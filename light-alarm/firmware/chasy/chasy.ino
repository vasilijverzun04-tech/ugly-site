// ============================================================
//  ЧАСЫ С КРУТИЛКОЙ ДЛЯ СВЕТОВОГО БУДИЛЬНИКА (беспроводные)
//  ESP32-C3 SuperMini + матрица WS2812B 16x16 + энкодер KY-040
//  + аккумулятор 18650 с зарядкой TP4056.
//  Провода к основному блоку нет: связь по радио ESP-NOW. Сами часы ничего
//  не решают — показывают то, что прислал основной блок, и отправляют ему щелчки крутилки.
//
//  На зарядке: горят всегда.
//  На аккумуляторе: экран и радио спят (глубокий сон, ~десятки микроампер),
//  просыпаются, если покрутить/нажать крутилку, воткнуть зарядку — и сами к рассвету.
//
//  Библиотека: FastLED (Daniel Garcia)
//  Плата: ESP32C3 Dev Module (пакет esp32 от Espressif),
//         USB CDC On Boot: Enabled — чтобы видеть сообщения в мониторе порта
//  Прошивка: если часы спят, USB-порт платы «пропадает». Тогда зажми BOOT,
//            воткни USB, отпусти BOOT — и загружай.
// ============================================================

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_sleep.h>
#include <esp_arduino_version.h>
#include <FastLED.h>
#include "soc/gpio_reg.h"
#include "soc/soc.h"
#include "config.h"
#include "link_protocol.h"
#include "font.h"

constexpr int NUM = MATRIX_W * MATRIX_H;
CRGB leds[NUM];

// Переживает глубокий сон (обычная память при этом стирается)
RTC_DATA_ATTR InputPkt input;          // счётчики крутилки — основной блок не теряет нажатия
RTC_DATA_ATTR uint8_t savedChannel = 0;   // канал, на котором нашли основной блок

// ---------------------------------------------------------------- матрица
uint16_t XY(int x, int y) {
  if (MATRIX_FLIP_X) x = MATRIX_W - 1 - x;
  if (MATRIX_FLIP_Y) y = MATRIX_H - 1 - y;
  if (MATRIX_VERTICAL) {
    if (MATRIX_SERPENTINE && (x & 1)) y = MATRIX_H - 1 - y;
    return x * MATRIX_H + y;
  }
  if (MATRIX_SERPENTINE && (y & 1)) x = MATRIX_W - 1 - x;
  return y * MATRIX_W + x;
}
void px(int x, int y, CRGB c) {
  if (x < 0 || y < 0 || x >= MATRIX_W || y >= MATRIX_H) return;
  leds[XY(x, y)] = c;
}

const Glyph4* glyph4(char c) {
  for (const Glyph4& g : FONT4) if (g.c == c) return &g;
  return nullptr;
}

// Строка до 3 символов, по центру, высота 7, верх строки — y
void drawLine(const char* s, int y, CRGB c) {
  int n = strnlen(s, 3);
  if (!n) return;
  bool big = true;                               // две цифры — крупным шрифтом 5x7
  for (int i = 0; i < n; i++) if (s[i] < '0' || s[i] > '9') big = false;
  if (n > 2) big = false;
  int cw = big ? 5 : 4;
  int width = n * cw + (n - 1);
  int x0 = (MATRIX_W - width + 1) / 2;
  for (int i = 0; i < n; i++) {
    int x = x0 + i * (cw + 1);
    const uint8_t* rows = nullptr;
    if (big) rows = DIGIT5[s[i] - '0'];
    else if (const Glyph4* g = glyph4(s[i])) rows = g->rows;
    if (!rows) continue;                         // пробел или незнакомая буква
    for (int r = 0; r < 7; r++)
      for (int b = 0; b < cw; b++)
        if (rows[r] & (1 << (cw - 1 - b))) px(x + b, y + r, c);
  }
}

void drawIcon(uint8_t icon, int y, CRGB c) {
  if (icon == ICON_NONE || icon >= ICON_COUNT) return;
  const uint8_t* rows = ICONS[icon - 1];
  int x0 = (MATRIX_W - 7) / 2;
  for (int r = 0; r < 7; r++)
    for (int b = 0; b < 7; b++)
      if (rows[r] & (1 << (6 - b))) px(x0 + b, y + r, c);
}

// ---------------------------------------------------------------- питание
bool matrixOn = false;
int  powerLimit = 0;

bool onUsb() {
  if (!BATTERY_ENABLED) return true;
  return digitalRead(PIN_VBUS) == HIGH;
}

float batteryVolts() {
  if (!BATTERY_ENABLED) return 4.2f;
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(PIN_VBAT);
  return mv / 8 * VBAT_DIVIDER / 1000.0f;
}

// Примерный заряд Li-ion по напряжению (без нагрузки)
int batteryPercent(float v) {
  static const float T[][2] = {{3.30f, 0}, {3.60f, 10}, {3.70f, 25}, {3.78f, 45}, {3.87f, 60},
                               {3.97f, 75}, {4.08f, 90}, {4.18f, 100}};
  if (v <= T[0][0]) return 0;
  for (int i = 1; i < 8; i++)
    if (v < T[i][0]) return (int)(T[i - 1][1] + (T[i][1] - T[i - 1][1]) * (v - T[i - 1][0]) / (T[i][0] - T[i - 1][0]));
  return 100;
}

void matrixPower(bool on) {
  if (on == matrixOn) return;
  if (!on) { fill_solid(leds, NUM, CRGB::Black); FastLED.show(); }   // линия данных — в ноль
  if (BATTERY_ENABLED) digitalWrite(PIN_MATRIX_PWR, on ? HIGH : LOW);
  if (on) delay(5);
  matrixOn = on;
}

void updatePowerLimit(bool usb) {
  int ma = usb ? MAX_MILLIAMPS_USB : MAX_MILLIAMPS_BAT;
  if (ma == powerLimit) return;
  FastLED.setMaxPowerInVoltsAndMilliamps(usb ? 5 : 4, ma);
  powerLimit = ma;
}

// ---------------------------------------------------------------- приём экрана
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
ScreenPkt screen;
volatile uint32_t lastRxMs = 0;
volatile bool gotAny = false;

static void onData(const uint8_t* data, int len) {
  if (len != (int)sizeof(ScreenPkt)) return;
  ScreenPkt p; memcpy(&p, data, sizeof p);
  if (p.magic != LINK_MAGIC || p.type != PKT_SCREEN || p.group != LINK_GROUP) return;
  portENTER_CRITICAL(&mux);
  screen = p; lastRxMs = millis(); gotAny = true;
  portEXIT_CRITICAL(&mux);
}
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t*, const uint8_t* data, int len) { onData(data, len); }
#else
void onRecv(const uint8_t*, const uint8_t* data, int len) { onData(data, len); }
#endif

bool linked() { return gotAny && millis() - lastRxMs < 3000; }

ScreenPkt lastScreen() { portENTER_CRITICAL(&mux); ScreenPkt s = screen; portEXIT_CRITICAL(&mux); return s; }

// Пока не слышим основной блок — перебираем каналы Wi-Fi (он сидит на канале роутера)
uint32_t lastHop = 0, hopWait = 300;
uint8_t channel = 1;
void setChannel(uint8_t ch) {
  channel = ch;
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
}
void hopChannel() {
  if (linked()) { savedChannel = channel; return; }
  if (millis() - lastHop < hopWait) return;
  lastHop = millis();
  hopWait = 300;
  setChannel(channel % 13 + 1);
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

uint32_t inputChangedMs = 0;     // когда последний раз трогали крутилку (0 — с пробуждения не трогали)
bool btnRaw = false, btnDown = false, btnLongFired = false, btnIgnore = false;
uint32_t btnRawT = 0, btnT0 = 0;

void readInput() {
  int32_t d = encRaw - encUsed;
  int steps = d / ENC_STEPS_PER_CLICK;
  uint32_t now = millis();
  if (steps) {
    encUsed += steps * ENC_STEPS_PER_CLICK;
    input.turns += ENC_REVERSE ? -steps : steps;
    inputChangedMs = now;
  }
  bool raw = digitalRead(PIN_ENC_SW) == LOW;
  if (raw != btnRaw) { btnRaw = raw; btnRawT = now; }
  if (now - btnRawT > 25 && raw != btnDown) {
    btnDown = raw;
    if (btnDown) { btnT0 = now; btnLongFired = false; }
    else if (btnIgnore) btnIgnore = false;            // это было нажатие, которым будили — не считаем
    else if (!btnLongFired) { input.shorts++; inputChangedMs = now; }
  }
  if (btnDown && !btnIgnore && !btnLongFired && now - btnT0 > 900) { btnLongFired = true; input.longs++; inputChangedMs = now; }
}

// После изменения шлём часто (вдруг пакет потеряется), потом — раз в секунду
void sendInput() {
  static uint32_t lastSend = 0;
  uint32_t now = millis();
  uint32_t period = now - inputChangedMs < 1000 ? 60 : 1000;
  bool fresh = inputChangedMs > lastSend;                 // только что покрутили/нажали — шлём сразу
  if (!fresh && lastSend && now - lastSend < period) return;
  static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  esp_now_send(BCAST, (const uint8_t*)&input, sizeof input);
  lastSend = now;
}

// ---------------------------------------------------------------- картинка
uint32_t batteryScreenUntil = 0;
int  batteryPct = 100;
float batteryV = 4.2f;
bool lowBattery = false;

// Батарейка во весь экран: контур, заливка по заряду, ниже — проценты
void drawBattery(int pct, bool charging) {
  CRGB frame(16, 16, 16);
  CRGB fill = pct <= 15 ? CRGB(30, 0, 0) : pct <= 40 ? CRGB(25, 15, 0) : CRGB(0, 25, 0);
  for (int x = 3; x <= 11; x++) { px(x, 1, frame); px(x, 6, frame); }
  for (int y = 1; y <= 6; y++) { px(3, y, frame); px(11, y, frame); }
  px(12, 3, frame); px(12, 4, frame);
  int w = (pct * 7 + 50) / 100;
  for (int x = 0; x < w; x++) for (int y = 2; y <= 5; y++) px(4 + x, y, fill);
  if (charging) { px(7, 2, CRGB(30, 25, 0)); px(6, 3, CRGB(30, 25, 0)); px(7, 3, CRGB(30, 25, 0)); px(8, 3, CRGB(30, 25, 0));
                  px(7, 4, CRGB(30, 25, 0)); px(6, 5, CRGB(30, 25, 0)); }
  char b[4];
  if (lowBattery && !charging) snprintf(b, sizeof b, "LO");
  else snprintf(b, sizeof b, "%d", pct);
  drawLine(b, 8, fill);
}

void render() {
  static CRGB prev[NUM];
  if (!matrixOn) return;
  ScreenPkt s = lastScreen();
  uint32_t ms = millis();
  fill_solid(leds, NUM, CRGB::Black);

  if (BATTERY_ENABLED && ms < batteryScreenUntil) {
    drawBattery(batteryPct, onUsb());
  } else if (!linked()) {
    // нет связи с основным блоком — тихо мигаем точкой внизу
    if ((ms / 700) % 2) { px(7, 15, CRGB(2, 0, 0)); px(8, 15, CRGB(2, 0, 0)); }
  } else {
    CRGB c(s.r, s.g, s.b), c2(s.r2, s.g2, s.b2);
    bool hide = (ms / 350) % 2;
    bool topOn = !(s.blink & BLINK_TOP) || !hide;
    bool botOn = !(s.blink & BLINK_BOTTOM) || !hide;
    if (s.layout == LAYOUT_ICON) { if (topOn) drawIcon(s.icon, 0, c2); }
    else if (topOn) drawLine(s.top, 0, c);
    if (botOn) drawLine(s.bottom, 8, c);
    if ((s.blink & BLINK_DOT) && (ms / 500) % 2 == 0) { px(7, 7, c); px(8, 7, c); }
    for (int x = 0; x < s.bar && x < MATRIX_W; x++) px(x, 15, c2);
    // Уголок справа вверху: мигает красным — пора заряжать; зелёный — заряжается
    if (BATTERY_ENABLED) {
      if (!onUsb() && batteryPct <= 15 && (ms / 1000) % 2) px(MATRIX_W - 1, 0, CRGB(6, 0, 0));
      if (onUsb() && batteryV < 4.15f) px(MATRIX_W - 1, 0, CRGB(0, 3, 0));
    }
  }
  if (memcmp(prev, leds, sizeof leds) != 0) {
    FastLED.show();
    memcpy(prev, leds, sizeof leds);
  }
}

void bootTest() {
  fill_solid(leds, NUM, CRGB::Black);
  drawLine("HI", 4, CRGB(20, 8, 0));
  px(0, 0, CRGB(30, 0, 0));                       // красный — левый верхний
  px(MATRIX_W - 1, 0, CRGB(0, 30, 0));            // зелёный — правый верхний
  px(0, MATRIX_H - 1, CRGB(0, 0, 30));            // синий — левый нижний
  FastLED.show();
  delay(1500);
}

// ---------------------------------------------------------------- сон (только на аккумуляторе)
bool quietWake = false;          // проснулись по таймеру — только узнать, не пора ли рассвет
uint32_t wakeMs = 0;             // когда проснулись
uint32_t awakeUntil = 0;         // до какого момента экран горит
uint32_t sleepSecWanted = 0;

// На сколько секунд уснуть, чтобы не проспать рассвет. 0 — будить только крутилкой.
// Часы во сне идут неточно (до нескольких %), поэтому спим не до самого рассвета,
// а на 85% остатка — просыпаемся, сверяемся с основным блоком и снова засыпаем.
uint32_t sleepPlan(bool& stayUp) {
  stayUp = false;
  if (!gotAny) return 15 * 60;                     // основной блок не ответил — спросим через 15 минут
  ScreenPkt s = lastScreen();
  if (!s.alarmIn) return 0;                        // будильник выключен
  int32_t left = (int32_t)s.alarmIn - (int32_t)((millis() - lastRxMs) / 1000);
  if (left <= 30) { stayUp = true; return 0; }     // рассвет вот-вот — ждём не засыпая
  if (left > 600) return (uint32_t)(left * 0.85f);
  return (uint32_t)(left - 20);
}

void goSleep(uint32_t sec) {
  matrixPower(false);
  esp_now_deinit();
  WiFi.mode(WIFI_OFF);
  if (sec) esp_sleep_enable_timer_wakeup((uint64_t)sec * 1000000ULL);
  esp_deep_sleep_enable_gpio_wakeup(1ULL << PIN_ENC_SW, ESP_GPIO_WAKEUP_GPIO_LOW);
  esp_deep_sleep_enable_gpio_wakeup(1ULL << PIN_ENC_A,
                                    digitalRead(PIN_ENC_A) ? ESP_GPIO_WAKEUP_GPIO_LOW : ESP_GPIO_WAKEUP_GPIO_HIGH);
  esp_deep_sleep_enable_gpio_wakeup(1ULL << PIN_VBUS, ESP_GPIO_WAKEUP_GPIO_HIGH);
  Serial.printf("Сплю %u с\n", (unsigned)sec);
  Serial.flush();
  esp_deep_sleep_start();
}

void showBattery(uint32_t ms) {
  batteryV = batteryVolts();
  batteryPct = batteryPercent(batteryV);
  batteryScreenUntil = millis() + ms;
}

bool wasUsb = true;
void updatePower() {
  static uint32_t lastBat = 0;
  uint32_t now = millis();
  bool usb = onUsb();
  if (usb != wasUsb) { wasUsb = usb; awakeUntil = now + AWAKE_SEC * 1000U; if (usb) showBattery(1500); }
  if (now - lastBat > 30000) { lastBat = now; float v = batteryVolts(); batteryV = v; batteryPct = batteryPercent(v); }
  updatePowerLimit(usb);

  if (usb) { quietWake = false; matrixPower(true); lowBattery = false; return; }

  // Аккумулятор
  if (batteryV < BATTERY_LOW_V) lowBattery = true;
  if (lowBattery) {                                     // сел — показать «LO» и спать до зарядки
    if (!quietWake && now - wakeMs < 2500) { matrixPower(true); batteryScreenUntil = now + 100; return; }
    goSleep(0);
  }

  ScreenPkt s = lastScreen();
  bool keep = linked() && (s.flags & FLAG_KEEP_AWAKE);  // рассвет, звонок, меню, список…
  if (inputChangedMs) {
    quietWake = false;
    uint32_t until = inputChangedMs + AWAKE_SEC * 1000U;
    if ((int32_t)(until - awakeUntil) > 0) awakeUntil = until;
  }
  if (keep) { quietWake = false; awakeUntil = now + AWAKE_SEC * 1000U; }

  if (quietWake) {                                      // проверка по таймеру: экран не включаем
    bool stayUp = false;
    uint32_t sec = sleepPlan(stayUp);
    if (stayUp) return;
    if (linked() || now - wakeMs > 4000) goSleep(sec);  // узнали, что надо, или блок молчит
    return;
  }

  matrixPower(true);
  if ((int32_t)(now - awakeUntil) < 0 || btnDown) return;
  bool stayUp = false;
  uint32_t sec = sleepPlan(stayUp);
  if (stayUp) { quietWake = true; matrixPower(false); return; }
  goSleep(sec);
}

// ---------------------------------------------------------------- старт
void setup() {
  Serial.begin(115200);
  esp_sleep_wakeup_cause_t why = esp_sleep_get_wakeup_cause();
  bool coldBoot = why != ESP_SLEEP_WAKEUP_GPIO && why != ESP_SLEEP_WAKEUP_TIMER;

  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  pinMode(PIN_ENC_SW, INPUT_PULLUP);
  if (BATTERY_ENABLED) {
    pinMode(PIN_VBUS, INPUT);
    pinMode(PIN_MATRIX_PWR, OUTPUT);
    digitalWrite(PIN_MATRIX_PWR, LOW);
  }
  btnIgnore = digitalRead(PIN_ENC_SW) == LOW;           // разбудили кнопкой — это нажатие не считаем
  btnDown = btnRaw = btnIgnore;
  btnT0 = btnRawT = millis();
  encState = ((digitalRead(PIN_ENC_A) & 1) << 1) | (digitalRead(PIN_ENC_B) & 1);
  encState |= encState << 2;
  encRaw = encUsed = 0;
  inputChangedMs = 0;
  gotAny = false;
  matrixOn = false;
  powerLimit = 0;

  FastLED.addLeds<WS2812B, PIN_MATRIX, COLOR_ORDER>(leds, NUM);
  FastLED.setDither(DISABLE_DITHER);
  FastLED.setBrightness(255);
  updatePowerLimit(onUsb());

  wasUsb = onUsb();
  wakeMs = millis();
  awakeUntil = wakeMs + (coldBoot ? 30000UL : AWAKE_SEC * 1000U);   // после включения — 30 с, чтобы успеть прошить
  quietWake = why == ESP_SLEEP_WAKEUP_TIMER && !onUsb();
  showBattery(0);
  if (!quietWake) {
    matrixPower(true);
    if (coldBoot) bootTest();
    else if (BATTERY_ENABLED) showBattery(1000);              // проснулись от крутилки или зарядки — покажем заряд
  }

  attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), encISR, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), encISR, CHANGE);

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.disconnect();
  if (esp_now_init() != ESP_OK) Serial.println("ESP-NOW не запустился");
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {};
  memset(peer.peer_addr, 0xFF, 6);
  peer.channel = 0;
  peer.encrypt = false;
  esp_now_add_peer(&peer);
  if (savedChannel) setChannel(savedChannel);           // сначала пробуем канал, где нашли в прошлый раз
  lastHop = millis(); hopWait = 700;                    // и даём ему немного времени

  if (coldBoot || input.magic != LINK_MAGIC) {
    input.magic = LINK_MAGIC; input.type = PKT_INPUT; input.group = LINK_GROUP;
    input.boot = (uint32_t)random(1, 0x7FFFFFFF) ^ micros();
    input.turns = 0; input.shorts = input.longs = 0;
  }
  Serial.print("MAC часов: "); Serial.println(WiFi.macAddress());
}

void loop() {
  readInput();
  sendInput();
  hopChannel();
  if (BATTERY_ENABLED) updatePower();
  else matrixPower(true);
  render();
  delay(2);
}
