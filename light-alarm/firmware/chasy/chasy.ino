// ============================================================
//  ЧАСЫ С СЕНСОРНЫМ ЭКРАНОМ ДЛЯ СВЕТОВОГО БУДИЛЬНИКА (беспроводные)
//  Плата Waveshare ESP32-S3-Touch-LCD-7 (7", 800x480) или ESP32-S3-Touch-LCD-4.3B
//  (4.3", 800x480): у них одинаковые выводы и экран с тем же разрешением.
//  Ёмкостный сенсор и зарядка аккумулятора — прямо на плате.
//  Провода к основному блоку нет: связь по радио ESP-NOW. Часы — экран
//  и пульт: показывают время, будильник, погоду, устройства комнаты
//  и отправляют команды основному блоку. Всё решает основной блок.
//
//  Библиотека: «GFX Library for Arduino» (moononournation)
//  Плата: ESP32S3 Dev Module (пакет esp32 от Espressif), меню «Инструменты»:
//    PSRAM: OPI PSRAM
//    Flash Size: 16MB (128Mb)
//    Partition Scheme: 16M Flash (3MB APP/9.9MB FATFS)
//    USB CDC On Boot: Enabled
// ============================================================

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_sleep.h>
#include <esp_arduino_version.h>
#include <Preferences.h>
#include "config.h"
#include "link_protocol.h"
#include "gfx.h"
#include "board.h"

RTC_DATA_ATTR uint8_t savedChannel = 0;   // канал, на котором нашли основной блок (переживает сон)

// ---------------------------------------------------------------- приём от основного блока
portMUX_TYPE rxMux = portMUX_INITIALIZER_UNLOCKED;
StatePkt rxState;  RoomPkt rxRoom;
volatile bool rxStateNew = false, rxRoomNew = false;
volatile uint32_t lastRxMs = 0;

StatePkt st;        // последнее состояние основного блока (по нему рисуем)
RoomPkt roomInfo;   // список устройств комнаты
bool linkSeen = false;

static void onData(const uint8_t* data, int len) {
  if (len < 6) return;
  uint32_t magic; memcpy(&magic, data, 4);
  if (magic != LINK_MAGIC || data[5] != LINK_GROUP) return;
  portENTER_CRITICAL(&rxMux);
  if (data[4] == PKT_STATE && len == (int)sizeof(StatePkt)) { memcpy(&rxState, data, len); rxStateNew = true; lastRxMs = millis(); }
  if (data[4] == PKT_ROOM && len == (int)sizeof(RoomPkt)) { memcpy(&rxRoom, data, len); rxRoomNew = true; }
  portEXIT_CRITICAL(&rxMux);
}
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t*, const uint8_t* data, int len) { onData(data, len); }
#else
void onRecv(const uint8_t*, const uint8_t* data, int len) { onData(data, len); }
#endif

bool linked() { return linkSeen && millis() - lastRxMs < 3000; }

// Забрать свежие пакеты. true — изменилось что-то, что видно на экране
bool pollRx() {
  bool changed = false;
  portENTER_CRITICAL(&rxMux);
  bool ns = rxStateNew, nr = rxRoomNew;
  StatePkt s = rxState; RoomPkt r = rxRoom;
  rxStateNew = rxRoomNew = false;
  portEXIT_CRITICAL(&rxMux);
  if (ns) {
    StatePkt a = s, b = st;              // номер подтверждения на картинку не влияет
    a.ackSeq = b.ackSeq = 0; a.ackBoot = b.ackBoot = 0; a.alarmIn = b.alarmIn = 0;
    if (!linkSeen || memcmp(&a, &b, sizeof a) != 0) changed = true;
    st = s; linkSeen = true;
  }
  if (nr && memcmp(&r, &roomInfo, sizeof r) != 0) { roomInfo = r; changed = true; }
  return changed;
}

// Пока не слышим основной блок — перебираем каналы (он сидит на канале роутера)
uint8_t channel = 1;
uint32_t lastHop = 0, hopWait = 300;
void setChannel(uint8_t ch) {
  channel = ch;
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
}
void hopChannel() {
  if (linked()) { savedChannel = channel; return; }
  if (millis() - lastHop < hopWait) return;
  lastHop = millis(); hopWait = 300;
  setChannel(channel % 13 + 1);
}

// ---------------------------------------------------------------- команды основному блоку
// Первую команду очереди повторяем каждые 80 мс, пока основной блок
// не ответит в своём состоянии её номером (ackBoot/ackSeq).
const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
const int CMDQ_MAX = 10;
CmdPkt cmdQ[CMDQ_MAX]; int cmdN = 0;
uint32_t bootId = 0;
uint16_t nextSeq = 1;

// Команды-«установки»: новая отменяет старую такую же, ещё не отправленную
bool sameSetting(const CmdPkt& c, uint8_t cmd, int a) {
  if (c.cmd != cmd) return false;
  if (cmd == CMD_ROOM) return c.a == a;
  return cmd == CMD_ALARM || cmd == CMD_DURATION || cmd == CMD_VOLUME || cmd == CMD_LAMP || cmd == CMD_SET_TIME;
}

void cmdQueue(uint8_t cmd, int a, int b, int c) {
  for (int i = 1; i < cmdN; i++)          // первая, может, уже выполняется — её не трогаем
    if (sameSetting(cmdQ[i], cmd, a)) { cmdQ[i].a = a; cmdQ[i].b = b; cmdQ[i].c = c; return; }
  if (cmdN >= CMDQ_MAX) { memmove(cmdQ + 1, cmdQ + 2, sizeof(CmdPkt) * (CMDQ_MAX - 2)); cmdN = CMDQ_MAX - 1; }
  CmdPkt& p = cmdQ[cmdN++];
  memset(&p, 0, sizeof p);
  p.magic = LINK_MAGIC; p.type = PKT_CMD; p.group = LINK_GROUP;
  p.boot = bootId; p.seq = nextSeq++; if (!nextSeq) nextSeq = 1;
  p.cmd = cmd; p.a = a; p.b = b; p.c = c;
}

bool roomPending(int k) {
  for (int i = 0; i < cmdN; i++) if (cmdQ[i].cmd == CMD_ROOM && cmdQ[i].a == k) return true;
  return false;
}

bool cmdSend() {
  static uint32_t last = 0;
  bool done = false;
  while (cmdN && st.ackBoot == bootId && st.ackSeq == cmdQ[0].seq) {   // выполнена
    memmove(cmdQ, cmdQ + 1, sizeof(CmdPkt) * (cmdN - 1)); cmdN--;
    last = 0; done = true;
  }
  if (cmdN && millis() - last >= 80) {
    esp_now_send(BCAST, (const uint8_t*)&cmdQ[0], sizeof(CmdPkt));
    last = millis();
  }
  return done;
}

// ---------------------------------------------------------------- экраны
#include "ui.h"

Preferences prefs;
void loadPrefs() {
  prefs.begin("chasy", true);
  battMode = prefs.getBool("batt", false);
  nightOff = prefs.getBool("nightOff", true);
  prefs.end();
}
void savePrefs() {
  prefs.begin("chasy", false);
  prefs.putBool("batt", battMode);
  prefs.putBool("nightOff", nightOff);
  prefs.end();
}

// ---------------------------------------------------------------- питание
bool onBattery() {
  if (USB_SENSE_PIN >= 0) return digitalRead(USB_SENSE_PIN) == LOW;
  return battMode;
}

void readBattery() {
  if (BAT_ADC_PIN < 0) return;
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(BAT_ADC_PIN);
  float v = mv / 8 * BAT_DIVIDER / 1000.0f;
  static const float T[][2] = {{3.30f, 0}, {3.60f, 10}, {3.70f, 25}, {3.78f, 45}, {3.87f, 60},
                               {3.97f, 75}, {4.08f, 90}, {4.18f, 100}};
  int p = 100;
  if (v <= T[0][0]) p = 0;
  else for (int i = 1; i < 8; i++)
    if (v < T[i][0]) { p = (int)(T[i - 1][1] + (T[i][1] - T[i - 1][1]) * (v - T[i - 1][0]) / (T[i][0] - T[i - 1][0])); break; }
  batteryPct = p;
}

uint32_t lastTouchMs = 0;     // последнее касание (или событие, которое надо показать)
bool quietWake = false;       // проснулись по таймеру — только узнать, не пора ли рассвет
uint32_t wakeMs = 0;
bool screenDark = false;

// На сколько секунд уснуть, чтобы не проспать рассвет. 0 — будить только касанием.
// Часы во сне идут неточно, поэтому спим на 85% остатка и сверяемся ещё раз.
uint32_t sleepPlan(bool& stayUp) {
  stayUp = false;
  if (!linkSeen) return 15 * 60;                 // основного блока не слышно — проверим через 15 мин
  if (!st.alarmIn) return 0;                     // будильник выключен
  int32_t left = (int32_t)st.alarmIn - (int32_t)((millis() - lastRxMs) / 1000);
  if (left <= 30) { stayUp = true; return 0; }
  if (left > 600) return (uint32_t)(left * 0.85f);
  return (uint32_t)(left - 20);
}

void goSleep(uint32_t sec) {
  backlight(false);
  screenDark = true;
  if (!touchWakeOk()) return;     // линия касания не в покое — от неё не проснуться, просто держим экран тёмным
  esp_now_deinit();
  WiFi.mode(WIFI_OFF);
  if (sec) esp_sleep_enable_timer_wakeup((uint64_t)sec * 1000000ULL);
  enableTouchWake();
  Serial.printf("Сплю, разбужу себя через %u с (0 — только касанием)\n", (unsigned)sec);
  Serial.flush();
  esp_deep_sleep_start();
}

void updatePower() {
  uint32_t now = millis();
  bool active = st.mode != MODE_IDLE;                   // рассвет и звонок — экран горит всегда
  if (active && linked()) { quietWake = false; lastTouchMs = now; }

  if (quietWake) {                                      // проснулись по таймеру: экран не включаем
    bool stayUp; uint32_t sec = sleepPlan(stayUp);
    if (!stayUp && (linked() || now - wakeMs > 4000)) goSleep(sec);
    screenDark = true; backlight(false);
    return;
  }

  uint32_t idle = now - lastTouchMs;
  bool dark = false;
  if ((st.flags & ST_NIGHT) && !active && nightOff && idle > NIGHT_OFF_SEC * 1000UL) dark = true;
  if (onBattery() && !active) {
    if (idle > 20000UL) dark = true;                    // на аккумуляторе экран гаснет быстрее
    if (idle > SLEEP_AFTER_SEC * 1000UL && cmdN == 0 && !touchWasDown) {
      bool stayUp; uint32_t sec = sleepPlan(stayUp);
      if (!stayUp) goSleep(sec);
      dark = true;
    }
  }
  screenDark = dark;
  backlight(!dark);
  if (idle > HOME_AFTER_SEC * 1000UL) screen = SCR_HOME;
}

// ---------------------------------------------------------------- старт
void setup() {
  Serial.begin(115200);
  esp_sleep_wakeup_cause_t why = esp_sleep_get_wakeup_cause();
  quietWake = why == ESP_SLEEP_WAKEUP_TIMER;
  loadPrefs();
  if (USB_SENSE_PIN >= 0) pinMode(USB_SENSE_PIN, INPUT);
  if (!gfxAlloc()) { Serial.println("Нет памяти для кадра: включи «PSRAM: OPI PSRAM» в меню Инструменты"); while (true) delay(1000); }
  boardBegin(false);
  readBattery();

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  if (esp_now_init() != ESP_OK) Serial.println("ESP-NOW не запустился");
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {};
  memset(peer.peer_addr, 0xFF, 6);
  peer.channel = 0;
  peer.encrypt = false;
  esp_now_add_peer(&peer);
  if (savedChannel) setChannel(savedChannel);   // сначала слушаем канал, где нашли в прошлый раз
  else setChannel(1);                           // канал основного блока, когда у него нет Wi-Fi
  lastHop = millis(); hopWait = 700;

  bootId = esp_random() | 1;
  lastTouchMs = wakeMs = millis();
  // касание, которым разбудили, — не нажатие кнопки
  if (why == ESP_SLEEP_WAKEUP_EXT0) touchWasDown = swallowTouch = true;
  Serial.print("Часы запущены. MAC: "); Serial.println(WiFi.macAddress());
}

void loop() {
  static uint32_t lastDraw = 0, lastTouchPoll = 0, lastBat = 0;
  static bool firstFrame = true;
  uint32_t now = millis();
  bool redraw = pollRx() || firstFrame;
  firstFrame = false;
  hopChannel();
  if (cmdSend()) redraw = true;

  if (now - lastTouchPoll >= 15) {
    lastTouchPoll = now;
    int x = 0, y = 0;
    bool down = touchRead(x, y);
    bool wasDark = screenDark;
    if (down) { lastTouchMs = now; quietWake = false; }
    if (handleTouch(down, x, y, wasDark)) redraw = true;
  }
  if (now - lastBat > 30000) { lastBat = now; readBattery(); }

  if (!quietWake && (redraw || now - lastDraw > 500)) {   // часы и погоду хватит обновлять 2 раза в секунду
    drawScreen();
    flushScreen();
    lastDraw = now;
  }
  updatePower();                                            // подсветку включаем, когда кадр уже на экране
  delay(2);
}
