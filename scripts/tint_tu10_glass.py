import json, struct, io, os, sys, shutil
# Тонировка стёкол ТУ10М: без аргумента расчёт проёмов и печать, с аргументом write запись модели
D = 'deploy/data/models/tu10/'
GP = D + 'tu10.gltf'; BP = D + 'tu10.bin'
SG = GP + '.bak_glass'; SB = BP + '.bak_glass'
fresh = os.path.exists(SG) and os.path.exists(SB)
g = json.loads(io.open(SG if fresh else GP, encoding='utf-8-sig').read())
b = bytearray(open(SB if fresh else BP, 'rb').read())
acc = g['accessors']; bv = g['bufferViews']; nodes = g['nodes']
assert len(g['buffers']) == 1
def off(a):
    A = acc[a]; V_ = bv[A['bufferView']]
    return A, V_, V_.get('byteOffset', 0) + A.get('byteOffset', 0)
def pos(a):
    A, V_, o = off(a); st = V_.get('byteStride') or 12
    return [struct.unpack_from('<3f', b, o + i * st) for i in range(A['count'])]
def idx(a):
    A, V_, o = off(a); c = {5121: 'B', 5123: 'H', 5125: 'I'}[A['componentType']]
    return struct.unpack_from('<%d%s' % (A['count'], c), b, o)
print('BLEND-материалы (КЛУБ-У и логотип исключены):', [m.get('name') for m in g['materials'] if m.get('alphaMode') == 'BLEND' and m.get('name') != 'Material_SideLogo' and 'cab1' not in m.get('name', '')])
S = 0.05; X0 = 0.0; Y0 = -2.2; NX = 180; NY = 46; YW = 5.008; E = 0.02
tris = []
for pr in g['meshes'][138]['primitives']:
    Q = pos(pr['attributes']['POSITION']); I = idx(pr['indices'])
    tris += [(Q[I[t]], Q[I[t + 1]], Q[I[t + 2]]) for t in range(0, len(I) - 2, 3)]
def nb(c):
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        n = (c[0] + dx, c[1] + dy)
        if 0 <= n[0] < NX and 0 <= n[1] < NY:
            yield n
def runs_of(l):
    r = []
    for i in l:
        if r and r[-1][1] == i - 1:
            r[-1][1] = i
        else:
            r.append([i, i])
    return [tuple(x) for x in r]
V = []; N = []; T = []
for sg in (1, -1):
    wall = [t for t in tris if all(sg * p[2] > 1.6 for p in t)]
    G = set()
    for (ax, ay, _), (bx, by, _), (cx, cy, _) in wall:
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-12:
            continue
        i0 = max(0, int((min(ax, bx, cx) - X0) / S)); i1 = min(NX - 1, int((max(ax, bx, cx) - X0) / S))
        j0 = max(0, int((min(ay, by, cy) - Y0) / S)); j1 = min(NY - 1, int((max(ay, by, cy) - Y0) / S))
        for i in range(i0, i1 + 1):
            for j in range(j0, j1 + 1):
                px = X0 + (i + 0.5) * S; py = Y0 + (j + 0.5) * S
                l1 = ((by - cy) * (px - cx) + (cx - bx) * (py - cy)) / d
                l2 = ((cy - ay) * (px - cx) + (ax - cx) * (py - cy)) / d
                if l1 >= -0.02 and l2 >= -0.02 and l1 + l2 <= 1.02:
                    G.add((i, j))
    out = set()
    st = [(i, NY - 1) for i in range(NX)] + [(i, 0) for i in range(NX)] + [(NX - 1, j) for j in range(NY)]
    st = [c for c in st if c not in G]
    while st:
        c = st.pop()
        if c in out:
            continue
        out.add(c)
        st += [n for n in nb(c) if n not in G and n not in out]
    seen = set()
    for i in range(NX):
        for j in range(NY):
            if (i, j) in G or (i, j) in out or (i, j) in seen:
                continue
            st = [(i, j)]; seen.add((i, j)); cs = []
            while st:
                c = st.pop(); cs.append(c)
                for n in nb(c):
                    if n not in G and n not in out and n not in seen:
                        seen.add(n); st.append(n)
            if len(cs) < 8 and (len(cs) < 3 or not print('????? ?????', sg, len(cs), 'X', round(X0 + cs[0][0] * S, 2), 'Y ???', round(Y0 + cs[0][1] * S + YW, 2))):
                continue
            xs = [c[0] for c in cs]; ys = [c[1] for c in cs]
            bx0 = X0 + min(xs) * S - 0.15; bx1 = X0 + (max(xs) + 1) * S + 0.15
            by0 = Y0 + min(ys) * S - 0.15; by1 = Y0 + (max(ys) + 1) * S + 0.15
            zz = sorted(abs(p[2]) for t in wall for p in t if bx0 <= p[0] <= bx1 and by0 <= p[1] <= by1)
            zg = min((zz[len(zz) // 2] if zz else 1.77) - 0.02, 1.685)
            cs = list({(c[0] + dx, c[1] + dy) for c in cs for dx in (-1, 0, 1) for dy in (-1, 0, 1) if 0 <= c[0] + dx < NX and 0 <= c[1] + dy < NY})
            rows = {}
            for c in cs:
                rows.setdefault(c[1], []).append(c[0])
            op = {}; done = []
            for jr in sorted(rows):
                nx_ = {}
                for k in runs_of(sorted(rows[jr])):
                    nx_[k] = [op[k][0], jr] if (k in op and op[k][1] == jr - 1) else [jr, jr]
                for k, v in op.items():
                    if nx_.get(k, [None])[0] != v[0]:
                        done.append((k, v))
                op = nx_
            done += list(op.items())
            for (a, c2), (ja, jb) in done:
                x0 = X0 + a * S - E; x1 = X0 + (c2 + 1) * S + E; y0 = Y0 + ja * S - E; y1 = Y0 + (jb + 1) * S + E; z = sg * zg
                k = len(V)
                V += [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)]; N += [(0, 0, sg)] * 4
                T += [k, k + 1, k + 2, k, k + 2, k + 3] if sg > 0 else [k, k + 2, k + 1, k, k + 3, k + 2]
            print('борт', sg, 'клеток', len(cs), 'X %.2f..%.2f' % (X0 + min(xs) * S, X0 + (max(xs) + 1) * S), 'Y мир %.2f..%.2f' % (Y0 + min(ys) * S + YW, Y0 + (max(ys) + 1) * S + YW), '|Z| стекла %.3f' % zg, 'прямоугольников', len(done))
print('вершин', len(V), 'треугольников', len(T) // 3)
m138 = acc[g['meshes'][138]['primitives'][0]['attributes']['POSITION']]
m275 = acc[g['meshes'][275]['primitives'][0]['attributes']['POSITION']]
print('mesh138', m138['count'], m138.get('min'), m138.get('max'))
print('mesh275', m275['count'], m275.get('min'), m275.get('max'))
bn = {n.get('name'): i for i, n in enumerate(nodes)}
print('ноды корпуса', bn.get('Body.front'), bn.get('Body.front.001'), 'children', nodes[bn['Body.front']].get('children'), nodes[bn['Body.front.001']].get('children'))
if len(sys.argv) > 1 and sys.argv[1] == 'write' and V:
    if not fresh:
        shutil.copyfile(GP, SG); shutil.copyfile(BP, SB)
    def addbv(data, target):
        while len(b) % 4:
            b.append(0)
        o = len(b); b.extend(data)
        bv.append({'buffer': 0, 'byteOffset': o, 'byteLength': len(data), 'target': target})
        return len(bv) - 1
    ib = addbv(b''.join(struct.pack('<3f', *v) for v in V), 34962)
    nbv = addbv(b''.join(struct.pack('<3f', *v) for v in N), 34962)
    xb = addbv(struct.pack('<%dI' % len(T), *T), 34963)
    acc.append({'bufferView': ib, 'componentType': 5126, 'count': len(V), 'type': 'VEC3', 'min': [min(v[i] for v in V) for i in range(3)], 'max': [max(v[i] for v in V) for i in range(3)]})
    ap = len(acc) - 1
    acc.append({'bufferView': nbv, 'componentType': 5126, 'count': len(N), 'type': 'VEC3'})
    an = len(acc) - 1
    acc.append({'bufferView': xb, 'componentType': 5125, 'count': len(T), 'type': 'SCALAR'})
    ai = len(acc) - 1
    g['materials'].append({'name': 'TU10_GLASS_TINT', 'pbrMetallicRoughness': {'baseColorFactor': [0.06, 0.09, 0.08, 0.65], 'roughnessFactor': 0.04, 'metallicFactor': 0.25}, 'alphaMode': 'BLEND', 'doubleSided': True})
    mat = len(g['materials']) - 1
    g['meshes'].append({'name': 'TU10_GLASS_MESH', 'primitives': [{'attributes': {'POSITION': ap, 'NORMAL': an}, 'indices': ai, 'material': mat, 'mode': 4}]})
    me = len(g['meshes']) - 1
    for nm in ('Body.front', 'Body.front.001'):
        nodes.append({'name': 'TU10_GLASS_' + nm, 'mesh': me})
        nodes[bn[nm]].setdefault('children', []).append(len(nodes) - 1)
    g['buffers'][0]['byteLength'] = len(b)
    txt = json.dumps(g, ensure_ascii=False, indent=2)
    json.loads(txt)
    io.open(GP, 'w', encoding='utf-8', newline='\n').write(txt)
    open(BP, 'wb').write(b)
    raw = open(GP, 'rb').read()
    g2 = json.loads(raw.decode('utf-8'))
    ok = all(v.get('byteOffset', 0) + v['byteLength'] <= len(b) for v in g2['bufferViews']) and raw[:1] != bytes([239])
    print('записано: материал', mat, 'меш', me, 'tu10.bin', len(b), 'структура ок', ok)