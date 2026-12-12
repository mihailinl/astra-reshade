"""Blender, background: author the petting clips on V's rig (male).

  blender -b --factory-startup -P bl_pet.py -- <rig.glb> <out.glb> [preview_dir]

<rig.glb>: any clip of V's male rig exported by WolvenKit on the user's own machine (game data: never in git). Only
the armature WolvenKit builds from the rig the glb names is used, in its rest pose; every key is ours: a standing
body from the T-pose, both arms posed here, the camera aimed here. Nothing of the clip's own motion is read.

Clips (30 fps, the workspot's auto-transition names):
  stand__astra_pet__01                                         the loop: palm on her head, stroke along the fingers,
                                                               lift, return; fingers curl and uncurl, the pinky last
  stand__2h_on_sides__01__to__stand__astra_pet__01__turn0__01  entry
  stand__astra_pet__01__to__stand__2h_on_sides__01__turn0__01  exit

The rig's helpers follow the pose (seen in the game's own clips): the hand IK joints (arm_*_ik,
Torso_*Arm_Hand_IK_JNT) sit ON the hands, the pole joints 0.437 m from the elbow along its bend, and the FPP camera's
Torso_fppCamera_Target_JNT is where V looks. Her head is a sphere (C, RR) in V's frame; the core puts her feet under
it (PetHerRight/PetHerAhead)."""
import math
import sys

import bpy
from mathutils import Matrix, Quaternion, Vector

a = sys.argv[sys.argv.index('--') + 1:]
SRC, DST = a[0], a[1]
PREVIEW = a[2] if len(a) > 2 else None
FPS = 30
LOOP_N = 66  # 2.2 s
INTRO_N = 36  # the entry, 1.2 s
EXIT_N = 30
IDLE = 'stand__astra_pet__01'
ENTRY = 'stand__2h_on_sides__01__to__' + IDLE + '__turn0__01'
EXIT = IDLE + '__to__stand__2h_on_sides__01__turn0__01'
U, F, R = Vector((0, 0, 1)), Vector((0, 1, 0)), Vector((1, 0, 0))  # V's frame: up, forward, right
C, RR = Vector((0.10, 0.59, 1.18)), 0.12  # her head
SD = (F * 0.93 - R * 0.37).normalized()  # the stroke: forward and a little inward, the way the forearm heads
LOOK = C + U * RR + F * 0.25  # V looks just past her crown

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


LAG = [0.0, 0.05, 0.10, 0.16]  # the pinky follows last


def curl(side, base, amount_deg, phase, weight=1.0):
    lat = lateral(side)
    for i, chain in enumerate(finger_chains(side)):
        wob = 1.5 * math.sin(2 * math.pi * (phase - LAG[i]))
        for j, name in enumerate(chain):
            ang = (base[j] + amount_deg + wob * (1.0 if j else 0.5)) * weight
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


def sync_helpers(camera, look_s=1.0):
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
    if camera:
        m = P['Torso_fppCamera_Target_JNT'].matrix.copy()
        m.translation = LOOK_FWD.lerp(LOOK, look_s)
        set_m('Torso_fppCamera_Target_JNT', m)


LEAN = (('Spine2', 3.0), ('Neck1', 4.0), ('Head', 6.0))  # V bows a little towards her (deg, pitch down)


def lean(s):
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
calibrate_curl('Right')
curl('Right', [10, 14, 9], 0, 0)
base = snapshot()  # neutral: both arms down, hands relaxed
W_DOWN = P['RightHand'].head.copy()
Q_DOWN = P['RightHand'].matrix.to_quaternion()
LOOK_FWD = P['Torso_fppCamera_Target_JNT'].head.copy()  # where the base pose looks

# ---- the hand: palm down, fingers along SD, from whatever hand the base has
apply(base)
calibrate_curl('Right')
Qb = P['RightHand'].matrix.to_quaternion()
fb = (P['RightHandMiddle1'].head - P['RightHand'].head).normalized()
nb = palm_normal('Right')
nb = (nb - fb * nb.dot(fb)).normalized()
src = Matrix((fb, nb, fb.cross(nb))).transposed()
dst_n = -U - SD * (-U).dot(SD)
dst_n.normalize()
dst = Matrix((SD, dst_n, SD.cross(dst_n))).transposed()
Q_FLAT = (dst @ src.transposed()).to_quaternion() @ Qb  # palm down, fingers along SD
pitch_axis = SD.cross(U).normalized()
if (Quaternion(pitch_axis, math.radians(10)) @ SD).dot(U) > SD.dot(U):
    pitch_axis = -pitch_axis  # a positive pitch lowers the fingers
PHI_A, PHI_B = -28.0, 22.0  # forehead side (towards V) .. crown/back
PITCH0 = 8.0
CURL_R = [4.0, 6.0, 4.0]  # on top of what the base hand has


def hand_frame(pitch_deg):
    qp = Quaternion(pitch_axis, math.radians(pitch_deg))
    return qp @ Q_FLAT, qp @ SD, qp @ U


def stroke(u):
    """u in [0,1): the loop's phase -> the palm's point on her head, the hand's orientation, the wrist that holds
    them, the finger curl delta (deg) and the lift (m)."""
    if u < 0.55:
        v = smooth(u / 0.55)
        phi = PHI_A + (PHI_B - PHI_A) * v
        lift = 0.0
        c = -2.0 * math.sin(math.pi * u / 0.55)
    else:
        v = smooth((u - 0.55) / 0.45)
        phi = PHI_B + (PHI_A - PHI_B) * v
        lift = 0.028 * math.sin(math.pi * (u - 0.55) / 0.45)
        c = 6.0 * math.sin(math.pi * (u - 0.55) / 0.45)
    side = 0.008 * math.sin(2 * math.pi * u + 0.6)
    n = (U * math.cos(math.radians(phi)) + SD * math.sin(math.radians(phi))).normalized()
    palm = C + n * (RR + 0.012 + lift) + pitch_axis * side
    qh, d, bn = hand_frame(PITCH0 + phi)
    wrist = palm - d * 0.075 + bn * 0.025
    return wrist, qh, c, palm, lift


def clear(v):
    return (v - C).length - RR


def knuckles():
    return [P['RightHand%s1' % n].head for n in ('Index', 'Middle', 'Ring', 'Pinky')]


def fingertips():
    out = []
    for ch in finger_chains('Right'):
        h2, h3 = P[ch[1]].head, P[ch[2]].head
        out.append(h3 + (h3 - h2).normalized() * 0.022)  # the distal phalanx's length
    return out


KNUCKLE_GAP, TIP_GAP = 0.020, 0.007  # joint centres above her hair: the palm and the finger pads rest on it
FIT = []


def place(u, lean_s=1.0):
    """Pose the arm for loop phase u, fitted to her head: the hand's height sets the knuckles' gap, its pitch about
    the palm point sets the fingertips'. Returns the fitted wrist, orientation and curl."""
    w, q, c, palm, lift = stroke(u)
    nrm = (palm - C).normalized()
    dh = dp = 0.0
    for it in range(8):
        apply(base)
        lean(lean_s)
        rot = Quaternion(pitch_axis, math.radians(dp))
        wq, qq = palm + nrm * dh + rot @ (w - palm), rot @ q
        pose_arm(wq, qq, pole_point())
        curl('Right', CURL_R, c, u)
        kc, tc = min(clear(k) for k in knuckles()), min(clear(t) for t in fingertips())
        dh += (KNUCKLE_GAP + lift) - kc
        dp -= 0.8 * math.degrees(((TIP_GAP + 0.7 * lift) - tc) / 0.09)
    FIT.append((u, kc, tc, dh, dp))
    return wq, qq, c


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


CAMERA = True
made = []
act = new_action(IDLE)
for f in range(LOOP_N + 1):
    u = (f % LOOP_N) / LOOP_N
    place(u)
    sync_helpers(CAMERA, 1.0)
    key_all(f)
made.append(act)

w0, q0, c0 = place(0.0)
for u, kc, tc, dh, dp in FIT[::11]:
    print(f'PET fit u={u:.2f}: knuckles {kc:+.3f} tips {tc:+.3f} m (height {dh:+.3f} m, pitch {dp:+.1f} deg)')


def reach(p):
    """The rest body: progress p from arms down (0) to the palm on her head (1). The wrist rises forward, over her
    head, and comes down onto it from above; the hand turns palm-down on the way up."""
    apply(base)
    e = smooth(p)
    lean(e)
    P0, P1 = W_DOWN, W_DOWN + F * 0.12 + U * 0.30
    P2, P3 = w0 + U * 0.16 - SD * 0.06, w0
    wt = P0 * (1 - e) ** 3 + P1 * 3 * (1 - e) ** 2 * e + P2 * 3 * (1 - e) * e * e + P3 * e ** 3
    qt = Q_DOWN.slerp(q0, smooth((p - 0.1) / 0.7))
    pose_arm(wt, qt, pole_point(), twist_share=0.5 * e)
    curl('Right', CURL_R, c0, 0.0, weight=e)


act = new_action(ENTRY)
for f in range(INTRO_N + 1):
    t = f / INTRO_N
    reach(t)
    sync_helpers(CAMERA, look_s=smooth(t))
    key_all(f)
made.append(act)

act = new_action(EXIT)
for k in range(EXIT_N + 1):
    t = k / EXIT_N
    reach(1 - t)
    sync_helpers(CAMERA, look_s=smooth(1 - t))
    key_all(k)
made.append(act)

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
            dd = (v - C).length - RR
            if dd < worst[0]:
                worst = (dd, f, name)
    print(f'PET clearance {act.name}: closest {worst[0]:+.3f} m at f={worst[1]} ({worst[2]})')
use(made[0])
for f in (0, 18, 36, 48, 60):
    scn.frame_set(f)
    w = P['RightHand'].head
    tips = fingertips()
    kn = knuckles()
    fa = (w - P['RightForeArm'].head).normalized()
    hd = (P['RightHandMiddle1'].head - w).normalized()
    ik = (P['arm_right_ik'].head - w).length
    print(f'PET loop f={f:2d} knuckles {min((x - C).length - RR for x in kn):+.3f} tips '
          f'{min((x - C).length - RR for x in tips):+.3f}..{max((x - C).length - RR for x in tips):+.3f} m; wrist bend '
          f'{math.degrees(fa.angle(hd)):.0f} deg; ik-helper off {ik:.4f} m; camera target '
          f'{tuple(round(x, 2) for x in P["Torso_fppCamera_Target_JNT"].head)}')
use(made[1])
for f in (0, INTRO_N // 2, INTRO_N):
    scn.frame_set(f)
    print(f'PET entry f={f:2d} wrist {tuple(round(x, 3) for x in P["RightHand"].head)} '
          f'elbow {tuple(round(x, 3) for x in P["RightForeArm"].head)}')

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
    bpy.ops.mesh.primitive_uv_sphere_add(radius=RR, location=arm.matrix_world @ C)
    bpy.context.active_object.data.materials.append(mh)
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
    shots = [(made[1], f) for f in (0, INTRO_N // 4, INTRO_N // 2, 3 * INTRO_N // 4, INTRO_N)] + \
            [(made[0], f) for f in (18, 36, 48)] + [(made[2], f) for f in (10, 20)]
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
