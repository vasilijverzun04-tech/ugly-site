// ============================================================
//  Радиосвязь основного блока и часов (ESP-NOW).
//  ЭТОТ ФАЙЛ ОДИНАКОВЫЙ в обеих прошивках: svetobudilnik/ и chasy/.
//  Поменял здесь — скопируй в другую папку.
// ============================================================
#pragma once
#include <stdint.h>

#define LINK_MAGIC 0x53554E34u      // "SUN4" (меняется, если меняется формат)

enum : uint8_t { PKT_SCREEN = 1, PKT_INPUT = 2 };

enum : uint8_t {
  ICON_NONE = 0, ICON_SUN, ICON_BELL, ICON_SOUND, ICON_MOON,
  ICON_CLOCK, ICON_LAMP, ICON_ZZZ, ICON_SMILE, ICON_CHECK,
  ICON_CLOUD, ICON_RAIN, ICON_SNOW, ICON_STORM, ICON_FOG,     // погода
  ICON_CHANDELIER, ICON_SOCKET, ICON_FAN, ICON_TV, ICON_POWER, ICON_STAR,   // умная комната
  ICON_COUNT
};

enum : uint8_t {
  LAYOUT_TWO  = 0,   // две строки: top сверху, bottom снизу (часы / минуты)
  LAYOUT_ICON = 1,   // значок сверху, bottom снизу
};

enum : uint8_t {
  BLINK_TOP = 1,     // мигает верхняя строка (или значок)
  BLINK_BOTTOM = 2,  // мигает нижняя строка
  BLINK_DOT = 4,     // мигающая точка между строками — «секунды»
};

enum : uint8_t {
  FLAG_KEEP_AWAKE = 1,   // часам на батарейке пока нельзя засыпать (рассвет, звонок, меню, список)
};

// Основной блок -> часы: что показать. Шлётся при каждом изменении и 4 раза в секунду.
// Часы на аккумуляторе спят и просыпаются от крутилки — тогда просто ловят следующий пакет.
struct __attribute__((packed)) ScreenPkt {
  uint32_t magic;
  uint8_t  type;          // PKT_SCREEN
  uint8_t  group;         // LINK_GROUP — чтобы не путаться с чужими такими же часами
  uint8_t  layout;
  uint8_t  icon;
  uint8_t  blink;
  uint8_t  r, g, b;       // цвет цифр/букв (уже с нужной яркостью)
  uint8_t  r2, g2, b2;    // цвет значка и полоски
  uint8_t  bar;           // 0..16 — полоска в самом низу (прогресс рассвета, уровень лампы)
  char     top[4];        // до 3 символов
  char     bottom[4];
  uint8_t  flags;         // FLAG_*
  uint32_t alarmIn;       // через сколько секунд начнётся рассвет (0 — будильник выключен/неизвестно)
};

// Часы -> основной блок: состояние крутилки. Счётчики только растут,
// поэтому потерянный пакет ничего не ломает — следующий принесёт всё.
struct __attribute__((packed)) InputPkt {
  uint32_t magic;
  uint8_t  type;          // PKT_INPUT
  uint8_t  group;
  uint32_t boot;          // случайное число при включении часов
  int32_t  turns;         // сумма щелчков крутилки (+ по часовой)
  uint16_t shorts;        // сколько было коротких нажатий
  uint16_t longs;         // сколько было долгих нажатий
};
