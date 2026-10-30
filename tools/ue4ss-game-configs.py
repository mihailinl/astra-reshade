#!/usr/bin/env python3
"""Stages UE4SS's own per-game data (RE-UE4SS's zCustomGameConfigs.zip, MIT) into a package's ue4ss/ folder.

    tools/ue4ss-game-configs.py <zCustomGameConfigs.zip> <our UE4SS-settings.ini> <staged ue4ss/ folder>

UE4SS makes `<its own folder>/<G>/` its working directory when G is the name of the game's install folder (the third
parent of the exe's folder: `<G>/<Project>/Binaries/Win64/`), and then reads UE4SS-settings.ini, VTableLayout.ini,
MemberVariableLayout.ini, UE4SS_Signatures/ and Mods/ from THERE, not from its own folder
(UE4SS/src/UE4SSProgram.cpp::setup_paths). Upstream ships one such folder per game whose engine was changed by its
developer (Borderlands 3's Gearbox UE 4.20, ...): the vtable and member layouts UE4SS cannot find on its own. So, per
upstream game folder:
  - its layout files (VTableLayout.ini, MemberVariableLayout.ini) are copied verbatim;
  - a FULL UE4SS-settings.ini is generated, because the folder's file replaces ours whole: ours, with upstream's
    values taken for [EngineVersionOverride] and [Hooks] (every key upstream's file sets there) and for the [General]
    keys that are about finding the engine (TAKEN_GENERAL below); every other key is ours - [CrashDump]
    EnableDumping, bUseUObjectArrayCache = false, the console, the mods' folder...;
  - a folder carrying UE4SS_Signatures/ is SKIPPED (a Lua signature override REPLACES UE4SS's own scan for that
    symbol; game-signatures/README.md), and so is one with variant subfolders (steam/, gamepass/) or nothing we use.
Our Mods/ is not copied in: the loader gives UE4SS our profile's Mods/ as UE4SS_MODS_PATHS (loader/dwmapi_proxy.cpp).
Prints what it staged and what it skipped, and why.
"""
import os
import re
import sys
import zipfile

LAYOUT_FILES = ("VTableLayout.ini", "MemberVariableLayout.ini")
SETTINGS = "UE4SS-settings.ini"
TAKEN_SECTIONS = ("EngineVersionOverride", "Hooks")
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
    taken_names = {e.lower() for e in os.listdir(ue4ss_dir)}
    staged, skipped = [], []
    for game in sorted(games):
        entries = games[game]
        rels = ["/".join(p) for p, i in entries if not i.is_dir()]
        if any("UE4SS_Signatures" in r.split("/") for r in rels):
            skipped.append((game, "carries UE4SS_Signatures (replaces UE4SS's own scan)"))
            continue
        if any(len(p) > 1 for p, i in entries if not i.is_dir()):
            skipped.append((game, "variant subfolders"))
            continue
        files = {p[0]: i for p, i in entries if not i.is_dir()}
        if not any(f in files for f in LAYOUT_FILES + (SETTINGS,)):
            skipped.append((game, "nothing UE4SS reads"))
            continue
        if BAD_NAME.search(game) or game.endswith((".", " ")) or game != game.strip():
            skipped.append((game, "a folder name the launcher refuses"))
            continue
        if game.lower() in taken_names:
            sys.exit("upstream's game folder %r collides with %s/%s" % (game, ue4ss_dir, game))
        staged.append((game, files))
    # every folder judged before any is written: a refusal above leaves the staged tree as it was
    for game, files in staged:
        out = os.path.join(ue4ss_dir, game)
        os.makedirs(out)
        for f in LAYOUT_FILES:
            if f in files:
                with open(os.path.join(out, f), "wb") as o:
                    o.write(z.read(files[f]))
        theirs = z.read(files[SETTINGS]).decode("utf-8-sig", errors="replace") if SETTINGS in files else ""
        with open(os.path.join(out, SETTINGS), "w", encoding="utf-8", newline="") as o:
            o.write(merge(ours_text, theirs))
    print("ue4ss game configs: %d staged: %s" % (len(staged), ", ".join(g for g, _ in staged)))
    for game, why in skipped:
        print("ue4ss game configs: skipped %s (%s)" % (game, why))


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
