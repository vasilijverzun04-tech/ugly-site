// ============================================================
//  Платы Waveshare ESP32-S3-Touch-LCD-7 и ESP32-S3-Touch-LCD-4.3B:
//  экран 800x480 (RGB), сенсор GT911, расширитель выводов CH422G
//  (подсветка, сбросы). Пины и тайминги у обеих плат одинаковые — взяты
//  из библиотеки ESP32_Display_Panel (Espressif):
//  BOARD_WAVESHARE_ESP32_S3_TOUCH_LCD_7.h и ..._4_3_B.h
//
//  Библиотека для экрана: «GFX Library for Arduino» (moononournation).
// ============================================================
#pragma once
#include <Wire.h>
#include <Arduino_GFX_Library.h>
#include "gfx.h"

#define PIN_I2C_SDA    8
#define PIN_I2C_SCL    9
#define PIN_TOUCH_INT  4

// CH422G: у него не регистры, а отдельные I2C-адреса на каждую команду
#define CH422G_SET     0x24   // режим: бит 0 — выводы IO0..7 работают как выходы
#define CH422G_OUT     0x38   // состояние выводов IO0..7
#define EXIO_TP_RST    1      // сброс сенсора
#define EXIO_BL        2      // подсветка
#define EXIO_LCD_RST   3      // сброс экрана

Arduino_ESP32RGBPanel* rgbpanel = new Arduino_ESP32RGBPanel(
  5 /* DE */, 3 /* VSYNC */, 46 /* HSYNC */, 7 /* PCLK */,
  1 /* R0 */, 2 /* R1 */, 42 /* R2 */, 41 /* R3 */, 40 /* R4 */,
  39 /* G0 */, 0 /* G1 */, 45 /* G2 */, 48 /* G3 */, 47 /* G4 */, 21 /* G5 */,
  14 /* B0 */, 38 /* B1 */, 18 /* B2 */, 17 /* B3 */, 10 /* B4 */,
  0 /* hsync_polarity */, 8 /* hsync_front_porch */, 4 /* hsync_pulse_width */, 8 /* hsync_back_porch */,
  0 /* vsync_polarity */, 8 /* vsync_front_porch */, 4 /* vsync_pulse_width */, 8 /* vsync_back_porch */,
  1 /* pclk_active_neg */, 16000000 /* prefer_speed */);
Arduino_RGB_Display* gfx = new Arduino_RGB_Display(SCR_W, SCR_H, rgbpanel, 0 /* rotation */, true /* auto_flush */);

uint8_t exio = 0xFF;
void exioWrite() { Wire.beginTransmission(CH422G_OUT); Wire.write(exio); Wire.endTransmission(); }
void exioSet(int pin, bool high) { if (high) exio |= 1 << pin; else exio &= ~(1 << pin); exioWrite(); }

bool backlightOn = false;
void backlight(bool on) { if (on == backlightOn) return; backlightOn = on; exioSet(EXIO_BL, on); }

// ---------------------------------------------------------------- сенсор GT911
uint8_t gtAddr = 0x5D;
bool gtWriteReg(uint16_t reg, uint8_t v) {
  Wire.beginTransmission(gtAddr); Wire.write(reg >> 8); Wire.write(reg & 0xFF); Wire.write(v);
  return Wire.endTransmission() == 0;
}
bool gtReadReg(uint16_t reg, uint8_t* buf, int n) {
  Wire.beginTransmission(gtAddr); Wire.write(reg >> 8); Wire.write(reg & 0xFF);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)gtAddr, n) != n) return false;
  for (int i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

// Палец на экране? x, y — где. Опрашивать часто (раз в 10–20 мс).
bool touchRead(int& x, int& y) {
  static bool down = false;
  static int lx = 0, ly = 0;
  uint8_t st;
  if (!gtReadReg(0x814E, &st, 1)) return false;
  if (st & 0x80) {                         // свежие данные
    int n = st & 0x0F;
    if (n > 0) {
      uint8_t b[4];
      if (gtReadReg(0x8150, b, 4)) { lx = b[0] | (b[1] << 8); ly = b[2] | (b[3] << 8); down = true; }
    } else down = false;
    gtWriteReg(0x814E, 0);
  }
  x = lx; y = ly;
  if (TOUCH_SWAP_XY) { int t = x; x = y; y = t; }
  if (TOUCH_FLIP_X) x = SCR_W - 1 - x;
  if (TOUCH_FLIP_Y) y = SCR_H - 1 - y;
  if (SCREEN_ROTATE_180) { x = SCR_W - 1 - x; y = SCR_H - 1 - y; }
  return down;
}

// ---------------------------------------------------------------- запуск
bool boardBegin(bool showNow) {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  Wire.beginTransmission(CH422G_SET); Wire.write(0x01); Wire.endTransmission();   // IO0..7 — выходы
  exio = 0xFF;
  exio &= ~(1 << EXIO_BL);                                    // подсветку включим, когда будет картинка
  exioWrite();

  // Сброс сенсора: INT держим в 0 — тогда у GT911 адрес 0x5D
  pinMode(PIN_TOUCH_INT, OUTPUT); digitalWrite(PIN_TOUCH_INT, LOW); delay(10);
  exioSet(EXIO_TP_RST, false); delay(100);
  exioSet(EXIO_TP_RST, true); delay(200);
  pinMode(PIN_TOUCH_INT, INPUT);
  uint8_t id[4];
  if (!gtReadReg(0x8140, id, 4)) { gtAddr = 0x14; if (!gtReadReg(0x8140, id, 4)) Serial.println("Сенсор GT911 не отвечает"); }

  // Сброс экрана
  exioSet(EXIO_LCD_RST, false); delay(10);
  exioSet(EXIO_LCD_RST, true); delay(100);
  if (!gfx->begin()) { Serial.println("Экран не запустился"); return false; }
  gfx->fillScreen(0);
  if (showNow) backlight(true);
  return true;
}

// Отправить изменившиеся строки кадра на экран
void flushScreen() {
  int y0, y1;
  if (!dirtyRows(y0, y1)) return;
  if (!SCREEN_ROTATE_180) {
    gfx->draw16bitRGBBitmap(0, y0, fb + y0 * SCR_W, SCR_W, y1 - y0 + 1);
    return;
  }
  static uint16_t line[SCR_W];                 // экран вверх ногами: переворачиваем по строке
  for (int y = y0; y <= y1; y++) {
    const uint16_t* src = fb + y * SCR_W;
    for (int x = 0; x < SCR_W; x++) line[x] = src[SCR_W - 1 - x];
    gfx->draw16bitRGBBitmap(0, SCR_H - 1 - y, line, SCR_W, 1);
  }
}

// Глубокий сон: проснуться от касания (INT сенсора падает в 0) и/или по таймеру
bool touchWakeOk() { return digitalRead(PIN_TOUCH_INT) == HIGH; }
void enableTouchWake() { esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_TOUCH_INT, 0); }
