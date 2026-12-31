#!/usr/bin/env python3
# -*- coding: utf-8 -*-
'''Диагностика экстерьера ТУ10М-001: тележки, колёса, сцепка, фонари, стёкла, логотип (только чтение).'''
import json
import os
import sys

import numpy as np

sys.stdout.reconfigure(encoding='utf-8')
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'deploy', 'data', 'models', 'tu10')
j = json.load(open(os.path.join(D, 'tu10.gltf'), encoding='utf-8'))
buf = [open(os.path.join(D, b['uri']), 'rb').read() for b in j['buffers']]
N = j['nodes']
M = j['materials']
CT = {5126: 'f4', 5125: 'u4', 5123: 'u2', 5121: 'u1'}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}
GROUPS = {
    'тележки/колёса': ('BOGIE', 'WHEEL', 'TELEZH', 'TROLLEY', 'KOLES', 'AXLE', 'WHEELSET'),
    'сцепка/розетки/подкузов': ('COUPL', 'SA3', 'SA_3', 'SCEP', 'SOCKET', 'ROZET', 'UNDERFRAME', 'UNDERBODY', 'PODKUZ'),
    'фонари': ('LAMP', 'LIGHT', 'FONAR', 'HEADL', 'BUFFER'),
    'стёкла': ('GLASS', 'WINDOW', 'STEKL', 'WINDSHIELD'),
    'логотип': ('LOGO', 'EMBLEM', 'RZD'),
}


def acc(i):
    a = j['accessors'][i]
    bv = j['bufferViews'][a['bufferView']]
    n = NC[a['type']]
    dt = np.dtype(CT[a['componentType']])
    st = bv.get('byteStride') or n * dt.itemsize
    off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    return np.ndarray((a['count'], n), dt, buf[bv['buffer']], off, (st, dt.itemsize))


par = {}
for i, n in enumerate(N):
    for c in n.get('children', []):
        par[c] = i


def loc(n):
    if 'matrix' in n:
        return np.array(n['matrix'], float).reshape(4, 4).T
    t = n.get('translation', [0, 0, 0])
    x, y, z, w = n.get('rotation', [0, 0, 0, 1])
    s = n.get('scale', [1, 1, 1])
    R = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)], [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    T = np.eye(4)
    T[:3, :3] = R * np.array(s)
    T[:3, 3] = t
    return T


def world(i):
    T = loc(N[i])
    return world(par[i]) @ T if i in par else T


def under(i):
    r = [i]
    for c in N[i].get('children', []):
        r += under(c)
    return r


anim = set()
for a in j.get('animations', []):
    for ch in a['channels']:
        anim.add(ch['target'].get('node'))


def info(i):
    lo = np.full(3, 1e9)
    hi = np.full(3, -1e9)
    mats = set()
    cnt = 0
    for k in under(i):
        if 'mesh' not in N[k]:
            continue
        W = world(k)
        for p in j['meshes'][N[k]['mesh']]['primitives']:
            P = acc(p['attributes']['POSITION']).astype(float)
            Pw = (np.c_[P, np.ones(len(P))] @ W.T)[:, :3]
            lo = np.minimum(lo, Pw.min(0))
            hi = np.maximum(hi, Pw.max(0))
            mats.add(p.get('material'))
            cnt += 1
    return lo, hi, mats, cnt


for g, keys in GROUPS.items():
    print('=== %s ===' % g)
    shown = 0
    for i, n in enumerate(N):
        nm = (n.get('name') or '').upper()
        if not any(k in nm for k in keys) or 'PRESSURE' in nm:
            continue
        lo, hi, mats, cnt = info(i)
        if cnt == 0:
            continue
        shown += 1
        if shown > 22:
            continue
        mn = ','.join('%s:%s' % (m, (M[m].get('name') if m is not None else None)) for m in sorted(x for x in mats if x is not None))
        print('%d %s prim=%d anim=%s Y %.3f..%.3f X %.2f..%.2f Z %.2f..%.2f mat=[%s]' % (i, n.get('name'), cnt, i in anim or any(k in anim for k in under(i)), lo[1], hi[1], lo[0], hi[0], lo[2], hi[2], mn))
    print('всего найдено: %d' % shown)

print('=== МАТЕРИАЛЫ: стекло, прозрачные, белые ===')
use = {}
for i, n in enumerate(N):
    if 'mesh' in n:
        for p in j['meshes'][n['mesh']]['primitives']:
            use.setdefault(p.get('material'), set()).add(n.get('name'))
for k, m in enumerate(M):
    pbr = m.get('pbrMetallicRoughness', {})
    bc = pbr.get('baseColorFactor') or [1, 1, 1, 1]
    nm = (m.get('name') or '').upper()
    white = min(bc[:3]) > 0.85 and 'baseColorTexture' not in pbr
    if m.get('alphaMode') in ('BLEND', 'MASK') or bc[3] < 1 or 'GLASS' in nm or 'STEKL' in nm or (white and use.get(k) and any(x and not x.startswith('Body') for x in use[k])):
        us = sorted(x for x in use.get(k, []) if x)
        print('%d %s bc=%s mf=%s rf=%s alpha=%s узлы=%s (%d)' % (k, m.get('name'), [round(x, 2) for x in bc], pbr.get('metallicFactor'), pbr.get('roughnessFactor'), m.get('alphaMode'), us[:4], len(us)))
