#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Поиск координат круглых гнёзд левого щитка (Object023) и эталонных приборов в tu10.gltf."""
import json, os, sys
from collections import Counter
import numpy as np

sys.stdout.reconfigure(encoding='utf-8')
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'deploy', 'data', 'models', 'tu10')
j = json.load(open(os.path.join(D, 'tu10.gltf'), encoding='utf-8'))
# бинарные буферы читаем в память
buf = [open(os.path.join(D, b['uri']), 'rb').read() for b in j['buffers']]
N = j['nodes']
CT = {5126: 'f4', 5125: 'u4', 5123: 'u2', 5121: 'u1'}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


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
    M = np.eye(4)
    M[:3, :3] = R * np.array(s)
    M[:3, 3] = t
    return M


def world(i):
    M = loc(N[i])
    return world(par[i]) @ M if i in par else M


def chain(i):
    r = []
    while i is not None:
        r.append(N[i].get('name'))
        i = par.get(i)
    return ' < '.join(str(x) for x in r[:6])


# 1) левый щиток Object023: круглые гнёзда ищем как замкнутые граничные петли меша
for i, n in enumerate(N):
    nm = n.get('name') or ''
    if 'Object023' not in nm or 'mesh' not in n:
        continue
    W = world(i)
    print('NODE', i, nm, '|', chain(i))
    print('world', np.round(W, 4).tolist())
    for p in j['meshes'][n['mesh']]['primitives']:
        P = acc(p['attributes']['POSITION']).astype(float)
        Pw = (np.c_[P, np.ones(len(P))] @ W.T)[:, :3]
        c = Pw.mean(0)
        nor = np.linalg.svd(Pw - c, full_matrices=False)[2][2]
        print('mat', j['materials'][p['material']].get('name'), 'verts', len(P), 'bbox', Pw.min(0).round(4).tolist(), Pw.max(0).round(4).tolist(), 'normal', nor.round(4).tolist())
        if 'indices' not in p:
            continue
        I = acc(p['indices']).reshape(-1).astype(int)
        key = {}
        wid = np.zeros(len(P), int)
        for k, v in enumerate(Pw):
            wid[k] = key.setdefault(tuple(np.round(v, 4)), len(key))
        WP = np.zeros((len(key), 3))
        WP[wid] = Pw
        E = Counter()
        for a, b, d in I.reshape(-1, 3):
            for e in ((a, b), (b, d), (d, a)):
                x, y = wid[e[0]], wid[e[1]]
                if x != y:
                    E[(min(x, y), max(x, y))] += 1
        uf = list(range(len(key)))

        def f(x):
            while uf[x] != x:
                uf[x] = uf[uf[x]]
                x = uf[x]
            return x
        bv = set()
        for (x, y), cn in E.items():
            if cn == 1:
                bv.add(x)
                bv.add(y)
                uf[f(x)] = f(y)
        grp = {}
        for v in bv:
            grp.setdefault(f(v), []).append(v)
        e1 = np.cross(nor, [0, 0, 1] if abs(nor[2]) < 0.9 else [1, 0, 0])
        e1 /= np.linalg.norm(e1)
        e2 = np.cross(nor, e1)
        res = []
        for g in grp.values():
            if len(g) < 8:
                continue
            pts = WP[g]
            cen = pts.mean(0)
            r = np.hypot((pts - cen) @ e1, (pts - cen) @ e2)
            if r.mean() > 0 and r.std() / r.mean() < 0.15:
                res.append((cen, r.mean(), r.std(), len(g)))
        res.sort(key=lambda t: (-round(t[0][2], 2), t[0][0]))
        print('круглые петли:', len(res))
        for cen, rm, rs, cnt in res[:20]:
            print('  центр', cen.round(4).tolist(), 'радиус', round(rm, 4), 'std', round(rs, 4), 'вершин', cnt)

# 2) эталонные приборы и стрелки
keys = ('GAUGE', 'NEEDLE', 'ARROW', 'STRELK', 'MANOM')
cnt = 0
for i, n in enumerate(N):
    nm = (n.get('name') or '')
    if any(k in nm.upper() for k in keys) and cnt < 40:
        cnt += 1
        W = world(i)
        print('REF', i, nm, '| mesh', n.get('mesh'), '| T', n.get('translation'), 'R', n.get('rotation'), 'S', n.get('scale'), '| world T', W[:3, 3].round(4).tolist(), '|', chain(i))
