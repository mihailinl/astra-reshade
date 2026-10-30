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
#   foreign     the player's own ReShade (the real ReShade 6.8.0, as dxgi.dll) beside the exe: nothing loaded, and
#               astra-loader-status.json says foreign-reshade
#   noprofile   no SteamAppId and no argv: nothing loaded, nothing written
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
RESHADE_REAL="$HERE/extern/minecraft-in-death-stranding/third_party/reshade-6.8.0-addon/ReShade64.dll"
OUT="$HERE/build/proxytest"
mkdir -p "$OUT/bin"
CL=(clang-cl --target=x86_64-pc-windows-msvc /nologo /O1 /MT /EHsc /D_CRT_SECURE_NO_WARNINGS -fuse-ld=lld-link -Wno-unused-command-line-argument
	/imsvc "$X/crt/include" /imsvc "$X/sdk/include/ucrt" /imsvc "$X/sdk/include/um" /imsvc "$X/sdk/include/shared")
LINK=(/link /libpath:"$X/crt/lib/x86_64" /libpath:"$X/sdk/lib/um/x86_64" /libpath:"$X/sdk/lib/ucrt/x86_64")
(cd "$OUT/bin" &&
	"${CL[@]}" "$HERE/tests/proxy/host.cpp" /Fe"host.exe" "${LINK[@]}" >/dev/null &&
	"${CL[@]}" /LD /DFAKE_RESHADE "$HERE/tests/proxy/fake_module.cpp" /Fe"fake_reshade.dll" "${LINK[@]}" >/dev/null &&
	"${CL[@]}" /LD "$HERE/tests/proxy/fake_module.cpp" /Fe"UE4SS.dll" "${LINK[@]}" >/dev/null &&
	rm -f ./*.obj ./*.lib ./*.exp)

# never a dialog on the desktop: no display at all; no menu entries written (winemenubuilder off)
export WINEPREFIX="$OUT/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winemenubuilder.exe=d;dwmapi=n,b"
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
	rm -rf "$T" && mkdir -p "$GAME" "$PROFILE/ue4ss" "$PROFILE/reshade"
	cp "$OUT/bin/host.exe" "$GAME/" && cp "$PROXY" "$GAME/dwmapi.dll"
	cp "$OUT/bin/UE4SS.dll" "$PROFILE/ue4ss/" && cp "$OUT/bin/fake_reshade.dll" "$PROFILE/reshade/$RS_NAME"
}
now_ms() { date +%s%3N; }
arm() { printf '{"schema":1,"appid":%s,"started_unix_ms":%s}' "$1" "$2" > "$PROFILE/play-arm.json"; }
# run <name> [env...] -- [args...]: the exe's stdout in $T/out.txt, its exit code in $rc
run() {
	local envs=() args=()
	while [ $# -gt 0 ] && [ "$1" != "--" ]; do envs+=("$1"); shift; done
	[ "$1" = "--" ] && shift
	args=("$@")
	rc=0
	(cd "$GAME" && env XDG_DATA_HOME="$T/xdg" "${envs[@]}" timeout 60 wine "$GAME/host.exe" "${args[@]}") > "$T/out.txt" 2>/dev/null || rc=$?
	tr -d '\r' < "$T/out.txt" > "$T/out.clean" && mv "$T/out.clean" "$T/out.txt"
}
has() { grep -qxF "$1" "$T/out.txt"; }
seen() { grep "^$1_seen=" "$T/out.txt" | cut -d= -f2-; }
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
	case "$u" in *"mods=${WPROFILE}/ue4ss/Mods|reshade_loaded=1") ;; *) bad "$name" "UE4SS saw $u (want its Mods folder, ReShade first)"; return 1 ;; esac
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
	if "$@"; then pass "$what"; else bad "$name" "log: $(tail -n 2 "$PROFILE/astra-loader.log" 2>/dev/null | tr '\n' ' ') status: $(cat "$PROFILE/astra-loader-status.json" 2>/dev/null)"; fi
}
logged() { grep -qF "$1" "$PROFILE/astra-loader.log" 2>/dev/null; }
no_status() { [ ! -e "$PROFILE/astra-loader-status.json" ]; }
nothing_written() { [ ! -e "$PROFILE/astra-loader.log" ] && no_status; }
plain_ok() { vanilla plain && logged 'not armed (no Astra argv; play-arm.json: no-file)' && no_status; }
stale_ok() { vanilla "$1" && logged "play-arm.json: $2" && no_status; }
foreign_ok() {
	vanilla foreign && python3 - "$PROFILE/astra-loader-status.json" <<'PY'
import json, sys
s = json.load(open(sys.argv[1]))
assert s["reason"] == "foreign-reshade" and s["file"] == "dxgi.dll" and s["version"] == "6.8.0" and not s["reshade"] and not s["ue4ss"], s
PY
}
ARGV=(-AstraConfig "$WPROFILE/astra-reshade.ini" --ue4ss-path "$WPROFILE/ue4ss/UE4SS.dll")

setup; run SteamAppId=$APPID --
expect plain "a plain Steam launch: nothing loaded, no dialog, exit 0, forwarded, logged" plain_ok

setup; run SteamAppId=$APPID -- "${ARGV[@]}"
expect argv "Astra's argv: ReShade, then UE4SS, from the profile, each with its environment" loaded argv argv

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
setup; arm $APPID "$(now_ms)"; run SteamAppId=$APPID -- "${ARGV[@]}"
expect argv-keeps "Astra's argv with a fresh play-arm.json beside it: loaded by argv, the file left for a restart" \
	eval 'loaded argv-keeps argv && [ -e "$PROFILE/play-arm.json" ]'
rm -f "$PROFILE/astra-loader-status.json"; run SteamAppId=$APPID --
expect argv-restart "the game's own restart without argv right after: armed by the file, which it consumes" eval 'loaded argv-restart play-arm && consumed'
rm -f "$PROFILE/astra-loader-status.json"; run SteamAppId=$APPID --
expect restart-then-plain "a plain start after that: nothing loaded" stale_ok restart-then-plain no-file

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
expect foreign "the player's own ReShade as dxgi.dll, Astra's argv: nothing loaded, foreign-reshade in the status" foreign_ok

setup; run --
expect noprofile "no SteamAppId, no argv: nothing loaded, nothing written" eval 'vanilla noprofile && nothing_written'

WINEPREFIX="$OUT/prefix" wineserver -k 2>/dev/null || true
[ $fail = 0 ] && echo "proxytest: all cases passed ($PROXY)" || echo "proxytest: FAILED ($PROXY)"
exit $fail
