// ============================================================
//  КОРПУС БЕСПРОВОДНЫХ ЧАСОВ ДЛЯ СВЕТОВОГО БУДИЛЬНИКА
//  Матрица WS2812B 16x16, шаг 10 мм (плата 160x160 мм)
//  Открыть в OpenSCAD, выбрать part, F6, File -> Export -> STL.
//  Готовые STL лежат рядом: chasy_front.stl, chasy_body.stl, chasy_knob.stl
// ============================================================

part = "assembled";   // [assembled, standing, exploded, front, body, knob]

// ---------- матрица ----------
N      = 16;      // светодиодов по стороне
P      = 10;      // шаг, мм (у матриц 16x16 160x160 мм — 10)
M      = N * P;   // размер матрицы

// ---------- передняя часть (решётка + рассеиватель) ----------
tol    = 0.5;     // зазор вокруг платы матрицы
wall   = 2.4;     // толщина стенок
diff_t = 0.6;     // белый рассеиватель: первые 3 слоя по 0.2 мм
grid_d = 10;      // глубина решётки (чем глубже — тем чётче квадратики)
grid_w = 1.2;     // толщина перегородок решётки

// ---------- корпус ----------
fit    = 0.25;    // зазор: передняя часть вставляется в корпус
depth  = 42;      // общая глубина часов
back_t = 2.4;     // толщина задней стенки
ledge_w = 1.6;    // уступ внутри корпуса, на него ложится передняя часть
foam   = 2;       // поролон/вспененный скотч на стойках — прижимает матрицу
enc_d  = 7.4;     // отверстие под резьбу энкодера (M7)
enc_x  = 45;      // где энкодер на верхней стенке (вправо от центра, если смотреть спереди)
usb_w  = 9.6;     // отверстие под гнездо USB-C (питание)
usb_h  = 3.8;
keyholes = true;  // отверстия, чтобы повесить на стену на два шурупа

// ---------- аккумулятор ----------
battery  = true;  // true — часы с аккумулятором 18650 и платой зарядки TP4056
usb_y    = -40;   // окошко зарядки — в левой стенке (если смотреть спереди), ближе к низу
usb_z    = 7.5;   // высота центра гнезда над дном (плата TP4056 лежит на дне на 2 мм скотче)
sw_y     = -12;   // окошко выключателя на той же стенке
sw_w     = 7.5;   // ход рычажка выключателя SS12D00 + запас
sw_h     = 3.2;
holder_l = 78;    // держатель одного 18650 (внутренний размер гнезда под него)
holder_w = 21.5;
holder_y = 22;    // где лежит держатель (выше центральной стойки)

// ---------- ручка ----------
knob_d = 24;
knob_h = 13;
shaft_d = 6.2;    // вал энкодера 6 мм с лыской
shaft_flat = 4.6;
shaft_depth = 10;

// ---------- вычисляемое ----------
A  = M + 2 * tol + 2 * wall;     // наружный размер передней части
BI = A + 2 * fit;                // внутренний размер корпуса
BO = BI + 2 * wall;              // наружный размер корпуса
F  = diff_t + grid_d;            // толщина передней части
ledge_z = depth - F;             // на этой высоте лежит передняя часть
pin_h = ledge_z - 0.3 - foam - back_t;   // стойки, прижимающие матрицу
space_mid = (back_t + ledge_z - 2) / 2;  // середина свободного места за матрицей
$fn = 48;

echo(str("Передняя часть: ", A, " x ", A, " x ", F, " мм"));
echo(str("Корпус: ", BO, " x ", BO, " x ", depth, " мм"));

// Передняя часть. Печатается ЛИЦОМ ВНИЗ (как в модели).
// Белый пластик 0.6 мм -> пауза (M600) -> чёрный до конца: квадратики не будут «перетекать» друг в друга.
module front() {
  difference() {
    translate([-A / 2, -A / 2, 0]) cube([A, A, F]);
    translate([-(M / 2 + tol), -(M / 2 + tol), diff_t]) cube([M + 2 * tol, M + 2 * tol, F]);
  }
  for (k = [0 : N]) {
    translate([-M / 2 + k * P - grid_w / 2, -M / 2, 0]) cube([grid_w, M, F]);
    translate([-M / 2, -M / 2 + k * P - grid_w / 2, 0]) cube([M, grid_w, F]);
  }
}

module slot(w, h, t) {       // скруглённая прорезь w x h, глубина t
  hull() {
    translate([-(w - h) / 2, 0, 0]) cylinder(d = h, h = t);
    translate([ (w - h) / 2, 0, 0]) cylinder(d = h, h = t);
  }
}

// Корпус. Печатается задней стенкой на столе, открытой стороной вверх (как в модели).
// Ось Y — верх часов, X — вправо (если смотреть спереди).
module body() {
  difference() {
    translate([-BO / 2, -BO / 2, 0]) cube([BO, BO, depth]);
    translate([-BI / 2, -BI / 2, back_t]) cube([BI, BI, depth]);
    // энкодер — в верхней стенке
    translate([enc_x, BO / 2 - wall - 1, space_mid]) rotate([-90, 0, 0]) cylinder(d = enc_d, h = wall + 2);
    if (battery) {
      // зарядка (гнездо платы TP4056) и выключатель — в боковой стенке
      translate([-BO / 2 - 1, usb_y, usb_z]) rotate([0, 90, 0]) rotate([0, 0, 90]) slot(usb_w, usb_h, wall + 2);
      translate([-BO / 2 - 1, sw_y, space_mid]) rotate([0, 90, 0]) rotate([0, 0, 90]) slot(sw_w, sw_h, wall + 2);
      // подписи на дне снаружи
      translate([-BO / 2 + 14, usb_y, -0.01]) mirror([1, 0, 0]) rotate(90)
        linear_extrude(0.6) text("USB-C", size = 4, halign = "center", valign = "center");
      translate([-BO / 2 + 14, sw_y, -0.01]) mirror([1, 0, 0]) rotate(90)
        linear_extrude(0.6) text("ON/OFF", size = 4, halign = "center", valign = "center");
    } else {
      // гнездо USB-C для питания — внизу задней стенки
      translate([0, -BO / 2 + wall + 10, -1]) slot(usb_w, usb_h, back_t + 2);
      translate([0, -BO / 2 + wall + 16, -0.01]) mirror([1, 0, 0])
        linear_extrude(0.6) text("5V USB-C", size = 4, halign = "center", valign = "bottom");
    }
    // окошко к USB платы ESP32-C3 — чтобы перепрошивать, не разбирая
    translate([-45, -BO / 2 + wall + 10, -1]) slot(usb_w, usb_h, back_t + 2);
    translate([-45, -BO / 2 + wall + 16, -0.01]) mirror([1, 0, 0])
      linear_extrude(0.6) text("PROG", size = 4, halign = "center", valign = "bottom");
    // крепление на стену
    if (keyholes) for (x = [-62, 62]) translate([x, 25, -1]) {
      cylinder(d = 8.5, h = back_t + 2);
      hull() { cylinder(d = 4.2, h = back_t + 2); translate([0, 9, 0]) cylinder(d = 4.2, h = back_t + 2); }
    }
  }
  // уступ с фаской снизу — печатается без поддержек
  difference() {
    translate([-BI / 2, -BI / 2, ledge_z - ledge_w - 1]) cube([BI, BI, ledge_w + 1]);
    hull() {
      translate([-(BI / 2 - ledge_w), -(BI / 2 - ledge_w), ledge_z - 1]) cube([BI - 2 * ledge_w, BI - 2 * ledge_w, 2]);
      translate([-BI / 2 + 0.01, -BI / 2 + 0.01, ledge_z - ledge_w - 1.01]) cube([BI - 0.02, BI - 0.02, 0.01]);
    }
  }
  // гнездо под держатель аккумулятора: бортик 5 мм, держатель кладётся на двусторонний скотч
  if (battery) translate([0, holder_y, back_t - 0.01]) difference() {
    translate([-holder_l / 2 - 1.6, -holder_w / 2 - 1.6, 0]) cube([holder_l + 3.2, holder_w + 3.2, 5]);
    translate([-holder_l / 2, -holder_w / 2, -1]) cube([holder_l, holder_w, 7]);
    for (x = [-holder_l / 4, holder_l / 4]) translate([x - 2.5, -holder_w, 1.5]) cube([5, 2 * holder_w, 2.2]);   // под стяжки
  }
  // стойки, которые прижимают матрицу к решётке
  for (p = [[-45, -45], [45, -45], [-45, 45], [45, 45], [0, 0]])
    translate([p[0], p[1], back_t - 0.01]) cylinder(d = 8, h = pin_h);
}

// Ручка на энкодер. Печатается верхом вниз (как в модели).
module knob() {
  difference() {
    union() {
      cylinder(d1 = knob_d - 2, d2 = knob_d, h = 1);
      translate([0, 0, 1]) cylinder(d = knob_d, h = knob_h - 1);
    }
    for (i = [0 : 23]) rotate(i * 15) translate([knob_d / 2 + 0.6, 0, -1]) cylinder(d = 2.4, h = knob_h + 2, $fn = 12);
    translate([0, 0, knob_h - shaft_depth]) intersection() {
      cylinder(d = shaft_d, h = shaft_depth + 1);
      translate([-shaft_d / 2, -shaft_d / 2, 0]) cube([shaft_d, shaft_flat, shaft_depth + 1]);
    }
    // метка-риска сверху
    translate([-0.8, knob_d / 2 - 6, -0.01]) cube([1.6, 4.5, 0.6]);
  }
}

// Как всё выглядит в сборе (только для просмотра)
module assembled() {
  color("#333") body();
  color("#f5f5f0") translate([0, 0, depth]) mirror([0, 0, 1]) front();
  color("#555") translate([enc_x, BO / 2 + 1.5, space_mid]) rotate([-90, 0, 0]) translate([0, 0, knob_h]) mirror([0, 0, 1]) knob();
}

// Разобранный вид — как всё вставляется
module exploded() {
  color("#2b2b2b") body();
  color("#e9e5da") translate([0, 0, depth + 45]) mirror([0, 0, 1]) front();
  color("#d35400") translate([enc_x, BO / 2 + 25, space_mid]) rotate([-90, 0, 0]) translate([0, 0, knob_h]) mirror([0, 0, 1]) knob();
}

// Только для картинки: часы стоят, на экране «07:00»
D5 = [[14,17,17,17,17,17,14], [31,1,2,4,8,8,8]];   // цифры 0 и 7 (шрифт 5x7)
module pixel_digit(d, col0, row0) {
  for (r = [0:6], b = [0:4]) if (floor(D5[d][r] / pow(2, 4 - b)) % 2 == 1)
    translate([-M / 2 + P * (col0 + b) + 0.6, M / 2 - P * (row0 + r + 1) + 0.6, depth]) cube([P - 1.2, P - 1.2, 0.2]);
}
module standing() {
  rotate([90, 0, 0]) {
    assembled();
    color("#ff3b1a") { pixel_digit(0, 2, 0); pixel_digit(1, 8, 0); pixel_digit(0, 2, 8); pixel_digit(0, 8, 8); }
  }
}

if (part == "front") front();
else if (part == "standing") standing();
else if (part == "exploded") exploded();
else if (part == "body") body();
else if (part == "knob") knob();
else assembled();
