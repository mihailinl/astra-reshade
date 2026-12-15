"""The top of her head as a petting hand meets it, measured on a VRM at rest (pure stdlib):
her head bone's height, the hair's top above it, and the dome's profile across her head (the hand's left-right sweep)
and front to back - the highest hair a hand of `--palm` metres half-width would rest on, per offset.

  py -I vrm_dome.py <model.vrm> [--palm 0.04] [--grid [--span N]]

--grid: the hair's highest point per 2 cm cell, N cells (default 6) each side of the head bone: bl_pet.py's DOME.
All in model metres (scale 1), glTF axes (x her left, y up, z her front)."""
import json
import struct
import sys

p = sys.argv[1]
palm = float(sys.argv[sys.argv.index('--palm') + 1]) if '--palm' in sys.argv else 0.04
d = open(p, 'rb').read()
off, j, b = 12, None, b''
while off < len(d):
    ln, kind = struct.unpack_from('<II', d, off)
    if kind == 0x4E4F534A:
        j = json.loads(d[off + 8:off + 8 + ln])
    else:
        b = d[off + 8:off + 8 + ln]
    off += 8 + ln


def mat_mul(a, c):
    return [[sum(a[r][k] * c[k][col] for k in range(4)) for col in range(4)] for r in range(4)]


def node_mat(n):
    if 'matrix' in n:
        m = n['matrix']
        return [[m[c * 4 + r] for c in range(4)] for r in range(4)]
    t = n.get('translation', [0, 0, 0])
    x, y, z, w = n.get('rotation', [0, 0, 0, 1])
    s = n.get('scale', [1, 1, 1])
    r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    return [[r[i][0] * s[0], r[i][1] * s[1], r[i][2] * s[2], t[i]] for i in range(3)] + [[0, 0, 0, 1]]


par = {}
for i, n in enumerate(j['nodes']):
    for c in n.get('children', []):
        par[c] = i
world = {}


def wm(i):
    if i not in world:
        m = node_mat(j['nodes'][i])
        world[i] = mat_mul(wm(par[i]), m) if i in par else m
    return world[i]


head = j['extensions']['VRMC_vrm']['humanoid']['humanBones']['head']['node']
H = [wm(head)[r][3] for r in range(3)]
print('head bone (rest, model m): x %.4f y %.4f z %.4f' % tuple(H))


def accessor(i):
    a = j['accessors'][i]
    bv = j['bufferViews'][a['bufferView']]
    assert a['componentType'] == 5126 and a['type'] == 'VEC3'
    start = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    stride = bv.get('byteStride', 12)
    return [struct.unpack_from('<fff', b, start + k * stride) for k in range(a['count'])]


pts = []
for ni, n in enumerate(j['nodes']):
    if 'mesh' not in n:
        continue
    m = j['meshes'][n['mesh']]
    if not m.get('name', '').startswith('髪'):  # 髪 (hair) only: the hand rests on her hair
        continue
    W = wm(ni) if 'skin' not in n else [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]
    for prim in m['primitives']:
        for v in accessor(prim['attributes']['POSITION']):
            pts.append(tuple(sum(W[r][k] * (v[k] if k < 3 else 1) for k in range(4)) for r in range(3)))
print('hair vertices', len(pts))


def top(cx, cz, half=palm, q=0.97):
    ys = sorted(v[1] for v in pts if abs(v[0] - cx) <= half and abs(v[2] - cz) <= half)
    if not ys:
        return None
    return ys[min(len(ys) - 1, int(q * len(ys)))], len(ys)


# the crown: the highest point of the hair a palm rests on, searched around the head bone (front to back)
best = None
for dz in [x * 0.01 for x in range(-8, 9)]:
    t = top(H[0], H[2] + dz)
    if t and (best is None or t[0] > best[1]):
        best = (dz, t[0])
print('crown (the palm-sized 97th percentile top): %.3f above the head bone, %.3f %s of it' % (
    best[1] - H[1], abs(best[0]), 'in front' if best[0] > 0 else 'behind'))
print('the hair\'s highest single vertex: %.3f above the head bone' % (max(v[1] for v in pts) - H[1]))
cz = H[2] + best[0]
print('across her head (the hand\'s sweep), at the crown, y above the head bone:')
for dx in [x * 0.02 for x in range(-6, 7)]:
    t = top(H[0] + dx, cz)
    print('  %+.2f: %s' % (dx, '%.3f (%d)' % (t[0] - H[1], t[1]) if t else '-'))
print('front to back (z+ = her face), at the centre:')
for dz in [x * 0.02 for x in range(-6, 7)]:
    t = top(H[0], H[2] + dz)
    print('  %+.2f: %s' % (dz, '%.3f' % (t[0] - H[1]) if t else '-'))

if '--grid' in sys.argv:
    # the hair's top per 2 cm cell (cm above the head bone), x across (her left +), z front (+) to back
    print('grid: max hair height per 2 cm cell, cm above the head bone; rows z (front first), cols x')
    n = int(sys.argv[sys.argv.index('--span') + 1]) if '--span' in sys.argv else 6  # cells each side of the head bone
    xs = [x * 0.02 for x in range(-n, n + 1)]
    print('      ' + ' '.join('%+5.0f' % (x * 100) for x in xs))
    for zz in [z * 0.02 for z in range(n, -n - 1, -1)]:
        row = []
        for xx in xs:
            ys = [v[1] for v in pts if abs(v[0] - H[0] - xx) <= 0.01 and abs(v[2] - H[2] - zz) <= 0.01]
            row.append('%5.1f' % ((max(ys) - H[1]) * 100) if ys else '    .')
        print('%+5.0f ' % (zz * 100) + ' '.join(row))
