// ============================================================
//  Рисование для экрана часов: кадр рисуется в памяти (PSRAM),
//  потом на экран уходят только изменившиеся строки.
//  Текст и значки — со сглаживанием (assets.h).
// ============================================================
#pragma once
#include <stdint.h>
#include <string.h>
#include "assets.h"

constexpr int SCR_W = 800, SCR_H = 480;

uint16_t* fb = nullptr;       // то, что рисуем сейчас
uint16_t* shown = nullptr;    // то, что уже на экране

constexpr uint16_t RGB(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// Смешать цвет c с тем, что уже нарисовано, прозрачность a = 0..15
inline void blendPx(int x, int y, uint16_t c, uint8_t a) {
  if ((unsigned)x >= (unsigned)SCR_W || (unsigned)y >= (unsigned)SCR_H || !a) return;
  uint16_t* p = fb + y * SCR_W + x;
  if (a >= 15) { *p = c; return; }
  uint16_t d = *p;
  int r = ((c >> 11) * a + (d >> 11) * (15 - a)) / 15;
  int g = (((c >> 5) & 63) * a + ((d >> 5) & 63) * (15 - a)) / 15;
  int b = ((c & 31) * a + (d & 31) * (15 - a)) / 15;
  *p = (uint16_t)((r << 11) | (g << 5) | b);
}

void fillRect(int x, int y, int w, int h, uint16_t c) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > SCR_W) w = SCR_W - x;
  if (y + h > SCR_H) h = SCR_H - y;
  if (w <= 0 || h <= 0) return;
  for (int j = 0; j < h; j++) {
    uint16_t* p = fb + (y + j) * SCR_W + x;
    for (int i = 0; i < w; i++) p[i] = c;
  }
}
void fillScreen(uint16_t c) { fillRect(0, 0, SCR_W, SCR_H, c); }

// Покрытие пикселя кругом радиуса r (сглаживание краёв), 0..15
inline uint8_t cover(float dx, float dy, float r) {
  float d = sqrtf(dx * dx + dy * dy) - r;
  if (d <= -0.5f) return 15;
  if (d >= 0.5f) return 0;
  return (uint8_t)((0.5f - d) * 15 + 0.5f);
}

void fillRoundRect(int x, int y, int w, int h, int r, uint16_t c) {
  if (r * 2 > w) r = w / 2;
  if (r * 2 > h) r = h / 2;
  fillRect(x + r, y, w - 2 * r, h, c);
  fillRect(x, y + r, r, h - 2 * r, c);
  fillRect(x + w - r, y + r, r, h - 2 * r, c);
  for (int j = 0; j < r; j++)
    for (int i = 0; i < r; i++) {
      uint8_t a = cover(r - i - 0.5f, r - j - 0.5f, r);
      blendPx(x + i, y + j, c, a);
      blendPx(x + w - 1 - i, y + j, c, a);
      blendPx(x + i, y + h - 1 - j, c, a);
      blendPx(x + w - 1 - i, y + h - 1 - j, c, a);
    }
}

void fillCircle(int cx, int cy, int r, uint16_t c) {
  for (int j = -r - 1; j <= r + 1; j++)
    for (int i = -r - 1; i <= r + 1; i++) blendPx(cx + i, cy + j, c, cover(i, j, r));
}

// Рамка со скруглением толщиной t
void strokeRoundRect(int x, int y, int w, int h, int r, int t, uint16_t c, uint16_t inside) {
  fillRoundRect(x, y, w, h, r, c);
  fillRoundRect(x + t, y + t, w - 2 * t, h - 2 * t, r > t ? r - t : 0, inside);
}

// ---------------------------------------------------------------- картинки из assets.h (RLE)
void blitRLE(int x, int y, int w, int h, uint32_t off, uint16_t c) {
  const uint8_t* p = ASSET_DATA + off;
  int total = w * h, i = 0;
  while (i < total) {
    uint8_t b = p[0]; p++;
    uint8_t a = b >> 4; int n = (b & 15) + 1;
    if (a) for (int k = 0; k < n; k++) { int q = i + k; blendPx(x + q % w, y + q / w, c, a); }
    i += n;
  }
}

void drawIcon(const AIcon* set, int id, int x, int y, uint16_t c) {
  const AIcon& ic = set[id];
  blitRLE(x, y, ic.w, ic.h, ic.off, c);
}
void drawIconC(const AIcon* set, int id, int cx, int cy, uint16_t c) {
  const AIcon& ic = set[id];
  blitRLE(cx - ic.w / 2, cy - ic.h / 2, ic.w, ic.h, ic.off, c);
}

// ---------------------------------------------------------------- текст (UTF-8)
uint32_t nextCp(const char*& s) {
  uint8_t c = *s++;
  if (c < 0x80) return c;
  if ((c >> 5) == 6) { uint32_t r = ((c & 31) << 6) | (*s & 63); if (*s) s++; return r; }
  if ((c >> 4) == 14) { uint32_t r = (c & 15) << 12; if (*s) r |= (*s++ & 63) << 6; if (*s) r |= (*s++ & 63); return r; }
  while ((*s & 0xC0) == 0x80) s++;
  return '?';
}

const AGlyph* findGlyph(const AFont& f, uint32_t cp) {
  int lo = 0, hi = f.n - 1;
  while (lo <= hi) {
    int m = (lo + hi) / 2;
    if (f.g[m].cp == cp) return &f.g[m];
    if (f.g[m].cp < cp) lo = m + 1; else hi = m - 1;
  }
  return nullptr;
}

int textWidth(const AFont& f, const char* s, int track = 0) {
  int w = 0; bool first = true;
  while (*s) {
    const AGlyph* g = findGlyph(f, nextCp(s));
    if (!g) g = findGlyph(f, '?');
    if (!g) continue;
    if (!first) w += track;
    w += g->adv; first = false;
  }
  return w;
}

// y — верх строки. Возвращает x после текста.
int drawText(const AFont& f, int x, int y, const char* s, uint16_t c, int track = 0) {
  while (*s) {
    const AGlyph* g = findGlyph(f, nextCp(s));
    if (!g) g = findGlyph(f, '?');
    if (!g) continue;
    if (g->w && g->h) blitRLE(x + g->x, y + g->y, g->w, g->h, g->off, c);
    x += g->adv + track;
  }
  return x - track;
}
void drawTextC(const AFont& f, int cx, int y, const char* s, uint16_t c, int track = 0) {
  drawText(f, cx - textWidth(f, s, track) / 2, y, s, c, track);
}
void drawTextR(const AFont& f, int rx, int y, const char* s, uint16_t c, int track = 0) {
  drawText(f, rx - textWidth(f, s, track), y, s, c, track);
}
// Верх строки так, чтобы заглавные/цифры были по центру высоты cy
int textTopForCenter(const AFont& f, int cy) {
  const AGlyph* g = findGlyph(f, '0');
  if (!g) return cy - f.height / 2;
  return cy - (g->y + g->h / 2);
}

// ---------------------------------------------------------------- вывод на экран
// Какие строки поменялись по сравнению с прошлым кадром
bool dirtyRows(int& y0, int& y1) {
  y0 = -1; y1 = -1;
  for (int y = 0; y < SCR_H; y++)
    if (memcmp(fb + y * SCR_W, shown + y * SCR_W, SCR_W * 2) != 0) { if (y0 < 0) y0 = y; y1 = y; }
  if (y0 < 0) return false;
  memcpy(shown + y0 * SCR_W, fb + y0 * SCR_W, (size_t)(y1 - y0 + 1) * SCR_W * 2);
  return true;
}

bool gfxAlloc() {
#ifdef ARDUINO
  fb = (uint16_t*)ps_malloc(SCR_W * SCR_H * 2);
  shown = (uint16_t*)ps_malloc(SCR_W * SCR_H * 2);
#else
  fb = (uint16_t*)malloc(SCR_W * SCR_H * 2);
  shown = (uint16_t*)malloc(SCR_W * SCR_H * 2);
#endif
  if (!fb || !shown) return false;
  memset(fb, 0, SCR_W * SCR_H * 2);
  memset(shown, 0xFF, SCR_W * SCR_H * 2);    // чтобы первый кадр ушёл целиком
  return true;
}
