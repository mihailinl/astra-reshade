"""Blender, background: compare two glbs of the same clips (ours vs read back from the game file) - per clip, the
largest gap of the right wrist, a fingertip and the head over all frames.  -- <a.glb> <b.glb>"""
import sys
import bpy
a = sys.argv[sys.argv.index('--') + 1:]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.scene.render.fps = 30


def load(p):
    before = set(bpy.data.objects)
    acts0 = set(bpy.data.actions)
    bpy.ops.import_scene.gltf(filepath=p)
    arm = next(o for o in set(bpy.data.objects) - before if o.type == 'ARMATURE')
    acts = {act.name.split('.')[0]: act for act in set(bpy.data.actions) - acts0}
    for t in list(arm.animation_data.nla_tracks):
        arm.animation_data.nla_tracks.remove(t)
    return arm, acts


A, actsA = load(a[0])
B, actsB = load(a[1])
scn = bpy.context.scene
for name in sorted(actsA):
    if name not in actsB:
        print('CMP missing in b:', name); continue
    for arm, act in ((A, actsA[name]), (B, actsB[name])):
        arm.animation_data.action = act
        if getattr(arm.animation_data, 'action_slot', None) is None and len(act.slots):
            arm.animation_data.action_slot = act.slots[0]
    n = int(actsA[name].frame_range[1])
    worst = {}
    for f in range(n + 1):
        scn.frame_set(f)
        for bone in ('RightHand', 'RightHandMiddle3', 'Head', 'RightForeArm', 'Torso_fppCamera_Target_JNT'):
            d = (A.pose.bones[bone].head - B.pose.bones[bone].head).length
            if d > worst.get(bone, (0, 0))[0]:
                worst[bone] = (d, f)
    print('CMP', name, 'frames', n, ' '.join(f'{k} {v[0]*1000:.1f}mm@{v[1]}' for k, v in worst.items()))
act = 'stand__astra_pet__01'
for arm, acts in ((A, actsA), (B, actsB)):
    arm.animation_data.action = acts[act]
for f in (0, 33):
    scn.frame_set(f)
    print('CMPABS f', f, 'a', tuple(round(x, 3) for x in A.pose.bones['RightHand'].head), 'b', tuple(round(x, 3) for x in B.pose.bones['RightHand'].head))
