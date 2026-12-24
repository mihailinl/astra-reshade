#!/usr/bin/env python3
"""The add-on's Astra Link against a stand-in daemon (tools/link-mock.py): tests/gamelink_driver.cpp - the real
src/gamelink.cpp, its thread and the WebSocket client - run with ASTRA_LINK_FILE naming the mock's link file, then both
sides read. Checks the handshake the daemon demands, that the first hello spends the file's token, that a dropped
session resumes (never spending the token again) and hears the context again, the rates, quiet, a call for a tool
the provider does not run answered unknown_tool and one it runs answered with its data, `world{alone:true}` in every
session, and that `end` stops it for good.

    py tests/gamelink_mock_test.py <gamelink_driver.exe> [<scratch dir>]

The driver is a Windows program: run this on Windows, or under Wine with WINE=wine set.
"""
import asyncio
import importlib.util
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("link_mock", os.path.join(HERE, "..", "tools", "link-mock.py"))
link_mock = importlib.util.module_from_spec(spec)
spec.loader.exec_module(link_mock)

fails = 0
checks = 0


def expect(ok, what):
    global fails, checks
    checks += 1
    if not ok:
        fails += 1
        print("FAIL: " + what)


async def run(driver, scratch):
    link_file = os.path.join(scratch, "profile", "link", "astra-link.json")
    granted = {"tools": ["game_0123abcd_money"], "triggers": [], "events": ["session_started", "player_hurt", "player_died"],
               "context": True, "skill": False, "speaks": True, "acts": True}
    d = link_mock.MockDaemon(link_file, "astra.cyberpunk2077", granted, os.path.join(scratch, "mock.jsonl"))
    await d.start()
    env = dict(os.environ, ASTRA_LINK_FILE=link_file)
    cmd = ([os.environ["WINE"]] if os.environ.get("WINE") else []) + [driver, "12"]
    proc = await asyncio.create_subprocess_exec(*cmd, env=env, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT)
    # the script: a call at 3 s and one for its tool at 3.5 s, a dropped connection at 5 s (the client resumes), the
    # end at 9 s. All from its first session on: under Wine the program itself may take seconds to start.
    for _ in range(600):
        if d.live_conn is not None:
            break
        await asyncio.sleep(0.1)
    await asyncio.sleep(3)
    await d.call_live()
    await asyncio.sleep(0.5)
    await d.call_live("game_0123abcd_money", {"currency": "eddies"})
    await asyncio.sleep(1.5)
    await d.drop_live()
    await asyncio.sleep(4)
    await d.end_live("game_exited")
    out, _ = await asyncio.wait_for(proc.communicate(), 30)
    await d.stop()
    return d, out.decode("utf-8", "replace").splitlines(), proc.returncode


def main():
    driver = sys.argv[1]
    scratch = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="gamelink-")
    os.makedirs(scratch, exist_ok=True)
    d, out, rc = asyncio.run(run(driver, scratch))
    with open(os.path.join(scratch, "driver.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(out))
    r = d.records
    got = [x for x in r if x["kind"] == "got"]
    sent = [x for x in r if x["kind"] == "sent"]
    hellos = [x for x in got if x["msg"].get("t") == "hello"]
    welcomes = [x for x in sent if x["msg"].get("t") == "welcome"]

    expect(rc == 0, "the driver ran to its end")
    expect(not [x for x in r if x["kind"] == "handshake_refused"], "every handshake passes the daemon's checks (path, Host, no Origin, subprotocol)")
    hs = [x for x in r if x["kind"] == "handshake"]
    expect(hs and all(h["headers"].get("sec-websocket-protocol") == "astra-link.1" for h in hs), "the subprotocol astra-link.1 is offered")
    expect(len(hellos) >= 2, "a hello, then another after the drop")
    if hellos:
        h0 = hellos[0]["msg"]
        expect(h0.get("token") == d.token and "resume" not in h0, "the first hello spends the file's token")
        expect(h0.get("integration") == "astra.cyberpunk2077" and h0.get("v") == 1 and h0.get("client") == "astra-reshade",
               "the hello names the integration, v 1 and the client")
    if len(hellos) >= 2 and welcomes:
        h1 = hellos[1]["msg"]
        expect("token" not in h1 and h1.get("resume") == welcomes[0]["msg"]["resume"], "after the drop it resumes with the welcome's resume")
    expect(len(welcomes) == 2, "two sessions: the first and the resumed one")

    def on(conn, t):
        return [x["msg"] for x in got if x["conn"] == conn and x["msg"].get("t") == t]

    c1 = hellos[0]["conn"] if hellos else -1
    c2 = hellos[1]["conn"] if len(hellos) > 1 else -1
    ctx1 = on(c1, "context")
    expect(ctx1 and ctx1[0]["data"] == {"district": "watson", "hour": 21, "combat": False},
           "the context handed over before the session goes once it is live")
    expect(any(c["data"].get("district") == "kabuki" for c in ctx1), "a new context goes")
    expect(on(c2, "context") and on(c2, "context")[0]["data"].get("district") == "kabuki", "the resumed session hears the newest context again")
    ev = on(c1, "event")
    expect(any(e["name"] == "session_started" and e["data"] == {} for e in ev), "session_started goes, data {}")
    hurts = [e for e in ev if e["name"] == "player_hurt"]
    expect(1 <= len(hurts) <= 5, f"a burst of 12 is cut under the rate ({len(hurts)} went)")
    q = on(c1, "quiet")
    expect([m["on"] for m in q][:2] == [True, False], "quiet on, then off")
    errors = [x["msg"]["code"] for x in sent if x["msg"].get("t") == "error"]
    expect(not errors, f"the mock refused nothing (rates, sizes, grants kept): {errors}")
    calls = [x["msg"] for x in sent if x["msg"].get("t") == "call"]
    results = [x["msg"] for x in got if x["msg"].get("t") == "result"]
    expect(calls and results and results[0] == {"t": "result", "id": calls[0]["id"], "ok": False, "error": "unknown_tool"},
           "a call for a tool the provider does not run is answered unknown_tool with its id")
    expect(len(calls) == 2 and len(results) == 2 and results[1] == {"t": "result", "id": calls[1]["id"], "ok": True, "data": {"eddies": 1234}},
           "a call for its tool is taken on the game's thread and answered with its data")
    expect(any(l == 'call money {"currency":"eddies"}' for l in out), "the provider got the tool's declared name and its args")
    expect(on(c1, "world") == [{"t": "world", "alone": True}] and on(c2, "world") == [{"t": "world", "alone": True}],
           "alone, said before any session, goes once in each session (a resumed one takes the player as not alone)")
    end_at = next((x["at"] for x in sent if x["msg"].get("t") == "end"), None)
    expect(end_at is not None and not [x for x in hellos if x["at"] > end_at], "after end, no hello again")
    states = [l for l in out if l.startswith("state ")]
    expect(states and states[-1].startswith("state 0") and any(s.startswith("state 2") for s in states), "the state went live, and off at the end")
    expect(any("Astra ended the session (game_exited)" in l for l in out), "the end and its reason are logged")
    print(f"gamelink_mock: {checks} checks, {'FAILED' if fails else 'ok'} (scratch {scratch})")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
