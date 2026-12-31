#!/usr/bin/env python3
# -*- coding: utf-8 -*-
'''Логотип на бортах ТУ10М-001. Слайс 1: поиск логотипа и габарит бортов (только чтение).'''
import json
import os
import sys

import numpy as np
from PIL import Image

sys.stdout.reconfigure(encoding='utf-8')
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'deploy', 'data', 'models', 'tu10')
GLTF = os.path.join(D, 'tu10.gltf')
BIN = os.path.join(D, 'tu10.bin')
BODY = ('Body.front', 'Body.front.001')
CT = {5126: 'f4', 5125: 'u4', 5123: 'u2', 5121: 'u1'}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


def find_logo():
    home = os.path.expanduser('~')
    for base in (os.path.join(home, 'Desktop'), os.path.join(home, 'OneDrive', 'Рабочий стол'), os.path.join(home, 'OneDrive', 'Desktop'), os.path.join(home, 'Рабочий стол')):
        p = os.path.join(base, 'логотип вверх.png')
        if os.path.exists(p):
            return p
    return None


def acc(j, buf, i):
    a = j['accessors'][i]
    bv = j['bufferViews'][a['bufferView']]
    k = NC[a['type']]
    dt = np.dtype(CT[a['componentType']])
    st = bv.get('byteStride') or k * dt.itemsize
    off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    return np.ndarray((a['count'], k), dt, buf, off, (st, dt.itemsize))


def make_world(j):
    N = j['nodes']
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
    return world


def side_faces(j, buf):
    '''Грани бортов кузова в мировых координатах: {материал: [(знак X, центры Y/Z, площади, вершины)]}.'''
    world = make_world(j)
    res = {}
    for i, n in enumerate(j['nodes']):
        if n.get('name') not in BODY or 'mesh' not in n:
            continue
        W = world(i)
        for p in j['meshes'][n['mesh']]['primitives']:
            P = acc(j, buf, p['attributes']['POSITION']).astype(float) @ W[:3, :3].T + W[:3, 3]
            I = acc(j, buf, p['indices']).reshape(-1, 3).astype(np.int64)
            cr = np.cross(P[I[:, 1]] - P[I[:, 0]], P[I[:, 2]] - P[I[:, 0]])
            ar = np.linalg.norm(cr, axis=1) / 2
            nn = cr / np.maximum(np.linalg.norm(cr, axis=1, keepdims=True), 1e-12)
            ok = np.abs(nn[:, 0]) > 0.8
            ce = P[I].mean(1)
            res.setdefault(j['materials'][p['material']]['name'], []).append((n['name'], np.sign(nn[ok, 0]), ce[ok], ar[ok], P))
    return res


def main():
    lp = find_logo()
    print('логотип:', lp)
    if lp:
        im = Image.open(lp)
        print('  размер %s режим %s альфа %s' % (im.size, im.mode, 'A' in im.mode or 'transparency' in im.info))
    j = json.load(open(GLTF, encoding='utf-8'))
    buf = open(BIN, 'rb').read()
    sf = side_faces(j, buf)
    for mat in sorted(sf):
        allv = np.vstack([t[4] for t in sf[mat]])
        print('%-22s мировой bbox min %s max %s' % (mat, allv.min(0).round(3).tolist(), allv.max(0).round(3).tolist()))
    for mat in ('Material__KUZOV', 'Material.006__KUZOV', 'Material.001__KUZOV', 'Material.002__KUZOV', 'Material.003__KUZOV'):
        for sg, name in ((1, 'борт +X'), (-1, 'борт -X')):
            C = np.vstack([t[2][t[1] == sg] for t in sf[mat]])
            A = np.concatenate([t[3][t[1] == sg] for t in sf[mat]])
            if len(C) == 0:
                continue
            print('%s %s: граней %d, площадь %.2f, X %.3f..%.3f Y %.2f..%.2f Z %.2f..%.2f' % (mat, name, len(C), A.sum(), C[:, 0].min(), C[:, 0].max(), C[:, 1].min(), C[:, 1].max(), C[:, 2].min(), C[:, 2].max()))
            if mat in ('Material__KUZOV', 'Material.006__KUZOV') and sg == 1:
                h, e = np.histogram(C[:, 1], bins=np.arange(0, 5.01, 0.25), weights=A)
                print('   площадь по высоте Y (шаг 0.25):', ' '.join('%.2f:%.1f' % (e[k], h[k]) for k in range(len(h)) if h[k] > 0.01))
                hz, ez = np.histogram(C[:, 2], bins=np.arange(-8.5, 8.51, 1.0), weights=A)
                print('   площадь по длине Z (шаг 1.0):', ' '.join('%.1f:%.1f' % (ez[k], hz[k]) for k in range(len(hz)) if hz[k] > 0.01))
    print('запись не выполнялась')


if __name__ == '__main__':
    main()
