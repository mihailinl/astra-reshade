"""Hand V's right hand to the game's world-space hand IK in the named clips: key the rig's float track
rightHandWorldSpace (index 9 of player_man_skeleton.rig) = 1 in them and 0 in every other clip, and pin their two
right-hand IK joints (Torso_World_RightArm_Hand_IK_JNT, Torso_RightArm_Hand_IK_JNT) to ONE model-space point C
(relative to Root), keeping their rotation = the hand's (RightHand) at every frame.

Why: with the rig's float track rightHandWorldSpace = 1, the player graph aims the arm's IK at
playerIK.point (model space, via the extended bone right_hand_offset under Trajectory) PLUS the clip's IK joint as
an offset (ParentConstraint, resaved against an identity reference). A clip whose IK joint sits on the hand adds the
whole hand position (~1.3 m up) to the point. Pinned at C, the target is point + C: the core sends point = wanted - C.

  py -I glb_ikjnt.py <in.glb> <out.glb> [--keep-joints] <clip> [<clip> ...]

--keep-joints: only the track; the IK joints stay ON the hand, as in the game's own clips. The graph then puts the
hand at point + the clip's hand, so the core sends point = her head bone - the clip's head bone (K) and the clip
carries the stroke (the clip mode, 2026-12-13). The read back checks the joints sit on the hand.
C is the clips' mean hand position (printed, glTF axes: x right, y up, z = -forward; the core's PetIKCx/Cy/Cz take it
in game axes). Run it after glb_extras_rig.py, whose trackKeys it edits. Seen live 2026-12-13: wrist within 0.06 m of
the core's target. Pure stdlib."""
import json
import struct
import sys

sys.path.insert(0, __file__.rsplit('\\', 1)[0] if '\\' in __file__ else '.')
import glb_fk as fk  # noqa: E402

args = [x for x in sys.argv[1:] if x != '--keep-joints']
keep = '--keep-joints' in sys.argv[1:]
src, out = args[0], args[1]
clips = set(args[2:])
raw = open(src, 'rb').read()
j, b = fk.load(src)
b = bytearray(b)
names = {n.get('name'): i for i, n in enumerate(j['nodes'])}
root, hand = names['Root'], names['RightHand']
joints = [names['Torso_World_RightArm_Hand_IK_JNT'], names['Torso_RightArm_Hand_IK_JNT']]
rst, par = fk.rest(j), fk.parents(j)
TRACK = 9  # rightHandWorldSpace

for an in j['animations']:
    keys = [k for k in an.get('extras', {}).get('trackKeys', []) if k['trackIndex'] == TRACK]
    assert keys, 'no trackKeys for rightHandWorldSpace in %s: run glb_extras_rig.py first' % an['name']
    for k in keys:
        k['value'] = 1.0 if an['name'] in clips else 0.0
    print(an['name'], 'rightHandWorldSpace', int(an['name'] in clips))


def write_vec(acc_i, k, vals):
    a = j['accessors'][acc_i]
    bv = j['bufferViews'][a['bufferView']]
    n = len(vals)
    stride = bv.get('byteStride', 4 * n)
    struct.pack_into('<' + 'f' * n, b, bv.get('byteOffset', 0) + a.get('byteOffset', 0) + k * stride, *vals)


# C: the mean hand position over every frame of the named clips
acc, count = [0.0, 0.0, 0.0], 0
for an in j['animations']:
    if an['name'] not in clips or keep:
        continue
    ch, frames = fk.channels(j, b, an)
    for f in range(frames):
        t = fk.pose(j, ch, rst, par, hand, f, root, {})[0]
        acc = [acc[i] + t[i] for i in range(3)]
        count += 1
assert not clips - {an['name'] for an in j['animations']}, 'no such clip'
C = tuple(v / count for v in acc) if count else (0.0, 0.0, 0.0)
if not keep:
    print('C (glTF, rel Root): %.4f %.4f %.4f   game (x right, y forward, z up): %.4f %.4f %.4f' % (C[0], C[1], C[2], C[0], -C[2], C[1]))

for an in j['animations']:
    if an['name'] not in clips or keep:
        continue
    ch, frames = fk.channels(j, b, an)
    # the samplers of the joints' channels (their own accessors, one key per frame)
    target = {}
    for c in an['channels']:
        if c['target']['node'] in joints:
            target[(c['target']['node'], c['target']['path'])] = an['samplers'][c['sampler']]['output']
    for jn in joints:
        assert (jn, 'translation') in target and (jn, 'rotation') in target, 'the joint is not keyed in ' + an['name']
        nt = j['accessors'][target[(jn, 'translation')]]['count']
        nr = j['accessors'][target[(jn, 'rotation')]]['count']
        assert nt == frames and nr == frames, (an['name'], nt, nr, frames)
    worst = 0.0
    for f in range(frames):
        cache = {}
        hand_rr = fk.pose(j, ch, rst, par, hand, f, root, cache)[1]
        want = (C, hand_rr)
        for jn in joints:
            parent = fk.pose(j, ch, rst, par, par[jn], f, root, cache)
            local = fk.compose(fk.inverse(parent), want)
            write_vec(target[(jn, 'translation')], f, local[0])
            write_vec(target[(jn, 'rotation')], f, local[1])
    print('pinned', an['name'], frames, 'frames')

# write: the edited JSON (track keys) and binary chunk (joint keys)
d = raw
off, chunks = 12, []
while off < len(d):
    ln, kind = struct.unpack_from('<II', d, off)
    chunks.append([kind, d[off + 8:off + 8 + ln]])
    off += 8 + ln
for c in chunks:
    c[1] = json.dumps(j, separators=(',', ':')).encode() if c[0] == 0x4E4F534A else bytes(b)
body = b''
for kind, data in chunks:
    pad = (4 - len(data) % 4) % 4
    data += (b' ' if kind == 0x4E4F534A else b'\0') * pad
    body += struct.pack('<II', len(data), kind) + data
open(out, 'wb').write(b'glTF' + struct.pack('<II', 2, 12 + len(body)) + body)

# read back: the joints at C, the hand untouched
j2, b2 = fk.load(out)
for an in j2['animations']:
    if an['name'] not in clips:
        continue
    ch, frames = fk.channels(j2, b2, an)
    err = 0.0
    for f in range(frames):
        cache = {}
        at = fk.pose(j2, ch, rst, par, hand, f, root, cache)[0] if keep else C
        for jn in joints:
            t = fk.pose(j2, ch, rst, par, jn, f, root, cache)[0]
            err = max(err, max(abs(t[i] - at[i]) for i in range(3)))
    on = {k['value'] for k in an['extras']['trackKeys'] if k['trackIndex'] == TRACK}
    print('read back', an['name'], 'joints off %s by at most %.6f m, rightHandWorldSpace' % (
        'the hand' if keep else 'C', err), sorted(on))
print('wrote', out)
