#!/bin/bash
# build/astra-gi-cyberpunk.zip, the release asset of "Astra in Cyberpunk 2077" (runners/redengine/cyberpunk/astra-gi.toml),
# staged in build/astra-gi-cyberpunk/ as the manifest lays it out:
#   game/      into the game (launcher 0.9.0's ${game_root}, so Astra 0.2.9): RED4ext's loader (bin/x64/winmm.dll) and
#              red4ext/RED4ext.dll, out of RED4ext's own release zip, our plugin, red4ext/plugins/AstraRED4/, and our
#              petting device, archive/pc/mod/astra_pet.archive (runners/redengine/cyberpunk/pet/, pinned in tools/pins.sh)
#   reshade/   into the profile: ReShade's Addon ReShade64.dll (tools/pins.sh) under the loader's name for it
#              (loader/loader_rules.h::kOurReShadeFile), our add-on beside it, astra-reshade/Shaders/ (her effect, this
#              game's hooks into it, ReShade.fxh) - what our RED4ext plugin loads on Astra's own start
#   astra/     Astra Link: the context's and the events' schemas, her skill for the game
#   packs/     into the companion's inbox: her pack for the game (runners/redengine/cyberpunk/animpack/), a content bundle
#              by tools/astrapack.py
#   LICENSES/
# Inputs, each checked: PLUGIN (default build/redengine/AstraRED4.dll, runners/redengine/cyberpunk/build-win.ps1);
# RED4EXT_ZIP (default build/cache/red4ext-<version>.zip, fetched from WopsS/RED4ext's release when absent), against
# tools/pins.sh; ADDON, RESHADE_DLL, RESHADE_FXH (tools/redengine-pack.sh). PYTHON (default python3) runs the packer,
# tools/gi-pack.py (on Windows' Git Bash python3 may be the Store stub: PYTHON=py). GI_REPO, GI_VERSION, GI_ID: the
# release's own [integration] repo, version and id (tools/gi-overrides.sh).
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/tools/redengine-pack.sh"
. "$HERE/tools/gi-overrides.sh"
OUT="$HERE/build/astra-gi-cyberpunk"
ZIP="$HERE/build/astra-gi-cyberpunk.zip"
CP="$HERE/runners/redengine/cyberpunk"
PLUGIN=${PLUGIN:-$HERE/build/redengine/AstraRED4.dll}
RED4EXT_ZIP=${RED4EXT_ZIP:-$CACHE/red4ext-$RED4EXT_VERSION.zip}
PYTHON=${PYTHON:-python3}

need "$PLUGIN" "run runners/redengine/cyberpunk/build-win.ps1, or set PLUGIN"
mkdir -p "$CACHE"
[ -f "$RED4EXT_ZIP" ] || curl -fsSL -o "$RED4EXT_ZIP" \
	"https://github.com/WopsS/RED4ext/releases/download/v$RED4EXT_VERSION/red4ext-$RED4EXT_VERSION.zip"
[ "$(sha "$RED4EXT_ZIP")" = "$RED4EXT_ZIP_SHA256" ] || { echo "$RED4EXT_ZIP is not RED4ext $RED4EXT_VERSION's release zip"; exit 1; }

rm -rf "$OUT"
mkdir -p "$OUT/game/red4ext/plugins/AstraRED4" "$OUT/game/archive/pc/mod" "$OUT/LICENSES"
# RED4ext's two files for the game and its licences, by name out of its zip (Git Bash may have no unzip)
"$PYTHON" -I - "$RED4EXT_ZIP" "$OUT" <<'PY'
import os, sys, zipfile
z, out = zipfile.ZipFile(sys.argv[1]), sys.argv[2]
for name, dest in (("bin/x64/winmm.dll", "game/bin/x64/winmm.dll"), ("red4ext/RED4ext.dll", "game/red4ext/RED4ext.dll"),
                   ("red4ext/LICENSE.txt", "LICENSES/RED4ext-MIT.txt"),
                   ("red4ext/THIRD_PARTY_LICENSES.txt", "LICENSES/RED4ext-THIRD_PARTY_LICENSES.txt")):
    os.makedirs(os.path.dirname(os.path.join(out, dest)), exist_ok=True)
    with open(os.path.join(out, dest), "wb") as f:
        f.write(z.read(name))
PY
[ "$(sha "$OUT/game/bin/x64/winmm.dll")" = "$RED4EXT_LOADER_SHA256" ] || { echo "RED4ext's winmm.dll is not the pinned one"; exit 1; }
[ "$(sha "$OUT/game/red4ext/RED4ext.dll")" = "$RED4EXT_DLL_SHA256" ] || { echo "RED4ext.dll is not the pinned one"; exit 1; }
cp "$PLUGIN" "$OUT/game/red4ext/plugins/AstraRED4/AstraRED4.dll"
[ "$(sha "$CP/pet/astra_pet.archive")" = "$PET_ARCHIVE_SHA256" ] || { echo "$CP/pet/astra_pet.archive is not the pinned build"; exit 1; }
cp "$CP/pet/astra_pet.archive" "$OUT/game/archive/pc/mod/astra_pet.archive"
reshade_stage "$OUT/reshade"
cp "$CP/AstraGame.fxh" "$OUT/reshade/astra-reshade/Shaders/AstraGame.fxh"
cp -r "$CP/astra" "$OUT/astra"
reshade_licenses "$OUT/LICENSES"
cp "$CP"/animpack/clips/*.LICENSE.txt "$OUT/LICENSES/" # what the clips in packs/glitch.astrapack are made from

gi_overrides "$CP/astra-gi.toml" "$HERE/build/astra-gi-cyberpunk.toml"
# her pack for the companion's inbox, claimed for the release's own integration id (a test release's GI_ID too)
"$PYTHON" -I "$HERE/tools/astrapack.py" "$CP/animpack" "$OUT/packs/glitch.astrapack" \
	--integration "$(sed -n 's/^id = "\(.*\)"/\1/p' "$MANIFEST" | head -1)"
staged_check "$CP/astra-gi.toml" "$MANIFEST" "$OUT"

rm -f "$ZIP"
"$PYTHON" "$HERE/tools/gi-pack.py" "$MANIFEST" "$OUT" "$ZIP"
echo "build/astra-gi-cyberpunk.zip  $(du -h "$ZIP" | cut -f1)  sha256 $(sha "$ZIP")"
