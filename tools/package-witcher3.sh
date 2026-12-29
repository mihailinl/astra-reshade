#!/bin/bash
# build/astra-gi-witcher3.zip, the release asset of "Astra in The Witcher 3" (runners/redengine/witcher3/astra-gi.toml),
# staged in build/astra-gi-witcher3/ as the manifest lays it out:
#   game/      into the game (launcher 0.9.0's ${game_root}, so Astra 0.2.9): bin/x64_dx12/dsound.dll, the loader, and
#              mods/modAstra/, the script mod
#   reshade/   into the profile: ReShade's Addon ReShade64.dll (tools/pins.sh) under the loaders' name for it
#              (loader/loader_rules.h::kOurReShadeFile), our add-on and the provider (AstraW3.addon64) beside it,
#              astra-reshade/Shaders/ (her effect, this game's hooks into it, ReShade.fxh) - what the loader loads
#              on Astra's own start
#   astra/     Astra Link: the context's and the events' schemas, her skill for the game
#   LICENSES/
# Inputs, each checked: LOADER and PROVIDER (default build/redengine/dsound.dll and AstraW3.addon64,
# runners/redengine/witcher3/build-win.ps1); ADDON, RESHADE_DLL, RESHADE_FXH (tools/redengine-pack.sh). PYTHON (default
# python3) runs the packer, tools/gi-pack.py (on Windows' Git Bash python3 may be the Store stub: PYTHON=py). GI_REPO,
# GI_VERSION, GI_ID: the release's own [integration] repo, version and id (tools/gi-overrides.sh).
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/tools/redengine-pack.sh"
. "$HERE/tools/gi-overrides.sh"
OUT="$HERE/build/astra-gi-witcher3"
ZIP="$HERE/build/astra-gi-witcher3.zip"
W3="$HERE/runners/redengine/witcher3"
LOADER=${LOADER:-$HERE/build/redengine/dsound.dll}
PROVIDER=${PROVIDER:-$HERE/build/redengine/AstraW3.addon64}
PYTHON=${PYTHON:-python3}

need "$LOADER" "run runners/redengine/witcher3/build-win.ps1, or set LOADER"
need "$PROVIDER" "run runners/redengine/witcher3/build-win.ps1, or set PROVIDER"

rm -rf "$OUT"
mkdir -p "$OUT/game/bin/x64_dx12" "$OUT/game/mods" "$OUT/LICENSES"
cp "$LOADER" "$OUT/game/bin/x64_dx12/dsound.dll"
cp -r "$W3/mod/modAstra" "$OUT/game/mods/modAstra"
reshade_stage "$OUT/reshade"
cp "$W3/AstraGame.fxh" "$OUT/reshade/astra-reshade/Shaders/AstraGame.fxh"
cp "$PROVIDER" "$OUT/reshade/AstraW3.addon64"
cp -r "$W3/astra" "$OUT/astra"
reshade_licenses "$OUT/LICENSES"

gi_overrides "$W3/astra-gi.toml" "$HERE/build/astra-gi-witcher3.toml"
staged_check "$W3/astra-gi.toml" "$MANIFEST" "$OUT"

rm -f "$ZIP"
"$PYTHON" "$HERE/tools/gi-pack.py" "$MANIFEST" "$OUT" "$ZIP"
echo "build/astra-gi-witcher3.zip  $(du -h "$ZIP" | cut -f1)  sha256 $(sha "$ZIP")"
