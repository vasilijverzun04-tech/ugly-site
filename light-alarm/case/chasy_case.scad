// ============================================================
//  КОРПУС ЧАСОВ С СЕНСОРНЫМ ЭКРАНОМ
//  Под плату Waveshare ESP32-S3-Touch-LCD-4.3B (112.4 x 75.1 мм)
//  и плоский аккумулятор LiPo за ней.
//  Три детали: рамка (корпус), крышка, подставка.
//  Открыть в OpenSCAD, выбрать part, F6, File -> Export -> STL.
//
//  ВАЖНО: размеры ниже со страницы платы. Глубину платы, место
//  экрана и разъёма USB-C ЗАМЕРЬ штангенциркулем у своей платы
//  и поправь, прежде чем печатать (см. README).
// ============================================================

part = "assembled";   // [assembled, exploded, frame, lid, stand]

// ---------- плата (замерь!) ----------
pcb_w   = 112.4;   // ширина платы
pcb_h   = 75.1;    // высота платы
pcb_t   = 13;      // глубина: от стекла экрана до самой высокой детали сзади
tol     = 0.4;     // зазор вокруг платы

// окно экрана: видимая область 4.3" 800x480 — 95.04 x 53.86 мм
win_w   = 95.6;
win_h   = 54.4;
win_dx  = 0;       // смещение центра экрана от центра платы: вправо +, если смотреть спереди
win_dy  = 0;       //                                         вверх +

// ---------- разъём USB-C (замерь!) ----------
usb_side = "right"; // [left, right, bottom, top] — на какой стороне платы, если смотреть спереди
usb_pos  = 0;       // смещение вдоль стороны от её середины (вверх/вправо +)
usb_z    = 9;       // от стекла экрана до середины гнезда
usb_w    = 13;      // окно под штекер (с запасом)
usb_h    = 7.5;

// ---------- аккумулятор ----------
bat_l   = 52;      // LiPo 1000–2000 мА·ч, например 103450: 50 x 34 x 10 мм
bat_w   = 36;
bat_t   = 10;

// ---------- корпус ----------
wall    = 2.4;
lip     = 2.0;     // толщина рамки перед экраном
lid_t   = 2.4;
r_out   = 6;       // скругление углов
tilt    = 15;      // наклон часов на подставке, градусов
stand_base = 3;    // толщина подставки под часами
$fn     = 48;

// ---------- вычисляемое ----------
IW = pcb_w + 2 * tol;              // внутри
IH = pcb_h + 2 * tol;
OW = IW + 2 * wall;                // снаружи
OH = IH + 2 * wall;
D  = lip + pcb_t + bat_t + 2;      // глубина рамки без крышки
DT = D + lid_t;                    // глубина часов целиком
boss = 7;                          // уголки под винты крышки
boss_z = lip + pcb_t + 1;          // уголки начинаются за платой

module rbox(w, h, d, r) {          // скруглённый брусок, центр по x/y, от z=0
  hull() for (x = [-1, 1], y = [-1, 1]) translate([x * (w / 2 - r), y * (h / 2 - r), 0]) cylinder(r = r, h = d);
}

// окно под USB-C в стенке рамки
module usb_cut() {
  z = usb_z;
  if (usb_side == "right")  translate([OW / 2 - wall - 1, usb_pos - usb_w / 2, z - usb_h / 2]) cube([wall + 2, usb_w, usb_h]);
  if (usb_side == "left")   translate([-OW / 2 - 1, usb_pos - usb_w / 2, z - usb_h / 2]) cube([wall + 2, usb_w, usb_h]);
  if (usb_side == "bottom") translate([usb_pos - usb_w / 2, -OH / 2 - 1, z - usb_h / 2]) cube([usb_w, wall + 2, usb_h]);
  if (usb_side == "top")    translate([usb_pos - usb_w / 2, OH / 2 - wall - 1, z - usb_h / 2]) cube([usb_w, wall + 2, usb_h]);
}

function corners() = [for (x = [-1, 1], y = [-1, 1]) [x * (IW / 2 - boss / 2 + 0.2), y * (IH / 2 - boss / 2 + 0.2)]];

// Рамка: печатать лицом вниз (как в файле), без поддержек
module frame() {
  difference() {
    union() {
      difference() {
        rbox(OW, OH, D, r_out);
        translate([0, 0, lip]) rbox(IW, IH, D, max(1, r_out - wall));
        // окно экрана со скосом наружу
        translate([win_dx, win_dy, -0.01])
          hull() {
            translate([0, 0, lip]) cube([win_w, win_h, 0.02], center = true);
            cube([win_w + 2 * lip, win_h + 2 * lip, 0.02], center = true);
          }
      }
      // уголки под винты крышки (снизу скос 45° — печатаются без поддержек)
      for (c = corners()) translate([c[0], c[1], 0])
        intersection() {
          hull() {
            translate([0, 0, boss_z + boss]) cylinder(d = boss, h = D - boss_z - boss);
            translate([sign(c[0]) * boss / 2, sign(c[1]) * boss / 2, boss_z]) cylinder(d = 0.1, h = D - boss_z);
          }
          translate([-c[0], -c[1], 0]) rbox(IW + 1, IH + 1, D, max(1, r_out - wall));
        }
    }
    for (c = corners()) translate([c[0], c[1], D - 10]) cylinder(d = 2.5, h = 11);   // саморез M3 x 8
    usb_cut();
  }
}

// гнездо аккумулятора — отдельно, чтобы было понятнее
module bat_holder() {
  translate([-(bat_l + 3.2) / 2, -(bat_w + 3.2) / 2, lid_t - 0.01]) difference() {
    cube([bat_l + 3.2, bat_w + 3.2, 4]);
    translate([1.6, 1.6, -1]) cube([bat_l, bat_w, 6]);
    translate([bat_l / 2 - 6, bat_w, -1]) cube([12, 6, 6]);     // выход проводов
  }
}

// Крышка: печатать наружной стороной вниз. Внутри — гнездо аккумулятора.
module lid_full() {
  difference() {
    union() {
      rbox(OW, OH, lid_t, r_out);
      translate([0, 0, lid_t - 0.01]) difference() {
        rbox(IW - 0.6, IH - 0.6, 2, max(1, r_out - wall));
        translate([0, 0, -1]) rbox(IW - 3.6, IH - 3.6, 4, max(1, r_out - wall - 1.5));
        for (c = corners()) translate([c[0], c[1], -1]) cylinder(d = boss + 1.5, h = 4);
      }
      bat_holder();
    }
    for (c = corners()) translate([c[0], c[1], -1]) {
      cylinder(d = 3.4, h = 10);
      cylinder(d1 = 6.5, d2 = 3.4, h = 1.6);
    }
    // вентиляция над платой (ESP32-S3 с экраном немного греется)
    for (i = [-3:3]) translate([i * 10, OH / 2 - 14, -1]) hull() {
      cylinder(d = 3, h = lid_t + 2); translate([0, -6, 0]) cylinder(d = 3, h = lid_t + 2);
    }
  }
}

// Подставка: часы стоят в ней с наклоном tilt. Печатать как в файле.
// Окошко USB-C остаётся открытым. Если разъём снизу — нужен Г-образный кабель USB-C.
module stand() {
  SW = OW * 0.7;                       // ширина подставки
  Hs = OH * 0.42;                      // высота спинки
  lift = stand_base + DT * sin(tilt);  // часы стоят на наклонной «полке»
  Yb = DT * cos(tilt) + Hs * tan(tilt) + 8;
  difference() {
    translate([-SW / 2, -8, 0]) cube([SW, 8 + Yb, Hs]);
    // сами часы (с зазором 0.4 мм)
    translate([0, 0, lift]) rotate([-tilt, 0, 0])
      translate([-OW / 2 - 0.4, -0.4, 0]) cube([OW + 0.8, DT + 0.8, OH * 2]);
    // всё, что перед экраном выше бортика 6 мм, — убрать
    translate([0, 0, lift]) rotate([-tilt, 0, 0])
      translate([-SW, -60, 6]) cube([2 * SW, 60, OH * 2]);
    // спинку делаем рамкой (меньше пластика, и сзади проходит провод)
    translate([0, 0, lift]) rotate([-tilt, 0, 0])
      translate([-SW / 2 + 10, DT + 0.3, 8]) cube([SW - 20, 40, OH]);
  }
}

module clock_assembled() {
  color("#2b2f3a") frame();
  color("#3b4150") translate([0, 0, DT]) mirror([0, 0, 1]) lid_full();
  color("#111") translate([win_dx, win_dy, lip - 0.5]) cube([win_w, win_h, 0.4], center = true);
}

if (part == "frame") frame();
else if (part == "lid") lid_full();
else if (part == "stand") stand();
else if (part == "exploded") {
  color("#2b2f3a") frame();
  color("#3b4150") translate([0, 0, DT + 30]) mirror([0, 0, 1]) lid_full();
  color("#d9d9d9") translate([OW + 20, 0, 0]) stand();
}
else {   // assembled: часы стоят в подставке
  color("#d9d9d9") stand();
  translate([0, 0, stand_base + DT * sin(tilt)]) rotate([-tilt, 0, 0]) translate([0, 0, OH / 2]) rotate([90, 0, 0]) mirror([0, 0, 1]) clock_assembled();
}
