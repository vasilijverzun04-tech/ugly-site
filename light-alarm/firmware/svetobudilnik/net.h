// ============================================================
//  ИНТЕРНЕТ-ЧАСТЬ ОСНОВНОГО БЛОКА: погода, бра (WiZ)
//  и умная комната (WiZ и Shelly). Всё, кроме погоды, — внутри
//  домашней сети, без облаков и аккаунтов.
//  Работает в отдельной задаче, чтобы медленная сеть
//  не мешала плавному рассвету.
// ============================================================
#pragma once
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <WiFiUdp.h>

#define ROOM_MAX_ITEMS 8

// Значки устройств комнаты (для ROOM_ITEMS в config.h)
enum : uint8_t { RICON_LAMP = 0, RICON_CHANDELIER, RICON_BULB, RICON_SOCKET, RICON_FAN, RICON_TV, RICON_SPEAKER, RICON_POWER, RICON_STAR };
const char* roomIconName(uint8_t i) {
  static const char* const N[] = {"lamp", "chandelier", "bulb", "socket", "fan", "tv", "speaker", "power", "star"};
  return i < sizeof N / sizeof N[0] ? N[i] : "bulb";
}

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

// Код погоды WMO -> значок для приложения
const char* weatherIcon(int c) {
  if (c <= 1) return "clear";
  if (c == 2) return "partly";
  if (c == 3) return "cloudy";
  if (c <= 48) return "fog";
  if ((c >= 71 && c <= 77) || c == 85 || c == 86) return "snow";
  if (c >= 95) return "storm";
  return "rain";
}

// ---------------------------------------------------------------- WiZ: лампы и розетки по домашней сети (UDP 38899)
WiFiUDP wizUdp;
bool wizUdpOpen = false;
void wizOpen() { if (!wizUdpOpen) { wizUdp.begin(38900); wizUdpOpen = true; } }

void wizSend(const char* ip, const String& m) {
  wizOpen();
  wizUdp.beginPacket(ip, 38899);
  wizUdp.write((const uint8_t*)m.c_str(), m.length());
  wizUdp.endPacket();
}

String wizMessage(const LampState& s) {
  char m[160];
  if (!s.on) snprintf(m, sizeof m, "{\"method\":\"setPilot\",\"params\":{\"state\":false}}");
  else snprintf(m, sizeof m, "{\"method\":\"setPilot\",\"params\":{\"state\":true,\"dimming\":%d,\"temp\":%d}}",
                max(10, (int)s.bright), (int)s.temp);
  return String(m);
}
String wizOnOff(bool on) {
  return String("{\"method\":\"setPilot\",\"params\":{\"state\":") + (on ? "true" : "false") + "}}";
}

// Ответ на getPilot: ..."result":{..."state":true,...}
int8_t parseWizState(const char* b) {
  const char* r = strstr(b, "\"result\"");
  if (!r) return -1;
  const char* s = strstr(r, "\"state\"");
  if (!s) return -1;
  s += 7;
  while (*s == ' ' || *s == ':') s++;
  if (strncmp(s, "true", 4) == 0) return 1;
  if (strncmp(s, "false", 5) == 0) return 0;
  return -1;
}

// ---------------------------------------------------------------- бра
const char* const SCONCE_IPS[] = SCONCE_WIZ_IPS;
bool sconceConfigured() { for (const char* ip : SCONCE_IPS) if (ip && *ip) return true; return false; }

void sendSconce(const LampState& s) {
  String m = wizMessage(s);
  for (int rep = 0; rep < 2; rep++)                // UDP может потеряться — шлём дважды
    for (const char* ip : SCONCE_IPS) if (ip && *ip) wizSend(ip, m);
}

// ---------------------------------------------------------------- Shelly (Plus / Gen3 / Mini): HTTP RPC
int8_t parseShellyOutput(const String& body) {
  int i = body.indexOf("\"output\":");
  if (i < 0) return -1;
  return body.substring(i + 9).startsWith("true") ? 1 : 0;
}
int8_t shellyGet(const char* ip) {
  HTTPClient http; WiFiClient cli;
  http.setTimeout(2000);
  if (!http.begin(cli, String("http://") + ip + "/rpc/Switch.GetStatus?id=0")) return -1;
  int code = http.GET();
  int8_t v = code == 200 ? parseShellyOutput(http.getString()) : -1;
  http.end();
  return v;
}
bool shellySet(const char* ip, bool on) {
  HTTPClient http; WiFiClient cli;
  http.setTimeout(2000);
  if (!http.begin(cli, String("http://") + ip + "/rpc/Switch.Set?id=0&on=" + (on ? "true" : "false"))) return false;
  int code = http.GET();
  http.end();
  if (code != 200) Serial.printf("Shelly %s: ошибка %d\n", ip, code);
  return code == 200;
}

// ---------------------------------------------------------------- умная комната
enum RoomKind : uint8_t { ROOM_WIZ = 1, ROOM_SHELLY, ROOM_ALL_OFF };
struct RoomItem { uint8_t kind; uint8_t icon; const char* name; const char* ip; };
const RoomItem ROOM_ALL[] = ROOM_ITEMS;
constexpr int ROOM_CFG = sizeof(ROOM_ALL) / sizeof(ROOM_ALL[0]);

int roomN = 0;                       // сколько устройств показываем (не больше ROOM_MAX_ITEMS)
int roomIdx[ROOM_MAX_ITEMS];         // их номера в ROOM_ALL
int8_t roomState[ROOM_MAX_ITEMS];    // -1 нет связи, 0 выкл, 1 вкл
uint8_t roomBusy = 0;                // биты: команда в пути
uint32_t roomSeen[ROOM_MAX_ITEMS];   // когда устройство последний раз ответило (millis)

struct RoomCmd { uint8_t k; bool on; };
RoomCmd roomQ[8];
int roomQHead = 0, roomQTail = 0;

void roomSetup() {
  roomN = 0;
  bool anyDevice = false;
  for (const RoomItem& it : ROOM_ALL) if (it.kind != ROOM_ALL_OFF && it.ip && *it.ip) anyDevice = true;
  for (int i = 0; i < ROOM_CFG && roomN < ROOM_MAX_ITEMS; i++) {
    const RoomItem& it = ROOM_ALL[i];
    bool ok = it.kind == ROOM_ALL_OFF ? anyDevice : (it.ip && *it.ip);
    if (!ok || strlen(WIFI_SSID) == 0) continue;
    roomState[roomN] = -1; roomSeen[roomN] = 0;
    roomIdx[roomN++] = i;
  }
}
const RoomItem& roomItem(int k) { return ROOM_ALL[roomIdx[k]]; }

void roomSnapshot(int8_t* st, uint8_t& busy) {
  portENTER_CRITICAL(&netMux);
  for (int k = 0; k < roomN; k++) st[k] = roomState[k];
  busy = roomBusy;
  portEXIT_CRITICAL(&netMux);
}

// Поставить команду в очередь (выполнит фоновая задача). Состояние показываем сразу.
void roomCommand(int k, bool on) {
  if (k < 0 || k >= roomN) return;
  portENTER_CRITICAL(&netMux);
  int next = (roomQTail + 1) % 8;
  if (next != roomQHead) {
    roomQ[roomQTail] = {(uint8_t)k, on};
    roomQTail = next;
    roomBusy |= 1 << k;
    if (roomItem(k).kind == ROOM_ALL_OFF) { for (int j = 0; j < roomN; j++) if (roomItem(j).kind != ROOM_ALL_OFF) roomState[j] = 0; }
    else roomState[k] = on;
  }
  portEXIT_CRITICAL(&netMux);
}

bool roomSet(int k, bool on) {
  const RoomItem& it = roomItem(k);
  if (it.kind == ROOM_WIZ) { String m = wizOnOff(on); wizSend(it.ip, m); wizSend(it.ip, m); return true; }
  if (it.kind == ROOM_SHELLY) return shellySet(it.ip, on);
  if (it.kind == ROOM_ALL_OFF) {
    bool ok = true;
    for (int j = 0; j < roomN; j++) if (roomItem(j).kind != ROOM_ALL_OFF) ok &= roomSet(j, false);
    sendSconce({false, 0, 0});
    return ok;
  }
  return true;
}

bool roomWork() {
  RoomCmd c; bool have = false;
  portENTER_CRITICAL(&netMux);
  if (roomQHead != roomQTail) { c = roomQ[roomQHead]; roomQHead = (roomQHead + 1) % 8; have = true; }
  portEXIT_CRITICAL(&netMux);
  if (!have) return false;
  bool ok = roomSet(c.k, c.on);
  portENTER_CRITICAL(&netMux);
  roomBusy &= ~(1 << c.k);
  if (!ok) roomState[c.k] = -1;
  portEXIT_CRITICAL(&netMux);
  return true;
}

// Спросить у всех устройств, включены ли они
void roomPoll() {
  // WiZ: шлём всем getPilot и 400 мс собираем ответы
  bool anyWiz = false;
  for (int k = 0; k < roomN; k++)
    if (roomItem(k).kind == ROOM_WIZ) { wizSend(roomItem(k).ip, "{\"method\":\"getPilot\",\"params\":{}}"); anyWiz = true; }
  if (anyWiz) {
    uint32_t t0 = millis();
    char buf[512];
    while (millis() - t0 < 400) {
      int n = wizUdp.parsePacket();
      if (n <= 0) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
      n = wizUdp.read((uint8_t*)buf, sizeof buf - 1);
      if (n <= 0) continue;
      buf[n] = 0;
      String from = wizUdp.remoteIP().toString();
      int8_t v = parseWizState(buf);
      for (int k = 0; k < roomN; k++)
        if (roomItem(k).kind == ROOM_WIZ && from == roomItem(k).ip && v >= 0) {
          portENTER_CRITICAL(&netMux);
          if (!(roomBusy & (1 << k))) roomState[k] = v;
          roomSeen[k] = millis();
          portEXIT_CRITICAL(&netMux);
        }
    }
  }
  for (int k = 0; k < roomN; k++) {
    const RoomItem& it = roomItem(k);
    if (it.kind == ROOM_SHELLY) {
      int8_t v = shellyGet(it.ip);
      portENTER_CRITICAL(&netMux);
      if (!(roomBusy & (1 << k))) roomState[k] = v;
      if (v >= 0) roomSeen[k] = millis();
      portEXIT_CRITICAL(&netMux);
    }
    if (it.kind == ROOM_WIZ && millis() - roomSeen[k] > 60000) {     // минуту молчит — «нет связи»
      portENTER_CRITICAL(&netMux); roomState[k] = -1; portEXIT_CRITICAL(&netMux);
    }
    while (roomWork()) {}                    // нажали, пока опрашивали, — сначала выполнить
  }
}

// ---------------------------------------------------------------- фоновая задача
void netTask(void*) {
  LampState sent = {false, 0, 0};          // при включении ничего не трогаем
  uint32_t lastLamp = 0, lastWeather = 0, lastPoll = 0;
  bool weatherOnce = false;
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      bool did = false;
      while (roomWork()) did = true;                       // нажатия в приложении — в первую очередь
      uint32_t now = millis();
      if (did) lastPoll = now - 13000;                     // через 2 с уточним, что получилось
      if (roomN && now - lastPoll > 15000) { roomPoll(); lastPoll = now; }
      if (sconceConfigured()) {
        LampState want = getLampWant();
        // Включить/выключить — сразу. Плавную яркость — не чаще раза в 2 с
        if (!(want == sent) && (want.on != sent.on || now - lastLamp > 2000)) {
          sendSconce(want); sent = want; lastLamp = now;
        }
      }
      if (WEATHER_ENABLED) {
        uint32_t period = getWeather().valid ? 15 * 60000UL : 60000UL;
        if (!weatherOnce || now - lastWeather > period) { fetchWeather(); lastWeather = now; weatherOnce = true; }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void netBegin() {
  roomSetup();
  if (strlen(WIFI_SSID) == 0) return;      // без Wi-Fi ни погоды, ни бра, ни комнаты
  if (!WEATHER_ENABLED && !sconceConfigured() && !roomN) return;
  xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, 1, nullptr, 0);
}
