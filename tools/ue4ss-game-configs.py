#!/usr/bin/env python3
"""Stages UE4SS's own per-game data (RE-UE4SS's zCustomGameConfigs.zip, MIT) into a package's ue4ss/ folder.

    tools/ue4ss-game-configs.py <zCustomGameConfigs.zip> <our UE4SS-settings.ini> <staged ue4ss/ folder>

UE4SS makes `<its own folder>/<G>/` its working directory when G is the name of the game's install folder (the third
parent of the exe's folder: `<G>/<Project>/Binaries/Win64/`), and then reads UE4SS-settings.ini, VTableLayout.ini,
MemberVariableLayout.ini, UE4SS_Signatures/ and Mods/ from THERE, not from its own folder
(UE4SS/src/UE4SSProgram.cpp::setup_paths). Upstream ships one such folder per game whose engine was changed by its
developer (Borderlands 3's Gearbox UE 4.20, ...): the vtable and member layouts UE4SS cannot find on its own. So, per
upstream game folder - ALL of them:
  - every file is copied verbatim (VTableLayout.ini, MemberVariableLayout.ini, UE4SS_Signatures/*.lua, a variant's
    steam/ or gamepass/ subfolder, Readme.md), except
  - UE4SS-settings.ini, generated FULL, because the folder's file replaces ours whole: ours, with upstream's values
    taken for [EngineVersionOverride] and [Hooks] (every key upstream's file sets there) and for the [General] keys
    that are about finding the engine (TAKEN_GENERAL below); every other key is ours - [CrashDump] EnableDumping,
    bUseUObjectArrayCache = false, the console, the mods' folder... (a folder without one gets ours whole).
A game folder's UE4SS_Signatures/ is safe to ship to every game: UE4SS reads its signature overrides from its WORKING
directory only (UE4SSProgram.cpp: setup_lua_scan_overrides(m_working_directory, ...), the folder setup_paths picked by
the game's install-folder name), so it reaches that one game and no other. What would reach EVERY game is a
UE4SS_Signatures/ at the ROOT of ue4ss/ (the working directory of every game no folder matches): this tool refuses to
run on a ue4ss/ that has one.
Each game folder also gets a Mods/ of its own - AstraUE (with its enabled.txt), shared/ (UEHelpers, which AstraUE
requires) and a mods.txt that enables AstraUE alone - copied from the staged ue4ss/Mods/: in such a game that folder
is UE4SS's FIRST mods folder (UE4SSProgram.cpp::setup_mod_directory_path, `<working directory>/Mods`), the one
require() reads shared/ from (LuaMod.cpp: get_mods_directory()), so AstraUE loads there without UE4SS_MODS_PATHS -
which v0.3.0's loader never got to UE4SS (the shared UCRT's environment; loader/loader_rules.h::kChainModsDir).
UE4SS's example mods are not copied: only AstraUE and what it requires run there, as in our root Mods/ (whose mods.txt
has every example mod off). Prints the folders it staged.
"""
import shutil
import os
import re
import sys
import zipfile

SETTINGS = "UE4SS-settings.ini"
TAKEN_SECTIONS = ("EngineVersionOverride", "Hooks")
# what every game folder's Mods/ must hold (copied from the staged ue4ss/Mods/), and its own mod list: AstraUE alone
ASTRA_MODS = (("AstraUE", "Scripts", "main.lua"), ("AstraUE", "enabled.txt"), ("shared", "UEHelpers", "UEHelpers.lua"))
# (UE4SS's example mods are not in that folder): AstraUE alone (UE4SS's example mods are not in that folder)
MODS_TXT = "; Astra's UE4SS in this game's folder: AstraUE only.\r\nAstraUE : 1\r\n"
TAKEN_GENERAL = (
    "SecondsToScanBeforeGivingUp",
    "MaxScanAttemptsNormal",
    "MaxScanAttemptsModular",
    "DefaultExecuteInGameThreadMethod",
    "DefaultFNameToStringMethod",
    "DoEarlyScan",
    "UseCache",
)
# a folder name the launcher's path jail accepts (astra-game-launcher src/paths.rs::check_component)
BAD_NAME = re.compile(r'[<>:"|?*\\/\x00-\x1f\x7f]')


def parse_ini(text):
    """{section: {key: value}} of an ini as UE4SS writes them (`Key = value`, `;` comments)."""
    out, section = {}, None
    for line in text.splitlines():
        s = line.strip()
        if not s or s[0] in ";#":
            continue
        m = re.match(r"\[(.+)\]$", s)
        if m:
            section = m.group(1).strip()
            out.setdefault(section, {})
            continue
        if "=" in s and section is not None:
            k, v = s.split("=", 1)
            out[section][k.strip()] = v.split(";", 1)[0].strip()
    return out


def taken(theirs):
    """The (section, key) -> value pairs of upstream's file that replace ours."""
    t = {}
    for section in TAKEN_SECTIONS:
        for k, v in theirs.get(section, {}).items():
            t[(section, k)] = v
    for k in TAKEN_GENERAL:
        if k in theirs.get("General", {}):
            t[("General", k)] = theirs["General"][k]
    return t


def merge(ours_text, theirs_text):
    """Our settings file, line by line (its comments kept), with upstream's taken values in place; a taken key our
    file lacks is added at the end of its section (the section is added when we lack it)."""
    t = taken(parse_ini(theirs_text))
    lines = ours_text.splitlines()
    out, section, seen = [], None, set()
    sections_in_ours = []

    def flush_missing(sec):
        for (s, k), v in t.items():
            if s == sec and (s, k) not in seen:
                out.append("%s = %s" % (k, v))
                seen.add((s, k))

    for line in lines:
        s = line.strip()
        m = re.match(r"\[(.+)\]$", s)
        if m:
            if section is not None:
                # before the blank lines that end the previous section
                tail = []
                while out and not out[-1].strip():
                    tail.append(out.pop())
                flush_missing(section)
                out.extend(reversed(tail))
            section = m.group(1).strip()
            sections_in_ours.append(section)
            out.append(line)
            continue
        if section is not None and s and s[0] not in ";#" and "=" in s:
            k = s.split("=", 1)[0].strip()
            if (section, k) in t:
                indent = line[: len(line) - len(line.lstrip())]
                out.append("%s%s = %s" % (indent, k, t[(section, k)]))
                seen.add((section, k))
                continue
        out.append(line)
    if section is not None:
        flush_missing(section)
    for sec in dict.fromkeys(s for s, _ in t):
        if sec not in sections_in_ours:
            out.append("")
            out.append("[%s]" % sec)
            flush_missing(sec)
    nl = "\r\n" if "\r\n" in ours_text else "\n"  # ours' own line ends (upstream's file is CRLF)
    return nl.join(out) + nl


def astra_mods_ok(game_dir):
    """A staged game folder's Mods/: AstraUE + shared/ present, its mods.txt ours, and nothing else in it."""
    mods = os.path.join(game_dir, "Mods")
    if not all(os.path.isfile(os.path.join(mods, *n)) for n in ASTRA_MODS) or not os.path.isfile(os.path.join(mods, "mods.txt")):
        return False
    with open(os.path.join(mods, "mods.txt"), encoding="utf-8", newline="") as f:
        return f.read() == MODS_TXT and sorted(os.listdir(mods)) == ["AstraUE", "mods.txt", "shared"]


def main(zip_path, ours_path, ue4ss_dir):
    with open(ours_path, encoding="utf-8-sig", newline="") as f:
        ours_text = f.read()
    z = zipfile.ZipFile(zip_path)
    games = {}
    for i in z.infolist():
        name = i.filename
        if name.startswith("/") or ".." in name.split("/") or "\\" in name or (i.external_attr >> 16) & 0o170000 == 0o120000:
            sys.exit("unsafe entry in %s: %s" % (zip_path, name))
        parts = [p for p in name.split("/") if p]
        if len(parts) < 2:
            continue  # a top-level file (Readme.md) or a folder entry
        games.setdefault(parts[0], []).append((parts[1:], i))
    if os.path.exists(os.path.join(ue4ss_dir, "UE4SS_Signatures")):
        sys.exit("%s/UE4SS_Signatures exists: a signature override there replaces UE4SS's own scan in EVERY game "
                 "(the shared runner must never carry one; game-signatures/README.md)" % ue4ss_dir)
    taken_names = {e.lower() for e in os.listdir(ue4ss_dir)}
    staged = []
    for game in sorted(games):
        entries = [(p, i) for p, i in games[game] if not i.is_dir()]
        for p, _ in [([game], None)] + entries:
            for c in p:
                if BAD_NAME.search(c) or c.endswith((".", " ")) or c != c.strip():
                    sys.exit("upstream's %r/%s: a name the launcher refuses" % (game, "/".join(p)))
        if game.lower() in taken_names:
            sys.exit("upstream's game folder %r collides with %s/%s" % (game, ue4ss_dir, game))
        if any(p[0].lower() == "mods" for p, _ in entries):
            sys.exit("upstream's game folder %r has a Mods/ of its own: ours would replace it" % game)
        staged.append((game, entries))
    our_mods = os.path.join(ue4ss_dir, "Mods")
    for need in ASTRA_MODS:
        if not os.path.isfile(os.path.join(our_mods, *need)):
            sys.exit("%s has no %s: stage UE4SS and AstraUE into it first (tools/package-unreal.sh)" % (our_mods, "/".join(need)))
    # every folder judged before any is written: a refusal above leaves the staged tree as it was
    for game, entries in staged:
        out = os.path.join(ue4ss_dir, game)
        os.makedirs(out)
        theirs = ""
        for p, i in entries:
            if p == [SETTINGS]:
                theirs = z.read(i).decode("utf-8-sig", errors="replace")
                continue
            dst = os.path.join(out, *p)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, "wb") as o:
                o.write(z.read(i))
        with open(os.path.join(out, SETTINGS), "w", encoding="utf-8", newline="") as o:
            o.write(merge(ours_text, theirs))
        mods = os.path.join(out, "Mods")
        shutil.copytree(os.path.join(our_mods, "AstraUE"), os.path.join(mods, "AstraUE"))
        shutil.copytree(os.path.join(our_mods, "shared"), os.path.join(mods, "shared"))
        with open(os.path.join(mods, "mods.txt"), "w", encoding="utf-8", newline="") as o:
            o.write(MODS_TXT)
    print("ue4ss game configs: %d staged: %s" % (len(staged), ", ".join(g for g, _ in staged)))


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
