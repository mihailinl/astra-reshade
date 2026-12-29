#!/bin/bash
# The game folder's dwmapi.dll (build/dwmapi.dll, loader/dwmapi_proxy.cpp) under Wine, beside a test exe that imports
# dwmapi (tests/proxy/host.cpp) - the place UE4SS's proxy sits in every Unreal game Astra is installed into. Each case
# is one launch of that exe; a fake ReShade / UE4SS.dll (tests/proxy/fake_module.cpp) in a scratch profile say
# whether the loader loaded them and what they saw:
#   plain       a plain Steam launch (SteamAppId, no argv, no arm file): nothing loaded, no dialog, exit 0, forwarded
#   argv        Astra's argv (-AstraConfig + --ue4ss-path): ReShade then UE4SS, each with its environment
#   arm         no argv, a fresh play-arm.json (just written, or 14 min old): loaded, and the file consumed - a second
#               start does not load; an argv start leaves it for the game's own restart without argv (GTA III DE)
#   stale       an arm file 16 min old / of another appid / from the future / malformed: nothing loaded
#   disable     --disable-ue4ss with Astra's argv: nothing loaded (upstream's own switch)
#   foreign     the player's own ReShade (the real ReShade of tools/pins.sh, as dxgi.dll) beside the exe: nothing loaded, and
#               astra-loader-status.json says foreign-reshade
#   noprofile   no SteamAppId and no argv: nothing loaded, nothing written
#   outside     Astra's argv with a profile outside Astra's games root (a Workshop item's): refused, nothing loaded
#   ue4ss-outside   --ue4ss-path alone, naming a UE4SS outside the game's folder: nothing loaded
#   dir-dotdot  Astra's argv as <profile>/x/y/.. (a file in the profile once full, its string's folder deeper): refused
#               (both from the stage B security review; tools/proxytest.ps1 runs them on Windows, with the shares)
#   home-*      no XDG_DATA_HOME: the games root under $HOME/.local/share, found by this Wine's own name for it -
#               WINE_HOST_HOME on Wine 11+, WINEHOMEDIR on Wine 10 and older (Proton 9 and 10); XDG_DATA_HOME, when
#               set, wins. Every other case sets XDG_DATA_HOME: WINE_HOST_XDG_DATA_HOME on Wine 11+, itself on Wine 10.
#               Run the script under both a Wine 11+ and a Wine 10 to cover all four names (steam_env::root_pieces)
#   home-dotdot $HOME with `..`: Wine 11+ passes it on as it is (WINE_HOST_HOME), so the root comes from WINEHOMEDIR,
#               which Wine resolves - Astra's argv into the profile under the home it names is taken (before, refused,
#               while a start with no argv found it through the `..`; the #5 review, S3)
#   no-z-warn   a prefix with no Z: drive, no HOME: WINEHOMEDIR is \??\unix\..., no root - nothing loaded, and the
#               reason in ONE WARN on the game's stderr, its only trace (no root, no profile, no log)
#   chain-*     CHAIN MODE: the player's own UE4SS beside the exe, Astra's start - theirs loaded (with our AstraUE-only
#               folder first in UE4SS_MODS_PATHS, a value they had kept after it) when it can carry AstraUE, else ours;
#               fakes: a 2025-11-24+ RE-UE4SS (-DFAKE_CHAIN, no version resource, as every real one), the same with a
#               3.0.1 version resource, with a 2.5.2 one (vetoed), one without the setting's name (the released
#               3.0.1), one that is not a DLL, one that cannot be read; and our profile without its AstraChainMods/
#   PROXY_DLL=<a dwmapi.dll>   run the cases against that one instead (UE4SS's own proxy fails "plain": its dialog)
# No display is given to Wine (DISPLAY/WAYLAND_DISPLAY unset): nothing can appear on the desktop. Needs wine and the
# xwin CRT/SDK (as build.sh); without them it says so and passes.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
X=${XWIN:-$HOME/.xwin}
command -v wine >/dev/null || { echo "proxytest: no wine, skipped"; exit 0; }
[ -d "$X/crt/include" ] || { echo "proxytest: no xwin CRT/SDK at $X, skipped"; exit 0; }
PROXY=${PROXY_DLL:-$HERE/build/dwmapi.dll}
[ -f "$PROXY" ] || { echo "proxytest: no $PROXY (run ./build.sh)"; exit 1; }
# our ReShade's file name in the profile, as the loader spells it (loader/loader_rules.h::kOurReShadeFile)
RS_NAME=$(sed -n 's/.*kOurReShadeFile = L"\(.*\)";.*/\1/p' "$HERE/loader/loader_rules.h")
[ -n "$RS_NAME" ] || { echo "proxytest: no kOurReShadeFile in loader/loader_rules.h"; exit 1; }
# chain mode's AstraUE-only folder in the profile's ue4ss/ (loader/loader_rules.h::kChainModsDir)
CHAIN_DIR=$(sed -n 's/.*kChainModsDir = L"\(.*\)";.*/\1/p' "$HERE/loader/loader_rules.h")
[ -n "$CHAIN_DIR" ] || { echo "proxytest: no kChainModsDir in loader/loader_rules.h"; exit 1; }
. "$HERE/tools/pins.sh"
RESHADE_REAL="$HERE/extern/minecraft-in-death-stranding/third_party/reshade-$RESHADE_VERSION-addon/ReShade64.dll"
OUT="$HERE/build/proxytest"
mkdir -p "$OUT/bin"
CL=(clang-cl --target=x86_64-pc-windows-msvc /nologo /O1 /MT /EHsc /D_CRT_SECURE_NO_WARNINGS -fuse-ld=lld-link -Wno-unused-command-line-argument
	/imsvc "$X/crt/include" /imsvc "$X/sdk/include/ucrt" /imsvc "$X/sdk/include/um" /imsvc "$X/sdk/include/shared")
# UE4SS and the games are built against the SHARED UCRT (/MD): the host and the fakes that check what its getenv sees
CL_MD=("${CL[@]/\/MT/\/MD}")
LINK=(/link /libpath:"$X/crt/lib/x86_64" /libpath:"$X/sdk/lib/um/x86_64" /libpath:"$X/sdk/lib/ucrt/x86_64")
(cd "$OUT/bin" &&
	"${CL[@]}" "$HERE/tests/proxy/host.cpp" /Fe"host.exe" "${LINK[@]}" >/dev/null &&
	"${CL[@]}" /LD /DFAKE_RESHADE "$HERE/tests/proxy/fake_module.cpp" /Fe"fake_reshade.dll" "${LINK[@]}" >/dev/null &&
	"${CL[@]}" /LD "$HERE/tests/proxy/fake_module.cpp" /Fe"UE4SS.dll" "${LINK[@]}" >/dev/null &&
	"${CL[@]}" /LD /DFAKE_CHAIN "$HERE/tests/proxy/fake_module.cpp" /Fe"chain.dll" "${LINK[@]}" >/dev/null &&
	llvm-rc -DFAKE_V1=3 -DFAKE_V2=0 -DFAKE_V3=1 '-DFAKE_VER="3.0.1"' -fo v3.res "$HERE/tests/proxy/fake_version.rc" &&
	llvm-rc -DFAKE_V1=2 -DFAKE_V2=5 -DFAKE_V3=2 '-DFAKE_VER="2.5.2"' -fo v2.res "$HERE/tests/proxy/fake_version.rc" &&
	"${CL[@]}" /LD /DFAKE_CHAIN "$HERE/tests/proxy/fake_module.cpp" v3.res /Fe"chain_v3.dll" "${LINK[@]}" >/dev/null &&
	"${CL[@]}" /LD /DFAKE_CHAIN "$HERE/tests/proxy/fake_module.cpp" v2.res /Fe"chain_v2.dll" "${LINK[@]}" >/dev/null &&
	"${CL_MD[@]}" "$HERE/tests/proxy/host.cpp" /Fe"host_md.exe" "${LINK[@]}" >/dev/null &&
	"${CL_MD[@]}" "$HERE/tests/proxy/host.cpp" /Fe"host_md8.exe" "${LINK[@]}" /manifest:embed /manifestinput:"$HERE/tests/proxy/utf8.manifest" >/dev/null &&
	"${CL_MD[@]}" /LD /DFAKE_CRT_GETENV "$HERE/tests/proxy/fake_module.cpp" /Fe"crt.dll" "${LINK[@]}" >/dev/null &&
	"${CL_MD[@]}" /LD /DFAKE_CHAIN /DFAKE_CRT_GETENV "$HERE/tests/proxy/fake_module.cpp" /Fe"chain_crt.dll" "${LINK[@]}" >/dev/null &&
	rm -f ./*.obj ./*.lib ./*.exp ./*.res)

# never a dialog on the desktop: no display at all; no menu entries written (winemenubuilder off). A ReShade's names
# native first, as a ReShade beside the exe needs to load at all under Wine (Proton's own overrides already make dxgi,
# d3d9/10/11 and d3d12 native for DXVK / vkd3d-proton): in a fresh prefix they are builtin, and version.dll then reads
# WINE's own dxgi.dll resource for <game>\dxgi.dll, so "foreign" would see no ReShade where none could load
export WINEPREFIX="$OUT/prefix" WINEDEBUG=-all \
	WINEDLLOVERRIDES="mscoree,mshtml=;winemenubuilder.exe=d;dwmapi=n,b;dxgi,d3d9,d3d10,d3d11,d3d12,opengl32,ddraw,dinput,dinput8=n,b"
unset DISPLAY WAYLAND_DISPLAY
[ -d "$WINEPREFIX" ] || wineboot -i >/dev/null 2>&1

APPID=4242
T="$OUT/run"
GAME="$T/game/Proj/Binaries/Win64"
PROFILE="$T/xdg/astra/games/$APPID"
WPROFILE="Z:$PROFILE"
fail=0
pass() { echo "proxytest: ok   $1"; }
bad() { echo "proxytest: FAIL $1: $2"; fail=1; }

# a fresh game folder (only the proxy and the exe) and profile (the fakes) per case
setup() {
	chmod -R u+rw "$T" 2>/dev/null || true
	rm -rf "$T" && mkdir -p "$GAME" "$PROFILE/ue4ss/$CHAIN_DIR/AstraUE" "$PROFILE/reshade"
	cp "$OUT/bin/host.exe" "$OUT/bin/host_md.exe" "$OUT/bin/host_md8.exe" "$GAME/" && cp "$PROXY" "$GAME/dwmapi.dll"
	cp "$OUT/bin/UE4SS.dll" "$PROFILE/ue4ss/" && cp "$OUT/bin/fake_reshade.dll" "$PROFILE/reshade/$RS_NAME"
}
now_ms() { date +%s%3N; }
arm() { printf '{"schema":1,"appid":%s,"started_unix_ms":%s}' "$1" "$2" > "$PROFILE/play-arm.json"; }
# run <name> [env...] -- [args...]: the exe's stdout in $T/out.txt, its stderr in $T/err.txt, its exit code in $rc.
# XDG_DATA_HOME is $XDG, else $T/xdg; XDG=none leaves it unset. EXE=<a Windows path> starts that exe instead
run() {
	local envs=() args=() xdg=(XDG_DATA_HOME="${XDG:-$T/xdg}")
	[ "${XDG:-}" = none ] && xdg=(-u XDG_DATA_HOME)
	while [ $# -gt 0 ] && [ "$1" != "--" ]; do envs+=("$1"); shift; done
	[ "$1" = "--" ] && shift
	args=("$@")
	rc=0
	(cd "$GAME" && env "${xdg[@]}" "${envs[@]}" timeout 60 wine "${EXE:-$GAME/${HOST:-host.exe}}" "${args[@]}") > "$T/out.txt" 2> "$T/err.txt" || rc=$?
	tr -d '\r' < "$T/out.txt" > "$T/out.clean" && mv "$T/out.clean" "$T/out.txt"
}
has() { grep -qxF "$1" "$T/out.txt"; }
seen() { grep -a "^$1_seen=" "$T/out.txt" | cut -d= -f2-; } # -a: under ACP 1251 the output holds cp1251 bytes
# nothing of ours loaded, the exe ran to its end and exited 0, the dwmapi call went through the forward
vanilla() {
	local name=$1
	if [ "$rc" != 0 ] || ! has done; then bad "$name" "exit $rc, no 'done' (a dialog, or the process ended): $(tr '\n' ' ' < "$T/out.txt")"; return 1; fi
	has dwm_forwarded=1 || { bad "$name" "the dwmapi call was not forwarded"; return 1; }
	has reshade=0 && has ue4ss=0 || { bad "$name" "something was loaded: $(tr '\n' ' ' < "$T/out.txt")"; return 1; }
	return 0
}
loaded() {
	local name=$1 r u
	if [ "$rc" != 0 ] || ! has done; then bad "$name" "exit $rc, no 'done': $(tr '\n' ' ' < "$T/out.txt")"; return 1; fi
	has reshade=1 && has ue4ss=1 || { bad "$name" "not both loaded: $(tr '\n' ' ' < "$T/out.txt")"; return 1; }
	r=$(seen reshade) u=$(seen ue4ss)
	case "$r" in "base=${WPROFILE}/reshade|check=1|"*) ;; *) bad "$name" "ReShade saw $r"; return 1 ;; esac
	case "$u" in *"mods=<unset>|reshade_loaded=1") ;; *) bad "$name" "UE4SS saw $u (want no UE4SS_MODS_PATHS - ours never sets it - and ReShade first)"; return 1 ;; esac
	has after_base_override=0 && has after_loading_check=0 || { bad "$name" "ReShade's variables were left set for the rest of the process"; return 1; }
	python3 - "$PROFILE/astra-loader-status.json" "$2" <<'PY' || { bad "$name" "status: $(cat "$PROFILE/astra-loader-status.json" 2>/dev/null)"; return 1; }
import json, sys
s = json.load(open(sys.argv[1]))
assert s["schema"] == 1 and s["reason"] == "loaded" and s["armed_by"] == sys.argv[2] and s["reshade"] and s["ue4ss"], s
PY
	return 0
}

# expect <name> <what it proves> <command...>: the command (a check) passes, or the case fails with the log
expect() {
	local name=$1 what=$2
	shift 2
	if "$@"; then pass "$what"; else bad "$name" "log: $(tail -n 2 "$PROFILE/astra-loader.log" 2>/dev/null | tr '\n' ' ') status: $(cat "$PROFILE/astra-loader-status.json" 2>/dev/null) seen: $(grep '_seen=' "$T/out.txt" | tr '\n' ' ')"; fi
}
logged() { grep -qF "$1" "$PROFILE/astra-loader.log" 2>/dev/null; }
no_status() { [ ! -e "$PROFILE/astra-loader-status.json" ]; }
nothing_written() { [ ! -e "$PROFILE/astra-loader.log" ] && no_status; }
plain_ok() { vanilla plain && logged 'not armed (no Astra argv; play-arm.json: no-file)' && no_status; }
stale_ok() { vanilla "$1" && logged "play-arm.json: $2" && no_status; }
foreign_ok() {
	vanilla "$1" && python3 - "$PROFILE/astra-loader-status.json" "$1" "$RESHADE_VERSION" <<'PY'
import json, sys
s = json.load(open(sys.argv[1]))
want = {"foreign": "foreign-reshade", "stale-astra": "stale-astra"}[sys.argv[2]]
assert s["reason"] == want and s["file"] == "dxgi.dll" and s["version"] == sys.argv[3] and not s["reshade"] and not s["ue4ss"], s
PY
}
ARGV=(-AstraConfig "$WPROFILE/astra-reshade.ini" --ue4ss-path "$WPROFILE/ue4ss/UE4SS.dll")

setup; run SteamAppId=$APPID --
expect plain "a plain Steam launch: nothing loaded, no dialog, exit 0, forwarded, logged" plain_ok

setup; run SteamAppId=$APPID -- "${ARGV[@]}"
expect argv "Astra's argv: ReShade, then UE4SS, from the profile, each with its environment" loaded argv argv

RS_INI="$PROFILE/reshade/ReShade.ini"
GD_NAME=$(sed -n 's/.*kGenericDepthFile = L"\(.*\)";.*/\1/p' "$HERE/loader/loader_rules.h")
depth_is() { [ "$(tr -d '\r' < "$RS_INI")" = "$1" ]; }
expect depth-none "no generic depth of ours in the profile: no ReShade.ini written, ReShade's own stays on" [ ! -e "$RS_INI" ]
setup; printf x > "$PROFILE/reshade/$GD_NAME"; run SteamAppId=$APPID -- "${ARGV[@]}"
expect depth-off "our generic depth beside ReShade: the built-in one is off in ReShade.ini before ReShade loads" \
	eval 'loaded depth-off argv && depth_is "[ADDON]
DisabledAddons=Generic Depth"'
rm -f "$PROFILE/reshade/$GD_NAME"; run SteamAppId=$APPID -- "${ARGV[@]}"
expect depth-back "...and on again once ours is gone" eval 'loaded depth-back argv && depth_is "[ADDON]
DisabledAddons="'

setup; run -- "${ARGV[@]}"
expect argv-no-appid "Astra's argv with no SteamAppId (a non-Steam launch): the profile from -AstraConfig" loaded argv-no-appid argv

consumed() { [ ! -e "$PROFILE/play-arm.json" ]; }
setup; arm $APPID "$(now_ms)"; run SteamAppId=$APPID --
expect arm "no argv, a fresh play-arm.json: loaded, and the file consumed" eval 'loaded arm play-arm && consumed'
rm -f "$PROFILE/astra-loader-status.json"; run SteamAppId=$APPID --
expect arm-again "a second plain start after it: the consumed file arms nothing" stale_ok arm-again no-file
setup; arm $APPID "$(now_ms)"; chmod 444 "$PROFILE/play-arm.json"; run SteamAppId=$APPID --
expect arm-undeletable "a fresh play-arm.json that cannot be deleted (read-only): logged, and this start armed all the same" \
	eval 'loaded arm-undeletable play-arm && logged "play-arm.json could not be deleted"'
chmod 644 "$PROFILE/play-arm.json"
setup; arm $APPID "$(( $(now_ms) - 14 * 60000 ))"; run SteamAppId=$APPID --
expect arm-14min "no argv, a play-arm.json 14 min old (Steam updated the game first): loaded" eval 'loaded arm-14min play-arm && consumed'
# GTA III DE: Steam starts the exe with our argv, it exits and the Rockstar launcher starts it again without any
W_MS=$(sed -n 's/.*kRestartWindowMs = \([0-9]*\);.*/\1/p' "$HERE/loader/loader_rules.h")
restart_only() { python3 - "$PROFILE/play-arm.json" "$APPID" "$W_MS" <<'PY'
import json, sys, time
a = json.load(open(sys.argv[1]))
assert a == {"schema": 1, "appid": int(sys.argv[2]), "started_unix_ms": a["started_unix_ms"], "restart_window_ms": int(sys.argv[3])}, a
assert abs(time.time() * 1000 - a["started_unix_ms"]) < 60000, a
PY
}
# age the arm file by <ms> (the clock moving on without waiting for it)
age_arm() { python3 - "$PROFILE/play-arm.json" "$1" <<'PY'
import json, sys
p = sys.argv[1]; a = json.load(open(p)); a["started_unix_ms"] -= int(sys.argv[2]); open(p, "w").write(json.dumps(a))
PY
}
setup; arm $APPID "$(now_ms)"; run SteamAppId=$APPID -- "${ARGV[@]}"
expect argv-consumes "Astra's argv with a fresh play-arm.json: loaded by argv, the file consumed into a restart-only arm (${W_MS} ms)" \
	eval 'loaded argv-consumes argv && restart_only'
rm -f "$PROFILE/astra-loader-status.json"; run SteamAppId=$APPID --
expect argv-restart "the game's own restart without argv inside the window: armed by the restart-only arm, which it consumes" \
	eval 'loaded argv-restart play-arm && consumed'
rm -f "$PROFILE/astra-loader-status.json"; run SteamAppId=$APPID --
expect restart-then-plain "a plain start after that: nothing loaded" stale_ok restart-then-plain no-file
setup; arm $APPID "$(now_ms)"; run SteamAppId=$APPID -- "${ARGV[@]}"; age_arm $((W_MS + 1000)); rm -f "$PROFILE/astra-loader-status.json"
run SteamAppId=$APPID --
expect argv-then-late "an argv start, then a plain start after the restart window: nothing loaded" stale_ok argv-then-late stale
setup; printf '{"schema":1,"appid":%s,"started_unix_ms":%s,"restart_window_ms":900000}' $APPID "$(( $(now_ms) - W_MS - 5000 ))" > "$PROFILE/play-arm.json"
run SteamAppId=$APPID --
expect restart-capped "a restart-only arm claiming a 15-min window, past ${W_MS} ms: nothing loaded (the window is capped)" stale_ok restart-capped stale
setup; { printf '{"schema":1,"appid":%s,"started_unix_ms":%s,"pad":"' $APPID "$(now_ms)"; head -c 5000 /dev/zero | tr '\0' x; printf '"}'; } > "$PROFILE/play-arm.json"
run SteamAppId=$APPID --
expect oversize "a play-arm.json over 4 KB: malformed, nothing loaded" stale_ok oversize malformed
setup; mkdir -p "$GAME/mine"; cp "$OUT/bin/UE4SS.dll" "$GAME/mine/UE4SS.dll"; run SteamAppId=$APPID -- --ue4ss-path "Z:$GAME/mine/UE4SS.dll"
expect not-our-flag "--ue4ss-path alone, a UE4SS in the game's folder (a player's own flag): not armed - no ReShade, no status; UE4SS loaded as upstream would" \
	eval 'has reshade=0 && has ue4ss=1 && has done && no_status && logged "not armed (no Astra argv"'
setup; run SteamAppId=$APPID -- --ue4ss-path "$WPROFILE/ue4ss/UE4SS.dll"
expect ue4ss-outside "--ue4ss-path alone, a UE4SS outside the game's folder (a steam:// link can name any): nothing loaded, said in the log" \
	eval 'vanilla ue4ss-outside && no_status && logged "a --ue4ss-path outside the game"'
setup; mkdir -p "$T/elsewhere/ue4ss" "$T/elsewhere/reshade"; cp "$OUT/bin/UE4SS.dll" "$T/elsewhere/ue4ss/"; cp "$OUT/bin/fake_reshade.dll" "$T/elsewhere/reshade/$RS_NAME"
run SteamAppId=$APPID -- -AstraConfig "Z:$T/elsewhere/astra-reshade.ini" --ue4ss-path "Z:$T/elsewhere/ue4ss/UE4SS.dll"
expect outside "Astra's argv with a profile outside the games root: nothing loaded, nothing written there, refused in the log" \
	eval 'vanilla outside && [ ! -e "$T/elsewhere/astra-loader.log" ] && no_status && logged "an -AstraConfig outside Astra"'
# the profile is the games root and the one folder checked, never the string's folder: <profile>/x/y/.. is a file in
# the profile once full, but its string's folder is <profile>/x/y/ (a ReShade of its own here); refused before
setup; mkdir -p "$PROFILE/x/y/reshade"; cp "$OUT/bin/fake_reshade.dll" "$PROFILE/x/y/reshade/$RS_NAME"
run SteamAppId=$APPID -- -AstraConfig "$WPROFILE/x/y/.." --ue4ss-path "$WPROFILE/ue4ss/UE4SS.dll"
expect dir-dotdot "-AstraConfig ending in .. (its string's folder deeper): nothing loaded, refused in the log" \
	eval 'vanilla dir-dotdot && [ ! -e "$PROFILE/x/y/astra-loader.log" ] && logged "an -AstraConfig outside Astra"'

# the player's OWN UE4SS beside the exe: their proxy's lookup on a plain start, ours on Astra's
their_path() { grep -q "^ue4ss_path=.*\\\\Win64\\\\$1\$" "$T/out.txt"; }
setup; mkdir -p "$GAME/ue4ss"; cp "$OUT/bin/UE4SS.dll" "$GAME/ue4ss/UE4SS.dll"; run SteamAppId=$APPID --
expect their-plain "a plain start, the player's own ue4ss/UE4SS.dll beside the exe: theirs loaded silently, nothing of Astra's" \
	eval 'has done && has dwm_forwarded=1 && has reshade=0 && has ue4ss=1 && their_path "ue4ss\\\\UE4SS.dll" && no_status && [ "$(seen ue4ss)" = "base=<unset>|check=<unset>|mods=<unset>|reshade_loaded=0" ]'
setup; mkdir -p "$GAME/mine"; cp "$OUT/bin/UE4SS.dll" "$GAME/mine/UE4SS.dll"; printf 'mine\r\n' > "$GAME/override.txt"; run SteamAppId=$APPID --
expect their-override "a plain start, the player's override.txt naming their folder: theirs loaded from it" \
	eval 'has ue4ss=1 && has reshade=0 && their_path "mine\\\\UE4SS.dll" && no_status'
setup; mkdir -p "$GAME/ue4ss"; printf 'not a PE' > "$GAME/ue4ss/UE4SS.dll"; cp "$OUT/bin/UE4SS.dll" "$GAME/UE4SS.dll"; run SteamAppId=$APPID --
expect their-fallthrough "a plain start, their ue4ss/UE4SS.dll there but not loadable: the next rung (UE4SS.dll) loaded, as upstream" \
	eval 'has ue4ss=1 && has reshade=0 && their_path "UE4SS.dll" && ! their_path "ue4ss\\\\UE4SS.dll" && logged "did not load" && no_status'
setup; mkdir -p "$GAME/ue4ss"; cp "$OUT/bin/UE4SS.dll" "$GAME/ue4ss/UE4SS.dll"; run SteamAppId=$APPID -- "${ARGV[@]}"
expect their-armed "Astra's start with the player's own UE4SS beside the exe: OURS from the profile, their_ue4ss in the status" \
	eval 'loaded their-armed argv && grep -q "^ue4ss_path=Z:.*\\\\4242\\\\ue4ss\\\\UE4SS.dll$" "$T/out.txt" && grep -q "\"their_ue4ss\":true" "$PROFILE/astra-loader-status.json"'

# CHAIN MODE: the player's own UE4SS (ue4ss/UE4SS.dll beside the exe, as RE-UE4SS's experimental zip lays it out)
# status <source> <their_ue4ss_version> <their_ue4ss_chain>: the status file says loaded, theirs present, and these
status_is() { python3 - "$PROFILE/astra-loader-status.json" "$@" <<'PY'
import json, sys
s = json.load(open(sys.argv[1]))
want = {"ue4ss_source": sys.argv[2], "their_ue4ss_version": sys.argv[3], "their_ue4ss_chain": sys.argv[4]}
assert s["reason"] == "loaded" and s["reshade"] and s["ue4ss"] and s["their_ue4ss"], s
assert {k: s[k] for k in want} == want, s
PY
}
their_ue4ss_is() { setup; mkdir -p "$GAME/ue4ss"; cp "$OUT/bin/$1" "$GAME/ue4ss/UE4SS.dll"; }
# theirs loaded from the game folder, after our ReShade, and it saw UE4SS_MODS_PATHS = $1 (exactly)
theirs_loaded() {
	has done && has dwm_forwarded=1 && has reshade=1 && has ue4ss=1 && their_path "ue4ss\\\\UE4SS.dll" &&
		case "$(seen ue4ss)" in *"|mods=$1|reshade_loaded=1") true ;; *) false ;; esac
}
# ours loaded from the profile, UE4SS_MODS_PATHS not set (ours never sets it)
ours_loaded() { loaded "$1" argv && grep -q "^ue4ss_path=Z:.*\\\\4242\\\\ue4ss\\\\UE4SS.dll$" "$T/out.txt"; }
CHAIN_MODS="${WPROFILE}/ue4ss/$CHAIN_DIR"
their_ue4ss_is chain.dll; run SteamAppId=$APPID -- "${ARGV[@]}"
expect chain "Astra's start, the player's own 2025-11-24+ UE4SS (no version resource, as every real one): THEIRS, with our AstraUE folder; status ue4ss_source=theirs" \
	eval 'theirs_loaded "$CHAIN_MODS" && status_is theirs "" chained && logged "the player'"'"'s own UE4SS"'
their_ue4ss_is chain_v3.dll; run SteamAppId=$APPID -- "${ARGV[@]}"
expect chain-v3 "the same with a 3.0.1 version resource: theirs, their_ue4ss_version 3.0.1" \
	eval 'theirs_loaded "$CHAIN_MODS" && status_is theirs 3.0.1 chained'
their_ue4ss_is chain_v3.dll; arm $APPID "$(now_ms)"; run SteamAppId=$APPID --
expect chain-arm "...armed by play-arm.json instead of argv: theirs" \
	eval 'has ue4ss=1 && their_path "ue4ss\\\\UE4SS.dll" && case "$(seen ue4ss)" in *"|mods="*"$CHAIN_DIR|reshade_loaded=1") true;; *) false;; esac && status_is theirs 3.0.1 chained'
their_ue4ss_is chain_v2.dll; run SteamAppId=$APPID -- "${ARGV[@]}"
expect chain-v2 "a UE4SS of theirs whose version resource says 2.5.2 (even naming both): OURS, as before; status ours, 2.5.2, too-old" \
	eval 'ours_loaded chain-v2 && status_is ours 2.5.2 too-old && logged "(too-old)"'
their_ue4ss_is UE4SS.dll; run SteamAppId=$APPID -- "${ARGV[@]}"
expect chain-301 "a UE4SS of theirs without ControllingModsTxt (the released 3.0.1; 2025-11 builds that never start our folder): ours, too-old" \
	eval 'ours_loaded chain-301 && status_is ours "" too-old'
setup; run SteamAppId=$APPID -- "${ARGV[@]}"
expect chain-none "no UE4SS of theirs: ours; status ours, their_ue4ss false, no chain verdict" \
	eval 'ours_loaded chain-none && python3 -c "import json,sys; s=json.load(open(sys.argv[1])); assert (s[\"ue4ss_source\"], s[\"their_ue4ss\"], s[\"their_ue4ss_version\"], s[\"their_ue4ss_chain\"]) == (\"ours\", False, \"\", \"\"), s" "$PROFILE/astra-loader-status.json"'
their_ue4ss_is chain.dll; rm -rf "$PROFILE/ue4ss/$CHAIN_DIR"; run SteamAppId=$APPID -- "${ARGV[@]}"
expect chain-no-astra "theirs can carry AstraUE but our profile has no $CHAIN_DIR/AstraUE (a package from before): ours, no-astra-mods" \
	eval 'ours_loaded chain-no-astra && status_is ours "" no-astra-mods'
setup; mkdir -p "$GAME/ue4ss"; printf 'not a PE, but it says UE4SS_MODS_PATHS and ControllingModsTxt' > "$GAME/ue4ss/UE4SS.dll"; run SteamAppId=$APPID -- "${ARGV[@]}"
expect chain-load-failed "theirs names both but does not load: ours, UE4SS_MODS_PATHS put back (unset); load-failed" \
	eval 'ours_loaded chain-load-failed && status_is ours "" load-failed && logged "did not load"'
their_ue4ss_is chain_v3.dll; chmod 000 "$GAME/ue4ss/UE4SS.dll"; run SteamAppId=$APPID -- "${ARGV[@]}"
expect chain-unreadable "theirs cannot be read: ours, unreadable" eval 'ours_loaded chain-unreadable && status_is ours "" unreadable'
chmod 644 "$GAME/ue4ss/UE4SS.dll"
their_ue4ss_is chain_v3.dll; run SteamAppId=$APPID "UE4SS_MODS_PATHS=C:\\theirs\\Mods;D:\\more" -- "${ARGV[@]}"
expect chain-env "a UE4SS_MODS_PATHS they had: kept whole, after our folder (ours wins a mod name: UE4SS's first listed folder)" \
	eval 'theirs_loaded "$CHAIN_MODS;C:\\theirs\\Mods;D:\\more" && status_is theirs 3.0.1 chained'
their_ue4ss_is chain_v3.dll; run SteamAppId=$APPID --
expect chain-plain "a plain Steam start with the same UE4SS of theirs: theirs, as their own proxy would - no ReShade, no UE4SS_MODS_PATHS, no status" \
	eval 'has done && has reshade=0 && has ue4ss=1 && their_path "ue4ss\\\\UE4SS.dll" && [ "$(seen ue4ss)" = "base=<unset>|check=<unset>|mods=<unset>|reshade_loaded=0" ] && no_status'

# what UE4SS really reads: std::getenv from the shared UCRT, whose copy of the environment was made before this DllMain
# (under Proton/Wine ucrtbase takes it when it loads; the game imports it). Setting only the process's variable never
# reached it (the live checks of v0.3.0: no "Environment variable 'UE4SS_MODS_PATHS' present" in any UE4SS.log)
status_is_ours() { python3 -c "import json,sys; s=json.load(open(sys.argv[1])); assert s[\"reason\"]==\"loaded\" and s[\"ue4ss_source\"]==\"ours\", s" "$PROFILE/astra-loader-status.json"; }
crt_saw() { case "$(seen ue4ss)" in *"|apc="*"|crt_mods=$1") true ;; *) false ;; esac; }
their_ue4ss_is chain_crt.dll; HOST=host_md.exe run SteamAppId=$APPID -- "${ARGV[@]}"
expect chain-crt "chain mode in a /MD game: THEIR UE4SS's own getenv (the shared UCRT's) sees our AstraUE folder" \
	eval 'has ue4ss=1 && their_path "ue4ss\\\\UE4SS.dll" && crt_saw "$CHAIN_MODS" && status_is theirs "" chained'
setup; cp "$OUT/bin/crt.dll" "$PROFILE/ue4ss/UE4SS.dll"; HOST=host_md.exe run SteamAppId=$APPID -- "${ARGV[@]}"
expect ours-crt "ours in a /MD game: UE4SS_MODS_PATHS never set, in neither copy (AstraUE comes from our Mods/ data)" \
	eval 'has ue4ss=1 && crt_saw "<unset>" && status_is_ours'

# our own 0.2.4-0.2.11 UE4SS left beside the exe (its digest, loader_rules.h::kAstraLeftoverUE4SSSha256): never chained.
# The real file is the staged package's (tools/package-unreal.sh); without it the case is skipped
LEFT_SHA=$(sed -n 's/.*kAstraBuildUE4SSSha256 = "\([0-9a-f]*\)";.*/\1/p' "$HERE/loader/loader_rules.h")
LEFT_DLL="$HERE/build/astra-gi/ue4ss/UE4SS.dll"
if [ -f "$LEFT_DLL" ] && [ "$(sha256sum "$LEFT_DLL" | cut -d' ' -f1)" = "$LEFT_SHA" ]; then
	setup; mkdir -p "$GAME/ue4ss"; cp "$LEFT_DLL" "$GAME/ue4ss/UE4SS.dll"; run SteamAppId=$APPID -- "${ARGV[@]}"
	expect chain-astra-build "the UE4SS build Astra ships (RE-UE4SS 3.0.1-1164: an Astra 0.2.x leftover, or the same bytes as the player's) beside the exe: never chained - ours, astra-build" \
		eval 'ours_loaded chain-astra-build && status_is ours "" astra-build'
else
	echo "proxytest: skip chain-astra-build (no staged UE4SS.dll with the leftover digest: run tools/package-unreal.sh)"
fi
# a pre-existing UE4SS_MODS_PATHS entry outside the ANSI code page (and with no 8.3 name: it does not exist) - UE4SS
# could not read it back, so ours, and the variable left as the game had it
their_ue4ss_is chain_crt.dll; HOST=host_md.exe run SteamAppId=$APPID LC_ALL=en_US.UTF-8 "UE4SS_MODS_PATHS=C:\\日本\\Mods" -- "${ARGV[@]}"
expect chain-path-not-ascii "chain mode with an entry UE4SS cannot read back: ours, path-not-ascii, reason loaded, that entry dropped for ours" \
	eval 'has ue4ss=1 && grep -q "^ue4ss_path=Z:.*\\\\4242\\\\ue4ss\\\\UE4SS.dll$" "$T/out.txt" && status_is ours "" path-not-ascii && case "$(seen ue4ss)" in *"|mods=<unset>|"*) true;; *) false;; esac'
# a start that is NOT Astra's which inherited our variable (the game's own restart): their UE4SS never sees our folders
INHERITED="C:\\theirs\\Mods;$CHAIN_MODS;${WPROFILE}/ue4ss/Mods"
their_ue4ss_is chain_crt.dll; HOST=host_md.exe run SteamAppId=$APPID "UE4SS_MODS_PATHS=$INHERITED" --
expect plain-strip "a plain start that inherited Astra's UE4SS_MODS_PATHS: theirs sees only their own entry, in both copies" \
	eval 'has reshade=0 && has ue4ss=1 && case "$(seen ue4ss)" in *"|mods=C:\\theirs\\Mods|"*) true;; *) false;; esac && crt_saw "C:\\theirs\\Mods" && no_status && logged "taken out of an inherited"'
# ...also another Astra profile's (an armed start's -AstraConfig elsewhere), known by its layout: AstraChainMods beside Mods
their_ue4ss_is chain_crt.dll; mkdir -p "$T/other/ue4ss/$CHAIN_DIR"
HOST=host_md.exe run SteamAppId=$APPID "UE4SS_MODS_PATHS=Z:$T/other/ue4ss/Mods;C:\\theirs\\Mods" --
expect plain-strip-other "...and another Astra profile's Mods/ (AstraChainMods beside it): taken out too" \
	eval 'has ue4ss=1 && crt_saw "C:\\theirs\\Mods" && case "$(seen ue4ss)" in *"|mods=C:\\theirs\\Mods|"*) true;; *) false;; esac'
their_ue4ss_is chain_crt.dll; HOST=host_md.exe run SteamAppId=$APPID "UE4SS_MODS_PATHS=$CHAIN_MODS" --
expect plain-strip-all "...and when it held only ours: unset for theirs" \
	eval 'has ue4ss=1 && case "$(seen ue4ss)" in *"|mods=<unset>|"*) true;; *) false;; esac && crt_saw "<unset>" && no_status'

# A NON-ASCII PROFILE (a Cyrillic Windows user name: the profile is under APPDATA), under ACP 1251 (LANG=ru_RU) and
# ACP 65001 (host_md8.exe's manifest). UE4SS decodes getenv's bytes as UTF-8 and loads NO mod when they are not: ours
# never sets the variable; chain mode sets only what reads back - an 8.3 name, or the path itself under 65001
# ACP 1251 needs a ru_RU.UTF-8 glibc locale (Wine takes its code page from it, and the Unix side must stay UTF-8 for the
# Cyrillic path to reach Windows whole): built into build/proxytest/locale when this box has none installed
LOC="$OUT/locale"
[ -d "$LOC/ru_RU.UTF-8" ] || { mkdir -p "$LOC" && localedef -i ru_RU -f UTF-8 "$LOC/ru_RU.UTF-8" >/dev/null 2>&1; } || true
RU=(LOCPATH="$LOC" LC_ALL=ru_RU.UTF-8)
ru_ok=1; [ -d "$LOC/ru_RU.UTF-8" ] || { ru_ok=0; echo "proxytest: skip the ACP 1251 cases (no ru_RU.UTF-8 locale and no localedef)"; }
SAVED=("$PROFILE" "$WPROFILE"); SAVED_ARGV=("${ARGV[@]}")
# below Astra's games root, as the launcher's is (an -AstraConfig anywhere else is refused): XDG_DATA_HOME under the
# Cyrillic folder, as APPDATA is under C:\Users\<name> on Windows
XDG="$T/Миша/xdg"; PROFILE="$XDG/astra/games/$APPID"; WPROFILE="Z:$PROFILE"
ARGV=(-AstraConfig "$WPROFILE/astra-reshade.ini" --ue4ss-path "$WPROFILE/ue4ss/UE4SS.dll")
setup_cyr() { setup; mkdir -p "$PROFILE/ue4ss/$CHAIN_DIR/AstraUE" "$PROFILE/reshade"; cp "$OUT/bin/crt.dll" "$PROFILE/ue4ss/UE4SS.dll"
	cp "$OUT/bin/fake_reshade.dll" "$PROFILE/reshade/$RS_NAME"; [ -z "${1:-}" ] || { mkdir -p "$GAME/ue4ss"; cp "$OUT/bin/$1" "$GAME/ue4ss/UE4SS.dll"; }; }
in_cyr_profile() { LC_ALL=C grep -aq "^ue4ss_path=Z:.*\\\\xdg\\\\astra\\\\games\\\\$APPID\\\\ue4ss\\\\UE4SS.dll$" "$T/out.txt"; }
acp_is() { has "acp=$1"; }
for H in host_md.exe:1251 host_md8.exe:65001; do
	HX=${H%:*} ACP=${H#*:}
	[ "$ACP" = 65001 ] || [ $ru_ok = 1 ] || continue
	setup_cyr; HOST=$HX run SteamAppId=$APPID "${RU[@]}" -- "${ARGV[@]}"
	expect ours-cyr-$ACP "a Cyrillic profile, ACP $ACP, ours: UE4SS_MODS_PATHS set in neither copy (AstraUE comes from the data)" \
		eval 'acp_is $ACP && has ue4ss=1 && in_cyr_profile && crt_saw "<unset>" && case "$(seen ue4ss)" in *"|mods=<unset>|"*) true;; *) false;; esac && status_is_ours'
done
[ $ru_ok = 1 ] && { setup_cyr chain_crt.dll; HOST=host_md.exe run SteamAppId=$APPID "${RU[@]}" -- "${ARGV[@]}"
expect chain-cyr-1251 "a Cyrillic profile, ACP 1251, chain: theirs, our folder by its ASCII 8.3 name - UE4SS's UTF-8 decode of getenv's bytes holds" \
	eval 'acp_is 1251 && has ue4ss=1 && their_path "ue4ss\\\\UE4SS.dll" && case "$(seen ue4ss)" in *"|crt_utf8=ok|crt_mods="*"~"*) true;; *) false;; esac && status_is theirs "" chained'; }
setup_cyr chain_crt.dll; HOST=host_md8.exe run SteamAppId=$APPID -- "${ARGV[@]}"
expect chain-cyr-65001 "a Cyrillic profile, ACP 65001, chain: theirs, our folder by its own name (getenv's bytes ARE its UTF-8)" \
	eval 'acp_is 65001 && has ue4ss=1 && their_path "ue4ss\\\\UE4SS.dll" && crt_saw "$WPROFILE/ue4ss/$CHAIN_DIR" && case "$(seen ue4ss)" in *"|crt_utf8=ok|"*) true;; *) false;; esac && status_is theirs "" chained'
[ $ru_ok = 1 ] && { setup_cyr chain_crt.dll; HOST=host_md.exe run SteamAppId=$APPID "${RU[@]}" "UE4SS_MODS_PATHS=C:\\Моды" -- "${ARGV[@]}"
expect chain-cyr-noshort "ACP 1251, an entry of theirs with no 8.3 name (it does not exist): ours, path-not-ascii, that entry dropped for ours" \
	eval 'acp_is 1251 && has ue4ss=1 && in_cyr_profile && status_is ours "" path-not-ascii && case "$(seen ue4ss)" in *"|mods=<unset>|"*) true;; *) false;; esac'; }
# ours with an inherited value UE4SS cannot decode under ACP 1251: the bad entry dropped in both copies, theirs kept -
# our UE4SS would otherwise load no mod at all
[ $ru_ok = 1 ] && { setup_cyr; HOST=host_md.exe run SteamAppId=$APPID "${RU[@]}" "UE4SS_MODS_PATHS=C:\\Моды;C:\\theirs\\Mods" -- "${ARGV[@]}"
expect ours-undecodable "ours, ACP 1251, an inherited UE4SS_MODS_PATHS with an entry UE4SS cannot decode: dropped in both copies, the rest kept" \
	eval 'acp_is 1251 && has ue4ss=1 && in_cyr_profile && status_is_ours && crt_saw "C:\\theirs\\Mods" && case "$(seen ue4ss)" in *"|mods=C:\\theirs\\Mods|"*"|crt_utf8=ok|"*) true;; *) false;; esac && LC_ALL=C grep -aq "could not decode" "$PROFILE/astra-loader.log"'; }
PROFILE=${SAVED[0]}; WPROFILE=${SAVED[1]}; ARGV=("${SAVED_ARGV[@]}"); unset XDG

# NO XDG_DATA_HOME: the games root is $HOME/.local/share/astra/games, from this Wine's own name for $HOME -
# WINE_HOST_HOME on Wine 11+, WINEHOMEDIR (`\??\Z:<home>`, HOME itself dropped) on Wine 10 and older, Proton 9 and 10
# (steam_env::root_pieces). With only the WINE_HOST_ names read, Wine 10 found no root: every Astra start ran vanilla
# which names this Wine gives them, asked of the Wine itself (a Proton may carry Wine 11's renaming on an older base)
case "$(cd "$OUT" && env XDG_DATA_HOME="$T/xdg" timeout 60 wine cmd /c set 2>/dev/null | tr -d '\r')" in
*WINE_HOST_HOME=*) HOME_NAME=WINE_HOST_HOME XDG_NAME=WINE_HOST_XDG_DATA_HOME ;;
*) HOME_NAME=WINEHOMEDIR XDG_NAME=XDG_DATA_HOME ;;
esac
echo "proxytest: $(wine --version 2>/dev/null): the cases above found the root by $XDG_NAME, home-* by $HOME_NAME"
HOMEDIR="$T/home"; PROFILE="$HOMEDIR/.local/share/astra/games/$APPID"; WPROFILE="Z:$PROFILE"
ARGV=(-AstraConfig "$WPROFILE/astra-reshade.ini" --ue4ss-path "$WPROFILE/ue4ss/UE4SS.dll")
setup; XDG=none run SteamAppId=$APPID HOME="$HOMEDIR" -- "${ARGV[@]}"
expect home-argv "no XDG_DATA_HOME, Astra's argv into the profile under HOME ($HOME_NAME): both loaded" loaded home-argv argv
setup; arm $APPID "$(now_ms)"; XDG=none run SteamAppId=$APPID HOME="$HOMEDIR" --
expect home-arm "no XDG_DATA_HOME, no argv, a fresh play-arm.json in the profile under HOME ($HOME_NAME): both loaded" \
	loaded home-arm play-arm
# XDG_DATA_HOME set (elsewhere): the root is there, as the daemon's is - the profile under HOME is outside it
setup; run SteamAppId=$APPID HOME="$HOMEDIR" -- "${ARGV[@]}"
expect home-xdg-first "XDG_DATA_HOME set elsewhere, Astra's argv into the profile under HOME: refused, nothing loaded" \
	eval 'vanilla home-xdg-first && [ ! -e "$PROFILE/astra-loader.log" ] && no_status'

# $HOME with `..` (a home that is a path through another folder): Wine 11+ passes it on as it is, WINE_HOST_HOME, and
# WINEHOMEDIR resolved (Wine 10 has only the latter). The root comes from the resolved one, so Astra's argv - the full
# path of the profile under the home it names - is taken; before, a root spelled with `..` refused it under Wine 11,
# while a start with no argv found the same folder through the `..` (the #5 review, S3)
setup; mkdir -p "$T/x"; XDG=none run SteamAppId=$APPID HOME="$T/x/../home" -- "${ARGV[@]}"
expect home-dotdot "HOME with .., no XDG_DATA_HOME, Astra's argv into the profile under the home it names: both loaded, no WARN" \
	eval 'loaded home-dotdot argv && ! grep -q WARN "$T/err.txt"'
# a prefix with no Z: drive, no HOME (WINE_HOST_HOME then unset, WINEHOMEDIR \??\unix\<passwd home>): no root, so no
# profile and no log - the reason goes to the game's stderr as ONE WARN, its only trace. The exe from C:, as a prefix
# with no Z: starts a game (Wine starts no exe by a Unix path there)
setup; mkdir -p "$WINEPREFIX/drive_c/astra-noz" && cp "$GAME/host.exe" "$GAME/dwmapi.dll" "$WINEPREFIX/drive_c/astra-noz/"
wineserver -k 2>/dev/null || true; rm -f "$WINEPREFIX/dosdevices/z:"
XDG=none EXE='C:\astra-noz\host.exe' run -u HOME SteamAppId=$APPID --
wineserver -k 2>/dev/null || true; ln -sfn / "$WINEPREFIX/dosdevices/z:"; rm -rf "$WINEPREFIX/drive_c/astra-noz"
expect no-z-warn "no Z: drive, no HOME: no root, nothing loaded, the reason as ONE WARN on stderr" \
	eval 'vanilla no-z-warn && [ "$(grep -c "WARN .*games root not found under Wine" "$T/err.txt")" = 1 ] && grep -q "is not on Z:" "$T/err.txt"'
PROFILE=${SAVED[0]}; WPROFILE=${SAVED[1]}; ARGV=("${SAVED_ARGV[@]}")

# a long value the game already had stays whole (ours is put back, or added to, never cut)
LONG="C:\\$(head -c 1500 /dev/zero | tr '\0' a)"
setup; run SteamAppId=$APPID "RESHADE_BASE_PATH_OVERRIDE=$LONG" "UE4SS_MODS_PATHS=$LONG" -- "${ARGV[@]}"
expect long-env "a 1500-character RESHADE_BASE_PATH_OVERRIDE / UE4SS_MODS_PATHS set before: ours for ReShade then theirs back; theirs untouched for ours" \
	eval 'has reshade=1 && has after_base_override=1 && case "$(seen reshade)" in "base=${WPROFILE}/reshade|"*) true;; *) false;; esac && case "$(seen ue4ss)" in *"mods=$LONG|"*) true;; *) false;; esac'


setup; arm $APPID "$(( $(now_ms) - 16 * 60000 ))"; run SteamAppId=$APPID --
expect stale "no argv, a play-arm.json 16 min old: nothing loaded, the file left" eval 'stale_ok stale "stale, written" && [ -e "$PROFILE/play-arm.json" ]'
setup; arm 4243 "$(now_ms)"; run SteamAppId=$APPID --
expect other-app "no argv, a play-arm.json of another appid: nothing loaded" stale_ok other-app other-app
setup; arm $APPID "$(( $(now_ms) + 600000 ))"; run SteamAppId=$APPID --
expect future "no argv, a play-arm.json from the future: nothing loaded" stale_ok future future
setup; printf '{"schema":2,"appid":%s,"started_unix_ms":%s}' $APPID "$(now_ms)" > "$PROFILE/play-arm.json"; run SteamAppId=$APPID --
expect malformed "no argv, a play-arm.json of another schema: nothing loaded" stale_ok malformed malformed

setup; run SteamAppId=$APPID -- -AstraConfig "$WPROFILE/astra-reshade.ini" --disable-ue4ss
expect disable "--disable-ue4ss with Astra's argv: nothing loaded" vanilla disable

setup; cp "$RESHADE_REAL" "$GAME/dxgi.dll"; run SteamAppId=$APPID -- "${ARGV[@]}"
expect foreign "the player's own ReShade as dxgi.dll, Astra's argv: nothing loaded, foreign-reshade in the status" foreign_ok foreign
setup; cp "$RESHADE_REAL" "$GAME/dxgi.dll"; printf 'old' > "$GAME/astra.addon64"; run SteamAppId=$APPID -- "${ARGV[@]}"
expect stale-astra "our own 0.2.x ReShade (dxgi.dll + astra.addon64) beside the exe: nothing loaded, stale-astra in the status" foreign_ok stale-astra

setup; run --
expect noprofile "no SteamAppId, no argv: nothing loaded, nothing written" eval 'vanilla noprofile && nothing_written'

WINEPREFIX="$OUT/prefix" wineserver -k 2>/dev/null || true
[ $fail = 0 ] && echo "proxytest: all cases passed ($PROXY)" || echo "proxytest: FAILED ($PROXY)"
exit $fail
