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
        z.writestr("Forked Game/Readme.md", "copied too")
        z.writestr("Layout Only/MemberVariableLayout.ini", "[UStruct]\nSuperStruct = 0x40\n")
        z.writestr("Signed/UE4SS-settings.ini", THEIRS)
        z.writestr("Signed/UE4SS_Signatures/GUObjectArray.lua", "x")
        z.writestr("Variants/steam/UE4SS-settings.ini", THEIRS)
        z.writestr("Empty/Readme.md", "x")
        z.writestr("Mods/VTableLayout.ini", "collides")
    ours = os.path.join(t, "UE4SS-settings.ini")
    open(ours, "w").write(OURS)
    ue = os.path.join(t, "ue4ss")

    def stage_our_mods(root, astra=True):
        """The staged ue4ss/Mods/ the tool copies from: AstraUE, shared/UEHelpers, and an example mod it must not copy."""
        m = os.path.join(root, "Mods")
        for rel, text in ((("AstraUE", "Scripts", "main.lua"), "astra"), (("AstraUE", "enabled.txt"), ""),
                          (("shared", "UEHelpers", "UEHelpers.lua"), "helpers"), (("Keybinds", "Scripts", "main.lua"), "k"),
                          (("mods.txt",), "Keybinds : 1\r\n")):
            if rel[0] == "AstraUE" and not astra:
                continue
            os.makedirs(os.path.join(m, *rel[:-1]), exist_ok=True)
            open(os.path.join(m, *rel), "w").write(text)
    stage_our_mods(ue)
    r = subprocess.run([sys.executable, TOOL, zp, ours, ue], capture_output=True, text=True)
    check(r.returncode != 0 and "collides" in (r.stderr + r.stdout), "a game folder named like one of ours (Mods) stops the build")
    check(os.listdir(ue) == ["Mods"], "...and stages nothing: %s" % os.listdir(ue))
    # a staged ue4ss/ without AstraUE in its Mods/: refused, nothing staged
    zp_ok = os.path.join(t, "z-ok.zip")
    with zipfile.ZipFile(zp_ok, "w") as z:
        z.writestr("Forked Game/VTableLayout.ini", "x")
    ue_na = os.path.join(t, "ue4ss-no-astra")
    stage_our_mods(ue_na, astra=False)
    r = subprocess.run([sys.executable, TOOL, zp_ok, ours, ue_na], capture_output=True, text=True)
    check(r.returncode != 0 and "AstraUE" in (r.stderr + r.stdout) and os.listdir(ue_na) == ["Mods"],
          "a staged ue4ss/ without Mods/AstraUE stops the build and stages nothing")
    # an upstream game folder with a Mods/ of its own: refused (ours would replace it)
    zp_m = os.path.join(t, "z-mods.zip")
    with zipfile.ZipFile(zp_m, "w") as z:
        z.writestr("Modded Game/Mods/Theirs/Scripts/main.lua", "x")
    ue_m = os.path.join(t, "ue4ss-mods")
    stage_our_mods(ue_m)
    r = subprocess.run([sys.executable, TOOL, zp_m, ours, ue_m], capture_output=True, text=True)
    check(r.returncode != 0 and "Mods/ of its own" in (r.stderr + r.stdout) and os.listdir(ue_m) == ["Mods"],
          "an upstream game folder with its own Mods/ stops the build")
    # again without the colliding folder
    zp2 = os.path.join(t, "z2.zip")
    with zipfile.ZipFile(zp) as src, zipfile.ZipFile(zp2, "w") as dst:
        for i in src.infolist():
            if not i.filename.startswith("Mods/"):
                dst.writestr(i, src.read(i))
    r = subprocess.run([sys.executable, TOOL, zp2, ours, ue], capture_output=True, text=True)
    check(r.returncode == 0, "the tool runs: " + r.stderr)
    out = r.stdout
    check("5 staged" in out, "every upstream folder is staged and counted: " + out)
    check(sorted(os.listdir(ue)) == ["Empty", "Forked Game", "Layout Only", "Mods", "Signed", "Variants"], "all staged: %s" % os.listdir(ue))
    check(open(os.path.join(ue, "Signed", "UE4SS_Signatures", "GUObjectArray.lua")).read() == "x",
          "a game folder's UE4SS_Signatures is staged verbatim (UE4SS reads it from that game's working dir only)")
    check(gc.parse_ini(open(os.path.join(ue, "Signed", "UE4SS-settings.ini")).read())["CrashDump"]["EnableDumping"] == "1",
          "...with our settings merge")
    check(open(os.path.join(ue, "Variants", "steam", "UE4SS-settings.ini")).read() == THEIRS, "a variant subfolder is verbatim")
    check(gc.parse_ini(open(os.path.join(ue, "Variants", "UE4SS-settings.ini")).read()) == gc.parse_ini(OURS),
          "...and the folder itself gets ours whole")
    f = os.path.join(ue, "Forked Game")
    check(sorted(os.listdir(f)) == ["Mods", "Readme.md", "UE4SS-settings.ini", "VTableLayout.ini"], "every file copied: %s" % os.listdir(f))
    for g in ("Empty", "Forked Game", "Layout Only", "Signed", "Variants"):
        check(gc.astra_mods_ok(os.path.join(ue, g)), "%s/Mods: AstraUE + shared/UEHelpers + a mods.txt enabling AstraUE alone" % g)
    check(open(os.path.join(ue, "Signed", "Mods", "AstraUE", "Scripts", "main.lua")).read() == "astra"
          and open(os.path.join(ue, "Signed", "Mods", "shared", "UEHelpers", "UEHelpers.lua")).read() == "helpers",
          "...copied from the staged ue4ss/Mods/")
    check(not os.path.exists(os.path.join(ue, "Signed", "Mods", "Keybinds")), "...and no example mod of UE4SS's with them")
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

    # a ROOT-level UE4SS_Signatures in ue4ss/ would replace the scan in every game: refused, nothing staged
    ue2 = os.path.join(t, "ue4ss-root-sig")
    os.makedirs(os.path.join(ue2, "UE4SS_Signatures"))
    r = subprocess.run([sys.executable, TOOL, zp2, ours, ue2], capture_output=True, text=True)
    check(r.returncode != 0 and "EVERY game" in (r.stderr + r.stdout), "a root-level ue4ss/UE4SS_Signatures stops the build")
    check(os.listdir(ue2) == ["UE4SS_Signatures"], "...and stages nothing")
    # a name the launcher refuses stops the build
    zp3 = os.path.join(t, "z3.zip")
    with zipfile.ZipFile(zp3, "w") as z:
        z.writestr("Bad: Name/VTableLayout.ini", "x")
    ue3 = os.path.join(t, "ue4ss-bad")
    os.makedirs(ue3)
    r = subprocess.run([sys.executable, TOOL, zp3, ours, ue3], capture_output=True, text=True)
    check(r.returncode != 0 and os.listdir(ue3) == [], "a folder name the launcher refuses stops the build")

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
    names = {n.split("/")[0] for n in z.namelist() if "/" in n}
    check(all(os.path.isdir(os.path.join(staged, n)) for n in names), "every upstream folder is staged (%d)" % len(names))
    sat = os.path.join(staged, "Satisfactory", "UE4SS_Signatures")
    check(os.path.isdir(sat) and all(open(os.path.join(sat, f), "rb").read() == z.read("Satisfactory/UE4SS_Signatures/" + f)
                                    for f in os.listdir(sat)), "Satisfactory's UE4SS_Signatures, verbatim")
    check(not os.path.exists(os.path.join(staged, "UE4SS_Signatures")), "no root-level UE4SS_Signatures in the runner")
    for pkg in ("astra-gi", "astra-gi-gta3"):
        root = os.path.join(HERE, "build", pkg, "ue4ss")
        if os.path.isdir(root):
            bad = [g for g in sorted(names) if not gc.astra_mods_ok(os.path.join(root, g))]
            check(not bad, "%s: every staged game folder (%d) holds AstraUE + shared/ + its mods.txt: missing in %s" % (pkg, len(names), bad))
            bl3_astra = os.path.join(root, "Borderlands 3", "Mods", "AstraUE", "Scripts", "main.lua")
            check(os.path.isfile(bl3_astra) and open(bl3_astra, "rb").read() ==
                  open(os.path.join(HERE, "runners", "unreal", "AstraUE", "Scripts", "main.lua"), "rb").read(),
                  "%s: a game folder's AstraUE is runners/unreal/AstraUE's" % pkg)
    print("game configs: checked the real upstream data too")
# our root mod list (runners/unreal/ue4ss-overlay): AstraUE is the ONE mod on - UE4SS's examples, Keybinds included
# (Ctrl+J dumps every object, Ctrl+H writes an SDK into the game's folder), are off, in mods.txt and mods.json alike
import json
ov = os.path.join(HERE, "runners", "unreal", "ue4ss-overlay", "Mods")
on = []
for line in open(os.path.join(ov, "mods.txt"), encoding="utf-8-sig").read().splitlines():
    if ";" in line or len(line) <= 4:
        continue  # UE4SS's own parse: a line with ';' or of 4 characters or fewer is skipped
    name, _, value = line.replace(" ", "").partition(":")
    if value.startswith("1"):
        on.append(name)
check(on == ["AstraUE"], "our mods.txt enables AstraUE alone: %s" % on)
on_json = [m["mod_name"] for m in json.load(open(os.path.join(ov, "mods.json"))) if m["mod_enabled"]]
check(on_json == ["AstraUE"], "our mods.json enables AstraUE alone: %s" % on_json)
print("game configs: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
