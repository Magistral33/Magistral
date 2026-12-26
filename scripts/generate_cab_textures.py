#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Отрисовка 2K-текстур шкал приборов и экрана МСУД для ТУ10М-001.

Скрипт:
  * перерисовывает циферблаты gauge_*.png в 1024x1024 (шкала, деления,
    красные отметки предельных значений, подписи на русском);
  * рисует экран МСУД display_MSUD_RGBA_1.jpg (1024x1024);
  * безопасно (без смещения UV-островов) повышает ep1m_9_RGBA.png и
    tu10_panel.png до 2048x2048 и усиливает резкость;
  * перед заменой сохраняет оригиналы как <имя>.bak (если .bak ещё нет);
  * сохраняет исходные имена файлов.

Запуск:
    deploy\\python\\python.exe scripts\\generate_cab_textures.py
"""

import math
import shutil
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

REPO_ROOT = Path(__file__).resolve().parent.parent
TEX_DIR = REPO_ROOT / "deploy" / "data" / "models" / "tu10"

GAUGE_SIZE = 1024
PANEL_SIZE = 2048

FONT_BOLD = ["arialbd.ttf", "segoeuib.ttf", "DejaVuSans-Bold.ttf"]
FONT_REG = ["arial.ttf", "segoeui.ttf", "DejaVuSans.ttf"]


def resolve_font(candidates):
    fonts_dir = Path("C:/Windows/Fonts")
    for name in candidates:
        path = fonts_dir / name
        if path.exists():
            return str(path)
    raise FileNotFoundError(f"Не найден шрифт: {candidates}")


BOLD = resolve_font(FONT_BOLD)
REG = resolve_font(FONT_REG)


def font(size, bold=True):
    return ImageFont.truetype(BOLD if bold else REG, size)


def backup(path):
    bak = path.with_name(path.name + ".bak")
    if path.exists() and not bak.exists():
        shutil.copy2(path, bak)
        print(f"  резервная копия: {bak.name}")


def polar(cx, cy, r, angle_deg):
    # 0 градусов — вверх (12 часов), положительное направление — по часовой стрелке
    rad = math.radians(angle_deg)
    return cx + r * math.sin(rad), cy - r * math.cos(rad)


def fmt_value(v):
    # Целые значения без дробной части, дробные — с одним знаком
    if abs(v - round(v)) < 1e-6:
        return str(int(round(v)))
    return f"{v:.1f}"


def draw_gauge(filename, spec):
    """Рисует круглый циферблат 1024x1024.

    spec: title, unit, max_value, major_step, minor_divisions,
          start_angle, end_angle, red_from, red_to, red_note, label_fmt.
    """
    size = GAUGE_SIZE
    img = Image.new("RGBA", (size, size), (26, 28, 31, 255))
    draw = ImageDraw.Draw(img)
    cx = cy = size // 2

    ring_outer = size * 0.47
    ring_inner = size * 0.455
    draw.ellipse([cx - ring_outer, cy - ring_outer, cx + ring_outer, cy + ring_outer],
                 fill=(58, 62, 68, 255))
    face_r = ring_inner - size * 0.004
    draw.ellipse([cx - face_r, cy - face_r, cx + face_r, cy + face_r],
                 fill=(24, 26, 29, 255), outline=(140, 146, 154, 255), width=4)

    start, end = spec["start_angle"], spec["end_angle"]
    span = end - start
    vmax = spec["max_value"]
    major_step = spec["major_step"]
    minor = spec["minor_divisions"]

    def val_to_angle(v):
        return start + span * (v / vmax)

    tick_outer = face_r - size * 0.02
    red_from = spec.get("red_from")
    red_to = spec.get("red_to")

    # Красная дуга предельного значения у внешнего края
    if red_from is not None:
        rr = tick_outer + size * 0.012
        a0 = val_to_angle(red_from)
        a1 = val_to_angle(red_to if red_to is not None else vmax)
        steps = max(2, int((a1 - a0) * 2))
        arc_w = int(size * 0.026)
        for i in range(steps):
            t0 = a0 + (a1 - a0) * i / steps
            t1 = a0 + (a1 - a0) * (i + 1) / steps + 0.3
            draw.line([polar(cx, cy, rr, t0), polar(cx, cy, rr, t1)],
                      fill=(225, 40, 40, 255), width=arc_w)

    # Деления и подписи значений
    total_minor = int(round(vmax / (major_step / minor)))
    for i in range(total_minor + 1):
        v = i * (major_step / minor)
        is_major = (i % minor) == 0
        angle = val_to_angle(v)
        inner = tick_outer - (size * 0.07 if is_major else size * 0.035)
        in_red = red_from is not None and v >= red_from
        color = (235, 60, 60, 255) if in_red else (240, 242, 245, 255)
        width = int(size * 0.008 if is_major else size * 0.004)
        draw.line([polar(cx, cy, inner, angle), polar(cx, cy, tick_outer, angle)],
                  fill=color, width=width)
        if is_major:
            label_r = tick_outer - size * 0.125
            lx, ly = polar(cx, cy, label_r, angle)
            text = spec["label_fmt"](v)
            f = font(int(size * 0.052), True)
            tb = draw.textbbox((0, 0), text, font=f)
            draw.text((lx - (tb[2] - tb[0]) / 2 - tb[0], ly - (tb[3] - tb[1]) / 2 - tb[1]),
                      text, font=f, fill=(242, 244, 247, 255))

    # Название прибора и единица измерения
    title_font = font(int(size * 0.052), True)
    tb = draw.textbbox((0, 0), spec["title"], font=title_font)
    draw.text((cx - (tb[2] - tb[0]) / 2 - tb[0], cy - size * 0.145),
              spec["title"], font=title_font, fill=(232, 235, 240, 255))

    unit_font = font(int(size * 0.044), False)
    tb = draw.textbbox((0, 0), spec["unit"], font=unit_font)
    draw.text((cx - (tb[2] - tb[0]) / 2 - tb[0], cy + size * 0.085),
              spec["unit"], font=unit_font, fill=(210, 214, 220, 255))

    # Контрастная подпись красной отметки
    if red_from is not None and spec.get("red_note"):
        nf = font(int(size * 0.04), True)
        nb = draw.textbbox((0, 0), spec["red_note"], font=nf)
        draw.text((cx - (nb[2] - nb[0]) / 2 - nb[0], cy + size * 0.18),
                  spec["red_note"], font=nf, fill=(240, 70, 70, 255))

    # Ось стрелки
    hub = size * 0.035
    draw.ellipse([cx - hub, cy - hub, cx + hub, cy + hub], fill=(70, 74, 80, 255),
                 outline=(210, 214, 220, 255), width=3)

    out = TEX_DIR / filename
    backup(out)
    # Стандартный 8-bit RGBA PNG
    img.convert("RGBA").save(out, "PNG")
    print(f"  отрисован {filename}: {size}x{size} (RGBA 8-bit)")


def draw_msud():
    """Экран МСУД: тёмный фон, таблица параметров с контрастными подписями."""
    size = 1024
    img = Image.new("RGBA", (size, size), (8, 12, 14, 255))
    draw = ImageDraw.Draw(img)

    draw.rectangle([16, 16, size - 16, size - 16], outline=(40, 70, 60, 255), width=6)

    hf = font(64, True)
    hb = draw.textbbox((0, 0), "МСУД", font=hf)
    draw.text(((size - (hb[2] - hb[0])) / 2 - hb[0], 40), "МСУД", font=hf,
              fill=(120, 240, 170, 255))
    sf = font(30, False)
    sub = "ТЕПЛОВОЗ ТУ10М-001"
    sb = draw.textbbox((0, 0), sub, font=sf)
    draw.text(((size - (sb[2] - sb[0])) / 2 - sb[0], 118), sub, font=sf,
              fill=(170, 220, 200, 255))

    rows = [
        ("СКОРОСТЬ", "0", "КМ/Ч"),
        ("ТМ", "0.00", "МПа"),
        ("ТЦ", "0.00", "МПа"),
        ("ГР", "0.00", "МПа"),
        ("НАПРЯЖЕНИЕ", "000", "В"),
        ("ТОК", "0", "А"),
        ("РАСХОД ТОПЛИВА", "0.0", "Л/Ч"),
        ("ПЕСОК", "ВЫКЛ", ""),
    ]
    label_f = font(38, True)
    value_f = font(46, True)
    unit_f = font(30, False)

    y = 190
    row_h = 88
    for i, (label, value, unit) in enumerate(rows):
        if i % 2 == 0:
            draw.rectangle([40, y - 8, size - 40, y + row_h - 14], fill=(14, 22, 24, 255))
        draw.text((60, y), label, font=label_f, fill=(160, 210, 190, 255))
        vb = draw.textbbox((0, 0), value, font=value_f)
        draw.text((size - 260 - (vb[2] - vb[0]), y - 4), value, font=value_f,
                  fill=(250, 220, 120, 255))
        if unit:
            draw.text((size - 240, y + 8), unit, font=unit_f, fill=(170, 220, 200, 255))
        draw.line([40, y + row_h - 12, size - 40, y + row_h - 12],
                  fill=(30, 50, 48, 255), width=2)
        y += row_h

    draw.rectangle([40, size - 90, size - 40, size - 36], fill=(20, 34, 34, 255))
    draw.text((60, size - 82), "СВЯЗЬ: НОРМА", font=unit_f, fill=(120, 240, 170, 255))

    out = TEX_DIR / "display_MSUD_RGBA_1.jpg"
    backup(out)
    img.convert("RGB").save(out, "JPEG", quality=95)
    print(f"  отрисован display_MSUD_RGBA_1.jpg: {size}x{size}")


def upscale_and_sharpen(filename, new_size):
    """Безопасный апскейл без изменения UV-раскладки."""
    out = TEX_DIR / filename
    src = Image.open(out)
    src = src.convert("RGBA")
    if src.size != (new_size, new_size):
        src = src.resize((new_size, new_size), Image.LANCZOS)
    src = src.filter(ImageFilter.UnsharpMask(radius=2.0, percent=120, threshold=2))
    backup(out)
    if out.suffix.lower() == ".png":
        # Стандартный 8-bit RGBA PNG
        src.convert("RGBA").save(out, "PNG")
    else:
        # Чистый RGB без альфа-канала
        src.convert("RGB").save(out, "JPEG", quality=95)
    print(f"  апскейл+резкость {filename}: {new_size}x{new_size} (RGBA/RGB 8-bit)")


SPECS = {
    "gauge_speed.png": dict(
        title="СКОРОСТЬ", unit="км/ч",
        max_value=60, major_step=10, minor_divisions=2,
        start_angle=225, end_angle=495,
        red_from=50, red_to=60, red_note="ПРЕДЕЛ 50",
        label_fmt=fmt_value,
    ),
    "gauge_tacho.png": dict(
        title="ОБОРОТЫ", unit="x100 об/мин",
        max_value=20, major_step=4, minor_divisions=2,
        start_angle=225, end_angle=495,
        red_from=16, red_to=20, red_note="ПРЕДЕЛ 16",
        label_fmt=fmt_value,
    ),
    "gauge_main.png": dict(
        title="НАПОРНАЯ", unit="МПа",
        max_value=1.0, major_step=0.2, minor_divisions=2,
        start_angle=225, end_angle=495,
        red_from=0.8, red_to=1.0, red_note="ПРЕДЕЛ 0.8",
        label_fmt=fmt_value,
    ),
    "gauge_brake.png": dict(
        title="ТОРМОЗНАЯ", unit="МПа",
        max_value=1.0, major_step=0.2, minor_divisions=2,
        start_angle=225, end_angle=495,
        red_from=0.8, red_to=1.0, red_note="ПРЕДЕЛ 0.8",
        label_fmt=fmt_value,
    ),
    "gauge_res.png": dict(
        title="ГЛ. РЕЗЕРВУАРЫ", unit="МПа",
        max_value=1.0, major_step=0.2, minor_divisions=2,
        start_angle=225, end_angle=495,
        red_from=0.8, red_to=1.0, red_note="ПРЕДЕЛ 0.8",
        label_fmt=fmt_value,
    ),
    "gauge_tc.png": dict(
        title="ТОРМ. ЦИЛИНДРЫ", unit="МПа",
        max_value=0.6, major_step=0.1, minor_divisions=2,
        start_angle=225, end_angle=495,
        red_from=0.45, red_to=0.6, red_note="ПРЕДЕЛ 0.45",
        label_fmt=fmt_value,
    ),
    "gauge_cyl.png": dict(
        title="ТОРМ. ЦИЛИНДРЫ", unit="МПа",
        max_value=0.6, major_step=0.1, minor_divisions=2,
        start_angle=225, end_angle=495,
        red_from=0.45, red_to=0.6, red_note="ПРЕДЕЛ 0.45",
        label_fmt=fmt_value,
    ),
    "gauge_current.png": dict(
        title="ТОК", unit="А",
        max_value=1000, major_step=100, minor_divisions=2,
        start_angle=225, end_angle=495,
        red_from=800, red_to=1000, red_note="ПРЕДЕЛ 800",
        label_fmt=lambda v: str(int(round(v))),
    ),
    # gauge_mors.png делят материалы ГР и ТЦ (UV 0..1 на один циферблат)
    "gauge_mors.png": dict(
        title="ГР / ТЦ", unit="МПа",
        max_value=1.0, major_step=0.2, minor_divisions=2,
        start_angle=225, end_angle=495,
        red_from=0.8, red_to=1.0, red_note="ПРЕДЕЛ 0.8",
        label_fmt=fmt_value,
    ),
}


def main():
    if not TEX_DIR.exists():
        print(f"Каталог не найден: {TEX_DIR}")
        return 1

    print("Отрисовка циферблатов:")
    for filename, spec in SPECS.items():
        draw_gauge(filename, spec)

    print("Отрисовка экрана МСУД:")
    draw_msud()

    print("Безопасный 2K-апскейл панелей (UV не смещаются):")
    upscale_and_sharpen("ep1m_9_RGBA.png", PANEL_SIZE)
    upscale_and_sharpen("tu10_panel.png", PANEL_SIZE)

    print("Готово.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
