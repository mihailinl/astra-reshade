#!/usr/bin/env python3
"""docs/walk-rules.json against the runners' own walking code (AstraUE's main.lua, the REDengine games' follow.hpp and
what each of them sets): every rule is followed, or differs here with its reason, or is said here to be missing.

docs/walk-rules.json is a copy, and so are docs/walk-routes.json and tests/walk_routes.py (its tools/walk_routes.py);
astra-bepinex holds the source. With that repository beside this one (or in ASTRA_BEPINEX_DIR) the copies are compared
with its main; without it that part is skipped.

    tests/walk_rules_test.py [repo root] [--write]      --write: take the source's files
"""
import json
import os
import re
import subprocess
import sys

ARGS = [a for a in sys.argv[1:] if a != "--write"]
HERE = ARGS[0] if ARGS else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
COPIES = {"docs/walk-rules.json": "docs/walk-rules.json", "docs/walk-routes.json": "docs/walk-routes.json", "tests/walk_routes.py": "tools/walk_routes.py"}
failed = 0


def fail(what):
    global failed
    failed += 1
    print("FAIL walk rules: " + what)


def read(rel):
    with open(os.path.join(HERE, *rel.split("/")), encoding="utf-8") as f:
        return f.read()


def lua_constants(text):
    """`M.A, M.B = 1.0, 2.0` as {"A": 1.0, "B": 2.0}."""
    out = {}
    for m in re.finditer(r"^((?:M\.\w+, *)*M\.\w+) *= *([-\d., ]+?) *(?:--.*)?$", text, re.M):
        names, values = re.findall(r"M\.(\w+)", m[1]), m[2].replace(" ", "").split(",")
        if len(names) == len(values):
            out.update(zip(names, map(float, values)))
    return out


def cpp_constants(text):
    """`constexpr double A = 1, B = 2;` as {"A": 1.0, "B": 2.0}, and Player's fields by their names."""
    out = {}
    for m in re.finditer(r"^\t?(?:constexpr )?double ([^;(]+);", text, re.M):
        for name, value in re.findall(r"(\w+) = ([-\d.]+)\s*(?:,|$)", m[1]):
            out.setdefault(name, float(value))
    return out


def number(text, pattern, group=1):
    m = re.search(pattern, text)
    return float(m[group]) if m else None


class Runner:
    """One place her walk is written: `at` finds a rule's number here (None: it is not here)."""

    def __init__(self, name, at, differs, missing):
        self.name, self.at, self.differs, self.missing = name, at, differs, missing


# ---- Unreal: centimetres; most names differ by their case alone

UE = "runners/unreal/AstraUE/Scripts/main.lua"
UE_NAMES = {
    "Follow.KeepDistance": "KEEP", "Follow.FollowStart": "FOLLOW_START", "Follow.TeleportDistance": "TELEPORT",
    "Follow.RoamRadius": "ROAM_RADIUS", "Follower.CatchUpPerUnit": "CATCH_UP_PER_M",
    "Headway.TeleportAfter": "STUCK_SECONDS", "HurryLaw.Most": "HURRY", "RoomLaw.OfFar": "SET_OF_FAR",
    "StandLaw.PauseShortest": "STAND_MIN", "StandLaw.PauseLongest": "STAND_MAX",
    "StandLaw.WalkUpSlowest": "WALK_UP", "StandLaw.WalkUpPerUnit": "WALK_UP_PER_M", "StandLaw.WalkUpFastest": "WALK_UP_TOP",
    "StandLaw.WalkUpFarFastest": "WALK_UP_FAR_TOP",
    "StandLaw.LensIn": "PICTURE_IN", "StandLaw.LensNear": "PICTURE_NEAR", "StandLaw.LensHides": "PICTURE_HIDES",
    "StandLaw.LensClear": "PICTURE_CLEAR", "StandLaw.FramedPart": "FRAME_PART", "StandLaw.FramedLeast": "FRAME_LEAST",
    "StandLaw.FramedMost": "FRAME_MOST", "RestLaw.Waves": "WAVE_SECONDS", "RestLaw.Face": "LENS_FACE", "RestLaw.Eyes": "LENS_EYES",
    "RestLaw.After": "AFK_AFTER", "RestLaw.Turned": "AFK_TURN", "RestLaw.Stepped": "AFK_STEP", "RestLaw.Every": "REST_EVERY",
    "RestLaw.Shortest": "REST_MIN", "RestLaw.Longest": "REST_MAX", "RestLaw.PlayFor": "PLAY_SECONDS",
    "RestLaw.VisitFor": "VISIT_SECONDS", "RestLaw.Still": "REST_STILL", "RestLaw.GetUp": "REST_UP",
    "RestLaw.WallWithin": "WALL_LOOK", "RestLaw.Far": "REST_FAR",
}


def snake(name):
    return re.sub(r"(?<=[a-z])(?=[A-Z])", "_", name).upper()


def unreal(rule):
    text = read(UE)
    name, unit = rule["name"], rule["unit"]
    literal = {
        "StandLaw.TurnNear": r"near_him and (\d+) or \d+", "StandLaw.TurnFar": r"near_him and \d+ or (\d+)",
        "StandLaw.TurnDone": r"s\.turning and off < (\d+)", "RestLaw.GetUpLying": r"rest_lie = ([\d.]+)",
        "RestLaw.LeaveLens": r"rest_camera = ([\d.]+)", "RestLaw.LeanChance": r"to\.tall and rand01\(s\) < ([\d.]+)",
    }.get(name)
    if literal:
        return number(text, literal)
    if name == "GaitLaw.RunTop":  # the fastest she ever goes beside a player of a person's size
        c = lua_constants(text)
        return max(c.get("RUN_TOP", 0), c.get("MAX_SPEED", 0) * (number(text, r"M\.MAX_SPEED \* (1\.\d+)") or 1)) / 100
    value = lua_constants(text).get(UE_NAMES.get(name) or snake(name.split(".")[1]))
    return value / 100 if value is not None and unit.startswith("m") else value


# ---- REDengine: metres; the common headers' numbers, and those a game sets itself

RED = "runners/redengine/common/follow.hpp"
RED_RESTS = ("runners/redengine/common/rest.hpp", "runners/redengine/common/rest_places.hpp")
RED_NAMES = {
    "Follow.KeepDistance": "KEEP", "Follow.FollowStart": "FOLLOW_START", "Follow.TeleportDistance": "TELEPORT",
    "Follow.RoamRadius": "ROAM_RADIUS", "Follower.CatchUpPerUnit": "CATCH_UP_PER_M",
    "Headway.TeleportAfter": "STUCK_TIME", "HurryLaw.Most": "HURRY", "RoomLaw.OfFar": "SIZE_OF_FAR",
    "StandLaw.PauseShortest": "STAND_SHORTEST", "StandLaw.PauseLongest": "STAND_LONGEST",
    "StandLaw.WalkUpSlowest": "WALK_UP", "StandLaw.WalkUpPerUnit": "WALK_UP_PER_M", "StandLaw.WalkUpFrom": "WALK_UP_NEAR",
    "StandLaw.WalkUpFastest": "WALK_UP_TOP", "StandLaw.WalkUpFarFastest": "WALK_UP_FAR_TOP",
    "StandLaw.FramedAfter": "WATCHES", "StandLaw.FramedPart": "PICTURE", "StandLaw.FramedLeast": "PICTURE_LEAST",
    "StandLaw.FramedMost": "PICTURE_MOST", "RestLaw.Waves": "WAVES_FOR", "RestLaw.Far": "FAR_OFF",
}
# What a game's own code sets over them: its ini's key (the default there).
RED_SETS = {
    "Follow.KeepDistance": "KeepDistance", "Follow.FollowStart": "FollowStart",
    "Follow.RoamRadius": "RoamRadius", "Follower.RunOff": "RunOff",
}


def redengine(game):
    def at(rule):
        text, name = read(RED), rule["name"]
        literal = {
            "StandLaw.TurnNear": r"near_him \? (\d+) : \d+", "StandLaw.TurnFar": r"near_him \? \d+ : (\d+)",
            "StandLaw.TurnDone": r"s\.turning && off < (\d+)",
        }.get(name)
        if literal:
            return number(text, literal)
        # Her rests are in headers of their own, and a name there may be another number in follow.hpp (LENS_FAR).
        rests = {}
        for header in RED_RESTS:
            rests.update(cpp_constants(read(header)))
        constants = {**cpp_constants(text), **rests} if name.startswith("RestLaw.") else {**rests, **cpp_constants(text)}
        sets = read(game)
        if name == "GaitLaw.RunTop":
            # The fastest she ever goes: her top speed, and what she may go over it after a player who outruns her.
            top = number(sets, r'L"MaxSpeed", ([\d.]+)f') or constants["MAX_SPEED"]
            return top * (number(sets, r"p\.over = ([\d.]+)") or constants.get("over") or number(text, r"p\.max_speed \* (1\.\d+)") or 1)
        own = number(sets, r'L"' + RED_SETS[name] + r'", ([\d.]+)f') if name in RED_SETS else None
        if own is not None:
            return own
        return constants.get(RED_NAMES.get(name) or snake(name.split(".")[1]))

    return at


# What is not here yet. A rule that has come is taken off its list, or the test fails.
HELD = {"RestLaw.HeldSize", "RestLaw.HeldNear"}  # what the player holds before the lens is no wall
CARRIED = {"RestLaw.FloorStands", "RestLaw.FloorStill"}  # a visit to the lens on a floor that carries her (a ship)
PICTURE = {"RestLaw.LensStep", "RestLaw.LensPart", "StandLaw.ChestSitting", "StandLaw.ChestStanding"}  # how much of the picture counts, and a step farther where she has no room

RUNNERS = [
    Runner("Unreal", unreal, {
        "GaitLaw.RunTop": (5.2, "many of these games' players run at 6 m/s and more; beside one who does not, she keeps to 4 (JOG). Not settled: how fast after one who runs on for long"),
    }, HELD | CARRIED),
    Runner("Cyberpunk 2077", redengine("runners/redengine/cyberpunk/src/core.cpp"), {
        "GaitLaw.RunTop": (5.2, "V sprints at 6.5 m/s; beside V who does not, she keeps to 4 (Jog)"),
        "Follower.RunOff": (4.5, "V's ordinary pace is 3.5 m/s: at 2.5 she ran after his every step"),
        "Follow.RoamRadius": (4, "to be 5 with the next release: no reason for it is known"),
    }, HELD | CARRIED | PICTURE),
    Runner("The Witcher 3", redengine("runners/redengine/witcher3/src/astra_w3.cpp"), {
        "GaitLaw.RunTop": (5.2, "as in Cyberpunk 2077: Geralt sprints at 8 m/s"),
        "Follower.RunOff": (4.5, "Geralt jogs at 3.5 m/s: at 2.5 she ran after his every step"),
    }, HELD | CARRIED | PICTURE),
]


def compare(rules):
    names = {r["name"] for r in rules}
    for runner in RUNNERS:
        for said in sorted((set(runner.differs) | runner.missing) - names):
            fail(f"{runner.name}: {said} is on a list here and is no rule")
        for rule in rules:
            name, want, have = rule["name"], rule["value"], runner.at(rule)
            same = have is not None and abs(have - want) < 1e-6
            what = f"{runner.name}: {name} ({rule['what']})"
            if name in runner.missing:
                if have is not None:
                    fail(f"{what} is here now: take it off the missing ones")
            elif have is None:
                fail(f"{what} is {want} {rule['unit']} and is not here")
            elif name in runner.differs:
                if abs(have - runner.differs[name][0]) > 1e-6:
                    fail(f"{what} is {have} here, {runner.differs[name][0]} as the differences say")
                elif same:
                    fail(f"{what} no longer differs: take it off the differences")
            elif not same:
                fail(f"{what} is {want} {rule['unit']}, {have:g} here: follow it, or say why not in the differences")


def source(name):
    """The source's file `name` on astra-bepinex's main; None: that repository is not here, or has none yet."""
    where = os.environ.get("ASTRA_BEPINEX_DIR")
    if not where:
        git = subprocess.run(["git", "-C", HERE, "rev-parse", "--path-format=absolute", "--git-common-dir"], capture_output=True, text=True)
        where = os.path.join(os.path.dirname(os.path.dirname(git.stdout.strip())), "astra-bepinex") if git.returncode == 0 else ""
    if not os.path.isdir(where):
        return None
    shown = subprocess.run(["git", "-C", where, "show", "origin/main:" + name], capture_output=True)
    return shown.stdout.decode("utf-8").replace("\r\n", "\n") if shown.returncode == 0 else None


for copy, name in COPIES.items():
    theirs = source(name)
    if theirs is None:
        print(f"walk rules: no astra-bepinex with {name} here, {copy} is not compared (ASTRA_BEPINEX_DIR)")
    elif "--write" in sys.argv:
        with open(os.path.join(HERE, copy), "w", encoding="utf-8", newline="\n") as f:
            f.write(theirs)
    elif read(copy) != theirs:
        fail(f"{copy} is not astra-bepinex's: tests/walk_rules_test.py --write takes it")
found = json.loads(read("docs/walk-rules.json"))["rules"]
compare(found)
print(f"walk rules: {len(found)} rules, {len(RUNNERS)} games, {failed} bad")
sys.exit(1 if failed else 0)
