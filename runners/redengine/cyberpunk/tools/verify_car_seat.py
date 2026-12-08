# Blender (background), a SEPARATE process from the authoring: reimport the exported car seat and the CC0
# source, frame by frame. The bones the car seat does not touch (pelvis, spine, neck, head, clavicles) must
# sit where the chair sit has them; the legs and hands must say what the authoring asked.
# Usage: blender --background --factory-startup --python-exit-code 1 --python verify_car_seat.py --
#          <ual.glb> <car_seat.glb> <verify.json>
import json
import sys

import bpy

src_path, car_path, out_path = sys.argv[sys.argv.index("--") + 1 :][:3]


def load(path):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    return next(o for o in bpy.data.objects if o not in before and o.type == "ARMATURE")


src = load(src_path)
car = load(car_path)
src.animation_data.action = bpy.data.actions["Sitting_Idle_Loop"]
car_actions = [a for a in bpy.data.actions if a.name.startswith("Car_Seat_Loop")]
assert len(car_actions) == 1, [a.name for a in bpy.data.actions]
car.animation_data.action = car_actions[0]
lo, hi = (int(x) for x in car_actions[0].frame_range)
scene = bpy.context.scene

KEPT = ["pelvis", "spine_01", "spine_02", "spine_03", "neck_01", "Head", "clavicle_l", "clavicle_r"]


def pos(o, name):
    return (o.matrix_world @ o.pose.bones[name].head).copy()


kept_worst = 0.0
rows = []
for f in range(lo, hi + 1):
    scene.frame_set(f)
    bpy.context.view_layer.update()
    kept_worst = max(kept_worst, max((pos(src, n) - pos(car, n)).length for n in KEPT))
    row = {"frame": f}
    for s in ("l", "r"):
        hip, ankle = pos(car, f"thigh_{s}"), pos(car, f"foot_{s}")
        row[f"ankle_below_hip_{s}"] = round(hip.z - ankle.z, 4)
        row[f"foot_ahead_{s}"] = round(hip.y - ankle.y, 4)
        row[f"hand_rise_{s}"] = round(pos(car, f"hand_{s}").z - pos(src, f"hand_{s}").z, 4)
        row[f"ball_z_{s}"] = round(pos(car, f"ball_{s}").z, 4)
    rows.append(row)

span = lambda k: (min(r[k] for r in rows), max(r[k] for r in rows))
report = {
    "frames": [lo, hi],
    "kept_bones_worst_m": kept_worst,
    "ankle_below_hip_l": span("ankle_below_hip_l"),
    "ankle_below_hip_r": span("ankle_below_hip_r"),
    "foot_ahead_l": span("foot_ahead_l"),
    "hand_rise_l": span("hand_rise_l"),
    "hand_rise_r": span("hand_rise_r"),
    "pelvis_z": round(pos(car, "pelvis").z, 4),
    "ball_z_l": span("ball_z_l"),
}
with open(out_path, "w", encoding="utf-8") as fh:
    json.dump(report, fh, indent=2)
print("VERIFY", json.dumps(report))
