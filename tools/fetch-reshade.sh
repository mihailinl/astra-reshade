#!/bin/bash
# Fetches the ReShade every package of ours carries (tools/pins.sh: RESHADE_VERSION, its setup's and DLL's digests) into
# the submodule's third_party/reshade-<version>-addon/, beside what its tools/fetch_deps.sh fetches: ReShade64.dll,
# extracted from the setup exe reshade.me publishes (it carries its DLLs as an appended zip). Needs curl and 7z, bsdtar,
# unzip, or a tar that is bsdtar (Windows' own; Git Bash's GNU tar reads no zip).
# Then the headers our build of its generic depth add-on takes (generic-depth/) into third_party/reshade-<version>-sdk/:
# ReShade's own (tag v<version>) and the Dear ImGui it is made with, each checked against generic-depth/headers.sha256.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/tools/pins.sh"
DIR="$HERE/extern/minecraft-in-death-stranding/third_party/reshade-$RESHADE_VERSION-addon"
UA="Mozilla/5.0 (X11; Linux x86_64) Firefox/140.0"
sha() { sha256sum "$1" | cut -d' ' -f1; }
mkdir -p "$DIR"
setup="$DIR/ReShade_Setup_${RESHADE_VERSION}_Addon.exe"
[ -f "$setup" ] || curl -fsSL -A "$UA" -e https://reshade.me/ -o "$setup" "https://reshade.me/downloads/ReShade_Setup_${RESHADE_VERSION}_Addon.exe"
[ "$(sha "$setup")" = "$RESHADE_SETUP_SHA256" ] || { echo "$setup is not the pinned ReShade $RESHADE_VERSION Addon setup"; exit 1; }
rm -f "$DIR/ReShade64.dll"
if command -v 7z >/dev/null; then
	7z e -y -o"$DIR" "$setup" ReShade64.dll >/dev/null
elif command -v bsdtar >/dev/null; then
	bsdtar -xf "$setup" -C "$DIR" ReShade64.dll
elif command -v unzip >/dev/null; then
	unzip -q -o -j "$setup" ReShade64.dll -d "$DIR" || [ -f "$DIR/ReShade64.dll" ] # 1: a warning (the exe before the zip)
elif tar --version 2>/dev/null | grep -q bsdtar; then
	tar -xf "$setup" -C "$DIR" ReShade64.dll
else
	echo "need 7z, bsdtar or unzip to unpack $setup"; exit 1
fi
[ "$(sha "$DIR/ReShade64.dll")" = "$RESHADE_DLL_SHA256" ] || { echo "$DIR/ReShade64.dll is not the pinned one"; exit 1; }
echo "$DIR/ReShade64.dll: ReShade $RESHADE_VERSION Addon"

SDK="$HERE/extern/minecraft-in-death-stranding/third_party/reshade-$RESHADE_VERSION-sdk"
RESHADE_RAW=${RESHADE_RAW:-https://raw.githubusercontent.com/crosire/reshade/v$RESHADE_VERSION}
IMGUI_RAW=${IMGUI_RAW:-https://raw.githubusercontent.com/ocornut/imgui/$RESHADE_IMGUI_COMMIT}
mkdir -p "$SDK/include" "$SDK/imgui"
while read -r want file; do
	file=${file%$'\r'} # (a Windows checkout's line ends)
	if [ ! -f "$SDK/$file" ] || [ "$(sha "$SDK/$file")" != "$want" ]; then
		case "$file" in
		include/*) url="$RESHADE_RAW/$file" ;;
		imgui/*) url="$IMGUI_RAW/${file#imgui/}" ;;
		*) echo "generic-depth/headers.sha256: $file is of neither"; exit 1 ;;
		esac
		curl -fsSL -o "$SDK/$file" "$url"
	fi
	[ "$(sha "$SDK/$file")" = "$want" ] || { echo "$SDK/$file is not the pinned one"; exit 1; }
done < "$HERE/generic-depth/headers.sha256"
echo "$SDK: ReShade $RESHADE_VERSION's add-on headers"
