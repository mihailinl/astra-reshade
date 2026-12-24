#!/bin/bash
# Builds the Unreal runner's release assets from the SAME staged build:
#   build/astra-gi.zip       astra-gi.toml ("any Unreal game") + every file it names
#   build/astra-gi-gta3.zip  astra-gi-gta3.toml ("GTA III - The Definitive Edition", exe-pinned) + its own
#                            extra UE4SS_Signatures override (game-signatures/README.md explains why it is a
#                            SEPARATE, exe-pinned package and not a file in the shared runner's ue4ss-overlay/)
# from: our build (./build.sh -> build/astra.addon64, build/generic_depth.addon64 and build/dwmapi.dll, the game folder's loader), shaders/,
# runners/unreal/ (AstraUE, the UE4SS mod list, the manifests); UE4SS (downloaded, digest-checked), ReShade's Addon
# build (tools/fetch-reshade.sh) and ReShade.fxh (the submodule's fetch_deps.sh), both digest-checked here. Fills each manifest's @sha256:<path>@ with
# our files' digests. The staged layout is the manifest's: dwmapi.dll (the only game file), ue4ss/ and reshade/ (both
# into the profile). No ReShade.ini: the add-on sets what her effect needs (src/config_rules.h), and sits beside
# our ReShade in reshade/, ReShade's base path, where ReShade looks for add-ons by default.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
TP="$HERE/extern/minecraft-in-death-stranding/third_party"
CACHE="$HERE/build/cache"
OUT="$HERE/build/astra-gi"
# RE-UE4SS's experimental line (UE 5.6-5.8). experimental-latest is a ROLLING tag: its asset is replaced at every
# upstream commit, so its URL died with the next one: the pinned zip (MIT, digest below) is mirrored as an asset of our
# own v0.2.1 release, and fetched from there.
UE4SS_URL=${UE4SS_URL:-https://github.com/mihailinl/astra-reshade/releases/download/v0.2.1/UE4SS_v3.0.1-1164-g5e627997.zip}
UE4SS_SHA256=3c72142a383e25e9f9553ac9e4d5677aa572e98cb369cac57200efb2e381e603
# UE4SS's own per-game data (vtable/member layouts of games whose engine was changed: Borderlands 3, ...), the
# zCustomGameConfigs.zip asset of RE-UE4SS's experimental-latest (MIT; 2026-10-29, beside 3.0.1-1185). experimental-latest
# is a ROLLING tag, so the pinned zip (digest below) is mirrored as an asset of our own v0.2.1 release, same as UE4SS_URL above.
CGC_URL=${CGC_URL:-https://github.com/mihailinl/astra-reshade/releases/download/v0.2.1/zCustomGameConfigs.zip}
CGC_SHA256=edb6445506c75a3b0c20c039eca41820e8a3aaa07a4559b519fe66020352b111
# ReShade's Addon build and ReShade.fxh: RESHADE_VERSION, RESHADE_DLL_SHA256, RESHADE_FXH_SHA256
. "$HERE/tools/pins.sh"

sha() { sha256sum "$1" | cut -d' ' -f1; }
need() { [ -f "$1" ] || { echo "missing $1 ($2)"; exit 1; }; }
need "$HERE/build/astra.addon64" "run ./build.sh"
need "$HERE/build/generic_depth.addon64" "run ./build.sh"
need "$HERE/build/dwmapi.dll" "run ./build.sh"
need "$TP/reshade-$RESHADE_VERSION-addon/ReShade64.dll" "run tools/fetch-reshade.sh"
need "$TP/shaders/ReShade.fxh" "run extern/minecraft-in-death-stranding/tools/fetch_deps.sh"
[ "$(sha "$TP/reshade-$RESHADE_VERSION-addon/ReShade64.dll")" = "$RESHADE_DLL_SHA256" ] || { echo "ReShade64.dll is not $RESHADE_VERSION Addon's"; exit 1; }
[ "$(sha "$TP/shaders/ReShade.fxh")" = "$RESHADE_FXH_SHA256" ] || { echo "ReShade.fxh is not the pinned one (reshade-shaders slim fd00221)"; exit 1; }

mkdir -p "$CACHE"
zip_file="$CACHE/$(basename "$UE4SS_URL")"
[ -f "$zip_file" ] || curl -fsSL -o "$zip_file" "$UE4SS_URL" || { echo "UE4SS download failed (rotated? set UE4SS_URL to a mirror)"; exit 1; }
[ "$(sha "$zip_file")" = "$UE4SS_SHA256" ] || { echo "UE4SS zip digest mismatch"; exit 1; }
cgc_zip="$CACHE/zCustomGameConfigs.zip"
[ -f "$cgc_zip" ] || curl -fsSL -o "$cgc_zip" "$CGC_URL" || { echo "zCustomGameConfigs download failed (rotated? set CGC_URL to a mirror)"; exit 1; }
[ "$(sha "$cgc_zip")" = "$CGC_SHA256" ] || { echo "zCustomGameConfigs.zip digest mismatch (upstream rolled it? set CGC_URL to our mirror)"; exit 1; }

rm -rf "$OUT"
mkdir -p "$OUT/reshade/astra-reshade/Shaders" "$OUT/LICENSES"
python3 - "$zip_file" "$OUT" <<'PY'
import sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
for i in z.infolist():
    if i.filename.startswith("/") or ".." in i.filename.split("/") or (i.external_attr >> 16) & 0o170000 == 0o120000:
        sys.exit("unsafe entry in the UE4SS zip: " + i.filename)
z.extractall(sys.argv[2])
PY
cp -r "$HERE/runners/unreal/ue4ss-overlay/." "$OUT/ue4ss/"
cp -r "$HERE/runners/unreal/AstraUE" "$OUT/ue4ss/Mods/AstraUE"
# ...and AstraUE ALONE (its enabled.txt with it) in the folder the loader's chain mode adds to a UE4SS of the player's
# own (loader/loader_rules.h::kChainModsDir, which says why it holds nothing else)
CHAIN_DIR=$(sed -n 's/.*kChainModsDir = L"\(.*\)";.*/\1/p' "$HERE/loader/loader_rules.h")
[ -n "$CHAIN_DIR" ] || { echo "package-unreal: no kChainModsDir in loader/loader_rules.h"; exit 1; }
mkdir -p "$OUT/ue4ss/$CHAIN_DIR"
cp -r "$HERE/runners/unreal/AstraUE" "$OUT/ue4ss/$CHAIN_DIR/AstraUE"
[ -f "$OUT/ue4ss/$CHAIN_DIR/AstraUE/enabled.txt" ] || { echo "package-unreal: AstraUE has no enabled.txt"; exit 1; }
# upstream's per-game folders beside UE4SS.dll, all of them verbatim, each with a full UE4SS-settings.ini made from
# ours (the tool's header says what is taken from theirs, and why a folder's UE4SS_Signatures reaches that game only);
# it refuses a ue4ss/ with a root-level UE4SS_Signatures, which would reach every game
python3 "$HERE/tools/ue4ss-game-configs.py" "$cgc_zip" "$OUT/ue4ss/UE4SS-settings.ini" "$OUT/ue4ss"
cp "$HERE/build/dwmapi.dll" "$OUT/dwmapi.dll"
# under the loader's name for it (loader/loader_rules.h::kOurReShadeFile says why it starts with "d3d")
RS_NAME=$(sed -n 's/.*kOurReShadeFile = L"\(.*\)";.*/\1/p' "$HERE/loader/loader_rules.h")
[ -n "$RS_NAME" ] || { echo "no kOurReShadeFile in loader/loader_rules.h"; exit 1; }
cp "$TP/reshade-$RESHADE_VERSION-addon/ReShade64.dll" "$OUT/reshade/$RS_NAME"
cp "$HERE/build/astra.addon64" "$OUT/reshade/astra.addon64"
# our build of ReShade's generic depth, which the loader has ReShade run in place of its own (generic-depth/README.md)
cp "$HERE/build/generic_depth.addon64" "$OUT/reshade/generic_depth.addon64"
cp "$HERE/shaders/AstraPassthrough.fx" "$HERE/shaders/AstraGame.fxh" "$TP/shaders/ReShade.fxh" "$OUT/reshade/astra-reshade/Shaders/"
cp "$HERE/LICENSE" "$OUT/LICENSES/astra-reshade-MIT.txt"
cp "$OUT/ue4ss/LICENSE" "$OUT/LICENSES/RE-UE4SS-MIT.txt"
# the WebSocket client and the fault guard compiled into astra.addon64 come from this MIT repository (and its own lineage)
cp "$HERE/extern/minecraft-in-death-stranding/LICENSE" "$OUT/LICENSES/minecraft-in-death-stranding-MIT.txt"
cp "$HERE/extern/minecraft-in-death-stranding/mc/LICENSE.universal-modder" "$OUT/LICENSES/universal-modder-MIT.txt"
[ -f "$CACHE/ReShade-LICENSE.md" ] || curl -fsSL -o "$CACHE/ReShade-LICENSE.md" https://raw.githubusercontent.com/crosire/reshade/v$RESHADE_VERSION/LICENSE.md
# ReShade64.dll's, and our changed build of its generic depth's (the same text: generic-depth/LICENSE.md)
cp "$CACHE/ReShade-LICENSE.md" "$OUT/LICENSES/ReShade-BSD-3-Clause.md"
cp "$HERE/generic-depth/LICENSE.md" "$OUT/LICENSES/generic_depth.addon64-BSD-3-Clause.md"

# the manifest: our digests in, every file it names staged and matching what it pins; then the zip (reproducible)
rm -f "$HERE/build/astra-gi.zip"
python3 "$HERE/tools/gi-pack.py" "$HERE/runners/unreal/astra-gi.toml" "$OUT" "$HERE/build/astra-gi.zip"
echo "build/astra-gi.zip  $(du -h "$HERE/build/astra-gi.zip" | cut -f1)"

# the GTA III DE package: a COPY of the same staged tree, plus its own signature override in ue4ss/UE4SS_Signatures/
# (UE4SS's override folder beside UE4SS.dll) - never added to $OUT itself, so the generic runner's zip never carries
# a byte keyed to one game's exe.
OUT_GTA3="$HERE/build/astra-gi-gta3"
rm -rf "$OUT_GTA3"
cp -r "$OUT" "$OUT_GTA3"
mkdir -p "$OUT_GTA3/ue4ss/UE4SS_Signatures"
cp "$HERE/runners/unreal/game-signatures/GTA3-DefinitiveEdition/UE4SS_Signatures/"*.lua "$OUT_GTA3/ue4ss/UE4SS_Signatures/"
rm -f "$HERE/build/astra-gi-gta3.zip"
python3 "$HERE/tools/gi-pack.py" "$HERE/runners/unreal/astra-gi-gta3.toml" "$OUT_GTA3" "$HERE/build/astra-gi-gta3.zip"
echo "build/astra-gi-gta3.zip  $(du -h "$HERE/build/astra-gi-gta3.zip" | cut -f1)"
