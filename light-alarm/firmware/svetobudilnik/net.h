// ============================================================
//  ИНТЕРНЕТ-ЧАСТЬ ОСНОВНОГО БЛОКА: погода, умный светильник
//  и умная комната (устройства и сценарии Алисы).
//  Работает в отдельной задаче, чтобы медленный интернет
//  не мешал плавному рассвету.
// ============================================================
#pragma once
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <WiFiUdp.h>

// ---------------------------------------------------------------- общие данные
struct LampState {
  bool on;
  uint8_t bright;      // 1..100 %
  uint16_t temp;       // цветовая температура, К
  bool operator==(const LampState& o) const { return on == o.on && (!on || (bright == o.bright && temp == o.temp)); }
};

struct Weather {
  bool valid;
  float temp;          // °C
  int code;            // код погоды WMO
  bool isDay;
  uint32_t ms;         // когда получена (millis)
};

portMUX_TYPE netMux = portMUX_INITIALIZER_UNLOCKED;
LampState lampWant = {false, 0, 0};
Weather weatherNow = {false, 0, 0, true, 0};

void setLampWant(const LampState& s) { portENTER_CRITICAL(&netMux); lampWant = s; portEXIT_CRITICAL(&netMux); }
LampState getLampWant() { portENTER_CRITICAL(&netMux); LampState s = lampWant; portEXIT_CRITICAL(&netMux); return s; }
Weather getWeather() { portENTER_CRITICAL(&netMux); Weather w = weatherNow; portEXIT_CRITICAL(&netMux); return w; }

// ---------------------------------------------------------------- погода (Open-Meteo, бесплатно, без ключа)
// Ищет "ключ": число после "current":{ в ответе
static bool jsonNumber(const String& body, int from, const char* key, float& out) {
  String k = String("\"") + key + "\":";
  int i = body.indexOf(k, from);
  if (i < 0) return false;
  out = body.substring(i + k.length()).toFloat();
  return true;
}

bool parseWeather(const String& body, Weather& w) {
  int c = body.indexOf("\"current\":{");
  if (c < 0) return false;
  float t, code, day = 1;
  if (!jsonNumber(body, c, "temperature_2m", t)) return false;
  if (!jsonNumber(body, c, "weather_code", code)) return false;
  jsonNumber(body, c, "is_day", day);
  w.valid = true; w.temp = t; w.code = (int)code; w.isDay = day > 0.5f; w.ms = millis();
  return true;
}

bool fetchWeather() {
  WiFiClientSecure cli;
  cli.setInsecure();                       // погода — не секрет, сертификат не проверяем
  HTTPClient http;
  http.setTimeout(8000);
  String url = String("https://api.open-meteo.com/v1/forecast?latitude=") + WEATHER_LAT +
               "&longitude=" + WEATHER_LON + "&current=temperature_2m,weather_code,is_day";
  if (!http.begin(cli, url)) return false;
  int code = http.GET();
  String body = code == 200 ? http.getString() : String("");
  http.end();
  Weather w;
  if (code != 200 || !parseWeather(body, w)) { Serial.printf("Погода: ошибка %d\n", code); return false; }
  portENTER_CRITICAL(&netMux); weatherNow = w; portEXIT_CRITICAL(&netMux);
  Serial.printf("Погода: %.1f°C, код %d\n", w.temp, w.code);
  return true;
}

// ---------------------------------------------------------------- умный светильник
const char* const YANDEX_IDS[] = YANDEX_DEVICE_IDS;
const char* const WIZ_IP_LIST[] = WIZ_IPS;

// 1) Через Алису: любой светильник/лампа/выключатель, добавленный в «Дом с Алисой»
String yandexBody(const LampState& s) {
  String acts = String("[{\"type\":\"devices.capabilities.on_off\",\"state\":{\"instance\":\"on\",\"value\":") +
                (s.on ? "true" : "false") + "}}";
  if (s.on && SMART_LAMP_DIMMABLE) {
    acts += String(",{\"type\":\"devices.capabilities.range\",\"state\":{\"instance\":\"brightness\",\"value\":") + String((int)s.bright) + "}}";
    acts += String(",{\"type\":\"devices.capabilities.color_setting\",\"state\":{\"instance\":\"temperature_k\",\"value\":") + String((int)s.temp) + "}}";
  }
  acts += "]";
  String body = "{\"devices\":[";
  bool first = true;
  for (const char* id : YANDEX_IDS) {
    if (!id || !*id) continue;
    if (!first) body += ",";
    body += String("{\"id\":\"") + id + "\",\"actions\":" + acts + "}";
    first = false;
  }
  body += "]}";
  return body;
}

// Запрос к API «Дома с Алисой». Возвращает код ответа (200 — всё хорошо)
int yandexRequest(const char* method, const String& url, const String& body, String* resp = nullptr) {
  WiFiClientSecure cli;
  cli.setInsecure();
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(cli, url)) return -1;
  http.addHeader("Authorization", String("Bearer ") + YANDEX_TOKEN);
  int code;
  if (strcmp(method, "GET") == 0) code = http.GET();
  else { http.addHeader("Content-Type", "application/json"); code = http.POST(body); }
  String r = http.getString();
  if (code != 200) Serial.printf("Алиса: ошибка %d %s\n", code, r.c_str());
  if (resp) *resp = r;
  http.end();
  return code;
}

bool sendYandex(const LampState& s) {
  return yandexRequest("POST", "https://api.iot.yandex.net/v1.0/devices/actions", yandexBody(s)) == 200;
}

// 2) Лампа WiZ — управляется прямо по домашней сети, без облака и ключей
String wizMessage(const LampState& s) {
  char m[160];
  if (!s.on) snprintf(m, sizeof m, "{\"method\":\"setPilot\",\"params\":{\"state\":false}}");
  else if (SMART_LAMP_DIMMABLE)
    snprintf(m, sizeof m, "{\"method\":\"setPilot\",\"params\":{\"state\":true,\"dimming\":%d,\"temp\":%d}}",
             max(10, (int)s.bright), (int)s.temp);
  else snprintf(m, sizeof m, "{\"method\":\"setPilot\",\"params\":{\"state\":true}}");
  return String(m);
}

bool sendWiz(const LampState& s) {
  WiFiUDP udp;
  String m = wizMessage(s);
  for (int rep = 0; rep < 2; rep++)                // UDP может потеряться — шлём дважды
    for (const char* ip : WIZ_IP_LIST) {
      if (!ip || !*ip) continue;
      udp.beginPacket(ip, 38899);
      udp.write((const uint8_t*)m.c_str(), m.length());
      udp.endPacket();
    }
  return true;
}

bool sendLamp(const LampState& s) {
  if (SMART_LAMP_TYPE == 1) return sendYandex(s);
  if (SMART_LAMP_TYPE == 2) return sendWiz(s);
  return true;
}


// ---------------------------------------------------------------- умная комната (список на часах)
enum RoomKind : uint8_t { ROOM_DEVICE = 1, ROOM_SCENARIO, ROOM_ALL_OFF };
struct RoomItem { uint8_t kind; uint8_t icon; const char* id; };
const RoomItem ROOM_ALL[] = ROOM_ITEMS;
constexpr int ROOM_MAX = sizeof(ROOM_ALL) / sizeof(ROOM_ALL[0]);

int roomN = 0;                       // сколько пунктов реально показываем
int roomIdx[ROOM_MAX];               // их номера в ROOM_ALL
int8_t roomState[ROOM_MAX];          // -1 неизвестно, 0 выключено, 1 включено
bool roomBusy[ROOM_MAX];             // команда ещё не дошла
volatile bool roomRefreshWanted = false;
volatile uint16_t roomErrors = 0;

struct RoomCmd { uint8_t item; bool on; };
RoomCmd roomQ[8];
int roomQHead = 0, roomQTail = 0;

void roomSetup() {
  roomN = 0;
  if (strlen(YANDEX_TOKEN) == 0 || strlen(WIFI_SSID) == 0) return;
  bool anyDevice = false;
  for (const RoomItem& it : ROOM_ALL) if (it.kind == ROOM_DEVICE && it.id && *it.id) anyDevice = true;
  for (int i = 0; i < ROOM_MAX; i++) {
    roomState[i] = -1; roomBusy[i] = false;
    const RoomItem& it = ROOM_ALL[i];
    bool ok = it.kind == ROOM_ALL_OFF ? anyDevice : (it.id && *it.id);
    if (ok) roomIdx[roomN++] = i;
  }
}

int8_t roomGetState(int i) { portENTER_CRITICAL(&netMux); int8_t v = roomState[i]; portEXIT_CRITICAL(&netMux); return v; }
bool roomIsBusy(int i) { portENTER_CRITICAL(&netMux); bool v = roomBusy[i]; portEXIT_CRITICAL(&netMux); return v; }

// Поставить команду в очередь (выполнит фоновая задача). on — для устройства.
void roomCommand(int i, bool on) {
  portENTER_CRITICAL(&netMux);
  int next = (roomQTail + 1) % 8;
  if (next != roomQHead) {
    roomQ[roomQTail] = {(uint8_t)i, on};
    roomQTail = next;
    roomBusy[i] = true;
    if (ROOM_ALL[i].kind == ROOM_DEVICE) roomState[i] = on;            // сразу показываем новое
    if (ROOM_ALL[i].kind == ROOM_ALL_OFF)
      for (int k = 0; k < ROOM_MAX; k++) if (ROOM_ALL[k].kind == ROOM_DEVICE) roomState[k] = 0;
  }
  portEXIT_CRITICAL(&netMux);
}

// Ответ GET /v1.0/devices/{id}: ищем "instance":"on" и рядом "value":true/false
int8_t parseOnOff(const String& body) {
  const char* b = body.c_str();
  if (strstr(b, "\"offline\"")) return -1;                  // устройство не в сети
  for (const char* p = strstr(b, "\"instance\""); p; p = strstr(p + 1, "\"instance\"")) {
    const char* q = p + 10;
    while (*q == ' ' || *q == ':') q++;
    if (strncmp(q, "\"on\"", 4) != 0) continue;
    const char* v = strstr(q, "\"value\"");
    if (!v) return -1;
    v += 7;
    while (*v == ' ' || *v == ':') v++;
    if (strncmp(v, "true", 4) == 0) return 1;
    if (strncmp(v, "false", 5) == 0) return 0;
    return -1;
  }
  return -1;
}

String roomOnOffBody(const char* const* ids, int n, bool on) {
  String body = "{\"devices\":[";
  for (int k = 0; k < n; k++) {
    if (k) body += ",";
    body += String("{\"id\":\"") + ids[k] + "\",\"actions\":[{\"type\":\"devices.capabilities.on_off\",\"state\":{\"instance\":\"on\",\"value\":" +
            (on ? "true" : "false") + "}}]}";
  }
  body += "]}";
  return body;
}

bool roomRun(const RoomCmd& c) {
  const RoomItem& it = ROOM_ALL[c.item];
  if (it.kind == ROOM_DEVICE)
    return yandexRequest("POST", "https://api.iot.yandex.net/v1.0/devices/actions", roomOnOffBody(&it.id, 1, c.on)) == 200;
  if (it.kind == ROOM_SCENARIO)
    return yandexRequest("POST", String("https://api.iot.yandex.net/v1.0/scenarios/") + it.id + "/actions", "") == 200;
  if (it.kind == ROOM_ALL_OFF) {
    const char* ids[ROOM_MAX]; int n = 0;
    for (const RoomItem& d : ROOM_ALL) if (d.kind == ROOM_DEVICE && d.id && *d.id) ids[n++] = d.id;
    return n == 0 || yandexRequest("POST", "https://api.iot.yandex.net/v1.0/devices/actions", roomOnOffBody(ids, n, false)) == 200;
  }
  return true;
}

// Выполнить одну команду из очереди. true — что-то сделали
bool roomWork() {
  RoomCmd c; bool have = false;
  portENTER_CRITICAL(&netMux);
  if (roomQHead != roomQTail) { c = roomQ[roomQHead]; roomQHead = (roomQHead + 1) % 8; have = true; }
  portEXIT_CRITICAL(&netMux);
  if (!have) return false;
  bool ok = roomRun(c);
  portENTER_CRITICAL(&netMux);
  roomBusy[c.item] = false;
  if (!ok) { roomErrors++; if (ROOM_ALL[c.item].kind == ROOM_DEVICE) roomState[c.item] = -1; }
  portEXIT_CRITICAL(&netMux);
  return true;
}

// Узнать, что сейчас включено (когда открывают список на часах)
void roomRefresh() {
  for (int k = 0; k < roomN; k++) {
    int i = roomIdx[k];
    if (ROOM_ALL[i].kind != ROOM_DEVICE) continue;
    String r;
    int code = yandexRequest("GET", String("https://api.iot.yandex.net/v1.0/devices/") + ROOM_ALL[i].id, "", &r);
    int8_t v = code == 200 ? parseOnOff(r) : -1;
    portENTER_CRITICAL(&netMux);
    if (!roomBusy[i]) roomState[i] = v;          // пока команда в пути — не затираем
    portEXIT_CRITICAL(&netMux);
    if (roomQHead != roomQTail) roomWork();      // нажали, пока обновлялись — сначала выполнить
  }
}

// ---------------------------------------------------------------- фоновая задача
void netTask(void*) {
  LampState sent = {false, 0, 0};          // при включении ничего не трогаем
  uint32_t lastLamp = 0, lastWeather = 0;
  bool weatherOnce = false;
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      while (roomWork()) {}                          // нажатия на часах — в первую очередь
      if (roomRefreshWanted) { roomRefreshWanted = false; roomRefresh(); }
      uint32_t now = millis();
      if (WEATHER_ENABLED) {
        uint32_t period = getWeather().valid ? 15 * 60000UL : 60000UL;
        if (!weatherOnce || now - lastWeather > period) { fetchWeather(); lastWeather = now; weatherOnce = true; }
      }
      if (SMART_LAMP_TYPE) {
        LampState want = getLampWant();
        // Включить/выключить — сразу. Плавную яркость — не чаще раза в 15 с (Алиса) / 2 с (WiZ)
        uint32_t gap = SMART_LAMP_TYPE == 1 ? 15000 : 2000;
        if (!(want == sent) && (want.on != sent.on || now - lastLamp > gap)) {
          if (sendLamp(want)) sent = want;
          lastLamp = now;
        }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void netBegin() {
  roomSetup();
  if (strlen(WIFI_SSID) == 0) return;      // без Wi-Fi ни погоды, ни светильника, ни комнаты
  if (!WEATHER_ENABLED && !SMART_LAMP_TYPE && !roomN) return;
  xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, 1, nullptr, 0);
}
