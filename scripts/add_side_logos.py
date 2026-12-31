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


LOGO_OUT = 'tu10_side_logo.png'
LW = 4.2
CY = 2.38
CZ = -0.1
GAP = 0.004
BAKG = GLTF + '.bak_logo'
BAKB = BIN + '.bak_logo'


def add_acc(j, out, raw, target, ct, typ, cnt, mm=None):
    '''Дописывает данные в конец буфера со смещением, кратным 4.'''
    while len(out) % 4:
        out.append(0)
    off = len(out)
    out.extend(raw)
    while len(out) % 4:
        out.append(0)
    j['bufferViews'].append({'buffer': 0, 'byteOffset': off, 'byteLength': len(raw), 'target': target})
    a = {'bufferView': len(j['bufferViews']) - 1, 'componentType': ct, 'count': cnt, 'type': typ}
    if mm is not None:
        a['min'] = mm.min(0).astype(float).tolist()
        a['max'] = mm.max(0).astype(float).tolist()
    j['accessors'].append(a)
    return len(j['accessors']) - 1


def surface_x(sf, sg):
    '''Внешняя поверхность серого борта под окнами: |X| по граням в зоне логотипа.'''
    xs = []
    for t in sf['Material__KUZOV']:
        c = t[2]
        m = (t[1] == sg) & (np.abs(c[:, 2] - CZ) < LW / 2) & (np.abs(c[:, 1] - CY) < 0.6)
        xs.append(c[m][:, 0] * sg)
    xs = np.concatenate(xs)
    if len(xs) < 5:
        raise SystemExit('Мало граней борта в зоне логотипа: %d' % len(xs))
    print('борт %+d: граней %d, |X| min %.3f мед %.3f max %.3f' % (sg, len(xs), xs.min(), np.median(xs), xs.max()))
    return float(np.percentile(xs, 90))


def add_decal(j, out, sf, sg, name, mat, H):
    '''Плоская декаль на борту sg (+1: X+, -1: X-), нормаль наружу, UV с переворотом V.'''
    x = sg * (surface_x(sf, sg) + GAP)
    r = -sg
    zl = CZ - r * LW / 2
    zr = CZ + r * LW / 2
    y0 = CY - H / 2
    y1 = CY + H / 2
    P = np.array([[x, y0, zl], [x, y0, zr], [x, y1, zr], [x, y1, zl]], '<f4')
    Nn = np.tile(np.array([sg, 0, 0], '<f4'), (4, 1))
    UV = np.array([[0, 1], [1, 1], [1, 0], [0, 0]], '<f4')
    I = np.array([0, 1, 2, 0, 2, 3], '<u2')
    at = {
        'POSITION': add_acc(j, out, P.tobytes(), 34962, 5126, 'VEC3', 4, P),
        'NORMAL': add_acc(j, out, Nn.tobytes(), 34962, 5126, 'VEC3', 4),
        'TEXCOORD_0': add_acc(j, out, UV.tobytes(), 34962, 5126, 'VEC2', 4),
    }
    ii = add_acc(j, out, I.tobytes(), 34963, 5123, 'SCALAR', 6)
    j['meshes'].append({'name': name, 'primitives': [{'attributes': at, 'indices': ii, 'material': mat, 'mode': 4}]})
    j['nodes'].append({'name': name, 'mesh': len(j['meshes']) - 1})
    j['scenes'][j.get('scene', 0)]['nodes'].append(len(j['nodes']) - 1)
    print('%s: X=%.4f, Y %.3f..%.3f, Z %.3f..%.3f, размер %.2f x %.2f м' % (name, x, y0, y1, zl, zr, LW, H))


def main_write():
    import shutil
    if not os.path.exists(BAKG):
        shutil.copyfile(GLTF, BAKG)
    if not os.path.exists(BAKB):
        shutil.copyfile(BIN, BAKB)
    lp = find_logo()
    if not lp:
        raise SystemExit('Логотип не найден')
    text = open(BAKG, encoding='utf-8', newline='').read()
    if text.startswith('\ufeff'):
        raise SystemExit('BOM в tu10.gltf.bak_logo')
    j = json.loads(text)
    nl = '\r\n' if '\r\n' in text[:2000] else '\n'
    body = text.rstrip('\r\n')
    tail = text[len(body):]
    dump = lambda: json.dumps(j, indent=2, ensure_ascii=False).replace('\n', nl)
    if dump() != body:
        raise SystemExit('Форматирование не воспроизводится json.dumps, запись отменена')
    if len(j['buffers']) != 1 or j['buffers'][0]['uri'] != 'tu10.bin':
        raise SystemExit('Ожидался один буфер tu10.bin')
    b0 = open(BAKB, 'rb').read()
    out = bytearray(b0)
    sf = side_faces(j, b0)

    im = Image.open(lp).convert('RGBA')
    w = 1024
    h = round(im.height * w / im.width)
    # ??????? ??????? ???????? ?????????? ?? ?????????? #2B2F36, ??????? ??????? ? ????? ???????????
    a = np.array(im)
    bright = (a[..., 0] > 180) & (a[..., 1] > 180) & (a[..., 2] > 180) & (a[..., 3] > 0)
    a[bright | (a[..., 3] == 0), :3] = (0x2B, 0x2F, 0x36)
    print('??????????? ??????? ????????: %d' % int(bright.sum()))
    Image.fromarray(a, 'RGBA').resize((w, h), Image.LANCZOS).save(os.path.join(D, LOGO_OUT), 'PNG')
    print('%s %dx%d RGBA' % (LOGO_OUT, w, h))
    j['images'].append({'uri': LOGO_OUT})
    tx = {'source': len(j['images']) - 1}
    if j.get('samplers'):
        tx['sampler'] = 0
    j['textures'].append(tx)
    j['materials'].append({'name': 'Material_SideLogo', 'pbrMetallicRoughness': {'baseColorTexture': {'index': len(j['textures']) - 1}, 'metallicFactor': 0.1, 'roughnessFactor': 0.45}, 'alphaMode': 'BLEND', 'doubleSided': False})
    mi = len(j['materials']) - 1
    H = LW * h / w
    add_decal(j, out, sf, 1, 'SIDE_LOGO_LEFT', mi, H)
    add_decal(j, out, sf, -1, 'SIDE_LOGO_RIGHT', mi, H)
    bad = [k for k, v in enumerate(j['bufferViews']) if v.get('byteOffset', 0) % 4]
    if bad:
        raise SystemExit('Смещения не кратны 4: %s' % bad[:5])
    j['buffers'][0]['byteLength'] = len(out)
    with open(BIN, 'wb') as f:
        f.write(out)
    with open(GLTF, 'w', encoding='utf-8', newline='') as f:
        f.write(dump() + tail)
    print('tu10.bin: %d -> %d байт, материал %d' % (len(b0), len(out), mi))


if __name__ == '__main__':
    if 'write' in sys.argv:
        main_write()
    else:
        main()
