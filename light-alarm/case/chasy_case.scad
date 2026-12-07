// ============================================================
//  КОРПУС ЧАСОВ С СЕНСОРНЫМ ЭКРАНОМ — БЕЗ РАМКИ СПЕРЕДИ
//  Плата Waveshare ESP32-S3-Touch-LCD-7 (сенсорная версия: спереди
//  стекло 192.96 x 110.76 мм, оно больше платы).
//  Стекло ложится прямо на кромку корпуса и приклеивается двусторонним
//  скотчем: спереди только стекло, никакой пластиковой рамки.
//  Корпус — тонкая «ванночка» сзади, края скошены, чтобы сбоку
//  часы казались ещё тоньше.
//
//  Детали: back (корпус) и stand (подставка). Открыть в OpenSCAD,
//  выбрать part, F6, File -> Export -> STL.
//
//  ВАЖНО: глубину платы, положение разъёмов USB-C и платы под
//  стеклом ЗАМЕРЬ у своей платы и поправь ниже (см. README).
// ============================================================

part  = "assembled";   // [assembled, back, stand, wall]
board = "7";           // [7, 4.3B] — какая плата

// ---------- стекло и плата (замерь!) ----------
// размеры стекла спереди
glass_w = board == "7" ? 192.96 : 112.4;
glass_h = board == "7" ? 110.76 : 75.1;
glass_r = 1.5;          // скругление углов стекла
// плата с экраном позади стекла: размер и смещение её центра от центра стекла
pcb_w   = board == "7" ? 164 : 110;
pcb_h   = board == "7" ? 97  : 72;
pcb_dx  = 0;            // вправо +, если смотреть спереди
pcb_dy  = 0;            // вверх +
pcb_t   = board == "7" ? 11 : 13;   // от задней стороны стекла до самой высокой детали платы

// разъёмы USB-C: [сторона, сдвиг вдоль стороны от середины, глубина центра от стекла]
// сторона: "left", "right", "bottom", "top" (если смотреть спереди)
usb_ports = [["right", -20, 7]];
usb_w = 13;             // окно под штекер (с запасом)
usb_h = 7.5;

// ---------- аккумулятор (лежит на дне, за платой) ----------
bat_l  = 60;            // плоский LiPo 2000 мА·ч, например 605060: 6 x 50 x 60 мм
bat_w  = 50;
bat_t  = 6;
bat_dx = 0;             // где лежит (от центра)
bat_dy = 0;

// ---------- корпус ----------
wall    = 1.6;          // стенки
floor_t = 1.6;          // дно
tape_w  = 4;            // ширина полочки под скотч по краю стекла
gap     = 1;            // зазор между платой и аккумулятором
taper   = 3;            // насколько задняя часть уже передней (скос по краю)
keyholes = true;        // отверстия, чтобы повесить на стену
tilt    = 15;           // наклон на подставке, градусов
stand_base = 3;
$fn = 40;

// ---------- вычисляемое ----------
D  = floor_t + bat_t + gap + pcb_t;        // глубина корпуса (без стекла)
GT = 1.8;                                  // толщина стекла с экраном — только для картинки
echo(str("Глубина корпуса ", D, " мм, вместе со стеклом ~", D + GT, " мм"));

module rbox(w, h, d, r) {
  hull() for (x = [-1, 1], y = [-1, 1]) translate([x * (w / 2 - r), y * (h / 2 - r), 0]) cylinder(r = r, h = d);
}

module usb_cut(p) {
  side = p[0]; pos = p[1]; z = D - p[2];
  if (side == "right")  translate([glass_w / 2 - 8, pos - usb_w / 2, z - usb_h / 2]) cube([10, usb_w, usb_h]);
  if (side == "left")   translate([-glass_w / 2 - 2, pos - usb_w / 2, z - usb_h / 2]) cube([10, usb_w, usb_h]);
  if (side == "bottom") translate([pos - usb_w / 2, -glass_h / 2 - 2, z - usb_h / 2]) cube([usb_w, 10, usb_h]);
  if (side == "top")    translate([pos - usb_w / 2, glass_h / 2 - 8, z - usb_h / 2]) cube([usb_w, 10, usb_h]);
}

// Корпус: печатать дном на стол (как в файле), без поддержек.
// z = 0 — дно (сзади), z = D — кромка, на которую ложится стекло.
module back() {
  difference() {
    // снаружи: спереди — ровно по стеклу, к задней стенке сужается
    hull() {
      rbox(glass_w - 2 * taper, glass_h - 2 * taper, 0.01, glass_r + 2);
      translate([0, 0, taper * 1.5]) rbox(glass_w, glass_h, D - taper * 1.5, glass_r);
    }
    // внутри: полость, сверху — полочка шириной tape_w под скотч
    hull() {
      translate([0, 0, floor_t]) rbox(glass_w - 2 * taper - 2 * wall, glass_h - 2 * taper - 2 * wall, 0.01, 2);
      translate([0, 0, floor_t + taper * 1.5]) rbox(glass_w - 2 * wall, glass_h - 2 * wall, D - 3 - floor_t - taper * 1.5 - (tape_w - wall), 2);
      translate([0, 0, D - 3]) rbox(glass_w - 2 * tape_w, glass_h - 2 * tape_w, 0.01, 2);
    }
    translate([0, 0, D - 3]) rbox(glass_w - 2 * tape_w, glass_h - 2 * tape_w, 10, 2);
    for (p = usb_ports) usb_cut(p);
    // вентиляция
    for (i = [-4:4]) translate([i * 12, glass_h / 2 - 22, -1]) hull() {
      cylinder(d = 3, h = floor_t + 2); translate([0, -10, 0]) cylinder(d = 3, h = floor_t + 2);
    }
    // отверстия «на гвоздик» (шляпка до 8 мм)
    if (keyholes) for (x = [-1, 1]) translate([x * glass_w / 3, glass_h / 2 - 30, -1]) {
      cylinder(d = 8, h = floor_t + 2);
      translate([-2, 0, 0]) cube([4, 8, floor_t + 2]);
    }
  }
  // гнездо аккумулятора: невысокий бортик на дне
  translate([bat_dx - bat_l / 2 - 1.6, bat_dy - bat_w / 2 - 1.6, floor_t - 0.01]) difference() {
    cube([bat_l + 3.2, bat_w + 3.2, 3]);
    translate([1.6, 1.6, -1]) cube([bat_l, bat_w, 5]);
    translate([bat_l / 2 - 6, -1, -1]) cube([12, 4, 5]);   // выход проводов
  }
  // упоры: не дают плате провалиться и болтаться (на них — кусочки поролона)
  for (x = [-1, 1], y = [-1, 1])
    translate([pcb_dx + x * (pcb_w / 2 - 12), pcb_dy + y * (pcb_h / 2 - 10), floor_t - 0.01])
      if (abs(pcb_dx + x * (pcb_w / 2 - 12) - bat_dx) > bat_l / 2 + 6 || abs(pcb_dy + y * (pcb_h / 2 - 10) - bat_dy) > bat_w / 2 + 6)
        cylinder(d = 8, h = bat_t + gap - 1);
}

// Подставка: часы стоят в ней с наклоном tilt. Бортик спереди 4 мм —
// закрывает только чёрный край стекла.
module stand() {
  SW = glass_w * 0.6;
  Hs = glass_h * 0.35;
  DT = D + GT;
  lift = stand_base + DT * sin(tilt);
  Yb = DT * cos(tilt) + Hs * tan(tilt) + 8;
  difference() {
    translate([-SW / 2, -6, 0]) cube([SW, 6 + Yb, Hs]);
    translate([0, 0, lift]) rotate([-tilt, 0, 0])
      translate([-glass_w / 2 - 0.4, -0.4, 0]) cube([glass_w + 0.8, DT + 0.8, glass_h * 2]);
    translate([0, 0, lift]) rotate([-tilt, 0, 0])
      translate([-SW, -60, 4]) cube([2 * SW, 60, glass_h * 2]);
    translate([0, 0, lift]) rotate([-tilt, 0, 0])
      translate([-SW / 2 + 10, DT + 0.3, 7]) cube([SW - 20, 40, glass_h]);
  }
}

module clock() {   // z = 0 — сзади, стекло спереди
  color("#2b2f3a") back();
  color("#0b0d12") translate([0, 0, D]) rbox(glass_w, glass_h, GT, glass_r);
  color("#1c2a4a") translate([pcb_dx, pcb_dy, D + GT - 0.05]) cube([154.2, 85.9, 0.2], center = true);
}

if (part == "back") back();
else if (part == "stand") stand();
else if (part == "wall") clock();
else {
  color("#d9d9d9") stand();
  translate([0, 0, stand_base + (D + GT) * sin(tilt)]) rotate([-tilt, 0, 0])
    translate([0, 0, glass_h / 2]) rotate([90, 0, 0]) translate([0, 0, -(D + GT)]) clock();
}
