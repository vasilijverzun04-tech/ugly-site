// ============================================================
//  СВЕТОВОЙ БУДИЛЬНИК ДЛЯ СТЕЛЛАЖА — ОСНОВНОЙ БЛОК (лежит в ящике)
//  ESP32 + лента WS2812B за стеллажом + DFPlayer Mini с динамиком.
//  Через Wi-Fi: точное время, погода, бра с лампой WiZ, устройства комнаты (WiZ, Shelly).
//  Часы с сенсорным экраном — отдельное устройство на другом конце комнаты,
//  связь по радио ESP-NOW (прошивка часов — в папке chasy/).
//  Основной блок — «мозг»: здесь будильник, свет, звук. Часы — экран и пульт.
//
//  Библиотеки (Arduino IDE -> Управлять библиотеками):
//    FastLED (Daniel Garcia), DFRobotDFPlayerMini (DFRobot)
//  Плата: ESP32 Dev Module (пакет плат esp32 от Espressif)
// ============================================================

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_arduino_version.h>
#include <Preferences.h>
#include <time.h>
#include <sys/time.h>
#include <FastLED.h>
#include <DFRobotDFPlayerMini.h>
#include "config.h"
#include "link_protocol.h"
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
  uint8_t dur;           // длительность рассвета, мин
  uint8_t vol;           // громкость 0..30
} S;

void loadSettings() {
  prefs.begin("budilnik", true);
  S.alH  = prefs.getUChar("alH", DEFAULT_ALARM_HOUR);
  S.alM  = prefs.getUChar("alM", DEFAULT_ALARM_MINUTE);
  S.alOn = prefs.getBool("alOn", true);
  S.dur  = prefs.getUChar("dur", DEFAULT_SUNRISE_MIN);
  S.vol  = prefs.getUChar("vol", DEFAULT_VOLUME);
  prefs.end();
}
void saveSettings() {
  prefs.begin("budilnik", false);
  prefs.putUChar("alH", S.alH);  prefs.putUChar("alM", S.alM);
  prefs.putBool("alOn", S.alOn); prefs.putUChar("dur", S.dur);
  prefs.putUChar("vol", S.vol);
  prefs.end();
}

// ---------------------------------------------------------------- время
bool timeValid() { return time(nullptr) > 1600000000; }
double nowSec() { timeval tv; gettimeofday(&tv, nullptr); return tv.tv_sec + tv.tv_usec / 1e6; }

// Ближайший будильник: сегодняшний, пока он ещё не «отзвенел» полностью, иначе завтрашний
time_t alarmFor(time_t now) {
  tm t; localtime_r(&now, &t);
  t.tm_hour = S.alH; t.tm_min = S.alM; t.tm_sec = 0; t.tm_isdst = -1;
  time_t a = mktime(&t);
  if (now >= a + AUTO_OFF_MIN * 60L) { t.tm_mday += 1; t.tm_isdst = -1; a = mktime(&t); }
  return a;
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
  time_t a = alarmFor(now);
  doneAlarm = (now >= a) ? a : 0;
}

// ---------------------------------------------------------------- свет
constexpr int LAMP_STEPS = 20;
int   lampLevel = 0;        // 0..LAMP_STEPS, ночник/лампа (ползунок на часах)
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
    time_t a = alarmFor(now);
    if (a != doneAlarm && now >= a - S.dur * 60L) {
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
// Подхватывает конец рассвета, звонок и лампу стеллажа с часов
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

// ---------------------------------------------------------------- радиосвязь с часами
const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
portMUX_TYPE linkMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool linkNew = false;
CmdPkt linkBuf;
uint32_t ackBoot = 0;        // последняя выполненная команда
uint16_t ackSeq = 0;
bool stateDirty = true;      // что-то поменялось — отправить часам сразу

static void onLinkData(const uint8_t* data, int len) {
  if (len != (int)sizeof(CmdPkt)) return;
  CmdPkt p; memcpy(&p, data, sizeof p);
  if (p.magic != LINK_MAGIC || p.type != PKT_CMD || p.group != LINK_GROUP) return;
  if (p.seq == 0) return;                    // «я тут» — ничего делать не надо
  portENTER_CRITICAL(&linkMux);
  linkBuf = p; linkNew = true;
  portEXIT_CRITICAL(&linkMux);
}
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t*, const uint8_t* data, int len) { onLinkData(data, len); }
#else
void onRecv(const uint8_t*, const uint8_t* data, int len) { onLinkData(data, len); }
#endif

void linkBegin() {
  if (esp_now_init() != ESP_OK) { Serial.println("ESP-NOW не запустился"); return; }
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BCAST, 6);
  peer.channel = 0;                          // текущий канал (канал роутера)
  peer.encrypt = false;
  esp_now_add_peer(&peer);
}

// ---------------------------------------------------------------- команды с часов
bool volTest = false;
uint32_t volTestUntil = 0;

void runCommand(const CmdPkt& c) {
  switch (c.cmd) {
    case CMD_ALARM:
      S.alH = constrain(c.a, 0, 23); S.alM = constrain(c.b, 0, 59); S.alOn = c.c != 0;
      saveSettings(); armAlarm();
      break;
    case CMD_DURATION: S.dur = constrain(c.a, 5, 60); saveSettings(); armAlarm(); break;
    case CMD_VOLUME:
      S.vol = constrain(c.a, 0, 30); saveSettings();
      if (volTest && dfOk) { if (S.vol) dfp.volume(S.vol); else dfp.stop(); }
      break;
    case CMD_VOL_TEST:
      if (mode != IDLE || !dfOk) break;
      if (c.a && S.vol) { dfp.volume(S.vol); dfp.loop(1); volTest = true; volTestUntil = millis() + 8000; }
      else if (volTest) { dfp.stop(); volTest = false; }
      break;
    case CMD_LAMP:
      if (mode == IDLE) lampLevel = constrain(c.a, 0, LAMP_STEPS);
      break;
    case CMD_ROOM:
      if (c.a >= 0 && c.a < roomN) {
        roomCommand(c.a, c.b != 0);
        if (roomItem(c.a).kind == ROOM_ALL_OFF && mode == IDLE) lampLevel = 0;   // и ленту тоже
      }
      break;
    case CMD_SNOOZE:
      if (mode == RINGING) { stopSound(); snoozeUntil = time(nullptr) + SNOOZE_MIN * 60; }
      break;
    case CMD_AWAKE:
      if (mode != IDLE) { shownQ = 1; finishAlarm(LAMP_AFTER_WAKE); }
      break;
    case CMD_CANCEL:
      if (mode == SUNRISE) {
        shownQ = (float)((nowSec() - (activeAlarm - S.dur * 60.0)) / (S.dur * 60.0));
        finishAlarm(false);
      }
      break;
    case CMD_SET_TIME: {
      time_t n = timeValid() ? time(nullptr) : 1767225600;   // если даты нет — 01.01.2026
      tm t; localtime_r(&n, &t);
      t.tm_hour = constrain(c.a, 0, 23); t.tm_min = constrain(c.b, 0, 59); t.tm_sec = 0; t.tm_isdst = -1;
      timeval tv = { mktime(&t), 0 };
      settimeofday(&tv, nullptr);
      armAlarm();
      break;
    }
  }
}

void handleLink() {
  if (!linkNew) return;
  CmdPkt p;
  portENTER_CRITICAL(&linkMux);
  p = linkBuf; linkNew = false;
  portEXIT_CRITICAL(&linkMux);
  if (p.boot == ackBoot && p.seq == ackSeq) return;   // эту уже выполнили (часы повторяют, пока не увидят ответ)
  runCommand(p);
  ackBoot = p.boot; ackSeq = p.seq;
  stateDirty = true;
}

// ---------------------------------------------------------------- состояние для часов
bool isDayTime() {
  if (!timeValid()) return true;
  time_t n = time(nullptr); tm t; localtime_r(&n, &t);
  return t.tm_hour >= DAY_FROM_HOUR && t.tm_hour < NIGHT_FROM_HOUR;
}

// Сколько секунд до начала следующего рассвета (0 — будильник выключен или время неизвестно)
uint32_t secondsToSunrise() {
  if (!S.alOn || !timeValid() || mode != IDLE) return 0;
  time_t now = time(nullptr);
  time_t a = alarmFor(now);
  if (a == doneAlarm) {                                   // сегодняшний уже был — значит завтра
    tm t; localtime_r(&a, &t); t.tm_mday += 1; t.tm_isdst = -1; a = mktime(&t);
  }
  long left = (long)(a - S.dur * 60L - now);
  return left > 0 ? (uint32_t)left : 1;
}

void buildState(StatePkt& p) {
  memset(&p, 0, sizeof p);
  p.magic = LINK_MAGIC; p.type = PKT_STATE; p.group = LINK_GROUP;
  if (timeValid()) {
    time_t n = time(nullptr); tm t; localtime_r(&n, &t);
    p.flags |= ST_TIME_VALID;
    p.year = t.tm_year + 1900; p.mon = t.tm_mon + 1; p.mday = t.tm_mday; p.wday = t.tm_wday;
    p.hour = t.tm_hour; p.min = t.tm_min; p.sec = t.tm_sec;
  }
  if (WiFi.status() == WL_CONNECTED) p.flags |= ST_WIFI;
  if (!isDayTime()) p.flags |= ST_NIGHT;
  if (dfOk) p.flags |= ST_SOUND;
  if (sconceConfigured()) p.flags |= ST_SCONCE;
  p.mode = mode == SUNRISE ? MODE_SUNRISE : mode == RINGING ? MODE_RINGING : MODE_IDLE;
  if (mode != IDLE) p.sunPct = (uint8_t)(sunProgress() * 100);
  if (mode == RINGING && !soundOn && timeValid()) {
    long left = (long)(snoozeUntil - time(nullptr));
    if (left > 0) { p.flags |= ST_SNOOZE; p.snoozeLeft = (uint16_t)left; }
  }
  p.alH = S.alH; p.alM = S.alM; p.alOn = S.alOn; p.dur = S.dur; p.vol = S.vol;
  p.lamp = lampLevel;
  p.sconceFrom = SCONCE_FROM_LEVEL;
  Weather w = getWeather();
  if (WEATHER_ENABLED && w.valid && millis() - w.ms < 3 * 3600000UL) {   // старше 3 часов — не показываем
    p.wx = weatherIcon(w.code); p.wxTemp10 = (int16_t)lroundf(w.temp * 10); p.wxDay = w.isDay;
  }
  p.roomN = roomN;
  roomSnapshot(p.roomState, p.roomBusy);
  p.alarmIn = secondsToSunrise();
  p.ackBoot = ackBoot; p.ackSeq = ackSeq;
}

void sendState() {
  static StatePkt last;
  static uint32_t lastSend = 0, lastRoom = 0;
  uint32_t ms = millis();
  StatePkt p; buildState(p);
  // Секунды меняются каждую секунду — это не повод слать чаще, чем 4 раза в секунду
  bool changed = memcmp(&p, &last, offsetof(StatePkt, sec)) != 0 ||
                 memcmp((uint8_t*)&p + offsetof(StatePkt, mode), (uint8_t*)&last + offsetof(StatePkt, mode),
                        sizeof p - offsetof(StatePkt, mode)) != 0;
  if (stateDirty || changed || ms - lastSend > 250) {
    esp_now_send(BCAST, (const uint8_t*)&p, sizeof p);
    last = p; lastSend = ms; stateDirty = false;
  }
  if (ms - lastRoom > 2000) {                  // названия устройств — раз в 2 секунды
    lastRoom = ms;
    RoomPkt r; memset(&r, 0, sizeof r);
    r.magic = LINK_MAGIC; r.type = PKT_ROOM; r.group = LINK_GROUP; r.n = roomN;
    for (int k = 0; k < roomN; k++) {
      r.it[k].icon = roomItem(k).icon;
      r.it[k].kind = roomItem(k).kind == ROOM_ALL_OFF ? RK_ALL_OFF : RK_SWITCH;
      strncpy(r.it[k].name, roomItem(k).name, sizeof r.it[k].name - 1);
    }
    esp_now_send(BCAST, (const uint8_t*)&r, sizeof r);
  }
}

// ---------------------------------------------------------------- старт
void setup() {
  Serial.begin(115200);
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
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);                     // иначе ESP-NOW пропускает пакеты от часов
  if (strlen(WIFI_SSID)) {
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    configTzTime(TZ_INFO, "pool.ntp.org", "ru.pool.ntp.org", "time.google.com");
  } else {
    esp_wifi_set_channel(LINK_CHANNEL, WIFI_SECOND_CHAN_NONE);
    setenv("TZ", TZ_INFO, 1);
    tzset();
  }
  linkBegin();
  netBegin();
  Serial.print("MAC основного блока: "); Serial.println(WiFi.macAddress());
}

void loop() {
  handleLink();
  updateAlarm();
  if (volTest && (mode != IDLE || millis() > volTestUntil)) { if (mode == IDLE && dfOk) dfp.stop(); volTest = false; }
  updateLeds();
  updateSconce();
  sendState();
  delay(1);
}
