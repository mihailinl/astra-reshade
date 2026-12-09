#!/bin/bash
# build/astra-gi-witcher3.zip, the release asset of "Astra in The Witcher 3" (runners/redengine/witcher3/astra-gi.toml),
# staged in build/astra-gi-witcher3/ as the manifest lays it out:
#   astra/     Astra Link: the context's and the events' schemas, her skill for the game
#   LICENSES/
# The game folder's files (the modAstra script mod, ReShade as dxgi.dll, astra.addon64, AstraW3.addon64) are not in it
# yet: the manifest's header says what the launcher owes; they are installed by hand.
# PYTHON (default python3) runs the packer, tools/gi-pack.py (on Windows' Git Bash python3 may be the Store stub:
# PYTHON=py). GI_REPO, GI_VERSION, GI_ID: the release's own [integration] repo, version and id (tools/gi-overrides.sh).
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/tools/gi-overrides.sh"
OUT="$HERE/build/astra-gi-witcher3"
ZIP="$HERE/build/astra-gi-witcher3.zip"
W3="$HERE/runners/redengine/witcher3"
PYTHON=${PYTHON:-python3}

sha() { sha256sum "$1" | cut -d' ' -f1; }
need() { [ -f "$1" ] || { echo "missing $1 ($2)"; exit 1; }; }

rm -rf "$OUT"
mkdir -p "$OUT/LICENSES" "$HERE/build"
cp -r "$W3/astra" "$OUT/astra"
cp "$HERE/LICENSE" "$OUT/LICENSES/astra-reshade-MIT.txt"

gi_overrides "$W3/astra-gi.toml" "$HERE/build/astra-gi-witcher3.toml"

# every file [integration.link] names must be in the zip (the install refuses link-invalid otherwise)
for f in $(sed -n 's/^\(context\|skill\|data\|params\|result\) *= *"\(.*\)".*/\2/p' "$MANIFEST"); do
	need "$OUT/$f" "named by [integration.link]"
done

rm -f "$ZIP"
"$PYTHON" "$HERE/tools/gi-pack.py" "$MANIFEST" "$OUT" "$ZIP"
echo "build/astra-gi-witcher3.zip  $(du -h "$ZIP" | cut -f1)  sha256 $(sha "$ZIP")"
