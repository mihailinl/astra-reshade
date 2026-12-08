#!/bin/bash
# build/astra-gi-cyberpunk.zip, the release asset of "Astra in Cyberpunk 2077" (runners/redengine/cyberpunk/astra-gi.toml),
# staged in build/astra-gi-cyberpunk/ as the manifest lays it out:
#   reshade/   into the profile: ReShade 6.8.0 Addon's ReShade64.dll under the loader's name for it
#              (loader/loader_rules.h::kOurReShadeFile), our add-on beside it, astra-reshade/Shaders/ (her effect, the
#              foundation's empty game hooks, ReShade.fxh) - what our RED4ext plugin loads on Astra's own start
#   astra/     Astra Link: the context's and the events' schemas, her skill for the game
#   LICENSES/
# The game folder's files (RED4ext, AstraRED4.dll) are not in it yet: the manifest's header says what the launcher owes.
# Inputs, each checked: ADDON (default build/astra.addon64, ./build.sh), RESHADE_DLL and RESHADE_FXH (default the
# submodule's third_party, its tools/fetch_deps.sh), both against tools/pins.sh. PYTHON (default python3) runs the
# packer, tools/gi-pack.py (on Windows' Git Bash python3 may be the Store stub: PYTHON=py). GI_REPO (a GitHub URL):
# the [integration] repo the zip's manifest names, when the release goes to another repository than the code's - the
# catalogue refuses an entry whose manifest names another repo than its release's (claim-mismatch). GI_VERSION: the
# [integration] version it names instead (a test release's own, "0.1.0-test.1": a tag names its version byte for byte).
# GI_ID: the [integration] id instead, for a release outside Astra's own repositories: the catalogue refuses a community
# release whose id has Astra's reserved "astra." prefix (reserved-id).
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/tools/pins.sh"
TP="$HERE/extern/minecraft-in-death-stranding/third_party"
CACHE="$HERE/build/cache"
OUT="$HERE/build/astra-gi-cyberpunk"
ZIP="$HERE/build/astra-gi-cyberpunk.zip"
CP="$HERE/runners/redengine/cyberpunk"
ADDON=${ADDON:-$HERE/build/astra.addon64}
RESHADE_DLL=${RESHADE_DLL:-$TP/reshade-6.8.0-addon/ReShade64.dll}
RESHADE_FXH=${RESHADE_FXH:-$TP/shaders/ReShade.fxh}
PYTHON=${PYTHON:-python3}
MANIFEST="$CP/astra-gi.toml"

sha() { sha256sum "$1" | cut -d' ' -f1; }
need() { [ -f "$1" ] || { echo "missing $1 ($2)"; exit 1; }; }
need "$ADDON" "run ./build.sh, or set ADDON"
need "$RESHADE_DLL" "run extern/minecraft-in-death-stranding/tools/fetch_deps.sh, or set RESHADE_DLL"
need "$RESHADE_FXH" "run extern/minecraft-in-death-stranding/tools/fetch_deps.sh, or set RESHADE_FXH"
[ "$(sha "$RESHADE_DLL")" = "$RESHADE_DLL_SHA256" ] || { echo "$RESHADE_DLL is not 6.8.0 Addon's ReShade64.dll"; exit 1; }
[ "$(sha "$RESHADE_FXH")" = "$RESHADE_FXH_SHA256" ] || { echo "$RESHADE_FXH is not the pinned ReShade.fxh (reshade-shaders slim fd00221)"; exit 1; }
RS_NAME=$(sed -n 's/.*kOurReShadeFile = L"\(.*\)";.*/\1/p' "$HERE/loader/loader_rules.h")
[ -n "$RS_NAME" ] || { echo "no kOurReShadeFile in loader/loader_rules.h"; exit 1; }

rm -rf "$OUT"
mkdir -p "$OUT/reshade/astra-reshade/Shaders" "$OUT/LICENSES" "$CACHE"
cp "$RESHADE_DLL" "$OUT/reshade/$RS_NAME"
cp "$ADDON" "$OUT/reshade/astra.addon64"
cp "$HERE/shaders/AstraPassthrough.fx" "$HERE/shaders/AstraGame.fxh" "$RESHADE_FXH" "$OUT/reshade/astra-reshade/Shaders/"
cp -r "$CP/astra" "$OUT/astra"
cp "$HERE/LICENSE" "$OUT/LICENSES/astra-reshade-MIT.txt"
# the WebSocket client and the fault guard compiled into astra.addon64 come from this MIT repository (and its own lineage)
cp "$HERE/extern/minecraft-in-death-stranding/LICENSE" "$OUT/LICENSES/minecraft-in-death-stranding-MIT.txt"
cp "$HERE/extern/minecraft-in-death-stranding/mc/LICENSE.universal-modder" "$OUT/LICENSES/universal-modder-MIT.txt"
[ -f "$CACHE/ReShade-LICENSE.md" ] || curl -fsSL -o "$CACHE/ReShade-LICENSE.md" https://raw.githubusercontent.com/crosire/reshade/v6.8.0/LICENSE.md
cp "$CACHE/ReShade-LICENSE.md" "$OUT/LICENSES/ReShade-BSD-3-Clause.md"

if [ -n "$GI_REPO$GI_VERSION$GI_ID" ]; then
	MANIFEST="$HERE/build/astra-gi-cyberpunk.toml"
	cp "$CP/astra-gi.toml" "$MANIFEST"
fi
if [ -n "$GI_REPO" ]; then
	case "$GI_REPO" in https://github.com/*/*) ;; *) echo "GI_REPO is not a GitHub repository URL: $GI_REPO"; exit 1 ;; esac
	sed -i "0,/^repo = \".*\"/s||repo = \"$GI_REPO\"|" "$MANIFEST"
	grep -q "^repo = \"$GI_REPO\"" "$MANIFEST" || { echo "the manifest has no [integration] repo line to set"; exit 1; }
fi
if [ -n "$GI_VERSION" ]; then
	case "$GI_VERSION" in *[!0-9A-Za-z.+-]*) echo "GI_VERSION is not a version: $GI_VERSION"; exit 1 ;; esac
	sed -i "0,/^version = \".*\"/s||version = \"$GI_VERSION\"|" "$MANIFEST"
	grep -q "^version = \"$GI_VERSION\"" "$MANIFEST" || { echo "the manifest has no [integration] version line to set"; exit 1; }
fi
if [ -n "$GI_ID" ]; then
	case "$GI_ID" in astra.*) echo "GI_ID $GI_ID: the astra. prefix is Astra's own (a community release is refused reserved-id)"; exit 1 ;; *[!0-9a-z._-]*) echo "GI_ID is not an id: $GI_ID"; exit 1 ;; esac
	sed -i "0,/^id = \".*\"/s||id = \"$GI_ID\"|" "$MANIFEST"
	grep -q "^id = \"$GI_ID\"" "$MANIFEST" || { echo "the manifest has no [integration] id line to set"; exit 1; }
fi

# every file [integration.link] names must be in the zip (the install refuses link-invalid otherwise)
for f in $(sed -n 's/^\(context\|skill\|data\|params\|result\) *= *"\(.*\)".*/\2/p' "$MANIFEST"); do
	need "$OUT/$f" "named by [integration.link]"
done

rm -f "$ZIP"
"$PYTHON" "$HERE/tools/gi-pack.py" "$MANIFEST" "$OUT" "$ZIP"
echo "build/astra-gi-cyberpunk.zip  $(du -h "$ZIP" | cut -f1)  sha256 $(sha "$ZIP")"
