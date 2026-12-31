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


def main():
    text, j = load()
    body = text.rstrip('\r\n')
    tail = text[len(body):]
    if dump(j) != body:
        raise SystemExit('Форматирование tu10.gltf.bak_gauges не воспроизводится json.dumps, запись отменена')
    shift_gauges(j)
    with open(GLTF, 'w', encoding='utf-8', newline='') as f:
        f.write(dump(j) + tail)
    print('tu10.gltf записан')


if __name__ == '__main__':
    main()
