#!/bin/bash
# The new package through the launcher players ALREADY have (astra-game-launcher 0.3.1, 9aa7874 - it refuses any
# manifest key it does not know, src/manifest.rs TOP_KEYS / LAUNCH_KEYS), on a fake Unreal game under Proton:
#   1. inspect + plan + install build/astra-gi.zip (and build/astra-gi-gta3.zip's manifest through inspect): the game
#      folder ends with ONLY dwmapi.dll beside the exe, ReShade/the add-on/the shaders/UE4SS in the profile, and the
#      Proton override is dwmapi alone;
#   2. the update players will make: v0.2.1 (the stable release: UE4SS's proxy + ReShade as dxgi.dll + the add-on
#      and shaders beside the exe), then this package over it - the game folder ends with only OUR dwmapi.dll, and
#      the dxgi override 0.2.1 set is gone;
#   3. uninstall: the game folder and user.reg are back to what they were before 0.2.1.
#   LAUNCHER=<astra-game-launcher binary>   (default: /mnt/data/cargo-target/reshade-proxy/release/astra-game-launcher;
#       build it from astra-game-launcher 9aa7874: cargo build --locked --release --bin astra-game-launcher)
#   V021_ZIP=<astra-gi.zip of v0.2.1>       (default: build/cache/astra-gi-v0.2.1.zip, fetched and digest-checked)
#   NEW_ZIP= / NEW_GTA3_ZIP=               the packages under test (default: build/astra-gi.zip, build/astra-gi-gta3.zip)
# Without the launcher binary it says so and passes. Touches only build/oldlaunchertest/.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
L=${LAUNCHER:-/mnt/data/cargo-target/reshade-proxy/release/astra-game-launcher}
[ -x "$L" ] || { echo "oldlaunchertest: no launcher at $L, skipped"; exit 0; }
V021_SHA256=e89fcd792fe53816dd47bf6f7cafd436cd59b1c766d6dba5aeb853ac1a1c4eea
V021=${V021_ZIP:-$HERE/build/cache/astra-gi-v0.2.1.zip}
if [ ! -f "$V021" ]; then
	mkdir -p "$(dirname "$V021")"
	curl -fsSL -o "$V021" https://github.com/mihailinl/astra-reshade/releases/download/v0.2.1/astra-gi.zip
fi
sha() { sha256sum "$1" | cut -d' ' -f1; }
[ "$(sha "$V021")" = "$V021_SHA256" ] || { echo "oldlaunchertest: $V021 is not v0.2.1's astra-gi.zip"; exit 1; }
NEW=${NEW_ZIP:-$HERE/build/astra-gi.zip}
NEW_GTA3=${NEW_GTA3_ZIP:-$HERE/build/astra-gi-gta3.zip}
[ -f "$NEW" ] && [ -f "$NEW_GTA3" ] || { echo "oldlaunchertest: run tools/package-unreal.sh first"; exit 1; }
echo "oldlaunchertest: $("$L" version)"

T="$HERE/build/oldlaunchertest"
fail=0
pass() { echo "oldlaunchertest: ok   $1"; }
bad() { echo "oldlaunchertest: FAIL $1"; fail=1; }
REG_HEAD=$'WINE REGISTRY Version 2\n;; All keys relative to \\\\User\\\\S-1-5-21-0-0-0-1000\n\n#arch=win64\n'
EXE_REL="Proj/Binaries/Win64/Proj-Win64-Shipping.exe"
fresh() {
	rm -rf "$T" && mkdir -p "$T/game/Proj/Binaries/Win64" "$T/game/Proj/Content/Paks" "$T/pfx"
	printf 'pak' > "$T/game/Proj/Content/Paks/Proj-Windows.pak"
	cp "$HERE/build/dwmapi.dll" "$T/game/$EXE_REL" # any PE: the launcher reads the exe's machine type, never runs it
	printf '%s' "$REG_HEAD" > "$T/pfx/user.reg"
	cp "$T/pfx/user.reg" "$T/user.reg.before"
	(cd "$T/game" && find . -type f | sort) > "$T/game.before"
}
L_GAME=(--game "$T/game" --exe "$EXE_REL" --platform linux-proton --proton-prefix "$T/pfx" --profile "$T/profile")
install() { "$L" install "$1" --sha256 "$(sha "$1")" "${L_GAME[@]}" --yes --accept-vac-unchecked --json > "$T/install.json"; }
# a Play as far as the launcher goes without starting Steam: its config writes and the Proton overrides
play() {
	"$L" launch "${L_GAME[@]}" --appid 4242 --steam /bin/true --var bridge_port=25600 --var bridge_token=t --dry-run --json > "$T/launch.json"
}
game_listing() { (cd "$T/game" && find . -type f | sort); }
only_our_dll() {
	[ "$(game_listing)" = "$( (cat "$T/game.before"; echo ./Proj/Binaries/Win64/dwmapi.dll) | sort)" ] &&
		[ "$(sha "$T/game/Proj/Binaries/Win64/dwmapi.dll")" = "$(unzip -p "$NEW" dwmapi.dll | sha256sum | cut -d' ' -f1)" ] && empty_dirs_note
}
# The 0.3.1 launcher never removes a FOLDER it made beside the exe (src/install.rs prunes only the profile's), so
# v0.2.1's astra-reshade/Shaders/ stays behind, empty, after the update or an uninstall: said, not failed - it holds
# no file, and no game reads it.
empty_dirs_note() {
	local e
	e=$(cd "$T/game" && find . -mindepth 1 -type d -empty | sort | tr '\n' ' ')
	[ -z "$e" ] || echo "oldlaunchertest: note an empty folder the launcher made is left beside the exe: $e"
}
profile_has() {
	for f in ue4ss/UE4SS.dll ue4ss/UE4SS-settings.ini ue4ss/Mods/AstraUE/Scripts/main.lua ue4ss/Mods/mods.txt reshade/d3d_ReShade64.dll \
		reshade/astra.addon64 reshade/astra-reshade/Shaders/AstraPassthrough.fx reshade/astra-reshade/Shaders/ReShade.fxh \
		"ue4ss/Borderlands 3/UE4SS-settings.ini" "ue4ss/Borderlands 3/VTableLayout.ini"; do
		[ -f "$T/profile/$f" ] || { echo "  missing in the profile: $f"; return 1; }
	done
}
overrides() { grep -o '"[a-z0-9]*"="native,builtin"' "$T/pfx/user.reg" | sort | tr '\n' ' '; }

# 1. a fresh install of this package
fresh
for z in "$NEW" "$NEW_GTA3"; do
	"$L" inspect "$z" --sha256 "$(sha "$z")" --json > "$T/inspect.json" 2>&1 && pass "inspect $(basename "$z"): the 0.3.1 launcher reads the manifest" ||
		bad "inspect $(basename "$z"): $(head -c 400 "$T/inspect.json")"
done
if "$L" plan "$NEW" --sha256 "$(sha "$NEW")" "${L_GAME[@]}" --json > "$T/plan.json" 2>&1 &&
	python3 - "$T/plan.json" <<'PY'; then
import json, sys
p = json.load(open(sys.argv[1]))
gf = [(g["rel_path"], g["action"]) for g in p["game_files"]]
assert gf == [("dwmapi.dll", "add")], gf
assert p["launch_args"][0] == "--ue4ss-path" and p["launch_args"][2] == "-AstraConfig", p["launch_args"]
PY
	pass "plan: one game file, dwmapi.dll, added"
else
	bad "plan: $(head -c 600 "$T/plan.json")"
fi
if install "$NEW" && only_our_dll && profile_has; then
	pass "install: the game folder holds only dwmapi.dll beside the exe; ReShade, the add-on, the shaders and UE4SS are in the profile"
else
	bad "install: game folder $(game_listing | tr '\n' ' ') $(head -c 300 "$T/install.json")"
fi
if play && [ "$(overrides)" = '"dwmapi"="native,builtin" ' ]; then
	pass "a Play: the Proton override is dwmapi alone; args $(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["process"]["args"][2:])' "$T/launch.json")"
else
	bad "a Play: overrides $(overrides) $(head -c 300 "$T/launch.json")"
fi

# 2. the update path: v0.2.1, then this package over it
fresh
if install "$V021" && play && [ -f "$T/game/Proj/Binaries/Win64/dxgi.dll" ] && [ -f "$T/game/Proj/Binaries/Win64/astra.addon64" ]; then
	pass "v0.2.1 installed and played: dxgi.dll + dwmapi.dll + the add-on + shaders beside the exe ($(overrides))"
else
	bad "v0.2.1 install: $(head -c 400 "$T/install.json")"
fi
if install "$NEW" && only_our_dll && profile_has; then
	pass "update v0.2.1 -> this package: the game folder ends with only our dwmapi.dll"
else
	bad "update: game folder $(game_listing | tr '\n' ' ') $(head -c 400 "$T/install.json")"
fi
play && [ "$(overrides)" = '"dwmapi"="native,builtin" ' ] && pass "update, then a Play: the dxgi override of v0.2.1 is gone, dwmapi stays" ||
	bad "update: overrides $(overrides)"

# 3. uninstall
if "$L" uninstall --profile "$T/profile" --game "$T/game" --exe "$EXE_REL" --platform linux-proton --proton-prefix "$T/pfx" --json > "$T/uninstall.json" &&
	[ "$(game_listing)" = "$(cat "$T/game.before")" ] && cmp -s "$T/pfx/user.reg" "$T/user.reg.before"; then
	pass "uninstall: the game folder and user.reg are as before v0.2.1"
else
	bad "uninstall: game folder $(game_listing | tr '\n' ' ') user.reg $(diff "$T/user.reg.before" "$T/pfx/user.reg" | tr '\n' ' ')"
fi

[ $fail = 0 ] && echo "oldlaunchertest: all cases passed" || echo "oldlaunchertest: FAILED"
exit $fail
