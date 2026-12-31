#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Окраска кузова ТУ10М-001 по ливрее РЖД в tu10.gltf.

Слайс 2: цвета и PBR-параметры материалов *__KUZOV.
Скрипт всегда работает от tu10.gltf.bak_body (создаётся при первом запуске).
"""
import json
import os
import shutil
import sys

sys.stdout.reconfigure(encoding='utf-8')
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'deploy', 'data', 'models', 'tu10')
GLTF = os.path.join(D, 'tu10.gltf')
BAK = GLTF + '.bak_body'

# Материал: (цвет sRGB, metallicFactor, roughnessFactor)
PAINT = {
    'Material__KUZOV': ('#B8BCC0', 0.25, 0.56),      # борт, светло-серый
    'Material.001__KUZOV': ('#9E1B1E', 0.25, 0.52),  # корпоративный красный
    'red__KUZOV': ('#9E1B1E', 0.25, 0.52),           # красные элементы низа
    'Material.002__KUZOV': ('#4A4F55', 0.30, 0.62),  # юбка, тёмно-серый
    'Material.003__KUZOV': ('#4A4F55', 0.30, 0.62),
}

# Ключевые слова нод тележек, сцепки и оконных рам (только вывод, без изменений)
CANDIDATES = ('BOGIE', 'TELEZH', 'TROLLEY', 'COUPL', 'SA3', 'SA_3', 'SCEP', 'WINDOW', 'FRAME', 'RAMA')


def lin(h):
    """HEX (sRGB) -> baseColorFactor в линейном пространстве."""
    h = h.lstrip('#')
    c = [int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    c = [((x + 0.055) / 1.055) ** 2.4 if x > 0.04045 else x / 12.92 for x in c]
    return [round(x, 4) for x in c] + [1.0]


ORM_NAME = 'tu10_body_ORM.png'


def make_orm(path):
    """ORM-карта 2048x2048, режим RGB: R - AO (без затемнения), G - шероховатость, B - металличность."""
    import numpy as np
    from PIL import Image
    S = 2048
    rng = np.random.default_rng(10)

    def octave(n):
        a = (rng.random((n, n)) * 255).astype('u1')
        return np.asarray(Image.fromarray(a).resize((S, S), Image.BICUBIC), dtype='f4') / 255.0

    low = (octave(16) + octave(64)) / 2.0
    fine = octave(512)
    rough = 0.88 + 0.12 * (0.6 * low + 0.4 * fine)
    metal = 0.80 + 0.20 * (0.5 * low + 0.5 * fine)
    rgb = np.stack([np.full((S, S), 255.0), rough * 255.0, metal * 255.0], axis=-1)
    Image.fromarray(np.clip(rgb, 0, 255).astype('u1'), 'RGB').save(path, 'PNG')
    chk = Image.open(path)
    print('%s %s %s' % (os.path.basename(path), chk.size, chk.mode))


def attach_orm(j):
    """Подключает ORM-карту как metallicRoughnessTexture к перекрашенным материалам кузова."""
    make_orm(os.path.join(D, ORM_NAME))
    j['images'].append({'uri': ORM_NAME})
    j['textures'].append({'sampler': 0, 'source': len(j['images']) - 1})
    ti = len(j['textures']) - 1
    for m in j['materials']:
        if m.get('name') in PAINT:
            m['pbrMetallicRoughness']['metallicRoughnessTexture'] = {'index': ti}
    print('ORM-текстура %d подключена к материалам: %s' % (ti, ', '.join(sorted(PAINT))))


def main():
    if not os.path.exists(BAK):
        shutil.copyfile(GLTF, BAK)
    text = open(BAK, encoding='utf-8', newline='').read()
    if text.startswith('\ufeff'):
        raise SystemExit('Обнаружен BOM в tu10.gltf.bak_body')
    j = json.loads(text)
    nl = '\r\n' if '\r\n' in text[:2000] else '\n'
    body = text.rstrip('\r\n')
    tail = text[len(body):]
    dump = lambda: json.dumps(j, indent=2, ensure_ascii=False).replace('\n', nl)
    if dump() != body:
        raise SystemExit('Форматирование tu10.gltf.bak_body не воспроизводится json.dumps, запись отменена')

    done = set()
    for m in j['materials']:
        p = PAINT.get(m.get('name'))
        if not p:
            continue
        pbr = m.setdefault('pbrMetallicRoughness', {})
        old = pbr.get('baseColorFactor')
        pbr['baseColorFactor'] = lin(p[0])
        pbr['metallicFactor'] = p[1]
        pbr['roughnessFactor'] = p[2]
        done.add(m['name'])
        print('%-22s %s -> %s %s mf=%.2f rf=%.2f' % (m['name'], old, pbr['baseColorFactor'], p[0], p[1], p[2]))
    miss = set(PAINT) - done
    if miss:
        raise SystemExit('Не найдены материалы: %s' % sorted(miss))

    # Материалы тележек, сцепки и рам: только список для следующего шага
    use = {}
    for n in j['nodes']:
        nm = (n.get('name') or '')
        if 'mesh' in n and any(k in nm.upper() for k in CANDIDATES):
            for pr in j['meshes'][n['mesh']]['primitives']:
                use.setdefault(pr.get('material'), set()).add(nm)
    print('--- кандидаты (тележки, сцепка, рамы), не изменены ---')
    for k, names in sorted(use.items(), key=lambda t: -1 if t[0] is None else t[0]):
        m = j['materials'][k] if k is not None else {}
        pbr = m.get('pbrMetallicRoughness', {})
        print('%s %-26s bc=%s mf=%s rf=%s узлы=%s' % (k, m.get('name'), pbr.get('baseColorFactor'), pbr.get('metallicFactor'), pbr.get('roughnessFactor'), sorted(names)[:5]))

    attach_orm(j)

    with open(GLTF, 'w', encoding='utf-8', newline='') as f:
        f.write(dump() + tail)
    print('tu10.gltf записан')


if __name__ == '__main__':
    main()
