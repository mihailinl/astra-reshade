"""astrapack.py - a game pack's folder as the .astrapack Astra's launcher hands the companion (`${astra_pack_inbox}`).

    py -I tools/astrapack.py <pack folder> <out.astrapack> --integration <id>

The archive is a CONTENT BUNDLE, the only .astrapack the launcher and the catalogue take (astra-game-launcher
src/content/bundle.rs, after AstraPlugins' ingest-v1.md section 3): the pack's files at the archive's root in byte order,
then `astrachar.json` LAST, listing every one of them with its digest and size - the shape the companion's own export
writes (astra-companion src/config/animpack/ops/archive.rs::export; its golden: the launcher's
tests/goldens/astraplugins/testdata/games/content/releases/bundle-animset-wave/packs/wave.astrapack).

What travels, as the export carries it: `animpack.toml` and the files its rows name (`file = "clips/..."`). A content
file in the folder that no row names is refused, and so is a row whose file is not there; a note beside a clip (its
`.LICENSE.txt`) stays in the repository.

--integration: the release's own [integration] id. The companion holds an inbox archive to the integration whose folder
it is found in (`uid = "<id>/<tail>"`, `owner = "integration:<id>"`, `games = ["<id>"]`), so a test release under
another id (tools/gi-overrides.sh, GI_ID) rewrites those three lines in the archive's copy; the folder's own pack is
never written.

The bytes are the same on every run and every machine: fixed times and attributes, a picture or a model Stored (as the
catalogue's ingest requires), the rest Deflated.
"""
import argparse
import hashlib
import json
import os
import re
import sys
import zipfile

PACK_FILE = "animpack.toml"
MANIFEST = "astrachar.json"
# what the launcher calls content-typed by extension (src/content.rs::is_content_typed)
CONTENT_EXTS = (".astrapack", ".astrachar", ".vrma", ".glb", ".vrm", ".gltf", ".fbx",
                ".png", ".jpg", ".jpeg", ".webp", ".gif", ".ogg", ".wav", ".mp3", ".flac")
STORED_EXTS = (".vrma", ".glb", ".vrm", ".fbx", ".png", ".jpg", ".jpeg", ".webp", ".gif", ".ogg", ".mp3", ".flac")
ID = re.compile(r"^[a-z0-9._-]{1,64}$")
ROW_FILE = re.compile(r'^\s*file\s*=\s*"(clips/[^"#]+)"', re.M)


def fail(msg):
    print(f"astrapack.py: {msg}", file=sys.stderr)
    sys.exit(1)


def claim(text, key, value, integration):
    """`key = value` in the [animpack] table, set to the integration's own claim."""
    pat = re.compile(rf'^({key}\s*=\s*).*$', re.M)
    if len(pat.findall(text)) != 1:
        fail(f"{PACK_FILE} has not exactly one `{key} =` line to set for {integration}")
    return pat.sub(lambda m: m.group(1) + value, text, count=1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("pack")
    ap.add_argument("out")
    ap.add_argument("--integration", required=True)
    a = ap.parse_args()
    integration = a.integration
    if not ID.match(integration) or integration.startswith("."):
        fail(f"--integration {integration!r} is not an id the companion reads as an inbox folder")

    with open(os.path.join(a.pack, PACK_FILE), encoding="utf-8") as f:
        text = f.read()
    m = re.search(r'^uid\s*=\s*"([^"/]+)/([^"]+)"', text, re.M)
    if not m:
        fail(f'{PACK_FILE} has no `uid = "<integration>/<tail>"`')
    tail = m.group(2)
    text = claim(text, "uid", f'"{integration}/{tail}"', integration)
    text = claim(text, "owner", f'"integration:{integration}"', integration)
    text = claim(text, "games", f'["{integration}"]', integration)
    toml = text.encode("utf-8")

    named = sorted(set(ROW_FILE.findall(text)))
    on_disk = []
    for root, _, files in os.walk(a.pack):
        for n in files:
            rel = os.path.relpath(os.path.join(root, n), a.pack).replace(os.sep, "/")
            if rel != PACK_FILE and rel.lower().endswith(CONTENT_EXTS):
                on_disk.append(rel)
    missing = [r for r in named if r not in on_disk]
    if missing:
        fail(f"rows name files the folder does not hold: {', '.join(missing)}")
    stray = [r for r in on_disk if r not in named]
    if stray:
        fail(f"content files no row names (they would not travel): {', '.join(sorted(stray))}")

    entries = [(PACK_FILE, toml)] + [(r, open(os.path.join(a.pack, r), "rb").read()) for r in named]
    entries.sort(key=lambda e: e[0].encode("utf-8"))
    files = {rel: {"sha256": "sha256:" + hashlib.sha256(b).hexdigest(), "size": len(b)} for rel, b in entries}
    name_m = re.search(r'^name\s*=\s*"([^"]*)"', text, re.M)
    kind_m = re.search(r'^kind\s*=\s*"([^"]*)"', text, re.M)
    if not kind_m or kind_m.group(1) != "vrm":
        fail("only a 3D pack (`kind = \"vrm\"`) is packed here: the bundle's `kind` of a 2D one is not written")
    manifest = {
        "accessories": [],
        "body": None,
        "builtins": {},
        "character": {"dir": "", "id": f"{integration}-{tail}", "name": name_m.group(1) if name_m else tail},
        "excluded": [],
        "files": files,
        "format": "astra.animpack",
        "format_version": 1,
        "generator": "astra-reshade tools/astrapack.py",
        "kind": "vrm",
        "needs": [],
        "packs": [],
        "schema": 5,
    }
    entries.append((MANIFEST, (json.dumps(manifest, indent=1, sort_keys=True) + "\n").encode("utf-8")))

    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    tmp = a.out + ".part"
    with zipfile.ZipFile(tmp, "w") as z:
        for rel, b in entries:
            zi = zipfile.ZipInfo(rel, date_time=(1980, 1, 1, 0, 0, 0))
            zi.create_system = 0
            zi.external_attr = 0
            zi.compress_type = zipfile.ZIP_STORED if rel.lower().endswith(STORED_EXTS) else zipfile.ZIP_DEFLATED
            z.writestr(zi, b, compresslevel=9 if zi.compress_type == zipfile.ZIP_DEFLATED else None)
    os.replace(tmp, a.out)
    total = sum(len(b) for _, b in entries)
    print(f"{a.out}: {len(entries)} entries ({', '.join(r for r, _ in entries)}), {total} bytes, "
          f"uid {integration}/{tail}")


if __name__ == "__main__":
    main()
