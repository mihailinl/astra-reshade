"""Astra's CAR seat, made from the CC0 chair sit of Quaternius' Universal Animation Library.

The chair sit (`Sitting_Idle_Loop`) hangs the feet 0.54 m below the pelvis — thigh level, shin straight
down. In Cyberpunk's low cars they came out under the car (Nikita, 2026-12-07). A car seat puts the feet
forward and up: each thigh lifted `--lift` degrees about its hip, the knee opened until the ankle is
`--ankle-drop` below the hip joint, the foot kept as the chair had it (flat). Her hands rest on her
thighs, so each rides with its thigh's lift (place and turn), reached by the arm's two bones: the elbow
bent in the arm's own plane, then the upper arm turned about the shoulder.

Written straight into a copy of the SOURCE GLB — the same nodes, skin and rest pose, one animation
`Car_Seat_Loop` (the source's channels, with new rotations for the 12 bones it moves) — so nothing goes
through an exporter's idea of a skeleton (Blender's drops the meshless skin the engine reads joints from).

  python make_car_seat.py SRC.glb OUT.glb REPORT.json --engine-tools <astra-companion>/tools/anims
         [--lift 15] [--ankle-drop 0.17]

SRC.glb: the engine's compiled UAL cut (`<astra-companion>/src/config/builtin/animations/ual.glb.gz`,
gunzipped). numpy + the engine repo's `tools/anims/extract_glb_clips.py` (read/write/cut a GLB).
The clip in `../animpack/clips/car_seat.glb` was made with the defaults (2026-12-07); `verify_car_seat.py`
reimports it in Blender beside the source and checks it.
"""
import argparse
import json
import math
import struct
import sys
from pathlib import Path

import numpy as np

ap = argparse.ArgumentParser()
ap.add_argument("src")
ap.add_argument("out")
ap.add_argument("report")
ap.add_argument("--engine-tools", required=True, help="astra-companion's tools/anims (extract_glb_clips.py)")
ap.add_argument("--lift", type=float, default=15.0)
ap.add_argument("--ankle-drop", type=float, default=0.17)
ap.add_argument("--source-action", default="Sitting_Idle_Loop")
ap.add_argument("--name", default="Car_Seat_Loop")
args = ap.parse_args()

sys.path.insert(0, str(Path(args.engine_tools)))
from extract_glb_clips import extract, read_glb, write_glb  # noqa: E402

# ── quaternions (x, y, z, w) and matrices ─────────────────────────────────────


def q_mul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return np.array([
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
        aw * bw - ax * bx - ay * by - az * bz,
    ])


def q_axis(axis, angle):
    axis = np.asarray(axis, float) / np.linalg.norm(axis)
    s = math.sin(angle / 2)
    return np.array([axis[0] * s, axis[1] * s, axis[2] * s, math.cos(angle / 2)])


def q_between(u, v):
    u = u / np.linalg.norm(u)
    v = v / np.linalg.norm(v)
    c = np.cross(u, v)
    w = 1.0 + float(np.dot(u, v))
    q = np.array([c[0], c[1], c[2], w])
    return q / np.linalg.norm(q)


def q_mat(q):
    x, y, z, w = q / np.linalg.norm(q)
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])


def mat_q(m):
    t = m[0, 0] + m[1, 1] + m[2, 2]
    if t > 0:
        s = math.sqrt(t + 1.0) * 2
        q = [(m[2, 1] - m[1, 2]) / s, (m[0, 2] - m[2, 0]) / s, (m[1, 0] - m[0, 1]) / s, 0.25 * s]
    elif m[0, 0] > m[1, 1] and m[0, 0] > m[2, 2]:
        s = math.sqrt(1.0 + m[0, 0] - m[1, 1] - m[2, 2]) * 2
        q = [0.25 * s, (m[0, 1] + m[1, 0]) / s, (m[0, 2] + m[2, 0]) / s, (m[2, 1] - m[1, 2]) / s]
    elif m[1, 1] > m[2, 2]:
        s = math.sqrt(1.0 + m[1, 1] - m[0, 0] - m[2, 2]) * 2
        q = [(m[0, 1] + m[1, 0]) / s, 0.25 * s, (m[1, 2] + m[2, 1]) / s, (m[0, 2] - m[2, 0]) / s]
    else:
        s = math.sqrt(1.0 + m[2, 2] - m[0, 0] - m[1, 1]) * 2
        q = [(m[0, 2] + m[2, 0]) / s, (m[1, 2] + m[2, 1]) / s, 0.25 * s, (m[1, 0] - m[0, 1]) / s]
    q = np.array(q)
    return q / np.linalg.norm(q)


# ── the GLB ───────────────────────────────────────────────────────────────────

doc, binary = read_glb(args.src)
doc, binary = extract(doc, binary, [args.source_action])  # the one clip and its skeleton
nodes = doc["nodes"]
index = {n.get("name"): i for i, n in enumerate(nodes)}
parent = {}
for i, n in enumerate(nodes):
    for c in n.get("children", []):
        parent[c] = i
anim = doc["animations"][0]

COMP = {5126: ("f", 4)}
NCOMP = {"SCALAR": 1, "VEC3": 3, "VEC4": 4}


def read_acc(i):
    a = doc["accessors"][i]
    bv = doc["bufferViews"][a["bufferView"]]
    fmt, size = COMP[a["componentType"]]
    n = NCOMP[a["type"]]
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    vals = struct.unpack_from("<" + fmt * (n * a["count"]), binary, off)
    return np.array(vals, float).reshape(a["count"], n)


times = None
track = {}  # (node, path) -> array of keys
for ch in anim["channels"]:
    s = anim["samplers"][ch["sampler"]]
    t = read_acc(s["input"])[:, 0]
    assert s.get("interpolation", "LINEAR") == "LINEAR"
    if times is None:
        times = t
    assert np.allclose(times, t), "the clip's channels must share one time track"
    track[(ch["target"]["node"], ch["target"]["path"])] = read_acc(s["output"])
K = len(times)


def rest(i, path):
    n = nodes[i]
    return np.array(n.get(path, {"translation": [0, 0, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]}[path]), float)


def local_at(k):
    """Per node: (t, q, s) at key k."""
    out = {}
    for i in range(len(nodes)):
        out[i] = [track.get((i, p), None) for p in ("translation", "rotation", "scale")]
        out[i] = tuple(rest(i, p) if v is None else v[k] for v, p in zip(out[i], ("translation", "rotation", "scale")))
    return out


def worlds(loc):
    """World (R 3x3 incl. scale, p 3) per node, by FK from the roots."""
    W = {}

    def w(i):
        if i in W:
            return W[i]
        t, q, s = loc[i]
        m = q_mat(q) * s  # columns scaled
        if i in parent:
            pm, pp = w(parent[i])
            W[i] = (pm @ m, pp + pm @ t)
        else:
            W[i] = (m, np.array(t, float))
        return W[i]

    for i in range(len(nodes)):
        w(i)
    return W


def set_world_rot(loc, i, R_world):
    """Give node i the world rotation `R_world` (its translation and scale kept)."""
    t, q, s = loc[i]
    W = worlds(loc)
    pm = W[parent[i]][0] if i in parent else np.eye(3)
    # world = pm @ (R_local * s)  =>  R_local = pm^-1 @ world / s
    r_local = np.linalg.inv(pm) @ (R_world * s) / s
    u, _, vt = np.linalg.svd(r_local)  # re-orthonormalise
    loc[i] = (t, mat_q(u @ vt), s)


def turn_about_own_head(loc, i, Q):
    """Rotate node i's world frame by quaternion Q (world axes) about its own head."""
    W = worlds(loc)
    set_world_rot(loc, i, q_mat(Q) @ (W[i][0] / np.linalg.norm(W[i][0], axis=0)))


def pos(loc, name):
    return worlds(loc)[index[name]][1]


# The axes, measured on the chair pose: up is +Y (glTF); forward is the knee's side of the hip.
loc0 = local_at(0)
UP = np.array([0.0, 1.0, 0.0])
fwd = pos(loc0, "calf_l") - pos(loc0, "thigh_l")
fwd = fwd - UP * fwd.dot(UP)
FWD = fwd / np.linalg.norm(fwd)
LAT = np.cross(UP, FWD)  # a positive turn about LAT takes FWD toward... measured below
lift_sign = 1.0 if (q_mat(q_axis(LAT, 0.1)) @ FWD).dot(UP) > 0 else -1.0  # the sign that raises a forward bone


def car_pose(loc):
    out = {}
    for side in ("l", "r"):
        thigh, calf, foot = (index[f"{b}_{side}"] for b in ("thigh", "calf", "foot"))
        upper, lower, hand = (index[f"{b}_{side}"] for b in ("upperarm", "lowerarm", "hand"))
        W = worlds(loc)
        hip = W[thigh][1].copy()
        foot_R0 = W[foot][0] / np.linalg.norm(W[foot][0], axis=0)
        hand_R0 = W[hand][0] / np.linalg.norm(W[hand][0], axis=0)
        hand_p0 = W[hand][1].copy()
        lift = q_axis(LAT, lift_sign * math.radians(args.lift))
        # 1. the thigh, lifted about the hip
        turn_about_own_head(loc, thigh, lift)
        # 2. the knee opened (the shin turned forward about the knee) until the ankle is low enough
        W = worlds(loc)
        knee, ankle = W[calf][1], W[foot][1]
        target = hip[1] - args.ankle_drop

        def ankle_y(a):
            return (knee + q_mat(q_axis(LAT, lift_sign * a)) @ (ankle - knee))[1]

        lo_a, hi_a = 0.0, math.radians(100)
        opened = 0.0
        if ankle_y(0.0) < target:
            for _ in range(60):
                mid = 0.5 * (lo_a + hi_a)
                lo_a, hi_a = (mid, hi_a) if ankle_y(mid) < target else (lo_a, mid)
            opened = 0.5 * (lo_a + hi_a)
            turn_about_own_head(loc, calf, q_axis(LAT, lift_sign * opened))
        # 3. the foot as the chair had it
        set_world_rot(loc, foot, foot_R0)
        # 4. the hand rides on the thigh: its place and its turn follow the lift about the hip
        L = q_mat(lift)
        goal = hip + L @ (hand_p0 - hip)
        W = worlds(loc)
        s, e, h = W[upper][1], W[lower][1], W[hand][1]
        want = np.linalg.norm(goal - s)
        n = np.cross(s - e, h - e)
        n = n / np.linalg.norm(n)

        def dist(a):
            return np.linalg.norm(e + q_mat(q_axis(n, a)) @ (h - e) - s)

        cur = np.linalg.norm(h - s)
        direction = 1.0 if dist(0.01) < cur else -1.0
        if want > cur:
            direction = -direction
        lo_a, hi_a = 0.0, math.radians(120)
        for _ in range(60):
            mid = 0.5 * (lo_a + hi_a)
            d = dist(direction * mid)
            closer = d > want if want < cur else d < want
            lo_a, hi_a = (mid, hi_a) if closer else (lo_a, mid)
        bend = direction * 0.5 * (lo_a + hi_a)
        turn_about_own_head(loc, lower, q_axis(n, bend))
        W = worlds(loc)
        aim = q_between(W[hand][1] - s, goal - s)
        turn_about_own_head(loc, upper, aim)
        set_world_rot(loc, hand, L @ hand_R0)
        W = worlds(loc)
        out[side] = {
            "knee_opened_deg": round(math.degrees(opened), 2),
            "elbow_bend_deg": round(math.degrees(bend), 2),
            "ankle_below_hip_m": round(float(hip[1] - W[foot][1][1]), 4),
            "foot_ahead_of_hip_m": round(float((W[foot][1] - hip).dot(FWD)), 4),
            "hand_miss_m": float(np.linalg.norm(W[hand][1] - goal)),
            "hand_rise_m": round(float(W[hand][1][1] - hand_p0[1]), 4),
        }
    return out


MOVED = [index[f"{b}_{s}"] for s in ("l", "r") for b in ("thigh", "calf", "foot", "upperarm", "lowerarm", "hand")]
new_rot = {i: np.zeros((K, 4)) for i in MOVED}
measured = []
for k in range(K):
    loc = local_at(k)
    measured.append(car_pose(loc))
    for i in MOVED:
        q = loc[i][1]
        prev = new_rot[i][k - 1] if k else None
        if prev is not None and np.dot(prev, q) < 0:  # keep the track on one hemisphere (no flips in LINEAR)
            q = -q
        new_rot[i][k] = q

# ── write: the source's channels, the moved bones' rotations swapped for new accessors ──
blob = bytearray(binary)
while len(blob) % 4:
    blob.append(0)
for ch in anim["channels"]:
    i, path = ch["target"]["node"], ch["target"]["path"]
    if path != "rotation" or i not in new_rot:
        continue
    data = new_rot[i].astype("<f4").tobytes()
    doc["bufferViews"].append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)})
    blob += data
    doc["accessors"].append({"bufferView": len(doc["bufferViews"]) - 1, "componentType": 5126, "count": K, "type": "VEC4"})
    sampler = anim["samplers"][ch["sampler"]]
    anim["samplers"].append({"input": sampler["input"], "output": len(doc["accessors"]) - 1, "interpolation": "LINEAR"})
    ch["sampler"] = len(anim["samplers"]) - 1
anim["name"] = args.name
doc["buffers"][0]["byteLength"] = len(blob)
doc, blob = extract(doc, bytes(blob), [args.name])  # drop what no longer is referenced
write_glb(args.out, doc, blob)

loop_gap = max(math.degrees(2 * math.acos(min(1.0, abs(float(np.dot(new_rot[i][0], new_rot[i][-1])))))) for i in MOVED)
worst = {s: {k: max(abs(m[s][k]) for m in measured) for k in measured[0][s]} for s in ("l", "r")}
report = {
    "source": f"{args.src} :: {args.source_action} (Quaternius UAL1 Standard, CC0 1.0)",
    "out": args.out,
    "keys": K,
    "seconds": float(times[-1]),
    "lift_deg": args.lift,
    "ankle_drop_m": args.ankle_drop,
    "first_key": measured[0],
    "worst_abs": worst,
    "loop_gap_deg": loop_gap,
}
Path(args.report).write_text(json.dumps(report, indent=2), encoding="utf-8")
print(json.dumps(report, indent=1))
