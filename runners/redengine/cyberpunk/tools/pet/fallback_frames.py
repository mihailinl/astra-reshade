"""Our clip's fallback frames: the pose the game shows until the clip's own data is streamed in.

  py -I fallback_frames.py <clip.glb> <rig.json> <in.anims.json> <out.anims.json>

A cooked animset keeps every clip's keys in a data chunk of its own, which the game loads when the clip first plays. The
first frame comes before that. The game's own animsets carry two small poses per clip for it, the clip's first and last
frame; an animset that WolvenKit imported has none, and the game then shows the rig's reference pose. There the camera's
aim sits on its control joint, not 0.20 m ahead of it as in the clip, so V's view jumped up by 0.2 m x sin(his pitch) for
one frame at every start (14 cm when he looked 41 degrees down at her).

The layout, read from the game's own handshake animset (all four of its frames decode to the exported clip's first and
last frames: rotations exactly, positions within 2 mm):

- `fallbackFrameIndices` of a clip: its first and its last pose, places in `fallbackAnimDescIndexes`.
- A pose's description (`fallbackAnimFrameDescs`): how many joints' positions (P) and rotations (R) it holds. A joint it
  does not hold stays at the rig's reference. `fallbackDataAddresses`: the bytes of its index part, 4 (P + R).
- The buffer: for every pose u16 position places [P], u16 joints [P], u16 rotation places [R], u16 joints [R]; then the
  positions all poses share, then their rotations.
- A position is 4 bytes: 10 bits an axis over -1..1 m - z in bits 0-9, y in 12-21, x in 22-31.
- A rotation is 4 u16 over -1..1: r, k, j, i."""
import base64
import json
import math
import struct
import sys

EPS_POS, EPS_ROT = 1e-4, 1e-4
FLAGS = 7471104  # the buffer's flags in the game's own animsets


def read_glb(path):
    """The glb's one animation: {(joint, 'translation'|'rotation'): [value per frame]}, glTF axes."""
    b = open(path, 'rb').read()
    n = struct.unpack_from('<I', b, 12)[0]
    doc = json.loads(b[20:20 + n])
    data = b[20 + n + 8:]
    if len(doc['animations']) != 1:
        raise SystemExit('expected one clip in %s, found %d' % (path, len(doc['animations'])))
    out = {}
    for ch in doc['animations'][0]['channels']:
        what = ch['target']['path']
        if what not in ('translation', 'rotation'):
            continue
        a = doc['accessors'][doc['animations'][0]['samplers'][ch['sampler']]['output']]
        if a['componentType'] != 5126:
            raise SystemExit('keys are not floats')
        v = doc['bufferViews'][a['bufferView']]
        c = {'VEC3': 3, 'VEC4': 4}[a['type']]
        f = struct.unpack_from('<%df' % (a['count'] * c), data, v.get('byteOffset', 0) + a.get('byteOffset', 0))
        out[(doc['nodes'][ch['target']['node']]['name'], what)] = [f[i * c:i * c + c] for i in range(a['count'])]
    return doc['animations'][0]['name'], out


def game_pos(v):
    return (v[0], -v[2], v[1])


def game_rot(q):  # r, k, j, i
    return (q[3], q[1], -q[2], q[0])


def pack_pos(p):
    x, y, z = (min(1023, max(0, math.floor((min(1.0, max(-1.0, c)) + 1.0) * 511.5 + 0.5))) for c in p)
    return z | y << 12 | x << 22


def unpack_pos(w):
    return tuple(((w >> s) & 1023) / 511.5 - 1.0 for s in (22, 12, 0))


def pack_rot(q):
    return tuple(min(65535, max(0, int(round(c * 32767)) + 32768)) for c in q)


def unpack_rot(u):
    return tuple((c - 32768) / 32767 for c in u)


def rot_far(a, b):
    return min(max(abs(x - y) for x, y in zip(a, b)), max(abs(x + y) for x, y in zip(a, b)))


def build(clip, rig):
    """(buffer, P, R, positions in the pool, rotations in the pool) of the clip's first and last pose."""
    names = [n['$value'] for n in rig['boneNames']]
    ends = (0, -1)
    pos_j, rot_j = [], []
    for j, n in enumerate(names):
        t = rig['boneTransforms'][j]
        ref_p = tuple(t['Translation'][k] for k in 'XYZ')
        ref_r = tuple(t['Rotation'][k] for k in 'rkji')
        p, r = clip.get((n, 'translation')), clip.get((n, 'rotation'))
        if p and any(max(abs(a - b) for a, b in zip(game_pos(p[e]), ref_p)) > EPS_POS for e in ends):
            pos_j.append(j)
        if r and any(rot_far(game_rot(r[e]), ref_r) > EPS_ROT for e in ends):
            rot_j.append(j)
    pool_p, pool_r, index = {}, {}, b''
    for e in ends:
        at_p = [pool_p.setdefault(pack_pos(game_pos(clip[(names[j], 'translation')][e])), len(pool_p)) for j in pos_j]
        at_r = [pool_r.setdefault(pack_rot(game_rot(clip[(names[j], 'rotation')][e])), len(pool_r)) for j in rot_j]
        row = at_p + pos_j + at_r + rot_j
        index += struct.pack('<%dH' % len(row), *row)
    for j in pos_j:
        for e in ends:
            v = game_pos(clip[(names[j], 'translation')][e])
            if max(abs(c) for c in v) > 1.0:
                print('  %s lies past 1 m from its parent (%.3f %.3f %.3f): held at 1 m, as the game does' % ((names[j],) + v))
    data = index + struct.pack('<%dI' % len(pool_p), *pool_p) + b''.join(struct.pack('<4H', *q) for q in pool_r)
    return data, len(pos_j), len(rot_j), len(pool_p), len(pool_r)


def decode(root):
    """The poses an animset holds: [({joint: position}, {joint: (r, k, j, i)})]. Raises ValueError on a wrong size."""
    raw = base64.b64decode(root['fallbackAnimDataBuffer']['Bytes'])
    off, rows = 0, []
    for i in root['fallbackAnimDescIndexes']:
        d = root['fallbackAnimFrameDescs'][i]
        p, r = d['mPositions'], d['mRotations']
        u = struct.unpack_from('<%dH' % (2 * p + 2 * r), raw, off)
        off += 2 * len(u)
        rows.append((dict(zip(u[p:2 * p], u[:p])), dict(zip(u[2 * p + r:], u[2 * p:2 * p + r]))))
    np, nr = root['fallbackNumPositionData'], root['fallbackNumRotationData']
    if off + 4 * np + 8 * nr != len(raw):
        raise ValueError('the fallback buffer is %d bytes, its poses take %d' % (len(raw), off + 4 * np + 8 * nr))
    ps = struct.unpack_from('<%dI' % np, raw, off)
    rs = [struct.unpack_from('<4H', raw, off + 4 * np + 8 * i) for i in range(nr)]
    return [({j: unpack_pos(ps[i]) for j, i in p.items()}, {j: unpack_rot(rs[i]) for j, i in r.items()}) for p, r in rows]


def main():
    glb, rig_path, src, dst = sys.argv[1:5]
    name, clip = read_glb(glb)
    rig = json.load(open(rig_path, encoding='utf-8'))['Data']['RootChunk']
    doc = json.load(open(src, encoding='utf-8'))
    root = doc['Data']['RootChunk']
    if len(root['animations']) != 1:
        raise SystemExit('expected one clip in %s, found %d' % (src, len(root['animations'])))
    anim = root['animations'][0]['Data']['animation']['Data']
    if anim['name']['$value'] != name:
        raise SystemExit('the animset holds %s, the glb %s' % (anim['name']['$value'], name))
    data, p, r, np, nr = build(clip, rig)
    root.update({
        'fallbackAnimDataBuffer': {'BufferId': '900', 'Flags': FLAGS, 'Bytes': base64.b64encode(data).decode('ascii')},
        'fallbackAnimDescIndexes': [0, 0],
        'fallbackAnimFrameDescs': [{'$type': 'animAnimFallbackFrameDesc', 'mFloatTracks': 0, 'mPositions': p, 'mRotations': r}],
        'fallbackDataAddresses': [4 * (p + r)],
        'fallbackDataAddressIndexes': [0, 0],
        'fallbackNumFloatTrackData': 0,
        'fallbackNumPositionData': np,
        'fallbackNumRotationData': nr,
    })
    anim['animBuffer']['Data']['fallbackFrameIndices'] = [0, 1]
    json.dump(doc, open(dst, 'w', encoding='utf-8'), indent=2)

    # what was written, read back against the clip's own ends
    names = [n['$value'] for n in rig['boneNames']]
    far_p = far_r = 0.0
    for e, (ps, rs) in zip((0, -1), decode(root)):
        for j, v in ps.items():
            want = [min(1.0, max(-1.0, c)) for c in game_pos(clip[(names[j], 'translation')][e])]
            far_p = max(far_p, max(abs(a - b) for a, b in zip(v, want)))
        for j, q in rs.items():
            far_r = max(far_r, rot_far(q, game_rot(clip[(names[j], 'rotation')][e])))
    print('fallback frames of %s: %d positions, %d rotations, %d bytes; off by %.4f m, %.5f at worst' % (name, p, r, len(data), far_p, far_r))
    if far_p > 0.0011 or far_r > 1e-4:
        raise SystemExit('the fallback frames do not match the clip')


if __name__ == '__main__':
    main()
