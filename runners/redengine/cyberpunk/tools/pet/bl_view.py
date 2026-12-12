"""Blender, background: look at a petting loop the way the player sees it. Imports a glb that bl_pet3.py wrote (V's rig
with the clips, her hair's top as the mesh `her_hair`), draws V's right arm and hand as tubes between the joints, and
renders the loop's frames from V's eye and from her front-left, close.

  blender -b --factory-startup -P bl_view.py -- <clip.glb> <out_dir> [clip name] [step]"""
import math
import os
import sys

import bpy
from mathutils import Vector

a = sys.argv[sys.argv.index('--') + 1:]
SRC, OUT = a[0], a[1]
CLIP = a[2] if len(a) > 2 else 'stand__astra_pet__01'
STEP = int(a[3]) if len(a) > 3 else 6
os.makedirs(OUT, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
scn = bpy.context.scene
bpy.ops.import_scene.gltf(filepath=SRC)
arm = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
for o in list(bpy.data.objects):
    if o.type == 'MESH' and o.name != 'her_hair':
        o.hide_render = True
hair = bpy.data.objects.get('her_hair')
ad = arm.animation_data
act = bpy.data.actions[CLIP]
for t in list(ad.nla_tracks):
    t.mute = True
ad.action = act
if getattr(ad, 'action_slot', None) is None and len(getattr(act, 'slots', [])):
    ad.action_slot = act.slots[0]
P = arm.pose.bones
W = arm.matrix_world
fingers = [['RightHand%s%d' % (f, i) for i in (1, 2, 3)] for f in ('Index', 'Middle', 'Ring', 'Pinky')]
thumb = [n for n in ('RightHandThumb1', 'RightHandThumb2', 'RightHandThumb3') if n in arm.pose.bones]


def pts_of(chain, tip=True):
    out = [W @ P[n].head for n in chain]
    if tip:
        out.append(out[-1] + (out[-1] - out[-2]).normalized() * 0.022)
    return out


def chains():
    hand = W @ P['RightHand'].head
    out = [[W @ P['RightArm'].head, W @ P['RightForeArm'].head, hand]]
    for ch in fingers + [thumb]:
        out.append([hand] + pts_of(ch))
    return out


mat_v = bpy.data.materials.new('v')
mat_v.diffuse_color = (0.75, 0.52, 0.42, 1)
mat_h = bpy.data.materials.new('hair')
mat_h.diffuse_color = (0.95, 0.85, 0.55, 1)
if hair:
    hair.data.materials.clear()
    hair.data.materials.append(mat_h)
curves = []
for i, ch in enumerate(chains()):
    cd = bpy.data.curves.new('c%d' % i, 'CURVE')
    cd.dimensions = '3D'
    cd.bevel_depth = 0.022 if i == 0 else 0.008
    cd.bevel_resolution = 3
    sp = cd.splines.new('POLY')
    sp.points.add(len(ch) - 1)
    ob = bpy.data.objects.new('c%d' % i, cd)
    scn.collection.objects.link(ob)
    cd.materials.append(mat_v)
    curves.append(sp)

cam_d = bpy.data.cameras.new('cam')
cam_d.lens = 35
cam = bpy.data.objects.new('cam', cam_d)
scn.collection.objects.link(cam)
scn.camera = cam
scn.render.engine = 'BLENDER_WORKBENCH'
scn.render.resolution_x, scn.render.resolution_y = 640, 400
scn.display.shading.color_type = 'MATERIAL'
scn.display.shading.light = 'STUDIO'
world = bpy.data.worlds.new('w')
world.color = (0.18, 0.2, 0.22)
scn.world = world


def aim(eye, look):
    d = look - eye
    cam.matrix_world = d.to_track_quat('-Z', 'Y').to_matrix().to_4x4()
    cam.location = eye


n = int(act.frame_range[1])
frames = list(range(0, n, STEP))
for f in frames:
    scn.frame_set(f)
    for sp, ch in zip(curves, chains()):
        for p, v in zip(sp.points, ch):
            p.co = (v.x, v.y, v.z, 1.0)
    head = W @ P['Head'].head
    target = W @ P['Torso_fppCamera_Target_JNT'].head
    up = W.to_3x3() @ Vector((0, 0, 1))
    fwd = (W.to_3x3() @ Vector((0, 1, 0))).normalized()
    right = (W.to_3x3() @ Vector((1, 0, 0))).normalized()
    eye = head + up * 0.10 + fwd * 0.10  # V's eyes, about where the FPP camera sits
    aim(eye, (W @ P["RightHandMiddle1"].head) - up * 0.06)  # V looks at her head under his hand
    scn.render.filepath = os.path.join(OUT, 'eye_%02d.png' % f)
    bpy.ops.render.render(write_still=True)
    crown = W @ (P['RightHand'].head) * 0 + (W @ P['RightHandMiddle1'].head)
    side_eye = crown + fwd * 0.55 - right * 0.45 + up * 0.12  # her front-left, a little above: the hand over her head
    aim(side_eye, crown - up * 0.03)
    scn.render.filepath = os.path.join(OUT, 'side_%02d.png' % f)
    bpy.ops.render.render(write_still=True)
print('VIEW', len(frames), 'frames ->', OUT)
