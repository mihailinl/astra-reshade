#!/usr/bin/env python3
"""tools/ue4ss-game-configs.py on a made-up zCustomGameConfigs.zip (each rule once), and - when the pinned upstream
zip is in build/cache - on the real one: Borderlands 3's merged settings and its layout file.

    tests/game_configs_test.py <repo root>
"""
import hashlib
import importlib.util
import io
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

sys.dont_write_bytecode = True  # importing the tool must not leave tools/__pycache__ behind

HERE = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOL = os.path.join(HERE, "tools", "ue4ss-game-configs.py")
spec = importlib.util.spec_from_file_location("gc", TOOL)
gc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gc)
checks = failed = 0


def check(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL game configs: " + what)


OURS = """[Overrides]
ModsFolderPath =

[General]
; a comment that stays
UseCache = 1
SecondsToScanBeforeGivingUp = 120
bUseUObjectArrayCache = false
DoEarlyScan = 0
DefaultExecuteInGameThreadMethod = EngineTick

[EngineVersionOverride]
MajorVersion = 
MinorVersion = 

[Hooks]
HookAActorTick = 1
HookEngineTick = 1
FExecVTableOffsetInLocalPlayer = 0x28

[CrashDump]
EnableDumping = 1
FullMemoryDump = 0
"""
THEIRS = """[General]
UseCache = 0
SecondsToScanBeforeGivingUp = 30
MaxScanAttemptsNormal = 60
bUseUObjectArrayCache = true
DefaultExecuteInGameThreadMethod = ProcessEvent ; a comment
EnableHotReloadSystem = 1

[EngineVersionOverride]
MajorVersion = 4
MinorVersion = 20
PointerHash =

[Hooks]
HookAActorTick = 0
FExecVTableOffsetInLocalPlayer = 0x30

[CrashDump]
EnableDumping = 0

[Debug]
ConsoleEnabled = 1
"""

with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as t:
    zp = os.path.join(t, "z.zip")
    with zipfile.ZipFile(zp, "w") as z:
        z.writestr("Readme.md", "x")
        z.writestr("Forked Game/UE4SS-settings.ini", THEIRS)
        z.writestr("Forked Game/VTableLayout.ini", "[UObject]\nFoo\n")
        z.writestr("Forked Game/Readme.md", "not copied")
        z.writestr("Layout Only/MemberVariableLayout.ini", "[UStruct]\nSuperStruct = 0x40\n")
        z.writestr("Signed/UE4SS-settings.ini", THEIRS)
        z.writestr("Signed/UE4SS_Signatures/GUObjectArray.lua", "x")
        z.writestr("Variants/steam/UE4SS-settings.ini", THEIRS)
        z.writestr("Empty/Readme.md", "x")
        z.writestr("Mods/VTableLayout.ini", "collides")
    ours = os.path.join(t, "UE4SS-settings.ini")
    open(ours, "w").write(OURS)
    ue = os.path.join(t, "ue4ss")
    os.makedirs(os.path.join(ue, "Mods"))
    r = subprocess.run([sys.executable, TOOL, zp, ours, ue], capture_output=True, text=True)
    check(r.returncode != 0 and "collides" in (r.stderr + r.stdout), "a game folder named like one of ours (Mods) stops the build")
    check(os.listdir(ue) == ["Mods"], "...and stages nothing: %s" % os.listdir(ue))
    # again without the colliding folder
    zp2 = os.path.join(t, "z2.zip")
    with zipfile.ZipFile(zp) as src, zipfile.ZipFile(zp2, "w") as dst:
        for i in src.infolist():
            if not i.filename.startswith("Mods/"):
                dst.writestr(i, src.read(i))
    r = subprocess.run([sys.executable, TOOL, zp2, ours, ue], capture_output=True, text=True)
    check(r.returncode == 0, "the tool runs: " + r.stderr)
    out = r.stdout
    check("skipped Signed (carries UE4SS_Signatures" in out, "a folder with UE4SS_Signatures is skipped and said: " + out)
    check("skipped Variants (variant subfolders)" in out, "a folder with variant subfolders is skipped and said")
    check("skipped Empty (nothing UE4SS reads)" in out, "a folder with nothing UE4SS reads is skipped")
    check(sorted(os.listdir(ue)) == ["Forked Game", "Layout Only", "Mods"], "only the usable folders are staged: %s" % os.listdir(ue))
    f = os.path.join(ue, "Forked Game")
    check(sorted(os.listdir(f)) == ["UE4SS-settings.ini", "VTableLayout.ini"], "layout copied, Readme not: %s" % os.listdir(f))
    check(open(os.path.join(f, "VTableLayout.ini")).read() == "[UObject]\nFoo\n", "the layout file is verbatim")
    text = open(os.path.join(f, "UE4SS-settings.ini")).read()
    m = gc.parse_ini(text)
    check(m["EngineVersionOverride"]["MajorVersion"] == "4" and m["EngineVersionOverride"]["MinorVersion"] == "20", "theirs: engine version")
    check("PointerHash" in m["EngineVersionOverride"], "theirs: a key we lack is added to its section")
    check(m["Hooks"]["HookAActorTick"] == "0" and m["Hooks"]["FExecVTableOffsetInLocalPlayer"] == "0x30", "theirs: [Hooks]")
    check(m["Hooks"]["HookEngineTick"] == "1", "ours: a [Hooks] key theirs does not set")
    check(m["General"]["UseCache"] == "0" and m["General"]["SecondsToScanBeforeGivingUp"] == "30", "theirs: UseCache, scan seconds")
    check(m["General"]["MaxScanAttemptsNormal"] == "60", "theirs: scan attempts, added")
    check(m["General"]["DefaultExecuteInGameThreadMethod"] == "ProcessEvent", "theirs: ExecuteInGameThread (its comment dropped)")
    check(m["General"]["bUseUObjectArrayCache"] == "false", "ours: bUseUObjectArrayCache stays false")
    check("EnableHotReloadSystem" not in m["General"], "ours: a [General] key not on the list is not taken")
    check(m["CrashDump"]["EnableDumping"] == "1", "ours: crash dumps stay on")
    check("Debug" not in m, "ours: a section not on the list is not taken")
    check("; a comment that stays" in text, "our comments are kept")
    check(text.index("MaxScanAttemptsNormal") < text.index("[EngineVersionOverride]"), "an added key lands in its own section")
    lo = open(os.path.join(ue, "Layout Only", "UE4SS-settings.ini")).read()
    check(gc.parse_ini(lo) == gc.parse_ini(OURS), "a folder without settings gets ours whole")

# the real upstream data, when tools/package-unreal.sh has it cached
real = os.path.join(HERE, "build", "cache", "zCustomGameConfigs.zip")
staged = os.path.join(HERE, "build", "astra-gi", "ue4ss")
if os.path.isfile(real) and os.path.isdir(os.path.join(staged, "Borderlands 3")):
    z = zipfile.ZipFile(real)
    bl3 = os.path.join(staged, "Borderlands 3")
    check(open(os.path.join(bl3, "VTableLayout.ini"), "rb").read() == z.read("Borderlands 3/VTableLayout.ini"), "BL3: upstream's VTableLayout.ini verbatim")
    m = gc.parse_ini(open(os.path.join(bl3, "UE4SS-settings.ini")).read())
    ours = gc.parse_ini(open(os.path.join(staged, "UE4SS-settings.ini")).read())
    check(m["EngineVersionOverride"]["MajorVersion"] == "4" and m["EngineVersionOverride"]["MinorVersion"] == "20", "BL3: UE 4.20")
    check(m["CrashDump"]["EnableDumping"] == "1" and m["General"]["bUseUObjectArrayCache"] == "false", "BL3: our crash dump and array cache")
    check(m["Debug"] == ours["Debug"] and m["Overrides"] == ours["Overrides"], "BL3: our [Debug] and [Overrides]")
    check(not os.path.exists(os.path.join(staged, "Satisfactory")), "Satisfactory (UE4SS_Signatures) is not staged")
    print("game configs: checked the real upstream data too")
print("game configs: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
