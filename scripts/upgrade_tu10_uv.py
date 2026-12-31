#!/usr/bin/env python3
# -*- coding: utf-8 -*-
'''Слайсы 3-4: планарная UV кузова ТУ10М-001 и текстура ливреи РЖД 2048x2048 RGB.'''
import json
import os
import shutil
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.stdout.reconfigure(encoding='utf-8')
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'deploy', 'data', 'models', 'tu10')
GLTF = os.path.join(D, 'tu10.gltf')
BIN = os.path.join(D, 'tu10.bin')
BAK = GLTF + '.bak_uv'
BIN0 = BIN + '.bak_full_ext'
BODY = ('Body.front', 'Body.front.001')
LIV = 'tu10_body_livery.png'
S = 2048
HY = 5.1
ZL = 16.6
CT = {5126: 'f4', 5125: 'u4', 5123: 'u2', 5121: 'u1'}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}
RIV = (205, 208, 212)
RIVO = (120, 124, 130)


def make_livery(path):
    '''Борт: u 0..0.8 по оси Z модели, морда: u 0.8..1.0 по оси X, v по высоте Y.'''
    rng = np.random.default_rng(7)
    img = Image.new('RGB', (S, S), (184, 188, 192))
    d = ImageDraw.Draw(img)
    sx = lambda z: (z + 8.3) / ZL * 0.8 * S
    fx = lambda x: (0.8 + 0.2 * (x + 2.2) / 4.4) * S
    vy = lambda y: (1 - (y + 0.02) / HY) * S
    seam = (142, 146, 152)
    zones = ((sx, -8.3, 8.3, 1.4, ((-3.6, -0.4), (0.4, 3.6))), (fx, -2.2, 2.2, 1.1, ()))
    for f, lo, hi, step, lv in zones:
        d.rectangle([f(lo), vy(1.46), f(hi), vy(1.30)], fill=(214, 67, 31))
        d.rectangle([f(lo), vy(1.30), f(hi), vy(1.28)], fill=(90, 40, 30))
        for y in (0.9, 1.9, 3.3):
            d.line([f(lo), vy(y), f(hi), vy(y)], fill=seam, width=2)
            for z in np.arange(lo + 0.1, hi, 0.12):
                d.ellipse([f(z) - 2, vy(y) - 8, f(z) + 2, vy(y) + 8], fill=RIV, outline=RIVO)
        for z in np.arange(lo + step / 2, hi, step):
            d.line([f(z), vy(3.9), f(z), vy(0.1)], fill=seam, width=1)
            for y in np.arange(0.2, 3.9, 0.12):
                for dx in (-5, 5):
                    d.ellipse([f(z) + dx - 2, vy(y) - 8, f(z) + dx + 2, vy(y) + 8], fill=RIV, outline=RIVO)
        for a, b in lv:
            for y in np.arange(2.3, 3.4, 0.05):
                d.rectangle([f(a), vy(y + 0.02), f(b), vy(y)], fill=(60, 64, 70))
                d.line([f(a), vy(y + 0.02), f(b), vy(y + 0.02)], fill=(215, 218, 222), width=1)
            d.rectangle([f(a) - 3, vy(3.45), f(b) + 3, vy(2.25)], outline=(110, 114, 120), width=3)

    fnt = None
    for fp in ('C:/Windows/Fonts/arialbd.ttf', 'C:/Windows/Fonts/arial.ttf', 'C:/Windows/Fonts/segoeuib.ttf'):
        try:
            fnt = ImageFont.truetype(fp, 300)
            break
        except OSError:
            pass
    if fnt is None:
        raise SystemExit('Не найден шрифт с кириллицей')

    def label(txt, w_m, h_m, f, cx, yc):
        wp = int(abs(f(1) - f(0)) * w_m)
        hp = int(h_m * S / HY)
        tmp = Image.new('L', (2400, 500), 0)
        ImageDraw.Draw(tmp).text((50, 50), txt, font=fnt, fill=255)
        tmp = tmp.crop(tmp.getbbox()).resize((wp, hp), Image.LANCZOS)
        img.paste((244, 245, 247), (int(f(cx) - wp / 2), int(vy(yc) - hp / 2)), tmp)

    label('ТУ10М-001', 3.4, 0.5, sx, 0.0, 1.85)
    label('ТУ10М-001', 2.4, 0.42, fx, 0.0, 1.9)

    a = np.asarray(img, dtype='f4')
    yy = (1 - (np.arange(S) + 0.5) / S) * HY - 0.02
    low = (np.clip((1.1 - yy) / 1.1, 0, 1) ** 1.3)[:, None]
    n = np.asarray(Image.fromarray((rng.random((64, 64)) * 255).astype('u1')).resize((S, S), Image.BICUBIC), dtype='f4') / 255.0
    col = np.asarray(Image.fromarray((rng.random((1, 64)) * 255).astype('u1')).resize((S, 1), Image.BICUBIC), dtype='f4')[0] / 255.0
    dirt = low * (0.35 + 0.65 * n) * (0.6 + 0.4 * col[None, :]) * 0.55
    a = a * (1 - dirt)[..., None] + rng.normal(0, 1.5, (S, S, 1))
    Image.fromarray(np.clip(a, 0, 255).astype('u1'), 'RGB').save(path, 'PNG')
    chk = Image.open(path)
    print('%s %s %s' % (LIV, chk.size, chk.mode))


def acc(j, buf, i):
    a = j['accessors'][i]
    bv = j['bufferViews'][a['bufferView']]
    k = NC[a['type']]
    dt = np.dtype(CT[a['componentType']])
    st = bv.get('byteStride') or k * dt.itemsize
    off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    return np.ndarray((a['count'], k), dt, buf, off, (st, dt.itemsize))


def add_acc(j, out, raw, target, ct, typ, cnt, norm=None, mm=None):
    '''Дописывает данные в конец буфера (смещение кратно 4) и создаёт bufferView и accessor.'''
    while len(out) % 4:
        out.append(0)
    off = len(out)
    out.extend(raw)
    while len(out) % 4:
        out.append(0)
    j['bufferViews'].append({'buffer': 0, 'byteOffset': off, 'byteLength': len(raw), 'target': target})
    a = {'bufferView': len(j['bufferViews']) - 1, 'componentType': ct, 'count': cnt, 'type': typ}
    if norm:
        a['normalized'] = True
    if mm is not None:
        a['min'] = mm.min(0).tolist()
        a['max'] = mm.max(0).tolist()
    j['accessors'].append(a)
    return len(j['accessors']) - 1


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


def rebuild_body(j, b0, out):
    '''Размножает вершины Body.front* по осям граней и строит планарную TEXCOORD_0 по мировым осям.'''
    N = j['nodes']
    world = make_world(j)
    users = {}
    for i, n in enumerate(N):
        if 'mesh' in n:
            users.setdefault(n['mesh'], []).append(i)
    done = 0
    for i, n in enumerate(N):
        if n.get('name') not in BODY or 'mesh' not in n:
            continue
        if len(users[n['mesh']]) != 1:
            raise SystemExit('Меш %s используется несколькими нодами' % n['mesh'])
        W = world(i)
        W3 = W[:3, :3]
        Wi = np.linalg.inv(W3)
        for p in j['meshes'][n['mesh']]['primitives']:
            if p.get('mode', 4) != 4 or 'indices' not in p:
                raise SystemExit('Неожиданный примитив в меше %s' % n['mesh'])
            at = p['attributes']
            Pw = acc(j, b0, at['POSITION']).astype(float) @ W3.T + W[:3, 3]
            I = acc(j, b0, p['indices']).reshape(-1, 3).astype(np.int64)
            if 'NORMAL' in at:
                fn = (acc(j, b0, at['NORMAL']).astype(float) @ Wi)[I].sum(1)
            else:
                fn = np.cross(Pw[I[:, 1]] - Pw[I[:, 0]], Pw[I[:, 2]] - Pw[I[:, 0]]) * np.sign(np.linalg.det(W3))
            ax = np.abs(fn).argmax(1)
            sg = fn[np.arange(len(fn)), ax] > 0
            fc = ax * 2 + sg
            uk, inv = np.unique((I * 6 + fc[:, None]).ravel(), return_inverse=True)
            old = uk // 6
            c = uk % 6
            Pn = Pw[old]
            axn = c // 2
            pos = (c % 2) == 1
            X, Y, Z = Pn[:, 0], Pn[:, 1], Pn[:, 2]
            v = 1 - (Y + 0.02) / HY
            nose = np.where(pos, 0.8 + 0.2 * (X + 2.2) / 4.4, 0.8 + 0.2 * (2.2 - X) / 4.4)
            side = np.where((axn == 0) & pos, (8.3 - Z) / ZL * 0.8, (Z + 8.3) / ZL * 0.8)
            u = np.where(axn == 2, nose, side)
            uv = np.stack([u, v], 1).astype('<f4')
            na = {}
            for k, ai in at.items():
                if k == 'TEXCOORD_0':
                    continue
                a = j['accessors'][ai]
                dd = np.ascontiguousarray(acc(j, b0, ai)[old])
                na[k] = add_acc(j, out, dd.tobytes(), 34962, a['componentType'], a['type'], len(old), a.get('normalized'), dd if k == 'POSITION' else None)
            na['TEXCOORD_0'] = add_acc(j, out, uv.tobytes(), 34962, 5126, 'VEC2', len(old))
            p['attributes'] = na
            p['indices'] = add_acc(j, out, inv.reshape(-1).astype('<u4').tobytes(), 34963, 5125, 'SCALAR', inv.size)
            print('%s мат %s: вершин %d -> %d, граней %d' % (n['name'], p.get('material'), len(Pw), len(old), len(I)))
            done += 1
    if done == 0:
        raise SystemExit('Меши кузова не найдены')


def main():
    if not os.path.exists(BIN0):
        raise SystemExit('Нет tu10.bin.bak_full_ext')
    if not os.path.exists(BAK):
        shutil.copyfile(GLTF, BAK)
    text = open(BAK, encoding='utf-8', newline='').read()
    if text.startswith('\ufeff'):
        raise SystemExit('BOM в tu10.gltf.bak_uv')
    j = json.loads(text)
    nl = '\r\n' if '\r\n' in text[:2000] else '\n'
    body = text.rstrip('\r\n')
    tail = text[len(body):]
    dump = lambda: json.dumps(j, indent=2, ensure_ascii=False).replace('\n', nl)
    if dump() != body:
        raise SystemExit('Форматирование не воспроизводится json.dumps, запись отменена')
    if len(j['buffers']) != 1 or j['buffers'][0]['uri'] != 'tu10.bin':
        raise SystemExit('Ожидался один буфер tu10.bin')

    b0 = open(BIN0, 'rb').read()
    out = bytearray(b0)
    rebuild_body(j, b0, out)
    bad = [k for k, v in enumerate(j['bufferViews']) if v.get('byteOffset', 0) % 4]
    if bad:
        raise SystemExit('Смещения bufferViews не кратны 4: %s' % bad[:5])

    make_livery(os.path.join(D, LIV))
    j['images'].append({'uri': LIV})
    j['textures'].append({'sampler': 0, 'source': len(j['images']) - 1})
    ti = len(j['textures']) - 1
    hit = 0
    for m in j['materials']:
        if m.get('name') == 'Material__KUZOV':
            pbr = m['pbrMetallicRoughness']
            pbr['baseColorFactor'] = [1.0, 1.0, 1.0, 1.0]
            pbr['baseColorTexture'] = {'index': ti}
            hit += 1
    if hit != 1:
        raise SystemExit('Material__KUZOV не найден')

    j['buffers'][0]['byteLength'] = len(out)
    with open(BIN, 'wb') as f:
        f.write(out)
    with open(GLTF, 'w', encoding='utf-8', newline='') as f:
        f.write(dump() + tail)
    print('tu10.bin: %d -> %d байт, текстура %d привязана к Material__KUZOV' % (len(b0), len(out), ti))


if __name__ == '__main__':
    main()
