// ============================================================
//  Радиосвязь основного блока и часов (ESP-NOW).
//  ЭТОТ ФАЙЛ ОДИНАКОВЫЙ в обеих прошивках: svetobudilnik/ и chasy/.
//  Поменял здесь — скопируй в другую папку.
//
//  Основной блок — «мозг»: время, будильник, свет, звук, умные устройства.
//  Часы с сенсорным экраном — «пульт»: показывают состояние и шлют команды.
// ============================================================
#pragma once
#include <stdint.h>

#define LINK_MAGIC 0x53554E35u      // "SUN5" (меняется, если меняется формат)
#define ROOM_MAX_ITEMS 8

enum : uint8_t { PKT_STATE = 1, PKT_CMD = 2, PKT_ROOM = 3 };

enum : uint8_t { MODE_IDLE = 0, MODE_SUNRISE = 1, MODE_RINGING = 2 };

// Погода — упрощённо, для значка
enum : uint8_t { WX_NONE = 0, WX_CLEAR, WX_PARTLY, WX_CLOUDY, WX_FOG, WX_RAIN, WX_SNOW, WX_STORM };

// Значки устройств комнаты
enum : uint8_t { RICON_LAMP = 0, RICON_CHANDELIER, RICON_BULB, RICON_SOCKET, RICON_FAN, RICON_TV, RICON_SPEAKER, RICON_POWER, RICON_STAR };

enum : uint8_t {
  ST_TIME_VALID = 1,   // основной блок знает время
  ST_WIFI = 2,         // основной блок в Wi-Fi
  ST_NIGHT = 4,        // сейчас ночь (с NIGHT_FROM_HOUR до DAY_FROM_HOUR)
  ST_SOUND = 8,        // mp3-плеер найден
  ST_SNOOZE = 16,      // звонок отложен («ещё 5 минут»)
  ST_SCONCE = 32,      // настроено бра
};

// Основной блок -> часы, 4 раза в секунду и сразу при изменении
struct __attribute__((packed)) StatePkt {
  uint32_t magic;
  uint8_t  type;          // PKT_STATE
  uint8_t  group;         // LINK_GROUP — чтобы не путаться с чужими такими же часами
  uint8_t  flags;         // ST_*
  uint16_t year;          // местное время
  uint8_t  mon, mday, wday, hour, min, sec;   // mon 1..12, wday 0 = воскресенье
  uint8_t  mode;          // MODE_*
  uint8_t  sunPct;        // прогресс рассвета 0..100
  uint16_t snoozeLeft;    // секунд до повторного звонка
  uint8_t  alH, alM, alOn, dur, vol;
  uint8_t  lamp;          // ночник/лампа стеллажа 0..20
  uint8_t  sconceFrom;    // с какого уровня лампы включается бра
  int16_t  wxTemp10;      // температура * 10
  uint8_t  wx;            // WX_*
  uint8_t  wxDay;         // 1 — день (солнце), 0 — ночь (луна)
  uint8_t  roomN;         // сколько устройств в комнате
  int8_t   roomState[ROOM_MAX_ITEMS];   // -1 неизвестно / нет связи, 0 выкл, 1 вкл
  uint8_t  roomBusy;      // биты: команда ещё выполняется
  uint32_t alarmIn;       // через сколько секунд начнётся рассвет (0 — будильник выключен)
  uint32_t ackBoot;       // последняя выполненная команда: от каких часов…
  uint16_t ackSeq;        // …и её номер
};

// Основной блок -> часы, раз в 2 секунды: названия и значки устройств комнаты
enum : uint8_t { RK_SWITCH = 0, RK_ALL_OFF = 1 };
struct __attribute__((packed)) RoomItemInfo {
  uint8_t icon;           // RICON_*
  uint8_t kind;           // RK_*
  char    name[22];       // UTF-8, до ~10 русских букв
};
struct __attribute__((packed)) RoomPkt {
  uint32_t magic;
  uint8_t  type;          // PKT_ROOM
  uint8_t  group;
  uint8_t  n;
  RoomItemInfo it[ROOM_MAX_ITEMS];
};

// Часы -> основной блок: команда. Часы повторяют её, пока не увидят ackSeq,
// а основной блок выполняет каждую (boot, seq) только один раз.
enum : uint8_t {
  CMD_NONE = 0,
  CMD_ALARM,       // a = часы, b = минуты, c = 1/0 включён
  CMD_DURATION,    // a = минут рассвета
  CMD_VOLUME,      // a = громкость 0..30
  CMD_VOL_TEST,    // a = 1 — играть пробу, 0 — стоп
  CMD_LAMP,        // a = уровень 0..20
  CMD_ROOM,        // a = номер устройства, b = 1 вкл / 0 выкл
  CMD_SNOOZE,      // ещё 5 минут
  CMD_AWAKE,       // я проснулся
  CMD_CANCEL,      // отменить сегодняшний рассвет
  CMD_SET_TIME,    // a = часы, b = минуты (если нет Wi-Fi)
};
struct __attribute__((packed)) CmdPkt {
  uint32_t magic;
  uint8_t  type;          // PKT_CMD
  uint8_t  group;
  uint32_t boot;          // случайное число при включении часов
  uint16_t seq;           // номер команды (0 — команд нет, просто «я тут»)
  uint8_t  cmd;
  int16_t  a, b, c;
};
