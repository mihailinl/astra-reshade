"""Blender, background: author the petting clip on V's rig (male).

  blender -b --factory-startup -P bl_pet.py -- <rig.glb> <out.glb> [preview_dir]

<rig.glb>: any clip of V's male rig exported by WolvenKit on the user's own machine (game data: never in git). Only
the armature WolvenKit builds from the rig the glb names is used, in its rest pose; every key is ours: a standing
body from the T-pose, both arms posed here, the camera keyed here. Nothing of the clip's own motion is read.

ONE clip (30 fps), astra_pet__01: V reaches out and lays his palm on her head (INTRO_N), strokes it left and right
STROKES times, the hand rolling with her head's curve, and takes the hand back (OUTRO_N). One, because the workspot
plays nothing else of ours: with the entry, the loop and the exit as three clips under the game's auto-transition names
it went straight to the loop and straight out of it, and V's hand was on her and off her within 0.25 s (measured
2026-12-15). The parts' lengths are the core's too: common/pet_clip.hpp.

The rig's helpers follow the pose (seen in the game's own clips): the hand IK joints (arm_*_ik,
Torso_*Arm_Hand_IK_JNT) sit ON the hands, the pole joints 0.437 m from the elbow along its bend, and the FPP camera's
Torso_fppCamera_Target_JNT is where V looks. The camera stays at V's own standing camera (CAM) and only turns: down to
her as the hand goes out and level again as it comes back. Its control joint is CAM_BACK behind it, as in the game's
clips: the game turns that joint by the player's own look and moves it so that a point CAM_BACK ahead of it stays put.

Her head: her head bone at K in V's frame, and the top of her hair as a height map over it, measured on her default
body (vrm_dome.py --grid --span 9; drop_strands takes out the strand standing up from her crown: it bends under a
hand). The hand: the rig's rest hand relaxed (relax_hand: the finger fan closed, the thumb beside the index), laid on
the tangent of her hair under the palm, and fitted per frame: its height (knuckles KNUCKLE_GAP over her hair), each
finger's curl (tips TIP_GAP over it; a sinking tip lifts at the knuckle only), the thumb's lift. The core puts her feet
under K (the core's kPetRight/kPetAhead), and with the loop's hand on the game's world-space hand IK it aims at her real head:
point = her head bone - K (PetIKCx/Cy/Cz = K), so the palm lands on her as it lands on the map here."""
import math
import sys

import bpy
from mathutils import Matrix, Quaternion, Vector

a = sys.argv[sys.argv.index('--') + 1:]
SRC, DST = a[0], a[1]
PREVIEW = a[2] if len(a) > 2 else None
FPS = 30
LOOP_N = 33  # one calm stroke there and back, 1.1 s (0.6 s looked too quick, 2.2 s too slow)
STROKES = 3
INTRO_N = 30  # 1.0 s: the owner after the 2026-12-15 show found a 0.5 s one sharp and jerky (V's arm shot up)
OUTRO_N = 30
STROKE_N = LOOP_N * STROKES
CLIP_N = INTRO_N + STROKE_N + OUTRO_N
CLIP = 'astra_pet__01'
U, F, R = Vector((0, 0, 1)), Vector((0, 1, 0)), Vector((1, 0, 0))  # V's frame: up, forward, right
K = Vector((0.10, 0.50, 1.15))  # her head bone (the core: point = her head bone - K)
# the top of her hair, cm above her head bone, per 2 cm: rows her z from +18 (her face, towards V) to -18, columns her x
# from -18 to +18 (her left = V's right); None: no hair there. vrm_dome.py --grid --span 9 on public/models/default.vrm.
DOME = [
    [None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None],
    [None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None],
    [None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None, None],
    [None, None, None, None, None, None, None, None, 10.1, 11.8, 8.5, 13.5, None, None, None, None, None, None, None],
    [None, None, None, None, None, None, 11.2, 12.9, 14.6, 14.9, 15.4, 16.4, None, None, None, None, None, None, None],
    [None, None, None, None, None, None, 13.7, 16.0, 16.3, 16.4, 17.3, 16.3, 13.9, 10.3, None, None, None, None, None],
    [None, None, None, None, 10.1, 13.3, 15.5, 16.5, 21.7, 22.6, 18.3, 16.3, 15.7, 13.3, 8.7, None, None, None, None],
    [None, None, None, None, 14.6, 15.7, 17.3, 18.3, 23.4, 24.1, 24.5, 17.4, 15.6, 13.4, 9.1, None, None, None, None],
    [None, None, None, 15.7, 15.5, 15.3, 16.4, 17.5, 19.6, 24.6, 24.9, 17.6, 16.7, 14.4, 9.3, None, None, None, None],
    [None, None, None, None, 13.7, 16.7, 18.4, 19.6, 20.1, 19.8, 23.7, 24.0, 18.4, 16.6, 13.5, None, None, None, None],
    [None, None, None, 10.4, 14.1, 17.4, 18.6, 19.7, 20.1, 20.0, 20.1, 19.7, 18.6, 17.4, 14.1, 10.7, None, None, None],
    [None, None, 3.8, 7.4, 14.4, 17.5, 18.7, 19.5, 20.0, 20.1, 20.0, 19.5, 18.7, 16.3, 14.6, 11.8, None, None, None],
    [None, None, None, 3.7, 12.8, 14.7, 17.8, 18.9, 19.0, 19.7, 19.0, 18.9, 17.8, 14.7, 13.6, 1.4, None, None, None],
    [None, -23.2, -9.1, -4.2, 4.8, 15.0, 15.2, 16.8, 18.1, 18.0, 18.1, 16.8, 15.2, 15.0, 4.8, -4.2, -16.8, -23.2, None],
    [-15.8, -13.4, -10.8, -8.8, 0.1, 11.4, 13.4, 15.4, 15.5, 16.9, 15.5, 15.4, 13.4, 11.4, 0.1, -8.8, -9.7, -13.5, -23.1],
    [-18.4, -16.6, -14.4, -11.0, -4.6, 2.6, 0.2, 7.5, 11.8, 11.9, 11.8, 7.5, 0.2, 2.6, -4.6, -11.0, -14.4, -15.5, -18.0],
    [-22.8, -23.7, -23.7, -9.1, -9.0, -6.4, -3.0, 0.3, 0.3, None, 0.3, -2.9, -3.0, -6.4, -9.0, -9.1, -23.7, -22.4, -22.5],
    [None, -20.4, -16.7, -13.0, -12.4, -9.0, -8.8, -6.2, -6.1, -37.0, -6.2, -6.2, -8.8, -9.0, -12.4, -13.0, -16.7, -20.4, None],
    [-23.2, -20.2, -20.0, -19.4, -19.3, -15.8, -12.1, -8.8, -8.8, -36.9, -12.3, -12.3, -12.1, -15.8, -19.3, -19.4, -20.0, -20.2, -23.2],
]
STRAND_CAP = 21.0  # cm: nothing above it is a surface (a safety net for the strand filter below)


def drop_strands(grid, over=1.5, rounds=3):
    """A strand standing up from her hair (her ahoge: up to 25 cm, 4-5 cm above the hair round it) bends under a hand;
    it is not a surface to rest on. A cell more than `over` cm above the median of its neighbours takes that median."""
    g = [row[:] for row in grid]
    n = len(g)
    for _ in range(rounds):
        out = [row[:] for row in g]
        for r in range(n):
            for c in range(n):
                v = g[r][c]
                if v is None:
                    continue
                nb = sorted(g[rr][cc] for rr in range(max(r - 1, 0), min(r + 2, n))
                            for cc in range(max(c - 1, 0), min(c + 2, n))
                            if (rr, cc) != (r, c) and g[rr][cc] is not None)
                if len(nb) >= 3 and v > nb[len(nb) // 2] + over:
                    out[r][c] = nb[len(nb) // 2]
        g = out
    return g


DOME = drop_strands(DOME)
FLOOR = -40.0  # no hair in the cell: far below (a finger there is not on her)
SPAN = 0.18  # the map's half width (m)


def dome_cm(r, c):
    r, c = min(max(r, 0), len(DOME) - 1), min(max(c, 0), len(DOME) - 1)
    v = DOME[r][c]
    return FLOOR if v is None else min(v, STRAND_CAP)


def surface(hx, hz):
    """The top of her hair (m above her head bone) at her (x, z), bilinear over the map."""
    fr, fc = (SPAN - hz) / 0.02, (hx + SPAN) / 0.02
    r0, c0 = int(math.floor(fr)), int(math.floor(fc))
    tr, tc = fr - r0, fc - c0
    v = (dome_cm(r0, c0) * (1 - tr) * (1 - tc) + dome_cm(r0, c0 + 1) * (1 - tr) * tc +
         dome_cm(r0 + 1, c0) * tr * (1 - tc) + dome_cm(r0 + 1, c0 + 1) * tr * tc)
    return v / 100.0


def her(v):
    """V's frame -> her (x, z) and the height above her head bone (she faces V: her front is -F, her left is R)."""
    d = v - K
    return d.x, -d.y, d.z


def clear(v):
    """How far above the top of her hair a point is (vertical, m; negative: in her hair). Beyond her head: 1 m."""
    hx, hz, h = her(v)
    if abs(hx) > SPAN or abs(hz) > SPAN:
        return 1.0
    return h - surface(hx, hz)


def top_at(x, y):
    """The point of her hair's top under V-frame (x, y), and its normal there (smoothed over a palm)."""
    hx, hz = x - K.x, -(y - K.y)
    # the slope under a palm (about 8 x 9 cm): central differences averaged over its area
    gx = gz = 0.0
    k = 0
    for ox in (-0.02, 0.0, 0.02):
        for oz in (-0.02, 0.0, 0.02):
            gx += (surface(hx + ox + 0.02, hz + oz) - surface(hx + ox - 0.02, hz + oz)) / 0.04
            gz += (surface(hx + ox, hz + oz + 0.02) - surface(hx + ox, hz + oz - 0.02)) / 0.04
            k += 1
    gx, gz = gx / k, gz / k
    # her (x, z) -> V's (x, y): dS/dvx = dS/dhx, dS/dvy = -dS/dhz
    return Vector((x, y, K.z + surface(hx, hz))), Vector((-gx, gz, 1.0)).normalized()


SD = (F * 0.93 - R * 0.37).normalized()  # the fingers: forward and a little inward, the way the forearm heads
# V's own standing camera (its aim joint in the first frame of the game's entries from standing), where the clip keeps
# it: the game takes a clip's camera as it is, with no blend in or out, so the clip starts and ends at the standing
# camera, level; the player's own look stays on top of it.
CAM = U * 1.600
CAM_BACK = 0.20  # the control joint behind it (0 here lifted the camera by 0.2 m x sin(the player's pitch) at once)
BODY_BACK = 0.20  # V's standing body behind the device's point, as in the game's clips; he leans in as he reaches
# Where V looks while he strokes her (deg, from his own look): her crown and his hand in the picture. The workspot's
# freeCamera lets the player's pitch go no lower than -12.5, and closes in on that from 88 down by exp(-t / 0.19 s); the
# clip looks down as that limit lifts a look that was on her, over LOOK_IN seconds, so the two together go from where
# he looked to -34.5 with no nod on the way (32 down over the whole reach, under lockedCamera, lifted V's view by 20
# degrees and put it down again).
LOOK_DOWN, LOOK_RIGHT, LOOK_IN = 22.0, 8.0, 0.75

bpy.ops.wm.read_factory_settings(use_empty=True)
scn = bpy.context.scene
scn.render.fps = FPS
bpy.ops.import_scene.gltf(filepath=SRC)
arm = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
ad = arm.animation_data
GAME = [act for act in bpy.data.actions]
for t in list(ad.nla_tracks):
    ad.nla_tracks.remove(t)
P = arm.pose.bones
for b in P:
    b.rotation_mode = 'QUATERNION'


def upd():
    bpy.context.view_layer.update()


def use(action):
    ad.action = action
    if action is not None and getattr(ad, 'action_slot', None) is None and len(getattr(action, 'slots', [])):
        ad.action_slot = action.slots[0]


def snapshot():
    return {b.name: (b.location.copy(), b.rotation_quaternion.copy(), b.scale.copy()) for b in P}


def apply(snap):
    for n, (l, r, s) in snap.items():
        P[n].location, P[n].rotation_quaternion, P[n].scale = l, r, s
    upd()


def smooth(x):
    x = min(max(x, 0.0), 1.0)
    return x * x * (3 - 2 * x)


def smoother(x):
    """0..1 with no jump in speed or in acceleration at either end (smoothstep's acceleration jumps there): a motion
    that starts and ends in a held pose."""
    x = min(max(x, 0.0), 1.0)
    return x * x * x * (x * (6 * x - 15) + 10)


def rotate_about(pb, pivot, q):
    pb.matrix = Matrix.Translation(pivot) @ q.to_matrix().to_4x4() @ Matrix.Translation(-pivot) @ pb.matrix
    upd()


def palm_normal(side):
    w = P[side + 'Hand'].head
    n = (P[side + 'HandIndex1'].head - w).cross(P[side + 'HandPinky1'].head - w).normalized()
    return n if side == 'Right' else -n  # out of the palm


def twist_to(side, bone, want):
    """Turn <bone> about the arm's shoulder-to-wrist axis so the palm faces <want>."""
    S, W = P[side + 'Arm'].head.copy(), P[side + 'Hand'].head.copy()
    axis = (W - S).normalized()
    pn = palm_normal(side)
    x = (pn - axis * pn.dot(axis)).normalized()
    y = (want - axis * want.dot(axis)).normalized()
    ang = math.atan2(axis.dot(x.cross(y)), x.dot(y))
    rotate_about(P[bone], P[bone].head.copy(), Quaternion(axis, ang))


def arm_down(side):
    """From the T-pose: the arm hangs a little out, the elbow a little bent, the palm to the thigh."""
    sg = 1 if side == 'Right' else -1
    S, E = P[side + 'Arm'].head.copy(), P[side + 'ForeArm'].head.copy()
    rotate_about(P[side + 'Arm'], S, (E - S).rotation_difference(Vector((sg * 0.16, 0.02, -0.99)).normalized()))
    twist_to(side, side + 'Arm', Vector((-sg, 0.15, 0)).normalized())
    E, W = P[side + 'ForeArm'].head.copy(), P[side + 'Hand'].head.copy()
    rotate_about(P[side + 'ForeArm'], E, (W - E).rotation_difference(Vector((sg * 0.10, 0.22, -0.97)).normalized()))


def finger_chains(side):
    return [[side + 'Hand' + f + str(i) for i in (1, 2, 3)] for f in ('Index', 'Middle', 'Ring', 'Pinky')]


CURL_SIGN = {}


def lateral(side):
    w = P[side + 'Hand'].head
    d = (P[side + 'HandMiddle1'].head - w).normalized()
    return d.cross(palm_normal(side)).normalized() * CURL_SIGN.get(side, 1)


def calibrate_curl(side):
    snap = snapshot()
    CURL_SIGN[side] = 1
    lat = lateral(side)
    pn = palm_normal(side)
    k = P[side + 'HandMiddle1']
    tip0 = P[side + 'HandMiddle3'].head.copy()
    rotate_about(k, k.head.copy(), Quaternion(lat, math.radians(10)))
    moved = P[side + 'HandMiddle3'].head - tip0
    apply(snap)
    CURL_SIGN[side] = 1 if moved.dot(pn) > 0 else -1  # a positive turn bends the finger into the palm


FAN = {'Index': -3.0, 'Ring': 4.0, 'Pinky': 8.0}  # a relaxed hand: each finger's spread from the middle (deg, + towards the pinky)
THUMB_OPEN, THUMB_DOWN = 28.0, 6.0
THUMB_ROOT = 0.016  # the thumb's knuckle under the palm's plane (m)  # the thumb beside the index (deg from it, in the palm's plane) and a little under it


def in_plane(v, n):
    return (v - n * v.dot(n)).normalized()


def relax_hand(side):
    """The rig's rest hand spreads its fingers like a fan and holds the thumb out square: close the fan to a relaxed
    hand's and lay the thumb along the index (a hand resting on a head, not a hand showing five)."""
    pn = palm_normal(side)
    h = side + 'Hand'
    dm = in_plane(P[h + 'Middle2'].head - P[h + 'Middle1'].head, pn)
    tp = in_plane(P[h + 'Pinky1'].head - P[h + 'Index1'].head, pn)
    sg = 1 if pn.dot(dm.cross(tp)) > 0 else -1  # + about pn turns the middle's direction towards the pinky

    def spread(d):
        return sg * math.degrees(math.atan2(pn.dot(dm.cross(d)), dm.dot(d)))

    for f, want in FAN.items():
        b1 = P[h + f + '1']
        d = in_plane(P[h + f + '2'].head - b1.head, pn)
        cur = spread(d)
        rotate_about(b1, b1.head.copy(), Quaternion(pn, math.radians(sg * (want - cur))))
        print('PET hand: %s spread %+.1f -> %+.1f deg' % (f, cur, want))
    # the thumb's root (its metacarpal) brings the thumb's knuckle up next to the palm's plane: a hand laid flat on
    # something, whose thumb lies beside it, not under it
    mc, t1 = P[side + 'InHandThumb'], P[h + 'Thumb1']
    w = P[h].head
    d0 = (t1.head - w).dot(pn)  # how far under the palm's plane (towards what the palm rests on)
    rr = t1.head - mc.head
    r = (rr - dm * rr.dot(dm)).length
    ax = dm.copy()
    if (Quaternion(ax, math.radians(5)) @ rr).dot(pn) > rr.dot(pn):
        ax = -ax  # a positive turn about ax raises the thumb's knuckle out of the palm's side
    turn = math.degrees(math.asin(min(d0 / r, 1.0)) - math.asin(min(THUMB_ROOT / r, 1.0)))
    rotate_about(mc, mc.head.copy(), Quaternion(ax, math.radians(turn)))
    print('PET hand: the thumb\'s knuckle %.1f cm under the palm\'s plane -> %.1f (its root turned %.0f deg)' % (
        d0 * 100, (t1.head - w).dot(pn) * 100, turn))
    t1, t2 = P[h + 'Thumb1'], P[h + 'Thumb2']
    di = in_plane(P[h + 'Index2'].head - P[h + 'Index1'].head, pn)
    cur = t2.head - t1.head
    o, dn = math.radians(THUMB_OPEN), math.radians(THUMB_DOWN)
    want = (di * math.cos(o) - tp * math.sin(o)) * math.cos(dn) + pn * math.sin(dn)
    print('PET hand: thumb %.1f deg from the index, %+.1f deg out of the palm\'s plane -> %.0f, %+.0f' % (
        math.degrees(in_plane(cur, pn).angle(di)), math.degrees(math.asin(cur.normalized().dot(pn))),
        THUMB_OPEN, THUMB_DOWN))
    rotate_about(t1, t1.head.copy(), cur.normalized().rotation_difference(want.normalized()))


LAG = [0.0, 0.05, 0.10, 0.16]  # the pinky follows last


SHARE = [0.45, 0.35, 0.20]  # how a finger's own extra curl spreads over its three joints


def curl(side, base, amount_deg, phase, weight=1.0, extra=None):
    lat = lateral(side)
    for i, chain in enumerate(finger_chains(side)):
        wob = 1.5 * math.sin(2 * math.pi * (phase - LAG[i]))
        for j, name in enumerate(chain):
            # a finger's own curl spreads over its joints; a NEGATIVE one (a tip that would sink into her hair) only
            # lifts it at the knuckle, the way a hand laid flat on something bends back there and nowhere else
            own = 0.0 if not extra else extra[i] * SHARE[j] if extra[i] >= 0 else extra[i] if j == 0 else 0.0
            ang = (base[j] + amount_deg + wob * (1.0 if j else 0.5) + own) * weight
            rotate_about(P[name], P[name].head.copy(), Quaternion(lat, math.radians(ang)))


def two_bone(S, L1, L2, W, pole):
    dv = W - S
    d = max(min(dv.length, L1 + L2 - 1e-4), abs(L1 - L2) + 1e-4)
    dirv = dv.normalized()
    a_ = (L1 * L1 - L2 * L2 + d * d) / (2 * d)
    h = math.sqrt(max(L1 * L1 - a_ * a_, 0.0))
    pv = pole - S
    pv = (pv - dirv * pv.dot(dirv)).normalized()
    return S + dirv * a_ + pv * h, S + dirv * d


def pole_point():
    return P['RightArm'].head + (-U * 0.8 + R * 0.3 - F * 0.1)


def pose_arm(W, Qhand, pole, twist_share=0.5):
    S = P['RightArm'].head.copy()
    E = P['RightForeArm'].head.copy()
    Wc = P['RightHand'].head.copy()
    L1, L2 = (E - S).length, (Wc - E).length
    Et, Wt = two_bone(S, L1, L2, W, pole)
    rotate_about(P['RightArm'], S, (E - S).rotation_difference(Et - S))
    E = P['RightForeArm'].head.copy()
    Wc = P['RightHand'].head.copy()
    rotate_about(P['RightForeArm'], E, (Wc - E).rotation_difference(Wt - E))
    E = P['RightForeArm'].head.copy()
    Wc = P['RightHand'].head.copy()
    axis = (Wc - E).normalized()
    delta = Qhand @ P['RightHand'].matrix.to_quaternion().inverted()
    p = axis * Vector((delta.x, delta.y, delta.z)).dot(axis)
    tw = Quaternion((delta.w, p.x, p.y, p.z)).normalized()
    rotate_about(P['RightForeArm'], E, Quaternion().slerp(tw, twist_share))
    Wc = P['RightHand'].head.copy()
    P['RightHand'].matrix = Matrix.Translation(Wc) @ Qhand.to_matrix().to_4x4()
    upd()


def set_m(name, m):
    P[name].matrix = m
    upd()


def sync_helpers(look):
    for side in ('Right', 'Left'):
        lo = side.lower()
        hand = P[side + 'Hand'].matrix.copy()
        for h in ('arm_%s_ik' % lo, 'Torso_World_%sArm_Hand_IK_JNT' % side, 'Torso_%sArm_Hand_IK_JNT' % side):
            set_m(h, hand)
        set_m('arm_%s_ik_weapon' % lo, P['Weapon' + side].matrix.copy())
        S, E, W = P[side + 'Arm'].head.copy(), P[side + 'ForeArm'].head.copy(), P[side + 'Hand'].head.copy()
        n = E - (S + W) * 0.5
        n = n.normalized() if n.length > 1e-4 else -U
        for h in ('Torso_%sArm_PoleVector_JNT' % side, 'Torso_World_%sArm_PoleVector_JNT' % side):
            m = P[h].matrix.copy()
            m.translation = E + n * 0.437
            set_m(h, m)
    down, right = math.radians(LOOK_DOWN * look), math.radians(LOOK_RIGHT * look)
    ahead = (F * math.cos(right) + R * math.sin(right)) * math.cos(down) - U * math.sin(down)
    for name, at in (('Torso_fppCamera_Control_GRP', CAM - F * CAM_BACK), ('Torso_fppCamera_Aim_JNT', CAM),
                     ('Torso_fppCamera_Target_JNT', CAM + ahead)):
        m = CAM_REST[name].copy()
        m.translation = at
        set_m(name, m)


LEAN = (('Spine2', 3.0), ('Neck1', 4.0), ('Head', 6.0))  # V bows a little towards her (deg, pitch down)


def lean(s):
    """V from standing (0) to bent over her (1): his body comes forward by BODY_BACK and he bows."""
    m = P['Hips'].matrix.copy()
    m.translation -= F * (BODY_BACK * (1 - s))
    set_m('Hips', m)
    for name, deg in LEAN:
        rotate_about(P[name], P[name].head.copy(), Quaternion(R, math.radians(-deg * s)))


# ---- the base body
use(None)
for b in P:
    b.rotation_quaternion, b.location, b.scale = Quaternion(), Vector(), Vector((1, 1, 1))
upd()
arm_down('Left')
arm_down('Right')
calibrate_curl('Left')
curl('Left', [14, 18, 12], 0, 0)
relax_hand('Right')
calibrate_curl('Right')
curl('Right', [10, 14, 9], 0, 0)
base = snapshot()  # neutral: both arms down, hands relaxed
CAM_REST = {n: P[n].matrix.copy() for n in ('Torso_fppCamera_Control_GRP', 'Torso_fppCamera_Aim_JNT', 'Torso_fppCamera_Target_JNT')}
W_DOWN = P['RightHand'].head.copy() - F * BODY_BACK  # where it hangs while he stands
Q_DOWN = P['RightHand'].matrix.to_quaternion()

# ---- the hand: palm down, fingers along SD, from whatever hand the base has
apply(base)
calibrate_curl('Right')
Qb = P['RightHand'].matrix.to_quaternion()
fb = (P['RightHandMiddle1'].head - P['RightHand'].head).normalized()
nb = palm_normal('Right')
nb = (nb - fb * nb.dot(fb)).normalized()
src = Matrix((fb, nb, fb.cross(nb))).transposed()


def hand_q(fdir, up):
    """The base hand turned so its fingers run along `fdir` and the back of the hand faces `up` (the palm -up)."""
    fdir = (fdir - up * fdir.dot(up)).normalized()
    dst_n = -up
    dst = Matrix((fdir, dst_n, fdir.cross(dst_n))).transposed()
    return (dst @ src.transposed()).to_quaternion() @ Qb, fdir


SWEEP = 0.035  # half the stroke across her head (m)
YAW = 5.0  # the hand turns about her hair's normal as it goes (deg): the wrist leads, the fingers trail
ALONG = -0.02  # the palm's line: this far behind her head bone (negative: in front of it, towards V); the fingers
# then lie on her crown's flat top and only their tips reach the back of her head
ROLL = 1.0  # how much of her head's curve the hand takes (1: the palm flat on the hair under it)
PALM_GAP = 0.012  # the palm's centre above her hair (half its thickness)
CURL_R = [6.0, 8.0, 6.0]  # on top of what the base hand has: the fingers lie on her hair, round with her head


def stroke(u):
    """u in [0,1): the loop's phase -> the wrist, the hand's orientation, the finger curl delta (deg), the palm's
    point, and a lift (0: the palm stays on her). One stroke across her head and back: a sine, so the hand slows at
    each side and turns there; the fingers trail the way the hand moves."""
    across = SWEEP * math.sin(2 * math.pi * u)
    along = 0.004 * math.sin(4 * math.pi * u)  # a hair of the curve a real stroke has at the turns
    top, n = top_at(K.x + across, K.y + ALONG + along)
    up = (U + (n - U) * ROLL).normalized()
    palm = top + up * PALM_GAP
    # moving towards V's right (cos > 0) the fingertips trail to his left: a positive turn about up takes forward to -R
    yaw = Quaternion(up, math.radians(YAW * math.cos(2 * math.pi * u)))
    qh, d = hand_q(yaw @ SD, up)
    wrist = palm - d * 0.075 + up * 0.025
    c = 2.0 * math.cos(2 * math.pi * u)  # the fingers relax a little going one way, press a little going back
    return wrist, qh, c, palm, 0.0


def knuckles():
    return [P['RightHand%s1' % n].head for n in ('Index', 'Middle', 'Ring', 'Pinky')]


def fingertips():
    out = []
    for ch in finger_chains('Right'):
        h2, h3 = P[ch[1]].head, P[ch[2]].head
        out.append(h3 + (h3 - h2).normalized() * 0.022)  # the distal phalanx's length
    return out


def thumb_pts():
    t1, t2 = P['RightHandThumb1'].head, P['RightHandThumb2'].head
    return [t2, t2 + (t2 - t1).normalized() * 0.028]  # its last joint and its tip


def lift_thumb(nrm, deg):
    """Raise the thumb about its root, off her hair (deg > 0 lifts it along nrm)."""
    t1 = P['RightHandThumb1']
    d = (P['RightHandThumb2'].head - t1.head).normalized()
    ax = d.cross(nrm).normalized()
    if (Quaternion(ax, math.radians(10)) @ d).dot(nrm) < d.dot(nrm):
        ax = -ax
    rotate_about(t1, t1.head.copy(), Quaternion(ax, math.radians(deg)))


KNUCKLE_GAP, TIP_GAP, WRIST_GAP = 0.020, 0.007, 0.030  # joint centres above her hair: the palm and the finger pads rest on it
FIT = []


# the hand lies on the tangent of her hair under the palm (its normal, averaged over a palm, sets pitch and roll); only
# its height and each finger's curl are fitted. FIT_TURN: fit pitch and roll too (the hand then changes shape across her
# head: tried 2026-12-13, rejected)
FIT_TURN = False
WARM = {'dh': 0.0, 'dp': 0.0, 'dr': 0.0, 'extra': [0.0] * 4, 'th': 0.0}


def place(u, lean_s=1.0):
    """Pose the arm for loop phase u, fitted to her head: the hand's height sets the knuckles' gap, its pitch about
    the palm point sets the fingertips'. Returns the fitted wrist, orientation and curl."""
    w, q, c, palm, lift = stroke(u)
    nrm = top_at(palm.x, palm.y)[1]
    apply(base)
    lean(lean_s)
    pose_arm(w, q, pole_point())
    fwd = (P['RightHandMiddle1'].head - P['RightHand'].head).normalized()
    lat = fwd.cross(nrm).normalized()  # a positive turn about it lowers the fingers
    if (Quaternion(lat, math.radians(10)) @ fwd).dot(nrm) > fwd.dot(nrm):
        lat = -lat
    across_v = (P['RightHandPinky1'].head - P['RightHandIndex1'].head).normalized()
    rax = fwd.copy()  # a positive turn about it lowers the pinky's side
    if (Quaternion(rax, math.radians(10)) @ across_v).dot(nrm) > across_v.dot(nrm):
        rax = -rax
    # warm: from the frame before's fit (the loop's frames follow each other, so the hand does not jump between them)
    dh, dp, dr, extra, th = WARM['dh'], WARM['dp'], WARM['dr'], list(WARM['extra']), WARM['th']
    for it in range(30):
        apply(base)
        lean(lean_s)
        rot = Quaternion(lat, math.radians(dp)) @ Quaternion(rax, math.radians(dr))
        wq, qq = palm + nrm * dh + rot @ (w - palm), rot @ q
        pose_arm(wq, qq, pole_point())
        curl('Right', CURL_R, c, u, extra=extra)
        lift_thumb(nrm, th)
        kn = [clear(k) for k in knuckles()]
        tips = [clear(t) for t in fingertips()]
        kc, tc = min(kn), min(tips)
        dh += 0.7 * ((KNUCKLE_GAP + lift) - kc)
        if FIT_TURN:
            dr = min(max(dr + 0.35 * math.degrees((kn[3] - kn[0]) / 0.065), -25.0), 25.0)
        # the palm lies along her hair: its heel (the wrist) as high over it as WRIST_GAP, the knuckles KNUCKLE_GAP
        if FIT_TURN:
            dp = min(max(dp - 0.45 * math.degrees((clear(P['RightHand'].head) - (WRIST_GAP + lift)) / 0.075), -30.0), 30.0)
        for i in range(4):  # a tip in the air curls its finger down onto her hair (never past 25 degrees: a tip a little over her hair, not a hand gripping her head; never back past 15)
            extra[i] = min(max(extra[i] + 0.4 * math.degrees((tips[i] - TIP_GAP) / 0.07), -15.0), 25.0)
        # the thumb lies beside the hand: where her head falls away under it, it stays; where her hair rises into it, it
        # lifts (up to 35 degrees), never sinking into her hair
        th = min(max(th + 0.5 * math.degrees((TIP_GAP - min(clear(t) for t in thumb_pts())) / 0.05), 0.0), 35.0)
    WARM.update(dh=dh, dp=dp, dr=dr, extra=list(extra), th=th)
    FIT.append((u, kc, tc, dh, dp, dr, list(extra) + [th]))
    return wq, qq, c, extra, (nrm, th)


prev_q = {}


def key_all(frame):
    for b in P:
        q = b.rotation_quaternion.copy()
        if b.name in prev_q:
            q.make_compatible(prev_q[b.name])
            b.rotation_quaternion = q
        prev_q[b.name] = q
        b.keyframe_insert('rotation_quaternion', frame=frame)
        b.keyframe_insert('location', frame=frame)
        b.keyframe_insert('scale', frame=frame)


def new_action(name):
    act = bpy.data.actions.new(name)
    use(act)
    prev_q.clear()
    return act


def phase(x):
    """The stroke's phase (in strokes) at x in [0,1] of the stroking: an even pace that comes out of rest and goes back
    to it over EDGE strokes at each end, so the hand does not start or stop across her head at once."""
    e = EDGE / STROKES
    v = 1.0 / (1.0 - e)
    if x < e:
        return STROKES * v * x * x / (2 * e)
    if x > 1 - e:
        return STROKES * (1 - v * (1 - x) * (1 - x) / (2 * e))
    return STROKES * v * (x - e / 2)


EDGE = 0.3
act = new_action(CLIP)
TIPS = []
for f in range(STROKE_N + 1):
    u = phase(f / STROKE_N) % 1.0
    place(u)
    sync_helpers(1.0)
    TIPS.append((f, [clear(t) for t in fingertips()] + [min(clear(t) for t in thumb_pts())],
                 [clear(k) for k in knuckles()], clear(P['RightHand'].head), P['RightHand'].head - K))
    key_all(INTRO_N + f)
for f, tips, kns, wr, rel in TIPS[::6]:
    print('PET across f=%2d: tips (thumb last) %s, knuckles %s cm over her hair; wrist %+.1f cm over it, from her head bone '
          '(right %+.3f fwd %+.3f up %+.3f)' % (f, ' '.join('%+.1f' % (t * 100) for t in tips),
                                                ' '.join('%+.1f' % (k * 100) for k in kns), wr * 100, rel.x, rel.y, rel.z))

w0, q0, c0, x0, thumb0 = place(0.0)
for u, kc, tc, dh, dp, dr, ex in FIT[::11]:
    print(f'PET fit u={u:.2f}: knuckles {kc:+.3f} tips {tc:+.3f} m (height {dh:+.3f} m, pitch {dp:+.1f} deg, roll '
          f'{dr:+.1f} deg, finger curl +{" +".join("%.0f" % e for e in ex)} deg)')


def reach(p):
    """The rest body: progress p from arms down (0) to the palm on her head (1). The wrist rises forward, over her
    head, and comes down onto it from above; the hand turns palm-down on the way up."""
    apply(base)
    e = smoother(p)
    lean(e)
    P0, P1 = W_DOWN, W_DOWN + F * 0.12 + U * 0.30
    P2, P3 = w0 + U * 0.16 - SD * 0.06, w0
    wt = P0 * (1 - e) ** 3 + P1 * 3 * (1 - e) ** 2 * e + P2 * 3 * (1 - e) * e * e + P3 * e ** 3
    qt = Q_DOWN.slerp(q0, smooth((p - 0.1) / 0.7))
    pose_arm(wt, qt, pole_point(), twist_share=0.5 * e)
    curl('Right', CURL_R, c0, 0.0, weight=e, extra=x0)
    lift_thumb(thumb0[0], thumb0[1] * e)


prev_q.clear()
for f in range(INTRO_N):
    t = f / INTRO_N
    reach(t)
    sync_helpers(smoother(f / FPS / LOOK_IN))
    key_all(f)
prev_q.clear()
for k in range(1, OUTRO_N + 1):
    t = k / OUTRO_N
    reach(1 - t)
    sync_helpers(smoother(1 - t))
    key_all(INTRO_N + STROKE_N + k)
made = [act]

# ---- report: the closest any hand point or forearm point comes to her head, per clip
HAND_PTS = ['RightHand'] + [n for c in finger_chains('Right') for n in c] + ['RightHandThumb1', 'RightHandThumb2', 'RightHandThumb3']
HAND_PTS = [n for n in HAND_PTS if n in P]
for act in made:
    use(act)
    n = int(act.frame_range[1])
    worst = (9.0, None, None)
    for f in range(n + 1):
        scn.frame_set(f)
        pts = [(P[x].head, x) for x in HAND_PTS] + [(t, 'tip%d' % i) for i, t in enumerate(fingertips())]
        E, W = P['RightForeArm'].head, P['RightHand'].head
        pts += [(E.lerp(W, k / 6), 'forearm%d' % k) for k in range(7)]
        for v, name in pts:
            dd = clear(v)
            if dd < worst[0]:
                worst = (dd, f, name)
    print(f'PET clearance {act.name}: closest {worst[0]:+.3f} m at f={worst[1]} ({worst[2]})')
worst = (0.0, 0, '')  # the biggest step of any of his bones from frame to frame: a jump in the clip shows here
last = None
for f in range(CLIP_N + 1):
    scn.frame_set(f)
    now = {n: P[n].head.copy() for n in ('Hips', 'RightArm', 'RightForeArm', 'RightHand', 'RightHandMiddle3')}
    if last:
        for n, v in now.items():
            worst = max(worst, ((v - last[n]).length * FPS, f, n))
    last = now
    if f % 9 == 0 or f == CLIP_N:
        w = P['RightHand'].head
        fa, hd = (w - P['RightForeArm'].head).normalized(), (P['RightHandMiddle1'].head - w).normalized()
        cam, tgt = P['Torso_fppCamera_Aim_JNT'].head, P['Torso_fppCamera_Target_JNT'].head
        print(f'PET clip f={f:3d} wrist {tuple(round(x, 3) for x in w)} bend {math.degrees(fa.angle(hd)):.0f} deg, shoulder to '
              f'wrist {(w - P["RightArm"].head).length:.3f} m; camera {tuple(round(x, 3) for x in cam)} look '
              f'{math.degrees(math.asin((tgt - cam).normalized().z)):+.1f} deg, control '
              f'{tuple(round(x, 3) for x in P["Torso_fppCamera_Control_GRP"].head)}; ik-helper off '
              f'{(P["arm_right_ik"].head - w).length:.4f} m')
print(f'PET fastest: {worst[2]} {worst[0]:.2f} m/s at f={worst[1]} of {CLIP_N}')

if PREVIEW:
    import os
    os.makedirs(PREVIEW, exist_ok=True)
    for o in list(bpy.data.objects):
        if o.type == 'MESH':
            o.hide_render = True
    mv = bpy.data.materials.new('v')
    mv.diffuse_color = (0.55, 0.38, 0.3, 1)
    mh = bpy.data.materials.new('her')
    mh.diffuse_color = (0.92, 0.85, 0.65, 1)
    # her hair's top as a mesh, from the map
    vs, fs, N = [], [], 37
    for i in range(N):
        for k in range(N):
            hx, hz = -SPAN + 2 * SPAN * k / (N - 1), SPAN - 2 * SPAN * i / (N - 1)
            vs.append(arm.matrix_world @ (K + Vector((hx, -hz, surface(hx, hz)))))
    for i in range(N - 1):
        for k in range(N - 1):
            fs.append((i * N + k, i * N + k + 1, (i + 1) * N + k + 1, (i + 1) * N + k))
    me = bpy.data.meshes.new('her_hair')
    me.from_pydata(vs, [], fs)
    ob = bpy.data.objects.new('her_hair', me)
    scn.collection.objects.link(ob)
    me.materials.append(mh)
    names = ['RightArm', 'RightForeArm', 'RightHand', 'LeftArm', 'LeftForeArm', 'LeftHand', 'Head', 'Hips',
             'LeftLeg', 'RightLeg', 'LeftFoot', 'RightFoot'] + [n for c in finger_chains('Right') for n in c]
    for name in names:
        bpy.ops.mesh.primitive_ico_sphere_add(radius=0.012 if 'Hand' in name and name != 'RightHand' else 0.03)
        o = bpy.context.active_object
        o.data.materials.append(mv)
        o.parent, o.parent_type, o.parent_bone = arm, 'BONE', name
        upd()
        o.matrix_world = arm.matrix_world @ Matrix.Translation(P[name].head)
    cd = bpy.data.cameras.new('cam')
    cd.lens = 30
    cam = bpy.data.objects.new('cam', cd)
    scn.collection.objects.link(cam)
    scn.camera = cam
    eye, look = Vector((2.4, 0.3, 1.2)), Vector((0.0, 0.3, 1.05))  # from V's right side: the path over her head
    cam.matrix_world = Matrix.Translation(arm.matrix_world @ eye) @ (
        (arm.matrix_world.to_3x3() @ (look - eye)).to_track_quat('-Z', 'Y').to_matrix().to_4x4())
    scn.render.engine = 'BLENDER_WORKBENCH'
    scn.render.resolution_x, scn.render.resolution_y = 480, 360
    scn.display.shading.color_type = 'MATERIAL'
    shots = [(made[0], f) for f in (0, 7, 14, 20, INTRO_N, INTRO_N + 8, INTRO_N + 25, CLIP_N - 16, CLIP_N - 8, CLIP_N)]
    for i, (act, f) in enumerate(shots):
        use(act)
        scn.frame_set(f)
        scn.render.filepath = os.path.join(PREVIEW, f'p{i:02d}_{f}.png')
        bpy.ops.render.render(write_still=True)

use(None)
for act in made:
    tr = ad.nla_tracks.new()
    tr.name = act.name
    tr.strips.new(act.name, 0, act)
for act in GAME:
    bpy.data.actions.remove(act)
bpy.ops.export_scene.gltf(
    filepath=DST, export_format='GLB', use_selection=False,
    export_animations=True, export_animation_mode='ACTIONS', export_force_sampling=True,
    export_frame_step=1, export_optimize_animation_size=False, export_anim_single_armature=True,
    export_skins=True, export_def_bones=False, export_yup=True, export_apply=False)
print('PET2 wrote', DST, [x.name for x in made])
