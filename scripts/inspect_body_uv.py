#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Диагностика материалов и UV кузова ТУ10М-001 в tu10.gltf (только чтение)."""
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
KEYS = ('KUZOV', 'BOGIE', 'TELEZH', 'TROLLEY', 'WHEEL', 'COUPL', 'SA3', 'SA-3', 'WINDOW', 'FRAME', 'GLASS')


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


# 1) материалы кузова и экипажной части
print('=== МАТЕРИАЛЫ ===')
use = {}
for ni, n in enumerate(N):
    if 'mesh' in n:
        for p in j['meshes'][n['mesh']]['primitives']:
            use.setdefault(p.get('material'), set()).add(n.get('name'))
for k, m in enumerate(M):
    nm = m.get('name', '')
    users = sorted(x for x in use.get(k, []) if x)
    hit = any(s in nm.upper() for s in KEYS) or any(any(s in (u or '').upper() for s in ('BODY', 'BOGIE', 'TELEZH', 'COUPL', 'SA3', 'WINDOW')) for u in users)
    if not hit:
        continue
    pbr = m.get('pbrMetallicRoughness', {})
    bc = pbr.get('baseColorFactor')
    print('%3d %-28s bc=%s mf=%s rf=%s tex=%s ds=%s alpha=%s' % (k, nm, [round(x, 3) for x in bc] if bc else None, pbr.get('metallicFactor'), pbr.get('roughnessFactor'), (pbr.get('baseColorTexture') or {}).get('index'), m.get('doubleSided'), m.get('alphaMode')))
    print('      узлы:', ', '.join(users[:8]), '(всего %d)' % len(users))

# 2) UV и габариты мешей Body.front / Body.front.001
print('=== МЕШИ КУЗОВА ===')
all_min = np.full(3, 1e9)
all_max = np.full(3, -1e9)
for i, n in enumerate(N):
    nm = n.get('name') or ''
    if 'mesh' not in n or not nm.startswith('Body.front'):
        continue
    W = world(i)
    for p in j['meshes'][n['mesh']]['primitives']:
        at = p['attributes']
        P = acc(at['POSITION']).astype(float)
        Pw = (np.c_[P, np.ones(len(P))] @ W.T)[:, :3]
        all_min = np.minimum(all_min, Pw.min(0))
        all_max = np.maximum(all_max, Pw.max(0))
        mt = M[p['material']]
        print('%s node %d mesh %d mat %d %s verts %d' % (nm, i, n['mesh'], p['material'], mt.get('name'), len(P)))
        print('   атрибуты:', sorted(at.keys()), 'TEXCOORD_0:', 'TEXCOORD_0' in at)
        print('   мировой bbox', Pw.min(0).round(3).tolist(), Pw.max(0).round(3).tolist())
        if 'TEXCOORD_0' in at:
            UV = acc(at['TEXCOORD_0']).astype(float)
            print('   UV диапазон', UV.min(0).round(3).tolist(), UV.max(0).round(3).tolist())
print('габариты кузова (мир): min', all_min.round(3).tolist(), 'max', all_max.round(3).tolist())
print('ноды Body*:', [(i, n.get('name')) for i, n in enumerate(N) if (n.get('name') or '').startswith('Body')][:20])
