# redengine-pack.sh - sourced by the REDengine packers (tools/package-cyberpunk.sh, tools/package-witcher3.sh) after
# they set HERE: the steps both take alike.
#   reshade_stage <dir>          <dir>/$OUR_RESHADE: ReShade's Addon ReShade64.dll under the name the in-game
#                                loaders load it by; <dir>/astra.addon64, our add-on; <dir>/generic_depth.addon64, our build of
#                                ReShade's generic depth; <dir>/astra-reshade/Shaders/: her effect, the foundation's empty game hooks, ReShade.fxh
#   reshade_licenses <dir>       ours, the WebSocket client's and the fault guard's lineage, ReShade's and its generic depth's
#   staged_check <manifest> <copy> <out>  every file [integration.link] names is staged (the install refuses
#                                link-invalid otherwise), and every file staged below <out>/game/ is a [[game_files]]
#                                entry's `from` (tools/gi-pack.py checks the other way: every entry's file is staged);
#                                when <copy>, the manifest that ships (tools/gi-overrides.sh), places no game files,
#                                <out>/game/ is dropped from the zip
# Inputs, each checked: ADDON and GENERIC_DEPTH (default build/astra.addon64, build/generic_depth.addon64, ./build.sh), RESHADE_DLL and RESHADE_FXH (default the
# submodule's third_party: tools/fetch-reshade.sh, its tools/fetch_deps.sh), both against tools/pins.sh.
. "$HERE/tools/pins.sh"
TP="$HERE/extern/minecraft-in-death-stranding/third_party"
CACHE="$HERE/build/cache"
ADDON=${ADDON:-$HERE/build/astra.addon64}
GENERIC_DEPTH=${GENERIC_DEPTH:-$HERE/build/generic_depth.addon64}
RESHADE_DLL=${RESHADE_DLL:-$TP/reshade-$RESHADE_VERSION-addon/ReShade64.dll}
RESHADE_FXH=${RESHADE_FXH:-$TP/shaders/ReShade.fxh}

sha() { sha256sum "$1" | cut -d' ' -f1; }
need() { [ -f "$1" ] || { echo "missing $1 ($2)"; exit 1; }; }
# our ReShade's file name in the profile, as the in-game loaders spell it (loader/loader_rules.h::kOurReShadeFile)
OUR_RESHADE=$(sed -n 's/.*kOurReShadeFile = L"\(.*\)";.*/\1/p' "$HERE/loader/loader_rules.h")
[ -n "$OUR_RESHADE" ] || { echo "no kOurReShadeFile in loader/loader_rules.h"; exit 1; }

reshade_stage() {
	need "$ADDON" "run ./build.sh, or set ADDON"
	need "$GENERIC_DEPTH" "run ./build.sh, or set GENERIC_DEPTH"
	need "$RESHADE_DLL" "run tools/fetch-reshade.sh, or set RESHADE_DLL"
	need "$RESHADE_FXH" "run extern/minecraft-in-death-stranding/tools/fetch_deps.sh, or set RESHADE_FXH"
	[ "$(sha "$RESHADE_DLL")" = "$RESHADE_DLL_SHA256" ] || { echo "$RESHADE_DLL is not $RESHADE_VERSION Addon's ReShade64.dll"; exit 1; }
	[ "$(sha "$RESHADE_FXH")" = "$RESHADE_FXH_SHA256" ] || { echo "$RESHADE_FXH is not the pinned ReShade.fxh (reshade-shaders slim fd00221)"; exit 1; }
	mkdir -p "$1/astra-reshade/Shaders"
	cp "$RESHADE_DLL" "$1/$OUR_RESHADE"
	cp "$ADDON" "$1/astra.addon64"
	cp "$GENERIC_DEPTH" "$1/generic_depth.addon64"
	cp "$HERE/shaders/AstraPassthrough.fx" "$HERE/shaders/AstraGame.fxh" "$RESHADE_FXH" "$1/astra-reshade/Shaders/"
}

reshade_licenses() {
	mkdir -p "$1" "$CACHE"
	cp "$HERE/LICENSE" "$1/astra-reshade-MIT.txt"
	# the WebSocket client and the fault guard compiled into astra.addon64 come from this MIT repository (and its own lineage)
	cp "$HERE/extern/minecraft-in-death-stranding/LICENSE" "$1/minecraft-in-death-stranding-MIT.txt"
	cp "$HERE/extern/minecraft-in-death-stranding/mc/LICENSE.universal-modder" "$1/universal-modder-MIT.txt"
	[ -f "$CACHE/ReShade-LICENSE.md" ] || curl -fsSL -o "$CACHE/ReShade-LICENSE.md" https://raw.githubusercontent.com/crosire/reshade/v$RESHADE_VERSION/LICENSE.md
	cp "$CACHE/ReShade-LICENSE.md" "$1/ReShade-BSD-3-Clause.md"
	cp "$HERE/generic-depth/LICENSE.md" "$1/generic_depth.addon64-BSD-3-Clause.md"
}

staged_check() {
	local f
	for f in $(sed -n 's/^\(context\|skill\|data\|params\|result\) *= *"\(.*\)".*/\2/p' "$1"); do
		need "$3/$f" "named by [integration.link]"
	done
	[ -d "$3/game" ] || return 0
	for f in $(cd "$3" && find game -type f | sort); do
		grep -q "^from = \"$f\"" "$1" || { echo "$f is staged but no [[game_files]] entry places it"; exit 1; }
	done
	grep -q '^\[\[game_files\]\]' "$2" || rm -rf "$3/game"
}
