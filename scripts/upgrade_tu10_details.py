#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Мелкие детали экстерьера ТУ10М-001: логотип, сцепка, тележки, фонари (только tu10.gltf).

Слайс 2. Работает от tu10.gltf.bak_full_ext (создаётся при первом запуске вместе с tu10.bin.bak_full_ext).
"""
import json
import os
import shutil
import sys

sys.stdout.reconfigure(encoding='utf-8')
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'deploy', 'data', 'models', 'tu10')
GLTF = os.path.join(D, 'tu10.gltf')
BIN = os.path.join(D, 'tu10.bin')
BAK = GLTF + '.bak_full_ext'

# Материалы по имени: (цвет sRGB, metallic, roughness)
BY_NAME = {
    'Material.004__KUZOV': ('#B5191D', 0.2, 0.35),   # логотип на морде
    'metal2__KUZOV': ('#5A6068', 0.6, 0.40),         # ободки фонарей
    'lights red__KUZOV': ('#B01C1C', 0.0, 0.08),     # линзы фонарей
}
# Материалы по именам нод: (цвет sRGB, metallic, roughness, убрать baseColorTexture)
BY_NODE = {
    'Cart.001': ('#25282D', 0.55, 0.50, True),            # тележки
    'Cart.002': ('#25282D', 0.55, 0.50, True),
    'aiprintgen_.obj': ('#22252A', 0.55, 0.45, False),    # автосцепка СА-3
    'aiprintgen_.obj.001': ('#22252A', 0.55, 0.45, False),
}


def lin(h):
    """HEX (sRGB) -> baseColorFactor в линейном пространстве."""
    h = h.lstrip('#')
    c = [int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    c = [((x + 0.055) / 1.055) ** 2.4 if x > 0.04045 else x / 12.92 for x in c]
    return [round(x, 4) for x in c] + [1.0]


def paint(m, col, mf, rf, drop_tex):
    pbr = m.setdefault('pbrMetallicRoughness', {})
    pbr['baseColorFactor'] = lin(col)
    pbr['metallicFactor'] = mf
    pbr['roughnessFactor'] = rf
    if drop_tex:
        pbr.pop('baseColorTexture', None)
    print('%-48s %s mf=%.2f rf=%.2f' % (m.get('name'), col, mf, rf))


def main():
    if not os.path.exists(BAK):
        shutil.copyfile(GLTF, BAK)
    if not os.path.exists(BIN + '.bak_full_ext'):
        shutil.copyfile(BIN, BIN + '.bak_full_ext')
    text = open(BAK, encoding='utf-8', newline='').read()
    if text.startswith('\ufeff'):
        raise SystemExit('Обнаружен BOM в tu10.gltf.bak_full_ext')
    j = json.loads(text)
    nl = '\r\n' if '\r\n' in text[:2000] else '\n'
    body = text.rstrip('\r\n')
    tail = text[len(body):]
    dump = lambda: json.dumps(j, indent=2, ensure_ascii=False).replace('\n', nl)
    if dump() != body:
        raise SystemExit('Форматирование не воспроизводится json.dumps, запись отменена')

    M = j['materials']
    done = set()
    for m in M:
        p = BY_NAME.get(m.get('name'))
        if p:
            paint(m, p[0], p[1], p[2], False)
            done.add(m['name'])
    miss = set(BY_NAME) - done
    if miss:
        raise SystemExit('Не найдены материалы: %s' % sorted(miss))

    seen = set()
    for n in j['nodes']:
        p = BY_NODE.get(n.get('name'))
        if not p or 'mesh' not in n:
            continue
        seen.add(n['name'])
        for pr in j['meshes'][n['mesh']]['primitives']:
            k = pr.get('material')
            if k is not None:
                paint(M[k], p[0], p[1], p[2], p[3])
    if set(BY_NODE) - seen:
        raise SystemExit('Не найдены ноды: %s' % sorted(set(BY_NODE) - seen))

    with open(GLTF, 'w', encoding='utf-8', newline='') as f:
        f.write(dump() + tail)
    print('tu10.gltf записан')


if __name__ == '__main__':
    main()
