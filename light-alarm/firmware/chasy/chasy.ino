// ============================================================
//  ЧАСЫ С КРУТИЛКОЙ ДЛЯ СВЕТОВОГО БУДИЛЬНИКА (беспроводные)
//  ESP32-C3 SuperMini + матрица WS2812B 16x16 + энкодер KY-040.
//  Питание — USB-зарядка 5 В. Провода к основному блоку нет:
//  связь по радио ESP-NOW. Сами часы ничего не решают — они
//  показывают то, что прислал основной блок, и отправляют ему щелчки крутилки.
//
//  Библиотека: FastLED (Daniel Garcia)
//  Плата: ESP32C3 Dev Module (пакет esp32 от Espressif),
//         USB CDC On Boot: Enabled — чтобы видеть сообщения в мониторе порта
// ============================================================

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_arduino_version.h>
#include <FastLED.h>
#include "soc/gpio_reg.h"
#include "soc/soc.h"
#include "config.h"
#include "link_protocol.h"
#include "font.h"

constexpr int NUM = MATRIX_W * MATRIX_H;
CRGB leds[NUM];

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

// Пока не слышим основной блок — перебираем каналы Wi-Fi (он сидит на канале роутера)
void hopChannel() {
  static uint32_t lastHop = 0;
  static uint8_t ch = 1;
  if (linked() || millis() - lastHop < 300) return;
  lastHop = millis();
  ch = ch % 13 + 1;
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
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

InputPkt input;
uint32_t inputChangedMs = 0;
bool btnRaw = false, btnDown = false, btnLongFired = false;
uint32_t btnRawT = 0, btnT0 = 0;

void readInput() {
  int32_t d = encRaw - encUsed;
  int steps = d / ENC_STEPS_PER_CLICK;
  if (steps) {
    encUsed += steps * ENC_STEPS_PER_CLICK;
    input.turns += ENC_REVERSE ? -steps : steps;
    inputChangedMs = millis();
  }
  bool raw = digitalRead(PIN_ENC_SW) == LOW;
  uint32_t now = millis();
  if (raw != btnRaw) { btnRaw = raw; btnRawT = now; }
  if (now - btnRawT > 25 && raw != btnDown) {
    btnDown = raw;
    if (btnDown) { btnT0 = now; btnLongFired = false; }
    else if (!btnLongFired) { input.shorts++; inputChangedMs = now; }
  }
  if (btnDown && !btnLongFired && now - btnT0 > 900) { btnLongFired = true; input.longs++; inputChangedMs = now; }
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
void render() {
  static CRGB prev[NUM];
  ScreenPkt s;
  portENTER_CRITICAL(&mux); s = screen; portEXIT_CRITICAL(&mux);
  uint32_t ms = millis();
  fill_solid(leds, NUM, CRGB::Black);

  if (!linked()) {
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

// ---------------------------------------------------------------- старт
void setup() {
  Serial.begin(115200);
  FastLED.addLeds<WS2812B, PIN_MATRIX, COLOR_ORDER>(leds, NUM);
  FastLED.setDither(DISABLE_DITHER);
  FastLED.setBrightness(255);
  FastLED.setMaxPowerInVoltsAndMilliamps(5, MAX_MILLIAMPS);
  bootTest();

  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  pinMode(PIN_ENC_SW, INPUT_PULLUP);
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

  input.magic = LINK_MAGIC; input.type = PKT_INPUT; input.group = LINK_GROUP;
  input.boot = (uint32_t)random(1, 0x7FFFFFFF) ^ micros();
  Serial.print("MAC часов: "); Serial.println(WiFi.macAddress());
}

void loop() {
  readInput();
  sendInput();
  hopChannel();
  render();
  delay(2);
}
