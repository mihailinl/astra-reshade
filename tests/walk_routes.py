#!/usr/bin/env python3
"""docs/walk-routes.json: the same player walks the same ways past the walking code of every runner, with no game, and
how Astra goes along with them keeps within the same limits everywhere. astra-bepinex holds this file and the routes;
a runner with walking code of its own carries copies of both and a program that walks its code along them.

    tools/walk_routes.py --plain routes.txt      the routes as such a program reads them
    tools/walk_routes.py <runner> trace.txt      judge what it wrote; --show: every number
    tools/walk_routes.py --unity [--show]        all of it for the stock follower (needs the .NET 8 SDK)
    tools/walk_routes.py --unity <library>       ...for the shared walk moved by Unity's own casts (astra-reshade's
                                                 behaviour/astra_behaviour.h, built), and what no route has: a
                                                 path map, doors, moving floors, the first time she comes, by both walks

routes.txt:  `route`, then its `go seconds vx vy` (the player's way, m/s: x ahead, y to the right) and
             `wall x0 y0 x1 y1` (m, 3 m tall)
trace.txt:   twenty times a second `route seed t player-x player-y her-x her-y puts` (puts: how often she was put near
             the player in her puff since the route began)
"""
import collections
import json
import math
import os
import shutil
import statistics
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WHAT = {
    "top": "her fastest, m/s",
    "far": "the farthest she was from the player, m",
    "puts": "times she was put near them in her puff",
    "back": "s from their stop until she is within 4 m",
    "close": "m from them, where she comes to as they stand (at least)",
    "sets_off": "times she sets off",
    "in_wall": "moments inside a wall",
}


def routes():
    with open(os.path.join(HERE, "docs", "walk-routes.json"), encoding="utf-8") as f:
        return json.load(f)


def plain(to):
    with open(to, "w", encoding="utf-8", newline="\n") as f:
        for r in routes()["routes"]:
            f.write("route\n" + "".join("go %g %g %g\n" % tuple(g) for g in r["go"]) + "".join("wall %g %g %g %g\n" % tuple(w) for w in r.get("walls", [])))


def measure(route, x):
    """One walk of one route: x is its moments (t, player-x, player-y, her-x, her-y, puts)."""
    apart = [math.hypot(a[3] - a[1], a[4] - a[2]) for a in x]
    top = sets_off = in_wall = 0
    going, stood, close, stopped = False, 0.0, 99.0, 0
    for k in range(1, len(x)):
        a, b = x[k - 1], x[k]
        dt, put = b[0] - a[0], b[5] != a[5]
        v = 0 if put else math.hypot(b[3] - a[3], b[4] - a[4]) / dt
        top = max(top, v)
        if v > 0.3 and not going:
            sets_off, going = sets_off + 1, True
        elif v < 0.05:
            going = False
        in_wall += any(w[0] < b[3] < w[2] and w[1] < b[4] < w[3] for w in route.get("walls", []))
        if math.hypot(b[1] - a[1], b[2] - a[2]) > 1e-3:
            stood, stopped = 0.0, k
        else:
            stood += dt
        if stood > 1 and apart[k] < apart[k - 1] - 1e-3 and not put:
            close = min(close, apart[k])
    back = next((x[k][0] - x[stopped][0] for k in range(stopped, len(x)) if apart[k] < 4), 99)
    return {"top": top, "far": max(apart), "puts": x[-1][5], "back": back, "close": close, "sets_off": sets_off, "in_wall": in_wall}


def judge(runner, trace, show):
    said, walks = routes(), collections.defaultdict(list)
    with open(trace, encoding="utf-8") as f:
        for line in f:
            w = line.split()
            walks[int(w[0]), int(w[1])].append(tuple(map(float, w[2:])))
    differs = {(d["route"], d["what"]): d for d in said["differs"] if d["runner"] == runner}
    bad = 0
    for i, route in enumerate(said["routes"]):
        got = [measure(route, x) for (r, _), x in sorted(walks.items()) if r == i]
        if not got:
            bad += 1
            print(f"FAIL walk routes: {runner}: {route['name']}: not walked")
            continue
        for what in WHAT:
            least, most = min(g[what] for g in got), max(g[what] for g in got)
            if show:
                print(f"{runner}: {route['name']}: {what} {least:.2f} .. {statistics.median(g[what] for g in got):.2f} .. {most:.2f}")
            low, high = {**said["always"], **route["keeps"]}.get(what, [None, None])
            fits = lambda lo, hi: (lo is None or least >= lo) and (hi is None or most <= hi)
            other = differs.pop((route["name"], what), None)
            where = f"FAIL walk routes: {runner}: {route['name']}: {what} ({WHAT[what]}) was {least:.2f} to {most:.2f}"
            if other and fits(low, high):
                bad += 1
                print(f"{where}, as everywhere: take it off the differences")
            elif not fits(*(other["keeps"] if other else (low, high))):
                bad += 1
                print(f"{where}, not within {other['keeps'] if other else [low, high]}")
    for route, what in differs:
        bad += 1
        print(f"FAIL walk routes: {runner}: {route}, {what} is among the differences and is no route or measure")
    print(f"walk routes: {runner}: {len(said['routes'])} routes, {len(walks)} walks, {bad} bad")
    return bad


def unity(show, library=None):
    project = os.path.join(HERE, "tests", "WalkRoutes")
    subprocess.run(["dotnet", "build", project, "-c", "Release", "--nologo", "-v", "q"], check=True, stdout=None if show else subprocess.DEVNULL)
    with tempfile.TemporaryDirectory() as d:
        way, trace = os.path.join(d, "routes.txt"), os.path.join(d, "trace.txt")
        plain(way)
        built = os.path.join(project, "bin", "Release", "net8.0")
        if library:
            shutil.copy(library, built)
        subprocess.run(["dotnet", os.path.join(built, "WalkRoutes.dll"), way, trace] + (["10", "core"] if library else []), check=True)
        bad = judge("Unity", trace, show)
        if library:
            bad += subprocess.run(["dotnet", os.path.join(built, "WalkRoutes.dll"), "cases", built]).returncode != 0
        return bad


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--show"]
    show = "--show" in sys.argv
    if args[:1] == ["--plain"] and len(args) == 2:
        plain(args[1])
    elif args == ["--unity"]:
        sys.exit(1 if unity(show) else 0)
    elif args[:1] == ["--unity"] and len(args) == 2:
        sys.exit(1 if unity(show, args[1]) else 0)
    elif len(args) == 2:
        sys.exit(1 if judge(args[0], args[1], show) else 0)
    else:
        sys.exit(__doc__)
