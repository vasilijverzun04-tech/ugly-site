#!/usr/bin/env python3
"""Иконка приложения «Рассвет»: солнце встаёт над полками. Рисует app/Rassvet/Assets.xcassets/AppIcon.appiconset."""
import json, math, os
from PIL import Image, ImageDraw, ImageFilter

OUT = os.path.join(os.path.dirname(__file__), '..', 'app', 'Rassvet', 'Assets.xcassets', 'AppIcon.appiconset')
S = 1024

def lerp(a, b, t): return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))

def art(size=S):
    img = Image.new('RGB', (size, size))
    px = img.load()
    top, mid, bot = (18, 14, 40), (120, 40, 60), (255, 150, 70)
    for y in range(size):
        t = y / (size - 1)
        c = lerp(top, mid, t / 0.62) if t < 0.62 else lerp(mid, bot, (t - 0.62) / 0.38)
        for x in range(size): px[x, y] = c
    k = size / S
    horizon = int(700 * k)
    # свечение
    glow = Image.new('L', (size, size), 0)
    ImageDraw.Draw(glow).ellipse([size/2 - 420*k, horizon - 420*k, size/2 + 420*k, horizon + 420*k], fill=170)
    glow = glow.filter(ImageFilter.GaussianBlur(120 * k))
    img = Image.composite(Image.new('RGB', (size, size), (255, 190, 110)), img, glow)
    d = ImageDraw.Draw(img)
    # лучи
    cx, cy, r = size / 2, horizon, 220 * k
    for i in range(9):
        a = math.radians(180 + 22.5 * i)
        x1, y1 = cx + math.cos(a) * (r + 50*k), cy + math.sin(a) * (r + 50*k)
        x2, y2 = cx + math.cos(a) * (r + 130*k), cy + math.sin(a) * (r + 130*k)
        d.line([x1, y1, x2, y2], fill=(255, 214, 150), width=int(34*k))
        d.ellipse([x1 - 17*k, y1 - 17*k, x1 + 17*k, y1 + 17*k], fill=(255, 214, 150))
        d.ellipse([x2 - 17*k, y2 - 17*k, x2 + 17*k, y2 + 17*k], fill=(255, 214, 150))
    d.pieslice([cx - r, cy - r, cx + r, cy + r], 180, 360, fill=(255, 226, 170))
    # полки стеллажа 4x4 (силуэт)
    sh = (24, 16, 30)
    d.rectangle([0, horizon, size, size], fill=sh)
    gap = 18 * k
    cell = (size - 5 * gap) / 4
    for row in range(2):
        for col in range(4):
            x0 = gap + col * (cell + gap)
            y0 = horizon + gap + row * (cell * 0.55 + gap)
            d.rounded_rectangle([x0, y0, x0 + cell, y0 + cell * 0.55], radius=10*k, fill=(52, 34, 46))
    d.rectangle([0, horizon - 6*k, size, horizon + 6*k], fill=(255, 170, 90))
    return img

def mac(img):
    # macOS не скругляет иконку сама: скруглённый квадрат с полями и тенью
    size = S
    base = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    m = 100
    inner = img.resize((size - 2*m, size - 2*m), Image.LANCZOS).convert('RGBA')
    mask = Image.new('L', inner.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, inner.size[0]-1, inner.size[1]-1], radius=185, fill=255)
    shadow = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    ImageDraw.Draw(shadow).rounded_rectangle([m, m + 12, size - m, size - m + 12], radius=185, fill=(0, 0, 0, 110))
    shadow = shadow.filter(ImageFilter.GaussianBlur(14))
    base.alpha_composite(shadow)
    base.paste(inner, (m, m), mask)
    return base

os.makedirs(OUT, exist_ok=True)
ios = art()
ios.save(os.path.join(OUT, 'icon-ios-1024.png'))
mm = mac(ios)
images = [{"filename": "icon-ios-1024.png", "idiom": "universal", "platform": "ios", "size": "1024x1024"}]
for pt in (16, 32, 128, 256, 512):
    for sc in (1, 2):
        px = pt * sc
        name = f'icon-mac-{pt}@{sc}x.png'
        if not os.path.exists(os.path.join(OUT, name)):
            mm.resize((px, px), Image.LANCZOS).save(os.path.join(OUT, name))
        images.append({"filename": name, "idiom": "mac", "scale": f"{sc}x", "size": f"{pt}x{pt}"})
json.dump({"images": images, "info": {"author": "xcode", "version": 1}}, open(os.path.join(OUT, 'Contents.json'), 'w'), indent=2)
print('ok')
