#!/usr/bin/env python3
# Генерирует firmware/chasy/assets.h: шрифты (Inter, со сглаживанием, кириллица) и значки.
# Нужно: python3 + Pillow, шрифт Inter (https://rsms.me/inter, лицензия SIL OFL 1.1).
# Запуск:  python3 tools/make_assets.py /путь/к/папке/с/Inter
import sys, os, math
from PIL import Image, ImageDraw, ImageFont

FONT_DIR = sys.argv[1] if len(sys.argv) > 1 else "/usr/share/fonts/opentype/inter"
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "firmware", "chasy", "assets.h")

TEXT = ("".join(chr(c) for c in range(32, 127)) + "АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯабвгдеёжзийклмнопрстуфхцчшщъыьэюя"
        + "°—–−…«»‹›№·→")
DIGITS = "0123456789:-−"

def rle(alpha_rows):
    """4-битная прозрачность, RLE: байт = (значение << 4) | (длина - 1), длина 1..16"""
    out = bytearray()
    flat = [v for row in alpha_rows for v in row]
    i = 0
    while i < len(flat):
        v = flat[i]; n = 1
        while i + n < len(flat) and flat[i + n] == v and n < 16: n += 1
        out.append((v << 4) | (n - 1)); i += n
    return out

def q4(img):
    w, h = img.size; px = img.load()
    return [[(px[x, y] * 15 + 127) // 255 for x in range(w)] for y in range(h)]

data = bytearray()
lines = []

def emit_font(name, path, size, chars, mono_digits=False):
    f = ImageFont.truetype(path, size)
    ascent, descent = f.getmetrics()
    glyphs = []
    digit_adv = max(f.getlength(d) for d in "0123456789") if mono_digits else 0
    for ch in sorted(set(chars), key=ord):
        bbox = f.getbbox(ch, anchor="ls")          # относительно базовой линии
        adv = f.getlength(ch)
        if mono_digits and ch in "0123456789": adv = digit_adv
        x0, y0, x1, y1 = bbox
        w, h = max(0, x1 - x0), max(0, y1 - y0)
        off = len(data)
        if w and h:
            img = Image.new("L", (w, h), 0)
            ImageDraw.Draw(img).text((-x0, -y0), ch, font=f, fill=255, anchor="ls")
            dx = 0
            if mono_digits and ch in "0123456789": dx = int(round((digit_adv - f.getlength(ch)) / 2))
            data.extend(rle(q4(img)))
        else:
            dx = 0
        glyphs.append((ord(ch), off, w, h, x0 + dx, ascent + y0, int(round(adv))))
    lines.append(f"static const AGlyph {name}_g[] = {{")
    for g in glyphs:
        lines.append("  {%d, %d, %d, %d, %d, %d, %d}," % g)
    lines.append("};")
    lines.append(f"static const AFont {name} = {{ {name}_g, {len(glyphs)}, {ascent + descent}, {ascent} }};")
    print(name, size, "glyphs", len(glyphs), "h", ascent + descent)

# ------------------------------------------------------------------ значки (рисуем в сетке 100x100)
def icon(draw_fn, size):
    S = 8; big = size * S
    img = Image.new("L", (big, big), 0); d = ImageDraw.Draw(img)
    k = big / 100.0
    P = lambda x, y: (x * k, y * k)
    def line(pts, w, fill=255):
        pts = [P(*p) for p in pts]
        d.line(pts, fill=fill, width=int(w * k), joint="curve")
        for p in (pts[0], pts[-1]):
            r = w * k / 2; d.ellipse((p[0] - r, p[1] - r, p[0] + r, p[1] + r), fill=fill)
    def circle(x, y, r, fill=255): d.ellipse((*P(x - r, y - r), *P(x + r, y + r)), fill=fill)
    def ring(x, y, r, w, fill=255): d.ellipse((*P(x - r, y - r), *P(x + r, y + r)), outline=fill, width=int(w * k))
    def rrect(x0, y0, x1, y1, r, fill=255): d.rounded_rectangle((*P(x0, y0), *P(x1, y1)), radius=r * k, fill=fill)
    def rrect_o(x0, y0, x1, y1, r, w, fill=255): d.rounded_rectangle((*P(x0, y0), *P(x1, y1)), radius=r * k, outline=fill, width=int(w * k))
    def poly(pts, fill=255): d.polygon([P(*p) for p in pts], fill=fill)
    def arc(x, y, r, a0, a1, w, fill=255): d.arc((*P(x - r, y - r), *P(x + r, y + r)), a0, a1, fill=fill, width=int(w * k))
    draw_fn(line, circle, ring, rrect, rrect_o, poly, arc)
    return img.resize((size, size), Image.LANCZOS)

def cloud(c, rr, dy=0):
    c(30, 62 + dy, 16); c(52, 50 + dy, 24); c(72, 62 + dy, 16)
    rr(30, 56 + dy, 72, 78 + dy, 11)

def i_sun(l, c, ri, rr, ro, p, a):
    c(50, 50, 19)
    for i in range(8):
        t = i * math.pi / 4
        l([(50 + 29 * math.cos(t), 50 + 29 * math.sin(t)), (50 + 41 * math.cos(t), 50 + 41 * math.sin(t))], 7)
def i_moon(l, c, ri, rr, ro, p, a):
    c(48, 52, 34); c(68, 36, 30, fill=0)
def i_cloud(l, c, ri, rr, ro, p, a): cloud(c, rr)
def i_rain(l, c, ri, rr, ro, p, a):
    cloud(c, rr, -14)
    for x in (34, 52, 70): l([(x, 74), (x - 6, 90)], 6)
def i_snow(l, c, ri, rr, ro, p, a):
    cloud(c, rr, -14)
    for x, y in ((32, 80), (52, 88), (72, 80)): c(x, y, 5.5)
def i_storm(l, c, ri, rr, ro, p, a):
    cloud(c, rr, -16)
    p([(56, 62), (38, 82), (50, 82), (42, 98), (66, 74), (53, 74), (62, 62)], fill=0)
    p([(55, 66), (41, 82), (51, 82), (45, 95), (62, 76), (51, 76), (59, 66)])
def i_fog(l, c, ri, rr, ro, p, a):
    for y, x0, x1 in ((28, 18, 82), (44, 10, 72), (60, 26, 90), (76, 16, 76)): l([(x0, y), (x1, y)], 7)
def i_cloudsun(l, c, ri, rr, ro, p, a):
    c(64, 36, 15)
    for i in range(8):
        t = i * math.pi / 4
        l([(64 + 22 * math.cos(t), 36 + 22 * math.sin(t)), (64 + 31 * math.cos(t), 36 + 31 * math.sin(t))], 5)
    c(28, 66, 19, fill=0); c(48, 56, 27, fill=0); c(70, 68, 19, fill=0); rr(20, 60, 80, 90, 14, fill=0)
    c(28, 68, 15); c(48, 58, 22); c(68, 70, 15); rr(24, 62, 76, 84, 10)
def i_bell(l, c, ri, rr, ro, p, a):
    c(50, 16, 6)
    d = [(50, 18)]
    p([(28, 70), (30, 42), (36, 28), (50, 20), (64, 28), (70, 42), (72, 70), (80, 78), (20, 78)])
    c(50, 34, 20); c(50, 86, 8)
def i_bell_off(l, c, ri, rr, ro, p, a):
    i_bell(l, c, ri, rr, ro, p, a)
    l([(14, 14), (86, 86)], 14, fill=0); l([(18, 18), (82, 82)], 7)
def i_bulb(l, c, ri, rr, ro, p, a):
    c(50, 40, 27); p([(34, 56), (66, 56), (60, 72), (40, 72)])
    rr(39, 74, 61, 81, 3); rr(41, 84, 59, 90, 3)
def i_gear(l, c, ri, rr, ro, p, a):
    for i in range(8):
        t = i * math.pi / 4; ct, st = math.cos(t), math.sin(t)
        pts = [(-7, 26), (7, 26), (6, 42), (-6, 42)]
        p([(50 + x * ct - y * st, 50 + x * st + y * ct) for x, y in pts])
    c(50, 50, 30); c(50, 50, 12, fill=0)
def i_sound(l, c, ri, rr, ro, p, a):
    p([(14, 38), (32, 38), (52, 20), (52, 80), (32, 62), (14, 62)])
    a(52, 50, 18, -50, 50, 7); a(52, 50, 33, -50, 50, 7)
def i_lamp(l, c, ri, rr, ro, p, a):
    p([(32, 14), (68, 14), (82, 50), (18, 50)])
    l([(50, 50), (50, 82)], 7); rr(28, 80, 72, 90, 5)
def i_chandelier(l, c, ri, rr, ro, p, a):
    l([(50, 6), (50, 34)], 6)
    a(50, 34, 32, 0, 180, 6); l([(18, 34), (18, 44)], 6); l([(82, 34), (82, 44)], 6); l([(50, 34), (50, 60)], 6)
    for x, y in ((18, 56), (50, 72), (82, 56)): p([(x - 9, y - 12), (x + 9, y - 12), (x + 6, y + 10), (x - 6, y + 10)])
def i_socket(l, c, ri, rr, ro, p, a):
    ri(50, 50, 38, 8); c(35, 50, 7); c(65, 50, 7)
def i_fan(l, c, ri, rr, ro, p, a):
    for i in range(3):
        t = i * 2 * math.pi / 3
        pts = []
        for j in range(24):
            u = j / 23 * math.pi
            r = 38 * math.sin(u); ang = t + (j / 23 - 0.5) * 1.3
            pts.append((50 + r * math.cos(ang), 50 + r * math.sin(ang)))
        p(pts)
    c(50, 50, 10, fill=0); c(50, 50, 6)
def i_tv(l, c, ri, rr, ro, p, a):
    ro(10, 18, 90, 72, 8, 8); l([(36, 86), (64, 86)], 7); l([(50, 72), (50, 86)], 6)
def i_speaker(l, c, ri, rr, ro, p, a):
    ro(22, 8, 78, 92, 10, 7); ri(50, 60, 17, 7); c(50, 27, 7)
def i_power(l, c, ri, rr, ro, p, a):
    a(50, 54, 32, -60 + 0, 240 - 0, 9) if False else a(50, 54, 32, 300, 600, 9)
    l([(50, 12), (50, 48)], 9)
def i_star(l, c, ri, rr, ro, p, a):
    pts = []
    for i in range(10):
        r = 44 if i % 2 == 0 else 19; t = -math.pi / 2 + i * math.pi / 5
        pts.append((50 + r * math.cos(t), 54 + r * math.sin(t)))
    p(pts)
def i_rooms(l, c, ri, rr, ro, p, a):
    for x, y in ((12, 12), (54, 12), (12, 54), (54, 54)): rr(x, y, x + 34, y + 34, 8)
def i_check(l, c, ri, rr, ro, p, a): l([(18, 52), (40, 74), (84, 28)], 11)
def i_play(l, c, ri, rr, ro, p, a): p([(28, 16), (84, 50), (28, 84)])
def i_back(l, c, ri, rr, ro, p, a): l([(64, 14), (30, 50), (64, 86)], 11)
def i_zzz(l, c, ri, rr, ro, p, a):
    l([(10, 40), (40, 40), (10, 74), (40, 74)], 7); l([(52, 18), (76, 18), (52, 44), (76, 44)], 6); l([(80, 58), (94, 58), (80, 74), (94, 74)], 5)
def i_sunrise(l, c, ri, rr, ro, p, a):
    c(50, 70, 22); rr(0, 70, 100, 100, 0, fill=0)
    for i in range(5):
        t = math.pi + (i + 1) * math.pi / 6
        l([(50 + 32 * math.cos(t), 70 + 32 * math.sin(t)), (50 + 44 * math.cos(t), 70 + 44 * math.sin(t))], 6)
    l([(8, 80), (92, 80)], 7)

ICONS = [("SUN", i_sun), ("MOON", i_moon), ("CLOUD", i_cloud), ("CLOUDSUN", i_cloudsun), ("RAIN", i_rain), ("SNOW", i_snow),
         ("STORM", i_storm), ("FOG", i_fog), ("BELL", i_bell), ("BELL_OFF", i_bell_off), ("BULB", i_bulb), ("GEAR", i_gear),
         ("SOUND", i_sound), ("LAMP", i_lamp), ("CHANDELIER", i_chandelier), ("SOCKET", i_socket), ("FAN", i_fan), ("TV", i_tv),
         ("SPEAKER", i_speaker), ("POWER", i_power), ("STAR", i_star), ("ROOMS", i_rooms), ("CHECK", i_check), ("PLAY", i_play),
         ("BACK", i_back), ("ZZZ", i_zzz), ("SUNRISE", i_sunrise)]

def emit_icons(name, size):
    lines.append(f"static const AIcon {name}[] = {{")
    for key, fn in ICONS:
        img = icon(fn, size)
        off = len(data); data.extend(rle(q4(img)))
        lines.append(f"  {{{size}, {size}, {off}}},   // {key}")
    lines.append("};")

lines.append("// СГЕНЕРИРОВАНО tools/make_assets.py — не редактировать руками.")
lines.append("// Шрифт Inter (c) The Inter Project Authors, SIL Open Font License 1.1.")
lines.append("#pragma once")
lines.append("#include <stdint.h>")
lines.append("struct AGlyph { uint32_t cp; uint32_t off; uint16_t w, h; int16_t x, y; uint16_t adv; };")
lines.append("struct AFont { const AGlyph* g; uint16_t n; uint16_t height, ascent; };")
lines.append("struct AIcon { uint16_t w, h; uint32_t off; };")
lines.append("extern const uint8_t ASSET_DATA[];")
lines.append("enum IconId {" + ", ".join("IC_" + k for k, _ in ICONS) + ", IC_COUNT };")

emit_font("FONT_TIME", os.path.join(FONT_DIR, "InterDisplay-Medium.otf"), 300, DIGITS, True)
emit_font("FONT_BIG", os.path.join(FONT_DIR, "InterDisplay-Medium.otf"), 170, DIGITS, True)
emit_font("FONT_L", os.path.join(FONT_DIR, "Inter-Medium.otf"), 44, TEXT)
emit_font("FONT_M", os.path.join(FONT_DIR, "Inter-Medium.otf"), 32, TEXT)
emit_font("FONT_S", os.path.join(FONT_DIR, "Inter-Regular.otf"), 24, TEXT)
emit_icons("ICON96", 96)
emit_icons("ICON56", 56)
emit_icons("ICON40", 40)

lines.append("const uint8_t ASSET_DATA[] = {")
for i in range(0, len(data), 24):
    lines.append("  " + ",".join(str(b) for b in data[i:i + 24]) + ",")
lines.append("};")
open(OUT, "w").write("\n".join(lines) + "\n")
print("data bytes", len(data), "->", OUT)
