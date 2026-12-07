// ============================================================
//  СВЕТОВОЙ БУДИЛЬНИК ДЛЯ СТЕЛЛАЖА — ОСНОВНОЙ БЛОК (лежит в ящике)
//  ESP32 + лента WS2812B за стеллажом + DFPlayer Mini с динамиком.
//  Через Wi-Fi: точное время, погода для часов, умный светильник (Алиса или WiZ).
//  Часы с крутилкой — отдельное устройство на другом конце комнаты,
//  связь по радио ESP-NOW (прошивка часов — в папке chasy/).
//
//  Управление крутилкой на часах:
//    обычный режим:  крутить        — ночник/лампа (от тускло-красного до тёплого белого)
//                    нажать         — список «умная комната»: будильник, люстра, розетки,
//                                     сценарии Алисы… (крутить — выбрать, нажать — вкл/выкл,
//                                     держать — закрыть). Если список пуст — вкл/выкл будильник.
//                    держать 1 сек  — меню настроек (нажатие — следующий пункт)
//    во время рассвета: держать     — отменить сегодняшний рассвет
//    когда звенит:   нажать         — «ещё 5 минуточек» (свет остаётся)
//                    держать        — «я проснулся»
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
  uint8_t disp;          // яркость часов ночью 0..8
} S;

void loadSettings() {
  prefs.begin("budilnik", true);
  S.alH  = prefs.getUChar("alH", DEFAULT_ALARM_HOUR);
  S.alM  = prefs.getUChar("alM", DEFAULT_ALARM_MINUTE);
  S.alOn = prefs.getBool("alOn", true);
  S.dur  = prefs.getUChar("dur", DEFAULT_SUNRISE_MIN);
  S.vol  = prefs.getUChar("vol", DEFAULT_VOLUME);
  S.disp = prefs.getUChar("disp", DEFAULT_DISPLAY_LEVEL);
  prefs.end();
}
void saveSettings() {
  prefs.begin("budilnik", false);
  prefs.putUChar("alH", S.alH);  prefs.putUChar("alM", S.alM);
  prefs.putBool("alOn", S.alOn); prefs.putUChar("dur", S.dur);
  prefs.putUChar("vol", S.vol);  prefs.putUChar("disp", S.disp);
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
int   lampLevel = 0;        // 0..LAMP_STEPS, ночник/лампа с крутилки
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

// ---------------------------------------------------------------- радиосвязь с часами
const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
portMUX_TYPE linkMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool linkNew = false;
InputPkt linkBuf;
uint32_t linkBoot = 0;
int32_t  linkTurns = 0;
uint16_t linkShorts = 0, linkLongs = 0;
uint32_t linkLastMs = 0;

static void onLinkData(const uint8_t* data, int len) {
  if (len != (int)sizeof(InputPkt)) return;
  InputPkt p; memcpy(&p, data, sizeof p);
  if (p.magic != LINK_MAGIC || p.type != PKT_INPUT || p.group != LINK_GROUP) return;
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

// Сколько щелчков и нажатий пришло с часов с прошлого раза
void linkPoll(int& turns, int& shorts, int& longs) {
  turns = shorts = longs = 0;
  if (!linkNew) return;
  InputPkt p;
  portENTER_CRITICAL(&linkMux);
  p = linkBuf; linkNew = false;
  portEXIT_CRITICAL(&linkMux);
  linkLastMs = millis();
  if (p.boot != linkBoot) {                  // часы только что включились — просто запоминаем
    linkBoot = p.boot; linkTurns = p.turns; linkShorts = p.shorts; linkLongs = p.longs;
    return;
  }
  turns  = p.turns - linkTurns;              linkTurns = p.turns;
  shorts = (uint16_t)(p.shorts - linkShorts); linkShorts = p.shorts;
  longs  = (uint16_t)(p.longs - linkLongs);   linkLongs = p.longs;
}

// ---------------------------------------------------------------- что показать на часах
ScreenPkt scr;
void scrReset() {
  memset(&scr, 0, sizeof scr);
  scr.magic = LINK_MAGIC; scr.type = PKT_SCREEN; scr.group = LINK_GROUP;
}
void scrColor(CRGB c)  { scr.r = c.r;  scr.g = c.g;  scr.b = c.b; }
void scrColor2(CRGB c) { scr.r2 = c.r; scr.g2 = c.g; scr.b2 = c.b; }
void scrText(char* dst, const char* s) { strncpy(dst, s, 3); dst[3] = 0; }
void scrTwo(const char* top, const char* bottom, CRGB c) {
  scrReset(); scr.layout = LAYOUT_TWO; scrText(scr.top, top); scrText(scr.bottom, bottom); scrColor(c); scrColor2(c);
}
void scrIcon(uint8_t icon, CRGB ic, const char* bottom, CRGB c) {
  scrReset(); scr.layout = LAYOUT_ICON; scr.icon = icon; scrText(scr.bottom, bottom); scrColor(c); scrColor2(ic);
}
void scrTime(int h, int m, CRGB c) {
  char a[4], b[4]; snprintf(a, sizeof a, "%02d", h); snprintf(b, sizeof b, "%02d", m);
  scrTwo(a, b, c);
}
void scrNum(uint8_t icon, CRGB ic, int v, CRGB c) {
  char b[4]; snprintf(b, sizeof b, "%d", v); scrIcon(icon, ic, b, c);
}

// Цвета. Ночью часы светят тускло-красным, чтобы не мешать спать.
const uint8_t NIGHT[9] = {0, 1, 2, 4, 8, 16, 32, 64, 128};
CRGB nightColor(uint8_t lvl) { uint8_t v = NIGHT[min((int)lvl, 8)]; return CRGB(v, v / 10, 0); }
uint8_t uiLevel() { return max((int)NIGHT[S.disp], 24); }             // меню и надписи — чуть ярче
CRGB uiOrange() { uint8_t m = uiLevel(); return CRGB(m, m * 2 / 5, 0); }
CRGB uiYellow() { uint8_t m = uiLevel(); return CRGB(m, m * 4 / 5, 0); }
CRGB uiBlue()   { uint8_t m = uiLevel(); return CRGB(0, m / 2, m); }
CRGB uiWhite()  { uint8_t m = uiLevel(); return CRGB(m, m * 3 / 4, m / 2); }

// День: часы ярче и показывают погоду. Ночью — только тускло-красное время.
bool isDayTime() {
  if (!timeValid()) return false;
  time_t n = time(nullptr); tm t; localtime_r(&n, &t);
  return t.tm_hour >= DAY_FROM_HOUR && t.tm_hour < NIGHT_FROM_HOUR;
}
bool displayAwake() { return isDayTime() || lampLevel > 0; }   // включил лампу ночью — значит не спишь
uint8_t dayLevel() { return mode != IDLE ? 60 : isDayTime() ? DAY_BRIGHTNESS : uiLevel(); }   // на звонке — поярче
CRGB dayColor() { uint8_t m = dayLevel(); return CRGB(m, m * 7 / 10, m * 2 / 5); }

// Погода: значок сверху, температура снизу
bool weatherScreen() {
  Weather w = getWeather();
  if (!w.valid || millis() - w.ms > 3 * 3600000UL) return false;   // старше 3 часов — не показываем
  uint8_t m = dayLevel();
  uint8_t icon; CRGB ic;
  int c = w.code;
  if (c <= 1)       { icon = w.isDay ? ICON_SUN : ICON_MOON; ic = w.isDay ? CRGB(m, m * 4 / 5, 0) : CRGB(m * 3 / 5, m * 3 / 5, m * 4 / 5); }
  else if (c <= 3)  { icon = ICON_CLOUD; ic = CRGB(m * 3 / 4, m * 3 / 4, m * 4 / 5); }
  else if (c <= 48) { icon = ICON_FOG;   ic = CRGB(m / 2, m / 2, m / 2); }
  else if ((c >= 71 && c <= 77) || c == 85 || c == 86) { icon = ICON_SNOW; ic = CRGB(m, m, m); }
  else if (c >= 95) { icon = ICON_STORM; ic = CRGB(m, m * 3 / 4, 0); }
  else              { icon = ICON_RAIN;  ic = CRGB(0, m / 2, m); }
  int t = (int)lroundf(w.temp);
  char b[8];
  if (t <= -10) snprintf(b, sizeof b, "%d", t);        // "-12" — на градус места нет
  else snprintf(b, sizeof b, "%d*", t);                // "-5°", "23°"
  CRGB tc = t <= 0 ? CRGB(m * 2 / 5, m * 7 / 10, m) : t >= 25 ? CRGB(m, m * 2 / 5, 0) : CRGB(m, m * 4 / 5, m * 3 / 5);
  scrIcon(icon, ic, b, tc);
  return true;
}

float sunProgress();

// Умный светильник: подхватывает конец рассвета, звонок и лампу с крутилки
void updateSmartLamp() {
  if (!SMART_LAMP_TYPE) return;
  LampState s = {false, 0, 0};
  auto light = [&](float k) {
    k = constrain(k, 0.0f, 1.0f);
    s.on = true;
    s.bright = (uint8_t)constrain((int)(1 + 99 * k + 0.5f), 1, 100);
    if (SMART_LAMP_TYPE == 1) s.bright = max(1, (s.bright + 2) / 5 * 5);   // Алисе — шагами по 5%
    s.temp = (uint16_t)((SMART_TEMP_WARM + (SMART_TEMP_COOL - SMART_TEMP_WARM) * k) / 100 + 0.5f) * 100;   // шагами по 100 К
  };
  if (mode == SUNRISE) {
    float p = sunProgress();
    if (SMART_LAMP_DIMMABLE && p >= SMART_LAMP_START) light((p - SMART_LAMP_START) / (1 - SMART_LAMP_START));
  } else if (mode == RINGING) {
    light(1);
  } else if (lampLevel >= SMART_LAMP_FROM_LEVEL) {
    light((float)(lampLevel - SMART_LAMP_FROM_LEVEL + 1) / (LAMP_STEPS - SMART_LAMP_FROM_LEVEL + 1));
  }
  setLampWant(s);
}

// Временные надписи (до двух подряд)
ScreenPkt msgA, msgB;
uint32_t msgAUntil = 0, msgBUntil = 0;
void showMsg(uint32_t ms) { msgA = scr; msgAUntil = millis() + ms; msgBUntil = 0; }
void showMsg2(uint32_t ms) { msgB = scr; msgBUntil = msgAUntil + ms; }

// ---------------------------------------------------------------- меню
enum MenuItem { M_AL_H, M_AL_M, M_DUR, M_VOL, M_DISP, M_CLK_H, M_CLK_M, M_COUNT };
int menu = -1;
uint32_t menuActT = 0, menuItemT = 0, menuTurnT = 0;
Settings E;                 // редактируемая копия
int clkH = 7, clkM = 0;
bool clkChanged = false;

bool clockItemsNeeded() { return strlen(WIFI_SSID) == 0 || !timeValid(); }

void menuEnterItem(int item) {
  if (menu == M_VOL && item != M_VOL && dfOk) dfp.stop();
  menu = item;
  menuItemT = millis();
  if (item == M_CLK_H && !timeValid()) clkChanged = true;   // часы ещё не знают время — запишем то, что выставили
  if (item == M_VOL && dfOk && E.vol > 0) { dfp.volume(E.vol); dfp.loop(1); }  // прослушать громкость
}
void menuOpen() {
  E = S;
  if (timeValid()) { time_t n = time(nullptr); tm t; localtime_r(&n, &t); clkH = t.tm_hour; clkM = t.tm_min; }
  clkChanged = false;
  menuActT = millis();
  menuEnterItem(M_AL_H);
}
void menuClose() {
  if (menu == M_VOL && dfOk) dfp.stop();
  menu = -1;
  S = E;
  saveSettings();
  if (clkChanged) {
    time_t n = timeValid() ? time(nullptr) : 1767225600;   // если даты нет — 01.01.2026
    tm t; localtime_r(&n, &t);
    t.tm_hour = clkH; t.tm_min = clkM; t.tm_sec = 0; t.tm_isdst = -1;
    timeval tv = { mktime(&t), 0 };
    settimeofday(&tv, nullptr);
  }
  armAlarm();
  scrIcon(ICON_CHECK, CRGB(0, uiLevel(), 0), "OK", uiOrange());
  showMsg(1000);
}
void menuNext() {
  int next = menu + 1;
  if (next == M_CLK_H && !clockItemsNeeded()) next = M_COUNT;
  if (next >= M_COUNT) menuClose(); else menuEnterItem(next);
}
void menuTurn(int d) {
  menuTurnT = millis();
  switch (menu) {
    case M_AL_H: E.alH = (E.alH + d + 24 * 10) % 24; break;
    case M_AL_M: E.alM = (E.alM + d + 60 * 10) % 60; break;
    case M_DUR:  E.dur = constrain(E.dur + d * 5, 5, 60); break;
    case M_VOL: {
      int prev = E.vol;
      E.vol = constrain(E.vol + d, 0, 30);
      if (dfOk) {
        if (!E.vol) dfp.stop();
        else { dfp.volume(E.vol); if (!prev) dfp.loop(1); }
      }
      break;
    }
    case M_DISP: E.disp = constrain(E.disp + d, 0, 8); break;
    case M_CLK_H: clkH = (clkH + d + 24 * 10) % 24; clkChanged = true; break;
    case M_CLK_M: clkM = (clkM + d + 60 * 10) % 60; clkChanged = true; break;
  }
}
void menuScreen() {
  uint32_t now = millis();
  bool label = now - menuItemT < 800;
  bool blink = now - menuTurnT > 600;        // пока крутишь — не мигает
  switch (menu) {
    case M_AL_H: case M_AL_M:
      if (menu == M_AL_H && label) { scrIcon(ICON_BELL, uiYellow(), "", uiOrange()); return; }
      scrTime(E.alH, E.alM, uiOrange());
      if (blink) scr.blink = menu == M_AL_H ? BLINK_TOP : BLINK_BOTTOM;
      return;
    case M_CLK_H: case M_CLK_M:
      if (menu == M_CLK_H && label) { scrIcon(ICON_CLOCK, uiBlue(), "", uiBlue()); return; }
      scrTime(clkH, clkM, uiBlue());
      if (blink) scr.blink = menu == M_CLK_H ? BLINK_TOP : BLINK_BOTTOM;
      return;
    case M_DUR:  scrNum(ICON_SUN, uiYellow(), E.dur, uiOrange()); return;      // рассвет, минут
    case M_VOL:  scrNum(ICON_SOUND, uiWhite(), E.vol, uiOrange()); return;     // громкость
    case M_DISP:                                                               // яркость часов ночью
      if (E.disp) scrNum(ICON_MOON, nightColor(E.disp), E.disp, nightColor(E.disp));
      else scrIcon(ICON_MOON, nightColor(1), "OFF", uiOrange());
      return;
  }
}

// ---------------------------------------------------------------- умная комната (список)
int room = -1;              // -1 — список закрыт; 0 — будильник; 1..roomN — пункты ROOM_ITEMS
uint32_t roomActT = 0;
uint16_t roomErrSeen = 0;

void roomOpen()  { room = 0; roomActT = millis(); roomRefreshWanted = true; }
void roomClose() { room = -1; }

void alarmToggle() {
  S.alOn = !S.alOn;
  saveSettings();
  armAlarm();
}

void roomScreen() {
  uint8_t m = uiLevel();
  CRGB off(m / 4 + 1, m / 4 + 1, m / 4 + 1);
  if (room == 0) {
    scrIcon(ICON_BELL, S.alOn ? uiYellow() : off, S.alOn ? "ON" : "OFF", uiOrange());
  } else {
    int i = roomIdx[room - 1];
    const RoomItem& it = ROOM_ALL[i];
    if (it.kind == ROOM_DEVICE) {
      int8_t st = roomGetState(i);
      scrIcon(it.icon, st == 1 ? uiYellow() : off, st == 1 ? "ON" : st == 0 ? "OFF" : "--", uiOrange());
    } else if (it.kind == ROOM_SCENARIO) {
      scrIcon(it.icon, uiBlue(), "GO", uiOrange());
    } else {
      scrIcon(it.icon, CRGB(m, 0, 0), "OFF", uiOrange());
    }
    if (roomIsBusy(i)) scr.blink = BLINK_BOTTOM;        // команда ещё в пути
  }
  scr.bar = (room + 1) * 16 / (roomN + 1);              // где мы в списке
}

void roomPress() {
  roomActT = millis();
  if (room == 0) {
    alarmToggle();
    if (S.alOn) { scrTime(S.alH, S.alM, uiOrange()); showMsg(1500); }   // напомнить, на сколько стоит
    return;
  }
  int i = roomIdx[room - 1];
  const RoomItem& it = ROOM_ALL[i];
  if (it.kind == ROOM_DEVICE) {
    roomCommand(i, roomGetState(i) != 1);
  } else if (it.kind == ROOM_SCENARIO) {
    roomCommand(i, true);
    scrIcon(ICON_CHECK, CRGB(0, uiLevel(), 0), "GO", uiOrange()); showMsg(1000);
  } else {
    roomCommand(i, false);
    lampLevel = 0;                                       // и лента тоже
    scrIcon(ICON_POWER, CRGB(uiLevel(), 0, 0), "OFF", uiOrange()); showMsg(1000);
  }
}

// ---------------------------------------------------------------- обработка нажатий
enum BtnEvt { B_NONE, B_SHORT, B_LONG };

void finishAlarm(bool keepLight) {
  stopSound();
  doneAlarm = activeAlarm;
  mode = IDLE;
  lampLevel = keepLight ? LAMP_STEPS : 0;
}

void handleEvent(int d, BtnEvt b) {
  if (menu >= 0) {
    menuActT = millis();
    if (d) menuTurn(d);
    if (b == B_SHORT) menuNext();
    if (b == B_LONG) menuClose();
    return;
  }

  if (mode == SUNRISE) {
    if (b == B_LONG) {                                 // отменить рассвет
      shownQ = (float)((nowSec() - (activeAlarm - S.dur * 60.0)) / (S.dur * 60.0));
      finishAlarm(false);
      scrIcon(ICON_SUN, uiYellow(), "OFF", uiOrange()); showMsg(1500);
    } else if (b == B_SHORT) {
      scrTime(S.alH, S.alM, uiOrange()); showMsg(2000);
    }
    return;
  }
  if (mode == RINGING) {
    if (b == B_SHORT) {                                // ещё 5 минуточек
      stopSound();
      snoozeUntil = time(nullptr) + SNOOZE_MIN * 60;
      scrNum(ICON_ZZZ, uiBlue(), SNOOZE_MIN, uiOrange()); showMsg(2000);
    } else if (b == B_LONG) {                          // я проснулся
      shownQ = 1;
      finishAlarm(LAMP_AFTER_WAKE);
      scrIcon(ICON_SMILE, uiYellow(), "HI", uiOrange()); showMsg(2000);
    }
    return;
  }

  if (room >= 0) {                                   // открыт список «умная комната»
    roomActT = millis();
    if (d) room = ((room + d) % (roomN + 1) + (roomN + 1) * 8) % (roomN + 1);
    if (b == B_SHORT) roomPress();
    if (b == B_LONG) roomClose();
    return;
  }

  // обычный режим
  if (d) {
    lampLevel = constrain(lampLevel + d, 0, LAMP_STEPS);
    if (lampLevel) scrNum(ICON_LAMP, uiYellow(), lampLevel, uiOrange());
    else scrIcon(ICON_LAMP, nightColor(2), "OFF", uiOrange());
    scr.bar = lampLevel * 16 / LAMP_STEPS;
    showMsg(1200);
  }
  if (b == B_SHORT && roomN > 0) { roomOpen(); return; }
  if (b == B_SHORT) {
    alarmToggle();
    scrIcon(ICON_BELL, S.alOn ? uiYellow() : nightColor(2), S.alOn ? "ON" : "OFF", uiOrange());
    showMsg(1000);
    if (S.alOn) { scrTime(S.alH, S.alM, uiOrange()); showMsg2(1500); }
  }
  if (b == B_LONG) menuOpen();
}

void handleInput() {
  int turns, shorts, longs;
  linkPoll(turns, shorts, longs);
  if (turns) handleEvent(turns, B_NONE);
  for (int i = 0; i < shorts && i < 5; i++) handleEvent(0, B_SHORT);
  for (int i = 0; i < longs && i < 5; i++) handleEvent(0, B_LONG);
}

// ---------------------------------------------------------------- логика будильника
void updateAlarm() {
  static bool wasValid = false;
  if (!timeValid()) return;
  if (!wasValid) { wasValid = true; armAlarm(); }   // время только что появилось

  time_t now = time(nullptr);
  if (mode == IDLE && menu < 0 && S.alOn) {
    time_t a = alarmFor(now);
    if (a != doneAlarm && now >= a - S.dur * 60L) {
      activeAlarm = a;
      snoozeUntil = 0;
      lampLevel = 0;
      roomClose();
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

float sunProgress() {
  if (mode == RINGING) return 1;
  double start = activeAlarm - S.dur * 60.0;
  return constrain((float)((nowSec() - start) / (S.dur * 60.0)), 0.0f, 1.0f);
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

// Собираем картинку для часов и отправляем по радио
void updateScreen() {
  static ScreenPkt last;
  static uint32_t lastSend = 0;
  uint32_t ms = millis();

  if (menu >= 0) {
    if (ms - menuActT > 30000) { menuClose(); return; }   // забыли в меню — сохраняем и выходим
    menuScreen();
  } else if (ms < msgAUntil) {
    scr = msgA;
  } else if (ms < msgBUntil) {
    scr = msgB;
  } else if (room >= 0) {
    if (ms - roomActT > ROOM_LIST_TIMEOUT_SEC * 1000UL) { roomClose(); return; }
    roomScreen();
  } else if (!timeValid()) {
    scrTwo("--", "--", nightColor(max((int)S.disp, 2)));
    scr.blink = BLINK_TOP | BLINK_BOTTOM;
  } else {
    time_t n = time(nullptr); tm t; localtime_r(&n, &t);
    CRGB c = displayAwake() ? dayColor() : nightColor(S.disp);
    if (mode != IDLE) {                                    // цифры разгораются вместе с рассветом
      float p = sunProgress();
      int i = (int)(min(1.0f, p + 0.15f) * LUT_N);
      CRGB s((uint8_t)(lut[i][0] * 0.4f), (uint8_t)(lut[i][1] * 0.4f), (uint8_t)(lut[i][2] * 0.4f));
      c = CRGB(max(c.r, s.r), max(c.g, s.g), max(c.b, s.b));
    }
    scrTime(t.tm_hour, t.tm_min, c);
    scr.blink = BLINK_DOT;
    if (mode == SUNRISE) scr.bar = (uint8_t)(sunProgress() * 16);
    // Погода: днём — 5 секунд из каждых 20, во время звонка — через раз по 4 секунды
    bool showW = mode == RINGING ? (n % 8) >= 4 : (mode == IDLE && displayAwake() && (n % 20) >= 15);
    if (showW && WEATHER_ENABLED) weatherScreen();
  }

  // Ошибка Алисы (нет интернета, неверный токен…) — коротко покажем
  if (roomErrors != roomErrSeen) {
    roomErrSeen = roomErrors;
    scrTwo("ERR", "", CRGB(uiLevel(), 0, 0)); showMsg(1500);
  }

  // Для часов на аккумуляторе: не засыпать, пока что-то происходит, и когда проснуться к рассвету
  if (mode != IDLE || menu >= 0 || room >= 0 || ms < msgAUntil || ms < msgBUntil) scr.flags |= FLAG_KEEP_AWAKE;
  scr.alarmIn = secondsToSunrise();

  if (memcmp(&scr, &last, sizeof scr) != 0 || ms - lastSend > 250) {
    esp_now_send(BCAST, (const uint8_t*)&scr, sizeof scr);
    last = scr;
    lastSend = ms;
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
  handleInput();
  updateAlarm();
  updateLeds();
  updateSmartLamp();
  updateScreen();
  delay(1);
}
