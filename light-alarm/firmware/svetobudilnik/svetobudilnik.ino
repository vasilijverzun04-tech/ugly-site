// ============================================================
//  СВЕТОВОЙ БУДИЛЬНИК ДЛЯ СТЕЛЛАЖА
//  ESP32 + лента WS2812B за стеллажом + DFPlayer Mini с динамиком
//  + выносной модуль: часы TM1637 и крутилка (энкодер с кнопкой)
//
//  Управление крутилкой:
//    обычный режим:  крутить        — ночник/лампа (от тускло-красного до тёплого белого)
//                    нажать         — включить/выключить будильник
//                    держать 1 сек  — меню настроек (нажатие — следующий пункт)
//    во время рассвета: держать     — отменить сегодняшний рассвет
//    когда звенит:   нажать         — «ещё 5 минуточек» (свет остаётся)
//                    держать        — «я проснулся»
//
//  Библиотеки (Arduino IDE -> Управлять библиотеками):
//    FastLED (Daniel Garcia), TM1637 (Avishay Orpaz), DFRobotDFPlayerMini (DFRobot)
//  Плата: ESP32 Dev Module (пакет плат esp32 от Espressif)
// ============================================================

#include <WiFi.h>
#include <Preferences.h>
#include <time.h>
#include <sys/time.h>
#include <FastLED.h>
#include <TM1637Display.h>
#include <DFRobotDFPlayerMini.h>
#include "soc/gpio_reg.h"
#include "soc/soc.h"
#include "config.h"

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
TM1637Display display(PIN_DISP_CLK, PIN_DISP_DIO, DISP_BIT_DELAY);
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

// ---------------------------------------------------------------- крутилка
volatile int32_t encRaw = 0;
volatile uint8_t encState = 0;
int32_t encUsed = 0;

void IRAM_ATTR encISR() {
  static const int8_t T[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
  uint32_t in = REG_READ(GPIO_IN_REG);
  uint8_t s = (((in >> PIN_ENC_A) & 1) << 1) | ((in >> PIN_ENC_B) & 1);
  encState = ((encState << 2) | s) & 0x0F;
  encRaw += T[encState];
}
int readEncoder() {
  int32_t d = encRaw - encUsed;
  int steps = d / ENC_STEPS_PER_CLICK;
  encUsed += steps * ENC_STEPS_PER_CLICK;
  return ENC_REVERSE ? -steps : steps;
}

enum BtnEvt { B_NONE, B_SHORT, B_LONG };
bool btnRaw = false, btnDown = false, btnLongFired = false;
uint32_t btnRawT = 0, btnT0 = 0;

BtnEvt readButton() {
  bool raw = digitalRead(PIN_ENC_SW) == LOW;
  uint32_t now = millis();
  if (raw != btnRaw) { btnRaw = raw; btnRawT = now; }
  if (now - btnRawT > 25 && raw != btnDown) {
    btnDown = raw;
    if (btnDown) { btnT0 = now; btnLongFired = false; }
    else if (!btnLongFired) return B_SHORT;
  }
  if (btnDown && !btnLongFired && now - btnT0 > 900) { btnLongFired = true; return B_LONG; }
  return B_NONE;
}

// ---------------------------------------------------------------- экран
uint8_t chr(char c) {
  switch (c) {
    case 'A': return SEG_A | SEG_B | SEG_C | SEG_E | SEG_F | SEG_G;
    case 'b': return SEG_C | SEG_D | SEG_E | SEG_F | SEG_G;
    case 'C': return SEG_A | SEG_D | SEG_E | SEG_F;
    case 'd': return SEG_B | SEG_C | SEG_D | SEG_E | SEG_G;
    case 'E': return SEG_A | SEG_D | SEG_E | SEG_F | SEG_G;
    case 'F': return SEG_A | SEG_E | SEG_F | SEG_G;
    case 'H': return SEG_B | SEG_C | SEG_E | SEG_F | SEG_G;
    case 'I': return SEG_E | SEG_F;
    case 'L': return SEG_D | SEG_E | SEG_F;
    case 'n': return SEG_C | SEG_E | SEG_G;
    case 'o': return SEG_C | SEG_D | SEG_E | SEG_G;
    case 'O': return SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F;
    case 'P': return SEG_A | SEG_B | SEG_E | SEG_F | SEG_G;
    case 'r': return SEG_E | SEG_G;
    case 'S': return SEG_A | SEG_C | SEG_D | SEG_F | SEG_G;
    case 'u': return SEG_C | SEG_D | SEG_E;
    case '-': return SEG_G;
    case ' ': return 0;
    default:
      if (c >= '0' && c <= '9') return display.encodeDigit(c - '0');
      return 0;
  }
}
void textSegs(const char* s, uint8_t* seg) { for (int i = 0; i < 4; i++) seg[i] = chr(s[i]); }
void timeSegs(int h, int m, bool colon, uint8_t* seg) {
  seg[0] = display.encodeDigit(h / 10); seg[1] = display.encodeDigit(h % 10);
  seg[2] = display.encodeDigit(m / 10); seg[3] = display.encodeDigit(m % 10);
  if (colon) seg[1] |= 0x80;
}
void valueSegs(char letter, int v, uint8_t* seg) {
  char b[5]; snprintf(b, sizeof b, "%c%3d", letter, v); textSegs(b, seg);
}

// Временные надписи (до двух подряд)
uint8_t msgA[4], msgB[4];
uint32_t msgAUntil = 0, msgBUntil = 0;
void showMsg(const uint8_t* a, uint32_t msA, const uint8_t* b = nullptr, uint32_t msB = 0) {
  memcpy(msgA, a, 4); msgAUntil = millis() + msA;
  if (b) { memcpy(msgB, b, 4); msgBUntil = msgAUntil + msB; } else msgBUntil = 0;
}
void showText(const char* s, uint32_t ms = 1500) { uint8_t seg[4]; textSegs(s, seg); showMsg(seg, ms); }

uint8_t lastSeg[4] = {1, 2, 3, 4};
int lastBright = -1;
void pushDisplay(const uint8_t* seg, int bright) {     // bright: -1 выкл, 0..7
  if (bright == lastBright && memcmp(seg, lastSeg, 4) == 0) return;
  display.setBrightness(bright < 0 ? 0 : bright, bright >= 0);
  display.setSegments(seg);
  memcpy(lastSeg, seg, 4); lastBright = bright;
}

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
  showText("donE", 1000);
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
void menuSegs(uint8_t* seg) {
  uint32_t now = millis();
  bool label = now - menuItemT < 800;
  bool blinkOff = (now / 300) % 2 == 1 && now - menuTurnT > 600;   // мигает, пока не крутишь
  switch (menu) {
    case M_AL_H: case M_AL_M:
      if (menu == M_AL_H && label) { textSegs("ALAr", seg); return; }
      timeSegs(E.alH, E.alM, true, seg);
      if (blinkOff) { int o = menu == M_AL_H ? 0 : 2; seg[o] = 0; seg[o + 1] = o ? 0 : 0x80; }
      return;
    case M_CLK_H: case M_CLK_M:
      if (menu == M_CLK_H && label) { textSegs("CLoC", seg); return; }
      timeSegs(clkH, clkM, true, seg);
      if (blinkOff) { int o = menu == M_CLK_H ? 0 : 2; seg[o] = 0; seg[o + 1] = o ? 0 : 0x80; }
      return;
    case M_DUR:  valueSegs('d', E.dur, seg); return;      // d 30 — рассвет 30 минут
    case M_VOL:  valueSegs('u', E.vol, seg); return;      // u 20 — громкость
    case M_DISP: valueSegs('b', E.disp, seg); return;     // b  1 — яркость часов ночью
  }
}

// ---------------------------------------------------------------- обработка нажатий
void finishAlarm(bool keepLight) {
  stopSound();
  doneAlarm = activeAlarm;
  mode = IDLE;
  lampLevel = keepLight ? LAMP_STEPS : 0;
}

void handleInput() {
  int d = readEncoder();
  BtnEvt b = readButton();
  if (!d && b == B_NONE) return;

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
      showText(" OFF");
    } else if (b == B_SHORT) {
      uint8_t seg[4]; timeSegs(S.alH, S.alM, true, seg); showMsg(seg, 2000);
    }
    return;
  }
  if (mode == RINGING) {
    if (b == B_SHORT) {                                // ещё 5 минуточек
      stopSound();
      snoozeUntil = time(nullptr) + SNOOZE_MIN * 60;
      showText("SLEP", 2000);
    } else if (b == B_LONG) {                          // я проснулся
      shownQ = 1;
      finishAlarm(LAMP_AFTER_WAKE);
      showText(" HI ", 2000);
    }
    return;
  }

  // обычный режим
  if (d) {
    lampLevel = constrain(lampLevel + d, 0, LAMP_STEPS);
    uint8_t seg[4];
    if (lampLevel) valueSegs('L', lampLevel, seg); else textSegs("LOFF", seg);
    showMsg(seg, 1200);
  }
  if (b == B_SHORT) {
    S.alOn = !S.alOn;
    saveSettings();
    armAlarm();
    uint8_t a[4], t[4];
    textSegs(S.alOn ? " On " : " OFF", a);
    timeSegs(S.alH, S.alM, true, t);
    if (S.alOn) showMsg(a, 1000, t, 1500); else showMsg(a, 1200);
  }
  if (b == B_LONG) menuOpen();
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

void updateDisplay() {
  uint8_t seg[4];
  uint32_t ms = millis();
  int bright;
  if (menu >= 0) {
    if (ms - menuActT > 30000) { menuClose(); return; }   // забыли в меню — сохраняем и выходим
    menuSegs(seg);
    pushDisplay(seg, 5);
    return;
  }
  if (ms < msgAUntil) { pushDisplay(msgA, 5); return; }
  if (ms < msgBUntil) { pushDisplay(msgB, 5); return; }

  if (!timeValid()) {
    textSegs((ms / 500) % 2 ? "----" : "    ", seg);
    pushDisplay(seg, max(0, S.disp - 1));
    return;
  }
  timeval tv; gettimeofday(&tv, nullptr);
  tm t; localtime_r(&tv.tv_sec, &t);
  timeSegs(t.tm_hour, t.tm_min, tv.tv_usec < 500000, seg);

  if (mode != IDLE) {                                     // часы разгораются вместе с рассветом
    int from = S.disp ? S.disp - 1 : -1;
    bright = from + (int)((7 - from) * sunProgress() + 0.5f);
  } else {
    bright = S.disp ? S.disp - 1 : -1;
  }
  pushDisplay(seg, bright);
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

  display.setBrightness(5);
  { uint8_t s[4]; textSegs("HI  ", s); display.setSegments(s); }

  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  pinMode(PIN_ENC_SW, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), encISR, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), encISR, CHANGE);

  Serial2.begin(9600, SERIAL_8N1, PIN_DF_RX, PIN_DF_TX);
  dfOk = dfp.begin(Serial2, true, true);
  if (dfOk) { dfp.setTimeOut(500); dfp.volume(0); }
  Serial.println(dfOk ? "DFPlayer OK" : "DFPlayer не найден (проверь провода и карту памяти)");

  if (strlen(WIFI_SSID)) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    configTzTime(TZ_INFO, "pool.ntp.org", "ru.pool.ntp.org", "time.google.com");
  } else {
    setenv("TZ", TZ_INFO, 1);
    tzset();
  }
}

void loop() {
  handleInput();
  updateAlarm();
  updateLeds();
  updateDisplay();
  delay(1);
}
