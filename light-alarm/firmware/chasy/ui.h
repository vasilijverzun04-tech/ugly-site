// ============================================================
//  ЭКРАНЫ ЧАСОВ: главный, будильник, свет, комната, «ещё».
//  Каждый кадр рисуется целиком в памяти (gfx.h), кнопки
//  регистрируются по ходу рисования, касания проверяются по ним.
// ============================================================
#pragma once

// Из chasy.ino: поставить команду основному блоку в очередь
void cmdQueue(uint8_t cmd, int a, int b, int c);
inline void cmdPush(uint8_t cmd, int a = 0, int b = 0, int c = 0) { cmdQueue(cmd, a, b, c); }

// ---------------------------------------------------------------- цвета
const uint16_t C_BG      = RGB(0, 0, 0);       // чёрный: экран сливается с чёрным стеклом
const uint16_t C_PANEL   = RGB(28, 32, 44);
const uint16_t C_PRESS   = RGB(60, 68, 92);
const uint16_t C_TEXT    = RGB(238, 234, 226);
const uint16_t C_DIM     = RGB(128, 136, 158);
const uint16_t C_ORANGE  = RGB(255, 152, 64);
const uint16_t C_AMBER   = RGB(150, 78, 18);
const uint16_t C_BLUE    = RGB(110, 170, 255);
const uint16_t C_BLUEBG  = RGB(34, 62, 140);
const uint16_t C_GREEN   = RGB(60, 200, 140);
const uint16_t C_GREENBG = RGB(24, 110, 78);
const uint16_t C_RED     = RGB(250, 110, 100);
const uint16_t C_REDBG   = RGB(120, 32, 30);
const uint16_t C_SUN     = RGB(255, 205, 80);
const uint16_t C_NIGHT_T = RGB(130, 30, 12);    // цифры ночью — тёмно-красные
const uint16_t C_NIGHT_D = RGB(70, 18, 8);
const uint16_t C_NIGHT_P = RGB(26, 8, 4);

// ---------------------------------------------------------------- кнопки
enum BtnId : uint8_t {
  B_NONE, B_GO_ALARM, B_GO_LIGHT, B_GO_ROOM, B_GO_MORE, B_BACK,
  B_AL_TOGGLE, B_H_UP, B_H_DN, B_M_UP, B_M_DN, B_DUR_UP, B_DUR_DN,
  B_SLIDER, B_PRESET, B_TILE, B_VOL_UP, B_VOL_DN, B_VOL_TEST, B_BATT, B_NIGHTOFF,
  B_TH_UP, B_TH_DN, B_TM_UP, B_TM_DN, B_SETTIME, B_SNOOZE, B_AWAKE, B_CANCEL,
};
struct Btn { int16_t x, y, w, h; uint8_t id; int8_t arg; bool repeat; };
Btn btns[48]; int nBtns = 0;
uint8_t pressedId = B_NONE; int8_t pressedArg = 0;

void addBtn(int x, int y, int w, int h, uint8_t id, int arg = 0, bool repeat = false) {
  if (nBtns < 48) btns[nBtns++] = {(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, id, (int8_t)arg, repeat};
}
const Btn* hitBtn(int x, int y) {
  for (int i = nBtns - 1; i >= 0; i--) {
    const Btn& b = btns[i];
    if (x >= b.x - 6 && x < b.x + b.w + 6 && y >= b.y - 6 && y < b.y + b.h + 6) return &b;   // палец толще пикселя
  }
  return nullptr;
}
bool isPressed(uint8_t id, int arg = 0) { return pressedId == id && pressedArg == arg; }

// Маленький значок над мелкой надписью — для узких кнопок
void smallButton(int x, int y, int w, int h, uint8_t id, int arg, const char* label, int icon, uint16_t bg, uint16_t fg) {
  fillRoundRect(x, y, w, h, 18, isPressed(id, arg) ? C_PRESS : bg);
  int th = FONT_S.height, top = y + (h - 40 - th) / 2;
  drawIconC(ICON40, icon, x + w / 2, top + 20, fg);
  drawTextC(FONT_S, x + w / 2, top + 40, label, fg);
  addBtn(x, y, w, h, id, arg);
}

// Кнопка: значок и/или надпись. Высокая (от 120) — значок над надписью.
void button(int x, int y, int w, int h, uint8_t id, int arg, const char* label, int icon,
            uint16_t bg, uint16_t fg, bool repeat = false, const AFont& f = FONT_M) {
  fillRoundRect(x, y, w, h, 18, isPressed(id, arg) ? C_PRESS : bg);
  bool both = icon >= 0 && label && *label;
  int tw = label ? textWidth(f, label) : 0;
  int iw = icon >= 0 ? 56 : 0;
  int gap = (iw && tw) ? 10 : 0;
  if (both && h >= 120) {                                   // высокая: значок над надписью
    drawIconC(ICON56, icon, x + w / 2, y + h / 2 - 24, fg);
    drawTextC(f, x + w / 2, y + h / 2 + 10, label, fg);
  } else if (both && iw + gap + tw > w - 24 && h >= 70 && !repeat) {   // в строку не влезает
    smallButton(x, y, w, h, id, arg, label, icon, bg, fg);
    return;
  } else {
    if (iw + gap + tw > w - 24) { iw = 0; gap = 0; icon = -1; }    // совсем узко — без значка
    int x0 = x + (w - iw - gap - tw) / 2;
    if (icon >= 0) drawIcon(ICON56, icon, x0, y + (h - 56) / 2, fg);
    if (tw) drawText(f, x0 + iw + gap, y + (h - f.height) / 2, label, fg);
  }
  addBtn(x, y, w, h, id, arg, repeat);
}

// Кнопка «−» или «+» (рисуем сами, без шрифта)
void pmButton(int x, int y, int w, int h, uint8_t id, bool plus, uint16_t bg = C_PANEL) {
  fillRoundRect(x, y, w, h, 16, isPressed(id) ? C_PRESS : bg);
  int cx = x + w / 2, cy = y + h / 2, L = min(w, h) / 3;
  fillRoundRect(cx - L, cy - 3, 2 * L, 7, 3, C_TEXT);
  if (plus) fillRoundRect(cx - 3, cy - L, 7, 2 * L, 3, C_TEXT);
  addBtn(x, y, w, h, id, 0, true);
}

void toggle(int x, int y, uint8_t id, bool on) {
  fillRoundRect(x, y, 150, 56, 28, isPressed(id) ? C_PRESS : on ? C_GREENBG : C_PANEL);
  drawTextC(FONT_M, x + 75, y + (56 - FONT_M.height) / 2, on ? "Вкл" : "Выкл", on ? C_TEXT : C_DIM);
  addBtn(x, y, 150, 56, id);
}

void header(const char* title) {
  fillScreen(C_BG);
  button(16, 12, 200, 60, B_BACK, 0, "Назад", IC_BACK, C_PANEL, C_TEXT);
  drawTextC(FONT_L, SCR_W / 2, 14, title, C_TEXT);
}

// ---------------------------------------------------------------- состояние экрана
enum Screen { SCR_HOME, SCR_ALARM, SCR_LIGHT, SCR_ROOM, SCR_MORE };
Screen screen = SCR_HOME;

// Пока пользователь что-то меняет, показываем его значения, а не те, что пришли по радио
struct Edit { int alH, alM, alOn, dur, vol, lamp; } ed;
uint32_t edUntil = 0, lampUntil = 0, volTestUntil = 0;
int setH = 12, setM = 0;                      // ручная установка времени

bool battMode = false;     // «часы на аккумуляторе» (засыпать)
bool nightOff = true;      // ночью гасить экран

void syncEdit() {
  uint32_t ms = millis();
  if ((int32_t)(ms - edUntil) >= 0) { ed.alH = st.alH; ed.alM = st.alM; ed.alOn = st.alOn; ed.dur = st.dur; ed.vol = st.vol; }
  if ((int32_t)(ms - lampUntil) >= 0) ed.lamp = st.lamp;
}
void editing() { edUntil = millis() + 2500; }

const char* const WDAY[] = {"воскресенье", "понедельник", "вторник", "среда", "четверг", "пятница", "суббота"};
const char* const MONTH[] = {"января", "февраля", "марта", "апреля", "мая", "июня", "июля", "августа",
                             "сентября", "октября", "ноября", "декабря"};

int wxIconId(uint8_t wx, bool day) {
  switch (wx) {
    case WX_CLEAR:  return day ? IC_SUN : IC_MOON;
    case WX_PARTLY: return day ? IC_CLOUDSUN : IC_CLOUD;
    case WX_CLOUDY: return IC_CLOUD;
    case WX_FOG:    return IC_FOG;
    case WX_RAIN:   return IC_RAIN;
    case WX_SNOW:   return IC_SNOW;
    case WX_STORM:  return IC_STORM;
  }
  return -1;
}
uint16_t wxColor(uint8_t wx, bool day) {
  if (wx == WX_CLEAR) return day ? C_SUN : RGB(200, 205, 235);
  if (wx == WX_RAIN || wx == WX_STORM) return C_BLUE;
  if (wx == WX_SNOW) return RGB(230, 240, 255);
  return RGB(190, 196, 214);
}
int roomIconId(uint8_t ri) {
  switch (ri) {
    case RICON_LAMP: return IC_LAMP; case RICON_CHANDELIER: return IC_CHANDELIER; case RICON_BULB: return IC_BULB;
    case RICON_SOCKET: return IC_SOCKET; case RICON_FAN: return IC_FAN; case RICON_TV: return IC_TV;
    case RICON_SPEAKER: return IC_SPEAKER; case RICON_POWER: return IC_POWER; case RICON_STAR: return IC_STAR;
  }
  return IC_BULB;
}

// Батарейка (если настроено измерение): маленький значок с процентами
int batteryPct = -1;
void drawBattery(int x, int y, uint16_t col) {
  if (batteryPct < 0) return;
  strokeRoundRect(x, y, 46, 24, 5, 3, col, C_BG);
  fillRect(x + 46, y + 7, 4, 10, col);
  int w = (40 * batteryPct + 50) / 100;
  fillRect(x + 3, y + 3, w, 18, batteryPct <= 15 ? C_RED : col);
  char b[8]; snprintf(b, sizeof b, "%d%%", batteryPct);
  drawText(FONT_S, x + 58, y + (24 - FONT_S.height) / 2, b, col);
}

// ---------------------------------------------------------------- главный экран
void drawHome() {
  bool night = (st.flags & ST_NIGHT) && st.mode == MODE_IDLE;
  bool ringing = st.mode == MODE_RINGING, sunrise = st.mode == MODE_SUNRISE;
  uint16_t bg = night ? 0 : ringing ? RGB(40, 20, 8) : C_BG;
  fillScreen(bg);
  bool timeOk = linkSeen && (st.flags & ST_TIME_VALID);

  // верх: будильник слева, погода справа
  if (linkSeen && !ringing) {
    uint16_t col = night ? C_NIGHT_D : st.alOn ? C_ORANGE : C_DIM;
    char b[16];
    if (st.alOn) snprintf(b, sizeof b, "%02d:%02d", st.alH, st.alM); else snprintf(b, sizeof b, "выкл");
    drawIcon(ICON56, st.alOn ? IC_BELL : IC_BELL_OFF, 24, 14, col);
    drawText(FONT_L, 90, 42 - FONT_L.height / 2, b, col);
    addBtn(10, 6, 260, 72, B_GO_ALARM);
    int ic = wxIconId(st.wx, st.wxDay);
    if (ic >= 0) {
      char t[12]; int tt = (st.wxTemp10 >= 0 ? st.wxTemp10 + 5 : st.wxTemp10 - 5) / 10;
      snprintf(t, sizeof t, "%s%d°", tt < 0 ? "−" : "", abs(tt));
      uint16_t tc = night ? C_NIGHT_D : C_TEXT;
      int tw = textWidth(FONT_L, t);
      drawText(FONT_L, SCR_W - 24 - tw, 42 - FONT_L.height / 2, t, tc);
      drawIcon(ICON56, ic, SCR_W - 24 - tw - 66, 14, night ? C_NIGHT_D : wxColor(st.wx, st.wxDay));
    }
  }
  drawBattery(SCR_W / 2 - 50, 30, night ? C_NIGHT_D : C_DIM);

  // время
  char tbuf[8];
  if (timeOk) snprintf(tbuf, sizeof tbuf, "%02d:%02d", st.hour, st.min); else snprintf(tbuf, sizeof tbuf, "--:--");
  uint16_t tcol = night ? C_NIGHT_T : timeOk ? C_TEXT : C_DIM;
  if (sunrise) tcol = RGB(255, 200 + st.sunPct / 2, 150 + st.sunPct);
  drawTextC(FONT_TIME, SCR_W / 2, textTopForCenter(FONT_TIME, 208), tbuf, tcol, -14);

  // строка под временем
  char line[80] = "";
  uint16_t lcol = night ? C_NIGHT_D : C_DIM;
  if (!linkSeen) { snprintf(line, sizeof line, "Ищу основной блок…"); lcol = C_RED; }
  else if (!linked()) { snprintf(line, sizeof line, "Нет связи с основным блоком"); lcol = C_RED; }
  else if (!timeOk) snprintf(line, sizeof line, "Время неизвестно: Wi-Fi или «Ещё» → Время");
  else if (ringing && (st.flags & ST_SNOOZE))
    snprintf(line, sizeof line, "Снова зазвонит через %d:%02d", st.snoozeLeft / 60, st.snoozeLeft % 60);
  else if (ringing) snprintf(line, sizeof line, "Доброе утро!");
  else if (sunrise) snprintf(line, sizeof line, "Рассвет · %d%% · подъём в %02d:%02d", st.sunPct, st.alH, st.alM);
  else snprintf(line, sizeof line, "%s, %d %s", WDAY[st.wday % 7], st.mday, MONTH[(st.mon + 11) % 12]);
  if (ringing) drawTextC(FONT_L, SCR_W / 2, 326, line, C_ORANGE);
  else drawTextC(FONT_M, SCR_W / 2, 330, line, lcol);
  if (sunrise) {
    fillRoundRect(60, 374, 680, 8, 4, C_PANEL);
    fillRoundRect(60, 374, 680 * st.sunPct / 100 + 8, 8, 4, C_ORANGE);
  }

  // кнопки внизу
  if (ringing) {
    button(16, 384, 376, 84, B_SNOOZE, 0, "Ещё 5 минут", IC_ZZZ, C_BLUEBG, C_TEXT, false, FONT_L);
    button(408, 384, 376, 84, B_AWAKE, 0, "Я проснулся", IC_SUN, RGB(200, 90, 20), C_TEXT, false, FONT_L);
  } else if (sunrise) {
    button(16, 392, 560, 76, B_CANCEL, 0, "Отменить рассвет", IC_SUNRISE, C_PANEL, C_TEXT);
    button(592, 392, 192, 76, B_GO_LIGHT, 0, "Свет", IC_BULB, C_PANEL, C_TEXT);
  } else if (linkSeen) {
    uint16_t pb = night ? C_NIGHT_P : C_PANEL, pf = night ? C_NIGHT_D : C_TEXT;
    int n = st.roomN ? 4 : 3;
    int w = (SCR_W - 32 - (n - 1) * 16) / n, x = 16;
    smallButton(x, 392, w, 76, B_GO_ALARM, 0, "Будильник", IC_BELL, pb, pf); x += w + 16;
    smallButton(x, 392, w, 76, B_GO_LIGHT, 0, "Свет", IC_BULB, pb, pf); x += w + 16;
    if (st.roomN) { smallButton(x, 392, w, 76, B_GO_ROOM, 0, "Комната", IC_ROOMS, pb, pf); x += w + 16; }
    smallButton(x, 392, w, 76, B_GO_MORE, 0, "Ещё", IC_GEAR, pb, pf);
  } else {
    button(592, 392, 192, 76, B_GO_MORE, 0, "Ещё", IC_GEAR, C_PANEL, C_TEXT);
  }
}

// ---------------------------------------------------------------- будильник
void drawAlarm() {
  header("Будильник");
  toggle(SCR_W - 166, 14, B_AL_TOGGLE, ed.alOn);
  uint16_t dc = ed.alOn ? C_TEXT : C_DIM;
  const int hx = 250, mx = 550, cy = 246;
  pmButton(hx - 85, 96, 170, 72, B_H_UP, true);
  pmButton(mx - 85, 96, 170, 72, B_M_UP, true);
  char b[4];
  snprintf(b, sizeof b, "%02d", ed.alH); drawTextC(FONT_BIG, hx, textTopForCenter(FONT_BIG, cy), b, dc, -6);
  snprintf(b, sizeof b, "%02d", ed.alM); drawTextC(FONT_BIG, mx, textTopForCenter(FONT_BIG, cy), b, dc, -6);
  drawTextC(FONT_BIG, SCR_W / 2, textTopForCenter(FONT_BIG, cy), ":", dc);
  pmButton(hx - 85, 324, 170, 72, B_H_DN, false);
  pmButton(mx - 85, 324, 170, 72, B_M_DN, false);

  // длительность рассвета
  drawIcon(ICON56, IC_SUNRISE, 24, 410, C_SUN);
  drawText(FONT_M, 90, 438 - FONT_M.height / 2, "Рассвет", C_TEXT);
  pmButton(250, 412, 80, 56, B_DUR_DN, false);
  char d[16]; snprintf(d, sizeof d, "%d мин", ed.dur);
  drawTextC(FONT_M, 400, 438 - FONT_M.height / 2, d, C_TEXT);
  pmButton(470, 412, 80, 56, B_DUR_UP, true);
  int start = (ed.alH * 60 + ed.alM - ed.dur + 24 * 60) % (24 * 60);
  char s[32]; snprintf(s, sizeof s, "свет с %02d:%02d", start / 60, start % 60);
  drawTextR(FONT_S, SCR_W - 24, 438 - FONT_S.height / 2, s, C_DIM);
}

// ---------------------------------------------------------------- свет стеллажа
const int SL_X = 70, SL_W = 660, SL_Y = 210;
void drawLight() {
  header("Свет стеллажа");
  char b[80];
  if (ed.lamp) snprintf(b, sizeof b, "%d из 20", ed.lamp); else snprintf(b, sizeof b, "Выключен");
  drawTextC(FONT_L, SCR_W / 2, 110, b, ed.lamp ? C_ORANGE : C_DIM);
  fillRoundRect(SL_X, SL_Y, SL_W, 40, 20, C_PANEL);
  int px = SL_X + SL_W * ed.lamp / 20;
  if (ed.lamp) fillRoundRect(SL_X, SL_Y, px - SL_X + 20, 40, 20, C_AMBER);
  fillCircle(px, SL_Y + 20, 34, isPressed(B_SLIDER) ? C_SUN : C_ORANGE);
  addBtn(SL_X - 40, SL_Y - 60, SL_W + 80, 160, B_SLIDER);
  const char* names[4] = {"Выкл", "Ночник", "Половина", "Ярко"};
  const int lv[4] = {0, 3, 10, 20};
  int w = (SCR_W - 32 - 3 * 16) / 4;
  for (int i = 0; i < 4; i++) button(16 + i * (w + 16), 320, w, 76, B_PRESET, lv[i], names[i], -1, C_PANEL, C_TEXT);
  if (st.flags & ST_SCONCE) {
    snprintf(b, sizeof b, "С уровня %d включается и бра", st.sconceFrom);
    drawTextC(FONT_S, SCR_W / 2, 424, b, C_DIM);
  }
}
int sliderValue(int x) { return constrain((x - SL_X + SL_W / 40) * 20 / SL_W, 0, 20); }

// ---------------------------------------------------------------- комната
bool roomPending(int k);
void drawRoom() {
  header("Комната");
  if (!roomInfo.n) {
    drawTextC(FONT_M, SCR_W / 2, 200, "Устройств пока нет", C_TEXT);
    drawTextC(FONT_S, SCR_W / 2, 250, "Впиши лампы WiZ и реле Shelly в ROOM_ITEMS", C_DIM);
    drawTextC(FONT_S, SCR_W / 2, 284, "в config.h основного блока", C_DIM);
    return;
  }
  int n = min((int)roomInfo.n, ROOM_MAX_ITEMS);
  int cols = n <= 3 ? n : n == 4 ? 2 : n <= 6 ? 3 : 4;
  int rows = (n + cols - 1) / cols;
  int gap = 16, top = 92, w = (SCR_W - 32 - (cols - 1) * gap) / cols, h = (SCR_H - top - 16 - (rows - 1) * gap) / rows;
  for (int k = 0; k < n; k++) {
    int x = 16 + (k % cols) * (w + gap), y = top + (k / cols) * (h + gap);
    const RoomItemInfo& it = roomInfo.it[k];
    int8_t s = k < st.roomN ? st.roomState[k] : -1;
    bool busy = roomPending(k) || (st.roomBusy & (1 << k));
    bool allOff = it.kind == RK_ALL_OFF;
    uint16_t bg = allOff ? C_REDBG : s == 1 ? C_AMBER : C_PANEL;
    if (isPressed(B_TILE, k)) bg = C_PRESS;
    fillRoundRect(x, y, w, h, 22, bg);
    uint16_t fg = allOff ? C_TEXT : s == 1 ? C_SUN : s == 0 ? C_TEXT : C_DIM;
    int cy = y + h / 2;
    drawIconC(ICON56, roomIconId(it.icon), x + w / 2, cy - 38, fg);
    char name[24]; memcpy(name, it.name, sizeof it.name); name[sizeof it.name] = 0;
    const AFont& nf = textWidth(FONT_M, name) <= w - 16 ? FONT_M : FONT_S;   // длинное имя — мельче
    drawTextC(nf, x + w / 2, cy + 2 + (FONT_M.height - nf.height) / 2, name, C_TEXT);
    const char* stt = busy ? "…" : allOff ? "нажми" : s == 1 ? "вкл" : s == 0 ? "выкл" : "нет связи";
    drawTextC(FONT_S, x + w / 2, cy + 40, stt, s == 1 && !allOff ? C_SUN : C_DIM);
    addBtn(x, y, w, h, B_TILE, k);
  }
}

// ---------------------------------------------------------------- «ещё»: настройки
void drawMore() {
  header("Ещё");
  int y = 96;
  auto label = [&](const char* s, int icon) {
    if (icon >= 0) drawIcon(ICON56, icon, 20, y + 6, C_DIM);
    drawText(FONT_M, icon >= 0 ? 88 : 30, y + (68 - FONT_M.height) / 2, s, C_TEXT);
  };
  char b[24];
  label("Громкость", IC_SOUND);
  pmButton(330, y + 6, 76, 56, B_VOL_DN, false);
  snprintf(b, sizeof b, "%d", ed.vol); drawTextC(FONT_M, 448, y + (68 - FONT_M.height) / 2, b, C_TEXT);
  pmButton(490, y + 6, 76, 56, B_VOL_UP, true);
  bool testing = (int32_t)(millis() - volTestUntil) < 0;
  button(584, y + 6, 200, 56, B_VOL_TEST, 0, testing ? "Стоп" : "Проба", testing ? -1 : IC_PLAY, testing ? C_BLUEBG : C_PANEL, C_TEXT);
  y += 76;
  label("Часы на аккумуляторе", -1);
  toggle(634, y + 6, B_BATT, battMode);
  drawText(FONT_S, 30, y + 58, USB_SENSE_PIN >= 0 ? "определяется само" : "экран засыпает через минуту, касание — проснуться", C_DIM);
  y += 96;
  label("Ночью гасить экран", -1);
  toggle(634, y + 6, B_NIGHTOFF, nightOff);
  y += 76;
  if (!(st.flags & ST_WIFI) || !(st.flags & ST_TIME_VALID)) {
    label("Время", IC_GEAR);
    pmButton(250, y + 6, 64, 56, B_TH_DN, false);
    snprintf(b, sizeof b, "%02d", setH); drawTextC(FONT_M, 350, y + (68 - FONT_M.height) / 2, b, C_TEXT);
    pmButton(386, y + 6, 64, 56, B_TH_UP, true);
    pmButton(470, y + 6, 64, 56, B_TM_DN, false);
    snprintf(b, sizeof b, "%02d", setM); drawTextC(FONT_M, 570, y + (68 - FONT_M.height) / 2, b, C_TEXT);
    pmButton(606, y + 6, 64, 56, B_TM_UP, true);
    button(686, y + 6, 98, 56, B_SETTIME, 0, "OK", -1, C_GREENBG, C_TEXT);
  }
  char s[120];
  snprintf(s, sizeof s, "Связь: %s · Wi-Fi: %s · Звук: %s", linked() ? "есть" : "нет",
           (st.flags & ST_WIFI) ? "есть" : "нет", (st.flags & ST_SOUND) ? "есть" : "нет");
  drawTextC(FONT_S, SCR_W / 2, 440, s, C_DIM);
  drawBattery(SCR_W - 130, 400, C_DIM);
}

void drawScreen() {
  nBtns = 0;
  syncEdit();
  if (st.mode != MODE_IDLE && screen != SCR_LIGHT) screen = SCR_HOME;   // рассвет и звонок — всегда на главном
  switch (screen) {
    case SCR_HOME:  drawHome(); break;
    case SCR_ALARM: drawAlarm(); break;
    case SCR_LIGHT: drawLight(); break;
    case SCR_ROOM:  drawRoom(); break;
    case SCR_MORE:  drawMore(); break;
  }
}

// ---------------------------------------------------------------- действия
void savePrefs();

void doAction(uint8_t id, int arg) {
  switch (id) {
    case B_GO_ALARM: screen = SCR_ALARM; break;
    case B_GO_LIGHT: screen = SCR_LIGHT; break;
    case B_GO_ROOM:  screen = SCR_ROOM; break;
    case B_GO_MORE:
      screen = SCR_MORE;
      if (st.flags & ST_TIME_VALID) { setH = st.hour; setM = st.min; }
      break;
    case B_BACK: screen = SCR_HOME; if ((int32_t)(millis() - volTestUntil) < 0) { cmdPush(CMD_VOL_TEST, 0); volTestUntil = millis(); } break;
    case B_AL_TOGGLE: ed.alOn = !ed.alOn; editing(); cmdPush(CMD_ALARM, ed.alH, ed.alM, ed.alOn); break;
    case B_H_UP: ed.alH = (ed.alH + 1) % 24; editing(); cmdPush(CMD_ALARM, ed.alH, ed.alM, ed.alOn); break;
    case B_H_DN: ed.alH = (ed.alH + 23) % 24; editing(); cmdPush(CMD_ALARM, ed.alH, ed.alM, ed.alOn); break;
    case B_M_UP: ed.alM = (ed.alM + 1) % 60; editing(); cmdPush(CMD_ALARM, ed.alH, ed.alM, ed.alOn); break;
    case B_M_DN: ed.alM = (ed.alM + 59) % 60; editing(); cmdPush(CMD_ALARM, ed.alH, ed.alM, ed.alOn); break;
    case B_DUR_UP: ed.dur = min(60, ed.dur + 5); editing(); cmdPush(CMD_DURATION, ed.dur); break;
    case B_DUR_DN: ed.dur = max(5, ed.dur - 5); editing(); cmdPush(CMD_DURATION, ed.dur); break;
    case B_PRESET: ed.lamp = arg; lampUntil = millis() + 2500; cmdPush(CMD_LAMP, arg); break;
    case B_TILE: {
      if (arg >= roomInfo.n) break;
      bool allOff = roomInfo.it[arg].kind == RK_ALL_OFF;
      int8_t s = arg < st.roomN ? st.roomState[arg] : -1;
      cmdPush(CMD_ROOM, arg, allOff ? 0 : (s == 1 ? 0 : 1));
      break;
    }
    case B_VOL_UP: ed.vol = min(30, ed.vol + 1); editing(); cmdPush(CMD_VOLUME, ed.vol); break;
    case B_VOL_DN: ed.vol = max(0, ed.vol - 1); editing(); cmdPush(CMD_VOLUME, ed.vol); break;
    case B_VOL_TEST:
      if ((int32_t)(millis() - volTestUntil) < 0) { cmdPush(CMD_VOL_TEST, 0); volTestUntil = millis(); }
      else { cmdPush(CMD_VOL_TEST, 1); volTestUntil = millis() + 8000; }
      break;
    case B_BATT: battMode = !battMode; savePrefs(); break;
    case B_NIGHTOFF: nightOff = !nightOff; savePrefs(); break;
    case B_TH_UP: setH = (setH + 1) % 24; break;
    case B_TH_DN: setH = (setH + 23) % 24; break;
    case B_TM_UP: setM = (setM + 1) % 60; break;
    case B_TM_DN: setM = (setM + 59) % 60; break;
    case B_SETTIME: cmdPush(CMD_SET_TIME, setH, setM); screen = SCR_HOME; break;
    case B_SNOOZE: cmdPush(CMD_SNOOZE); break;
    case B_AWAKE: cmdPush(CMD_AWAKE); break;
    case B_CANCEL: cmdPush(CMD_CANCEL); break;
  }
}

// ---------------------------------------------------------------- касания
bool touchWasDown = false, swallowTouch = false;
uint32_t touchT0 = 0, lastRepeat = 0;
const Btn* curBtn = nullptr;
Btn curBtnCopy;

// Возвращает true, если что-то поменялось и надо перерисовать
bool handleTouch(bool down, int x, int y, bool screenDark) {
  uint32_t now = millis();
  bool changed = false;
  if (down && !touchWasDown) {                       // палец коснулся
    touchT0 = now; lastRepeat = now;
    if (screenDark) { swallowTouch = true; }         // первое касание только будит экран
    else if (const Btn* b = hitBtn(x, y)) {
      curBtnCopy = *b; curBtn = &curBtnCopy;
      pressedId = b->id; pressedArg = b->arg;
      if (b->id == B_SLIDER) { ed.lamp = sliderValue(x); lampUntil = now + 2500; cmdPush(CMD_LAMP, ed.lamp); }
      else if (b->repeat) doAction(b->id, b->arg);
      changed = true;
    }
  } else if (down && curBtn) {                       // держим
    if (curBtn->id == B_SLIDER) {
      int v = sliderValue(x);
      if (v != ed.lamp) { ed.lamp = v; lampUntil = now + 2500; cmdPush(CMD_LAMP, v); changed = true; }
      lampUntil = now + 2500;
    } else if (curBtn->repeat && now - touchT0 > 500 && now - lastRepeat > 120) {
      lastRepeat = now; doAction(curBtn->id, curBtn->arg); changed = true;
    }
  } else if (!down && touchWasDown) {                // отпустили
    if (curBtn && !swallowTouch && !curBtn->repeat && curBtn->id != B_SLIDER) {
      const Btn& b = *curBtn;
      if (x >= b.x - 20 && x < b.x + b.w + 20 && y >= b.y - 20 && y < b.y + b.h + 20) doAction(b.id, b.arg);
    }
    curBtn = nullptr; pressedId = B_NONE; swallowTouch = false;
    changed = true;
  }
  touchWasDown = down;
  return changed;
}
