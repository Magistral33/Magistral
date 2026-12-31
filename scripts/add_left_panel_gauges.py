#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Левый щиток кабины №1 ТУ10М-001: приборы и стрелки в tu10.gltf.

Слайс 1: выдвижение 4 приборов и их стрелок по нормали щитка Object023.
Скрипт всегда работает от tu10.gltf.bak_gauges (создаётся при первом запуске).
"""
import json
import os
import shutil
import sys

import numpy as np

sys.stdout.reconfigure(encoding='utf-8')
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'deploy', 'data', 'models', 'tu10')
GLTF = os.path.join(D, 'tu10.gltf')
BAK = GLTF + '.bak_gauges'

# Нормаль лицевой поверхности щитка Object023 (к машинисту), мировые координаты
NORMAL = np.array([-0.0138, 0.3691, 0.9293])
NORMAL = NORMAL / np.linalg.norm(NORMAL)

# Желаемое положение циферблата относительно лица щитка, мм
TARGET_MM = 2.5

# Прибор: (текущая глубина циферблата относительно лица щитка, мм; ноды стрелок)
GAUGES = {
    'GAUGE_SPEED': (-12.2, ['CAB1_NEEDLE_SPEED']),
    'GAUGE_CURRENT': (-11.1, ['CAB1_NEEDLE_CURRENT']),
    'GAUGE_MAIN': (-12.2, ['CAB1_NEEDLE_MAIN', 'CAB1_NEEDLE_MAIN_2']),
    'GAUGE_BRAKE': (-12.2, ['CAB1_NEEDLE_BRAKE', 'CAB1_NEEDLE_BRAKE_2']),
}


def load():
    if not os.path.exists(BAK):
        shutil.copyfile(GLTF, BAK)
    text = open(BAK, encoding='utf-8', newline='').read()
    return text, json.loads(text)


def dump(j):
    nl = '\r\n' if '\r\n' in open(BAK, encoding='utf-8', newline='').read(2000) else '\n'
    return json.dumps(j, indent=2, ensure_ascii=False).replace('\n', nl)


def node(j, name):
    r = [n for n in j['nodes'] if n.get('name') == name]
    if len(r) != 1:
        raise SystemExit('Нода %s: найдено %d, ожидалась 1' % (name, len(r)))
    return r[0]


def shift_gauges(j):
    for gauge, (depth, needles) in GAUGES.items():
        d = (TARGET_MM - depth) / 1000.0
        for name in [gauge] + needles:
            n = node(j, name)
            old = np.array(n['translation'], float)
            new = old + NORMAL * d
            n['translation'] = [float(x) for x in new]
            print('%-22s сдвиг %.1f мм: %s -> %s' % (name, d * 1000, old.round(4).tolist(), new.round(4).tolist()))


RED_C = (225, 40, 40)
GRN_C = (60, 190, 90)
YEL_C = (255, 200, 40)

# Описание новых циферблатов: диапазон, шаги шкалы, цветные зоны и отметки
FACES = {
    'gauge_oil.png': dict(title=['ДАВЛЕНИЕ МАСЛА', 'ЯМЗ'], unit='МПа', rng=(0.0, 1.0), major=0.2, minor=2,
                          zones=[(0.0, 0.15, RED_C), (0.2, 0.8, GRN_C)], marks=[], note='НОРМА 0.2-0.8'),
    'gauge_temp_water.png': dict(title=['ТЕМПЕРАТУРА', 'ВОДЫ'], unit='°C', rng=(40, 120), major=20, minor=2,
                                 zones=[(100, 120, RED_C)], marks=[], note='ПРЕДЕЛ 100'),
    'gauge_temp_voith.png': dict(title=['МАСЛО ГМП', 'VOITH'], unit='°C', rng=(40, 140), major=20, minor=2,
                                 zones=[(115, 140, RED_C)], marks=[], note='ПРЕДЕЛ 115'),
    'gauge_volt.png': dict(title=['НАПРЯЖЕНИЕ', 'БС'], unit='В', rng=(0, 36), major=6, minor=2,
                           zones=[(0, 20, RED_C), (30, 36, RED_C)], marks=[(24, '24'), (28, '28')], note='НОРМА 24-28'),
}


def draw_faces():
    """Рисует 4 циферблата 1024x1024 в режиме RGB (8 бит), шкала 225..495 градусов."""
    import math
    from PIL import Image, ImageDraw, ImageFont
    fd = 'C:/Windows/Fonts/'
    S = 1024
    C = S // 2

    def fnt(sz, bold=True):
        return ImageFont.truetype(fd + ('arialbd.ttf' if bold else 'arial.ttf'), int(sz))

    def num(v):
        return str(int(round(v))) if abs(v - round(v)) < 1e-6 else '%.1f' % v

    def pol(r, a):
        t = math.radians(a)
        return C + r * math.sin(t), C - r * math.cos(t)

    def text_at(d, x, y, s, f, fill):
        b = d.textbbox((0, 0), s, font=f)
        d.text((x - (b[2] - b[0]) / 2 - b[0], y - (b[3] - b[1]) / 2 - b[1]), s, font=f, fill=fill)

    for fn, sp in FACES.items():
        img = Image.new('RGB', (S, S), (26, 28, 31))
        d = ImageDraw.Draw(img)
        ro = S * 0.47
        d.ellipse([C - ro, C - ro, C + ro, C + ro], fill=(58, 62, 68))
        fr = S * 0.455 - S * 0.004
        d.ellipse([C - fr, C - fr, C + fr, C + fr], fill=(24, 26, 29), outline=(140, 146, 154), width=4)
        vmin, vmax = sp['rng']

        def ang(v):
            return 225 + 270.0 * (v - vmin) / (vmax - vmin)

        to = fr - S * 0.02
        rr = to + S * 0.012
        aw = int(S * 0.026)
        for a, b, col in sp['zones']:
            R = rr + aw / 2.0
            d.arc([C - R, C - R, C + R, C + R], ang(a) - 90, ang(b) - 90, fill=col, width=aw)

        step = sp['major'] / sp['minor']
        n = int(round((vmax - vmin) / step))
        for i in range(n + 1):
            v = vmin + i * step
            major = (i % sp['minor']) == 0
            a = ang(v)
            red = any(col == RED_C and za - 1e-9 <= v <= zb + 1e-9 for za, zb, col in sp['zones'])
            col = (235, 60, 60) if red else (240, 242, 245)
            inner = to - (S * 0.07 if major else S * 0.035)
            d.line([pol(inner, a), pol(to, a)], fill=col, width=int(S * (0.008 if major else 0.004)))
            if major:
                x, y = pol(to - S * 0.125, a)
                text_at(d, x, y, num(v), fnt(S * 0.052), (242, 244, 247))

        for v, s in sp['marks']:
            a = ang(v)
            d.line([pol(to - S * 0.10, a), pol(to + S * 0.005, a)], fill=YEL_C, width=int(S * 0.01))
            if (v - vmin) % sp['major'] > 1e-9:
                x, y = pol(to - S * 0.125, a)
                text_at(d, x, y, s, fnt(S * 0.048), YEL_C)

        lines = sp['title']
        y0 = C - S * 0.145 - (len(lines) - 1) * S * 0.052
        for k, s in enumerate(lines):
            text_at(d, C, y0 + k * S * 0.052 + S * 0.026, s, fnt(S * 0.040), (232, 235, 240))
        text_at(d, C, C + S * 0.085 + S * 0.022, sp['unit'], fnt(S * 0.044, False), (210, 214, 220))
        text_at(d, C, C + S * 0.18 + S * 0.02, sp['note'], fnt(S * 0.04), (240, 70, 70) if sp['zones'][0][2] == RED_C and sp['zones'][0][0] > vmin else (150, 220, 160))
        hub = S * 0.035
        d.ellipse([C - hub, C - hub, C + hub, C + hub], fill=(70, 74, 80), outline=(210, 214, 220), width=3)

        out = os.path.join(D, fn)
        img.save(out, 'PNG')
        chk = Image.open(out)
        print('%-22s %s %s %s' % (fn, chk.size, chk.mode, chk.format))


ANIM_DIR = os.path.join(D, '..', '..', 'animations', 'tu10')

# Прибор, новый циферблат, старая стрелка, новое имя стрелки, analogSignal, лишние стрелки
FACE_MAP = [
    ('GAUGE_SPEED', 'gauge_oil.png', 'CAB1_NEEDLE_SPEED', 'CAB1_NEEDLE_OIL', 210, []),
    ('GAUGE_CURRENT', 'gauge_temp_water.png', 'CAB1_NEEDLE_CURRENT', 'CAB1_NEEDLE_WATER', 211, []),
    ('GAUGE_MAIN', 'gauge_temp_voith.png', 'CAB1_NEEDLE_MAIN', 'CAB1_NEEDLE_VOITH', 212, ['CAB1_NEEDLE_MAIN_2']),
    ('GAUGE_BRAKE', 'gauge_volt.png', 'CAB1_NEEDLE_BRAKE', 'CAB1_NEEDLE_VOLT', 209, ['CAB1_NEEDLE_BRAKE_2']),
]


def retarget(j):
    """Новые циферблаты, имена стрелок и XML-анимации под новые сигналы."""
    import re
    for gauge, png, old, new, sig, extra in FACE_MAP:
        g = node(j, gauge)
        prim = j['meshes'][g['mesh']]['primitives'][0]
        mat = j['materials'][prim['material']]
        tex = j['textures'][mat['pbrMetallicRoughness']['baseColorTexture']['index']]
        im = dict(j['images'][tex['source']])
        im['uri'] = png
        j['images'].append(im)
        tex['source'] = len(j['images']) - 1
        node(j, old)['name'] = new
        node(j, old + '_MESH')['name'] = new + '_MESH'
        for e in extra:
            node(j, e)['children'] = []
        src = os.path.join(ANIM_DIR, old + '.xml')
        xml = open(src, encoding='utf-8', newline='').read()
        xml = re.sub(r'<SignalID>\s*\d+\s*</SignalID>', '<SignalID>%d</SignalID>' % sig, xml)
        with open(os.path.join(ANIM_DIR, new + '.xml'), 'w', encoding='utf-8', newline='') as f:
            f.write(xml)
        print('%-20s -> %-20s текстура %s сигнал %d' % (gauge, new, png, sig))


def main():
    if '--faces' in sys.argv:
        draw_faces()
        return
    text, j = load()
    body = text.rstrip('\r\n')
    tail = text[len(body):]
    if dump(j) != body:
        raise SystemExit('Форматирование tu10.gltf.bak_gauges не воспроизводится json.dumps, запись отменена')
    shift_gauges(j)
    retarget(j)
    with open(GLTF, 'w', encoding='utf-8', newline='') as f:
        f.write(dump(j) + tail)
    print('tu10.gltf записан')


if __name__ == '__main__':
    main()
