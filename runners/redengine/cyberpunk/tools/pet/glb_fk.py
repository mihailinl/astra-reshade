"""Forward kinematics over a WolvenKit/Blender glb of V's rig (pure stdlib): per animation and frame, each bone's
transform relative to the Root bone, from the animation's channels or the node's rest TRS.

  py -I glb_fk.py <in.glb> <bone> [<bone> ...]      prints, per animation, frame 0/mid/last: each bone's position
                                                     relative to Root and the position of every later bone in the
                                                     FIRST bone's space (to see how an IK joint sits against the hand)
Importable: load(glb) -> (json, bin), rest(j), channels(j, bin, anim), pose(j, ...) and the quaternion helpers."""
import json
import struct
import sys

COMP = {5126: ('f', 4), 5123: ('H', 2), 5121: ('B', 1), 5125: ('I', 4)}
NCOMP = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}


def load(p):
    d = open(p, 'rb').read()
    assert d[:4] == b'glTF'
    off, j, b = 12, None, b''
    while off < len(d):
        ln, kind = struct.unpack_from('<II', d, off)
        chunk = d[off + 8:off + 8 + ln]
        if kind == 0x4E4F534A:
            j = json.loads(chunk)
        else:
            b = chunk
        off += 8 + ln
    return j, b


def accessor(j, b, i):
    a = j['accessors'][i]
    bv = j['bufferViews'][a['bufferView']]
    fmt, size = COMP[a['componentType']]
    n = NCOMP[a['type']]
    start = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    stride = bv.get('byteStride', size * n)
    out = []
    for k in range(a['count']):
        out.append(struct.unpack_from('<' + fmt * n, b, start + k * stride))
    return out


def qmul(a, b):  # (x, y, z, w)
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def qconj(q):
    return (-q[0], -q[1], -q[2], q[3])


def qrot(q, v):
    p = qmul(qmul(q, (v[0], v[1], v[2], 0.0)), qconj(q))
    return (p[0], p[1], p[2])


def compose(parent, local):  # (t, r) transforms, scale ignored (1)
    pt, pr = parent
    lt, lr = local
    rt = qrot(pr, lt)
    return ((pt[0] + rt[0], pt[1] + rt[1], pt[2] + rt[2]), qmul(pr, lr))


def inverse(tr):
    t, r = tr
    ri = qconj(r)
    it = qrot(ri, t)
    return ((-it[0], -it[1], -it[2]), ri)


def rest(j):
    out = {}
    for i, n in enumerate(j['nodes']):
        out[i] = (tuple(n.get('translation', (0, 0, 0))), tuple(n.get('rotation', (0, 0, 0, 1))))
    return out


def parents(j):
    par = {}
    for i, n in enumerate(j['nodes']):
        for c in n.get('children', []):
            par[c] = i
    return par


def channels(j, b, an):
    """{node: {'translation': [vec per frame], 'rotation': [...]}}, frame count."""
    out, frames = {}, 0
    for ch in an['channels']:
        s = an['samplers'][ch['sampler']]
        vals = accessor(j, b, s['output'])
        frames = max(frames, len(vals))
        out.setdefault(ch['target']['node'], {})[ch['target']['path']] = vals
    return out, frames


def pose(j, ch, rst, par, node, f, root, cache):
    """`node`'s transform relative to `root` at frame f."""
    key = (node, f)
    if key in cache:
        return cache[key]
    c = ch.get(node, {})
    t = c['translation'][min(f, len(c['translation']) - 1)] if 'translation' in c else rst[node][0]
    r = c['rotation'][min(f, len(c['rotation']) - 1)] if 'rotation' in c else rst[node][1]
    local = (tuple(t), tuple(r))
    if node == root or node not in par:
        res = ((0.0, 0.0, 0.0), (0.0, 0.0, 0.0, 1.0)) if node == root else local
    else:
        res = compose(pose(j, ch, rst, par, par[node], f, root, cache), local)
    cache[key] = res
    return res


if __name__ == '__main__':
    j, b = load(sys.argv[1])
    names = {n.get('name'): i for i, n in enumerate(j['nodes'])}
    root = names['Root']
    rst, par = rest(j), parents(j)
    bones = sys.argv[2:]
    for an in j['animations']:
        ch, frames = channels(j, b, an)
        print('==', an['name'], frames, 'frames; animated:', sorted(j['nodes'][n]['name'] for n in ch if j['nodes'][n].get('name') in bones))
        for f in (0, frames // 2, frames - 1):
            cache = {}
            trs = [pose(j, ch, rst, par, names[x], f, root, cache) for x in bones]
            line = ' '.join('%s(%.3f %.3f %.3f)' % (x, *t[0]) for x, t in zip(bones, trs))
            base = inverse(trs[0])
            rel = ' '.join('%s@%s(%.3f %.3f %.3f)' % (x, bones[0], *compose(base, t)[0]) for x, t in zip(bones[1:], trs[1:]))
            print('  f%d %s | %s' % (f, line, rel))
