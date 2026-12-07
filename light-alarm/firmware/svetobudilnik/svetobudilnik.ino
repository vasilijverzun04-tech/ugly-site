// ============================================================
//  СВЕТОВОЙ БУДИЛЬНИК ДЛЯ СТЕЛЛАЖА — ОСНОВНОЙ БЛОК (лежит в ящике)
//  ESP32 + лента WS2812B за стеллажом + DFPlayer Mini с динамиком.
//  Через Wi-Fi: точное время, погода, бра с лампой WiZ, устройства комнаты (WiZ, Shelly).
//  Управление — приложение «Рассвет» для iPhone и Mac (папка app/), оно ходит сюда
//  по домашней сети: http://svet.local/api/... Будильник, свет и звук живут здесь,
//  поэтому телефон можно выключить — рассвет всё равно начнётся.
//
//  Библиотеки (Arduino IDE -> Управлять библиотеками):
//    FastLED (Daniel Garcia), DFRobotDFPlayerMini (DFRobot)
//  Плата: ESP32 Dev Module (пакет плат esp32 от Espressif)
// ============================================================

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <time.h>
#include <sys/time.h>
#include <FastLED.h>
#include <DFRobotDFPlayerMini.h>
#include "config.h"
#include "net.h"

// ---------------------------------------------------------------- лента
constexpr int NUM_LEDS = LEDS_BOTTOM + LEDS_SIDE_1 + LEDS_TOP + LEDS_SIDE_2;
CRGB leds[NUM_LEDS];
float ledHeight[NUM_LEDS];          // 0 — низ стеллажа, 1 — верх

constexpr int LUT_N = 512;
float lut[LUT_N + 1][3];            // цвет рассвета, уже в «линейной» яркости 0..255

// Цвета рассвета (как видит глаз): темнота -> тёмно-красный -> оранжевый -> тёплый белый
const float STOPS[][4] = {
  {0.00f,   0,   0,   0},
  {0.10f,  40,   3,   0},
  {0.25f,  90,  12,   0},
  {0.42f, 160,  40,   4},
  {0.60f, 220,  90,  15},
  {0.78f, 255, 150,  50},
  {0.90f, 255, 190, 100},
  {1.00f, 255, 215, 150},
};
constexpr int N_STOPS = sizeof(STOPS) / sizeof(STOPS[0]);

// ---------------------------------------------------------------- остальное железо
DFRobotDFPlayerMini dfp;
bool dfOk = false;
Preferences prefs;

// ---------------------------------------------------------------- настройки
struct Settings {
  uint8_t alH, alM;      // время будильника
  bool    alOn;          // будильник включён
  uint8_t days;          // дни недели: бит 0 — воскресенье, 1 — понедельник … 6 — суббота
  uint8_t dur;           // длительность рассвета, мин
  uint8_t vol;           // громкость 0..30
} S;

void loadSettings() {
  prefs.begin("budilnik", true);
  S.alH  = prefs.getUChar("alH", DEFAULT_ALARM_HOUR);
  S.alM  = prefs.getUChar("alM", DEFAULT_ALARM_MINUTE);
  S.alOn = prefs.getBool("alOn", true);
  S.days = prefs.getUChar("days", 0x7F) & 0x7F;
  if (!S.days) S.days = 0x7F;
  S.dur  = prefs.getUChar("dur", DEFAULT_SUNRISE_MIN);
  S.vol  = prefs.getUChar("vol", DEFAULT_VOLUME);
  prefs.end();
}
void saveSettings() {
  prefs.begin("budilnik", false);
  prefs.putUChar("alH", S.alH);  prefs.putUChar("alM", S.alM);
  prefs.putBool("alOn", S.alOn); prefs.putUChar("dur", S.dur);
  prefs.putUChar("days", S.days);
  prefs.putUChar("vol", S.vol);
  prefs.end();
}

// ---------------------------------------------------------------- время
bool timeValid() { return time(nullptr) > 1600000000; }
double nowSec() { timeval tv; gettimeofday(&tv, nullptr); return tv.tv_sec + tv.tv_usec / 1e6; }

// Ближайший будильник, который ещё не «отзвенел» полностью (звонок + AUTO_OFF_MIN минут),
// с учётом дней недели. 0 — ни одного дня не выбрано.
time_t nextAlarm(time_t from) {
  if (!(S.days & 0x7F)) return 0;
  tm base; localtime_r(&from, &base);
  for (int d = -1; d <= 7; d++) {                 // со вчерашнего: поздний будильник мог ещё не закончиться
    tm t = base;
    t.tm_mday += d; t.tm_hour = S.alH; t.tm_min = S.alM; t.tm_sec = 0; t.tm_isdst = -1;
    time_t a = mktime(&t);
    tm chk; localtime_r(&a, &chk);
    if (!(S.days & (1 << chk.tm_wday))) continue;
    if (a + AUTO_OFF_MIN * 60L > from) return a;
  }
  return 0;
}

// ---------------------------------------------------------------- состояние будильника
enum Mode { IDLE, SUNRISE, RINGING };
Mode mode = IDLE;
time_t activeAlarm = 0;     // будильник, который сейчас идёт
time_t doneAlarm = 0;       // будильник, который уже выключили (чтобы не начать снова)
time_t snoozeUntil = 0;

// Вызывается при смене настроек/времени: уже прошедший сегодня будильник не запускаем
void armAlarm() {
  if (!timeValid()) return;
  time_t now = time(nullptr);
  time_t a = nextAlarm(now);
  doneAlarm = (a && now >= a) ? a : 0;
}

// ---------------------------------------------------------------- свет
constexpr int LAMP_STEPS = 20;
int   lampLevel = 0;        // 0..LAMP_STEPS, ночник/лампа (ползунок в приложении)
float shownQ = 0;           // плавно догоняет нужную яркость лампы
bool  ledsDark = true;

void buildLut() {
  for (int i = 0; i <= LUT_N; i++) {
    float q = (float)i / LUT_N;
    int k = 1;
    while (k < N_STOPS - 1 && q > STOPS[k][0]) k++;
    float t = (q - STOPS[k - 1][0]) / (STOPS[k][0] - STOPS[k - 1][0]);
    t = constrain(t, 0.0f, 1.0f);
    for (int c = 0; c < 3; c++) {
      float v = STOPS[k - 1][c + 1] + (STOPS[k][c + 1] - STOPS[k - 1][c + 1]) * t;
      lut[i][c] = powf(v / 255.0f, 2.2f) * 255.0f;   // гамма: так рассвет нарастает ровно для глаза
    }
  }
}

void buildHeights() {
  int i = 0;
  for (int k = 0; k < LEDS_BOTTOM; k++) ledHeight[i++] = 0;
  for (int k = 0; k < LEDS_SIDE_1; k++) ledHeight[i++] = (k + 0.5f) / LEDS_SIDE_1;
  for (int k = 0; k < LEDS_TOP; k++)    ledHeight[i++] = 1;
  for (int k = 0; k < LEDS_SIDE_2; k++) ledHeight[i++] = 1 - (k + 0.5f) / LEDS_SIDE_2;
}

// q — общий прогресс 0..1. sunShape — свет поднимается снизу вверх, как солнце.
void renderLeds(float q, bool sunShape) {
  static float target[NUM_LEDS][3];
  float totalMa = NUM_LEDS * 1.0f;                // ~1 мА на светодиод даже когда он тёмный
  for (int i = 0; i < NUM_LEDS; i++) {
    float lq = sunShape ? constrain(q * 1.35f - ledHeight[i] * 0.35f, 0.0f, 1.0f) : constrain(q, 0.0f, 1.0f);
    float f = lq * LUT_N;
    int a = (int)f; if (a >= LUT_N) a = LUT_N - 1;
    float t = f - a;
    for (int c = 0; c < 3; c++) {
      target[i][c] = lut[a][c] + (lut[a + 1][c] - lut[a][c]) * t;
      totalMa += target[i][c] / 255.0f * 20.0f;    // до 20 мА на канал
    }
  }
  float scale = totalMa > MAX_MILLIAMPS ? MAX_MILLIAMPS / totalMa : 1.0f;

  // Дробная яркость -> целые 0..255. Остаток переносим на соседний светодиод,
  // чтобы самое начало рассвета было плавным, а не ступеньками (и без мерцания).
  float err[3] = {0, 0, 0};
  bool any = false;
  for (int i = 0; i < NUM_LEDS; i++) {
    uint8_t out[3];
    for (int c = 0; c < 3; c++) {
      float v = target[i][c] * scale + err[c];
      int o = (int)(v + 0.5f);
      o = constrain(o, 0, 255);
      err[c] = v - o;
      out[c] = o;
      if (o) any = true;
    }
    leds[i] = CRGB(out[0], out[1], out[2]);
  }
  FastLED.show();
  ledsDark = !any;
}

void ledsOff() {
  if (ledsDark) return;
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  FastLED.show();
  ledsDark = true;
}

// ---------------------------------------------------------------- звук
bool soundOn = false;
uint32_t soundT0 = 0;
int soundVol = -1, soundVol0 = 0;

void startSound() {
  soundOn = true;
  soundT0 = millis();
  if (!dfOk || S.vol == 0) return;
  soundVol0 = min(5, (int)S.vol);
  soundVol = soundVol0;
  dfp.volume(soundVol);
  dfp.loop(1);                               // файл 0001.mp3 по кругу
}
void stopSound() {
  if (soundOn && dfOk) dfp.stop();
  soundOn = false;
}
void rampVolume() {
  if (!soundOn || !dfOk || S.vol == 0) return;
  float k = min(1.0f, (millis() - soundT0) / (VOLUME_RAMP_SEC * 1000.0f));
  int v = soundVol0 + (int)((S.vol - soundVol0) * k + 0.5f);
  if (v != soundVol) { soundVol = v; dfp.volume(v); }
}

// ---------------------------------------------------------------- состояние будильника: действия
void finishAlarm(bool keepLight) {
  stopSound();
  doneAlarm = activeAlarm;
  mode = IDLE;
  lampLevel = keepLight ? LAMP_STEPS : 0;
}

float sunProgress() {
  if (mode == RINGING) return 1;
  double start = activeAlarm - S.dur * 60.0;
  return constrain((float)((nowSec() - start) / (S.dur * 60.0)), 0.0f, 1.0f);
}

void updateAlarm() {
  static bool wasValid = false;
  if (!timeValid()) return;
  if (!wasValid) { wasValid = true; armAlarm(); }   // время только что появилось

  time_t now = time(nullptr);
  if (mode == IDLE && S.alOn) {
    time_t a = nextAlarm(now);
    if (a && a != doneAlarm && now >= a - S.dur * 60L) {
      activeAlarm = a;
      snoozeUntil = 0;
      lampLevel = 0;
      mode = now < a ? SUNRISE : RINGING;
    }
  }
  if (mode == SUNRISE && now >= activeAlarm) mode = RINGING;
  if (mode == RINGING) {
    if (now >= activeAlarm + AUTO_OFF_MIN * 60L) { finishAlarm(false); shownQ = 1; return; }
    if (!soundOn && now >= snoozeUntil) startSound();
    rampVolume();
  }
}

void updateLeds() {
  static uint32_t lastFrame = 0, lastMs = 0;
  uint32_t now = millis();
  if (now - lastFrame < 16) return;                   // ~60 кадров в секунду
  float dt = (now - lastMs) / 1000.0f; lastMs = now; lastFrame = now;
  if (dt > 0.2f) dt = 0.2f;

  if (mode != IDLE) { renderLeds(sunProgress(), true); return; }

  float target = (float)lampLevel / LAMP_STEPS;
  float speed = target < shownQ ? 1.5f : 4.0f;          // гаснет помедленнее
  shownQ += (target - shownQ) * min(1.0f, dt * speed);
  if (fabsf(target - shownQ) < 0.002f) shownQ = target;
  if (shownQ <= 0.0005f) { shownQ = 0; ledsOff(); return; }
  renderLeds(shownQ, false);
}

// ---------------------------------------------------------------- бра (лампа WiZ)
// Подхватывает конец рассвета, звонок и лампу стеллажа
void updateSconce() {
  if (!sconceConfigured()) return;
  LampState s = {false, 0, 0};
  auto light = [&](float k) {
    k = constrain(k, 0.0f, 1.0f);
    s.on = true;
    s.bright = (uint8_t)constrain((int)(1 + 99 * k + 0.5f), 1, 100);
    s.temp = (uint16_t)((SCONCE_TEMP_WARM + (SCONCE_TEMP_COOL - SCONCE_TEMP_WARM) * k) / 100 + 0.5f) * 100;   // шагами по 100 К
  };
  if (mode == SUNRISE) {
    float p = sunProgress();
    if (p >= SCONCE_START) light((p - SCONCE_START) / (1 - SCONCE_START));
  } else if (mode == RINGING) {
    light(1);
  } else if (lampLevel >= SCONCE_FROM_LEVEL) {
    light((float)(lampLevel - SCONCE_FROM_LEVEL + 1) / (LAMP_STEPS - SCONCE_FROM_LEVEL + 1));
  }
  setLampWant(s);
}

// ---------------------------------------------------------------- команды из приложения
bool volTest = false;
uint32_t volTestUntil = 0;

void cmdAlarm(int h, int m, bool on, int days) {
  S.alH = constrain(h, 0, 23); S.alM = constrain(m, 0, 59); S.alOn = on;
  if ((days & 0x7F) != 0) S.days = days & 0x7F;     // хотя бы один день должен остаться
  saveSettings(); armAlarm();
}
void cmdDuration(int v) { S.dur = constrain(v, 5, 60); saveSettings(); armAlarm(); }
void cmdVolume(int v) {
  S.vol = constrain(v, 0, 30); saveSettings();
  if (volTest && dfOk) { if (S.vol) dfp.volume(S.vol); else { dfp.stop(); volTest = false; } }
}
void cmdVolTest(bool on) {
  if (mode != IDLE || !dfOk) return;
  if (on && S.vol) { dfp.volume(S.vol); dfp.loop(1); volTest = true; volTestUntil = millis() + 8000; }
  else if (volTest) { dfp.stop(); volTest = false; }
}
void cmdLamp(int v) { if (mode == IDLE) lampLevel = constrain(v, 0, LAMP_STEPS); }
void cmdRoom(int k, bool on) {
  if (k < 0 || k >= roomN) return;
  roomCommand(k, on);
  if (roomItem(k).kind == ROOM_ALL_OFF && mode == IDLE) lampLevel = 0;   // и ленту тоже
}
void cmdSnooze() { if (mode == RINGING) { stopSound(); snoozeUntil = time(nullptr) + SNOOZE_MIN * 60; } }
void cmdAwake() { if (mode != IDLE) { shownQ = 1; finishAlarm(LAMP_AFTER_WAKE); } }
void cmdCancel() {
  if (mode == SUNRISE) {
    shownQ = (float)((nowSec() - (activeAlarm - S.dur * 60.0)) / (S.dur * 60.0));
    finishAlarm(false);
  }
}
// Время с телефона — когда блок сам его не знает (нет интернета или Wi-Fi роутера)
void cmdSetTime(long long epoch) {
  if (epoch < 1600000000LL) return;
  timeval tv = { (time_t)epoch, 0 };
  settimeofday(&tv, nullptr);
  armAlarm();
}

// ---------------------------------------------------------------- кнопка на стеллаже
// Рассвет или звонок — выключает будильник. Будильник молчит, а свет горит — гасит свет.
void updateButton() {
  static bool down = false;
  static uint32_t changed = 0;
  bool pressed = digitalRead(PIN_BUTTON) == LOW;
  uint32_t now = millis();
  if (pressed == down || now - changed < 40) return;    // дребезг контактов
  down = pressed; changed = now;
  if (!pressed) return;                                 // срабатываем на нажатие
  if (mode == SUNRISE) cmdCancel();
  else if (mode == RINGING) cmdAwake();
  else if (volTest) cmdVolTest(false);
  else lampLevel = 0;
  Serial.println("Кнопка");
}

// ---------------------------------------------------------------- состояние для приложения
// Сколько секунд до начала следующего рассвета (0 — будильник выключен или время неизвестно)
time_t upcomingAlarm() {
  if (!S.alOn || !timeValid()) return 0;
  time_t now = time(nullptr);
  time_t a = nextAlarm(now);
  if (a && a == doneAlarm) a = nextAlarm(a + AUTO_OFF_MIN * 60L);   // этот уже был — значит следующий
  return a;
}

const char* modeName() { return mode == SUNRISE ? "sunrise" : mode == RINGING ? "ringing" : "idle"; }

void jsonStr(String& o, const char* s) {
  o += '"';
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') { o += '\\'; o += *s; }
    else if ((uint8_t)*s >= 0x20) o += *s;
  }
  o += '"';
}

String stateJson() {
  char b[200];
  String o; o.reserve(1200);
  o += "{";
  if (timeValid()) {
    time_t n = time(nullptr); tm t; localtime_r(&n, &t);
    snprintf(b, sizeof b, "\"time\":{\"epoch\":%lld,\"y\":%d,\"mo\":%d,\"d\":%d,\"wd\":%d,\"h\":%d,\"m\":%d,\"s\":%d},",
             (long long)n, t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_wday, t.tm_hour, t.tm_min, t.tm_sec);
    o += b;
  } else o += "\"time\":null,";
  snprintf(b, sizeof b, "\"wifi\":%d,\"sound\":%d,\"sconce\":%d,\"sconceFrom\":%d,\"lampMax\":%d,\"snoozeMin\":%d,",
           WiFi.status() == WL_CONNECTED, dfOk, sconceConfigured(), SCONCE_FROM_LEVEL, LAMP_STEPS, SNOOZE_MIN);
  o += b;
  snprintf(b, sizeof b, "\"mode\":\"%s\",\"sun\":%d,", modeName(), mode != IDLE ? (int)(sunProgress() * 100) : 0);
  o += b;
  long snoozeLeft = 0;
  if (mode == RINGING && !soundOn && timeValid()) snoozeLeft = max(0L, (long)(snoozeUntil - time(nullptr)));
  time_t up = upcomingAlarm();
  long ringIn = up ? max(0L, (long)(up - time(nullptr))) : -1;
  snprintf(b, sizeof b, "\"snooze\":%ld,\"ringIn\":%ld,\"activeAt\":%lld,",
           snoozeLeft, ringIn, (long long)(mode != IDLE ? activeAlarm : 0));
  o += b;
  snprintf(b, sizeof b, "\"alarm\":{\"h\":%d,\"m\":%d,\"on\":%d,\"days\":%d},\"dur\":%d,\"vol\":%d,\"lamp\":%d,\"volTest\":%d,",
           S.alH, S.alM, S.alOn, S.days, S.dur, S.vol, lampLevel, volTest);
  o += b;
  Weather w = getWeather();
  if (WEATHER_ENABLED && w.valid && millis() - w.ms < 3 * 3600000UL) {     // старше 3 часов — не показываем
    snprintf(b, sizeof b, "\"wx\":{\"icon\":\"%s\",\"t\":%.1f,\"day\":%d},", weatherIcon(w.code), w.temp, w.isDay);
    o += b;
  } else o += "\"wx\":null,";
  int8_t st[ROOM_MAX_ITEMS]; uint8_t busy;
  roomSnapshot(st, busy);
  o += "\"room\":[";
  for (int k = 0; k < roomN; k++) {
    const RoomItem& it = roomItem(k);
    if (k) o += ',';
    o += "{\"name\":"; jsonStr(o, it.name);
    snprintf(b, sizeof b, ",\"icon\":\"%s\",\"all\":%d,\"state\":%d,\"busy\":%d}",
             roomIconName(it.icon), it.kind == ROOM_ALL_OFF, st[k], (busy >> k) & 1);
    o += b;
  }
  o += "]}";
  return o;
}

// ---------------------------------------------------------------- веб-сервер: API для приложения
//  GET /api/state                 — всё состояние в JSON
//  GET|POST /api/cmd?c=...        — команда, в ответ новое состояние:
//    alarm&h=7&m=0&on=1&days=127  dur&v=30  vol&v=20  test&v=1  lamp&v=0..20  room&i=0&on=1
//    snooze  awake  cancel  stop  time&t=<unix-время>
WebServer server(80);

void sendState() {
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", stateJson());
}

long argNum(const char* k, long d) { return server.hasArg(k) ? server.arg(k).toInt() : d; }

void handleCmd() {
  String c = server.arg("c");
  if (c == "alarm")       cmdAlarm(argNum("h", S.alH), argNum("m", S.alM), argNum("on", S.alOn) != 0, argNum("days", S.days));
  else if (c == "dur")    cmdDuration(argNum("v", S.dur));
  else if (c == "vol")    cmdVolume(argNum("v", S.vol));
  else if (c == "test")   cmdVolTest(argNum("v", 1) != 0);
  else if (c == "lamp")   cmdLamp(argNum("v", lampLevel));
  else if (c == "room")   cmdRoom(argNum("i", -1), argNum("on", 1) != 0);
  else if (c == "snooze") cmdSnooze();
  else if (c == "awake")  cmdAwake();
  else if (c == "cancel") cmdCancel();
  else if (c == "stop")   { if (mode == SUNRISE) cmdCancel(); else cmdAwake(); }   // «выключи будильник» для Siri
  else if (c == "time")   cmdSetTime(atoll(server.arg("t").c_str()));
  else { server.send(400, "text/plain", "unknown command"); return; }
  sendState();
}

void webBegin() {
  server.on("/", HTTP_GET, [] { server.send(200, "text/plain; charset=utf-8", "Светобудильник на связи. Управление — в приложении «Рассвет».\n"); });
  server.on("/api/state", HTTP_GET, sendState);
  server.on("/api/cmd", handleCmd);                 // GET и POST: GET удобен для «Быстрых команд» на iPhone
  server.onNotFound([] { server.send(404, "text/plain", "not found"); });
  server.begin();
  if (MDNS.begin(MDNS_NAME)) MDNS.addService("http", "tcp", 80);
}

// ---------------------------------------------------------------- старт
void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  loadSettings();
  buildLut();
  buildHeights();

  FastLED.addLeds<LED_TYPE, PIN_LED_DATA, COLOR_ORDER>(leds, NUM_LEDS);
  FastLED.setDither(DISABLE_DITHER);
  FastLED.setBrightness(255);
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  FastLED.show();

  Serial2.begin(9600, SERIAL_8N1, PIN_DF_RX, PIN_DF_TX);
  dfOk = dfp.begin(Serial2, true, true);
  if (dfOk) { dfp.setTimeOut(500); dfp.volume(0); }
  Serial.println(dfOk ? "DFPlayer OK" : "DFPlayer не найден (проверь провода и карту памяти)");

  WiFi.persistent(false);
  WiFi.setHostname(MDNS_NAME);
  if (strlen(WIFI_SSID)) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);                   // приложение отвечает быстрее
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    configTzTime(TZ_INFO, "pool.ntp.org", "ru.pool.ntp.org", "time.google.com");
  } else {
    // Без домашнего Wi-Fi блок сам раздаёт сеть, время берёт с телефона
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_NAME, AP_PASSWORD);
    setenv("TZ", TZ_INFO, 1);
    tzset();
    Serial.printf("Своя сеть «%s», приложение: http://192.168.4.1\n", AP_NAME);
  }
  netBegin();
  webBegin();
}

void loop() {
  static wl_status_t lastWifi = WL_IDLE_STATUS;
  if (WiFi.status() != lastWifi) {
    lastWifi = WiFi.status();
    if (lastWifi == WL_CONNECTED)
      Serial.printf("Wi-Fi: подключено. Приложение: http://%s.local или http://%s\n", MDNS_NAME, WiFi.localIP().toString().c_str());
  }
  server.handleClient();
  updateButton();
  updateAlarm();
  if (volTest && (mode != IDLE || millis() > volTestUntil)) { if (mode == IDLE && dfOk) dfp.stop(); volTest = false; }
  updateLeds();
  updateSconce();
  delay(1);
}
