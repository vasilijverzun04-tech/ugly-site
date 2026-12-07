// ============================================================
//  ИНТЕРНЕТ-ЧАСТЬ ОСНОВНОГО БЛОКА: погода и умный светильник.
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

bool sendYandex(const LampState& s) {
  WiFiClientSecure cli;
  cli.setInsecure();
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(cli, "https://api.iot.yandex.net/v1.0/devices/actions")) return false;
  http.addHeader("Authorization", String("Bearer ") + YANDEX_TOKEN);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(yandexBody(s));
  if (code != 200) Serial.printf("Алиса: ошибка %d %s\n", code, http.getString().c_str());
  http.end();
  return code == 200;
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

// ---------------------------------------------------------------- фоновая задача
void netTask(void*) {
  LampState sent = {false, 0, 0};          // при включении ничего не трогаем
  uint32_t lastLamp = 0, lastWeather = 0;
  bool weatherOnce = false;
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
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
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

void netBegin() {
  if (strlen(WIFI_SSID) == 0) return;      // без Wi-Fi ни погоды, ни светильника
  if (!WEATHER_ENABLED && !SMART_LAMP_TYPE) return;
  xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, 1, nullptr, 0);
}
