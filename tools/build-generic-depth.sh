#!/bin/bash
# Builds our generic depth add-on (generic-depth/README.md) with clang-cl + lld-link:
#   tools/build-generic-depth.sh <out.addon64>
# against xwin's MSVC CRT and Windows SDK, as ./build.sh (XWIN), or, where there is none, the ones a Visual Studio prompt
# names in INCLUDE and LIB (vcvars64.bat). Built as upstream's project builds it: C++17, a static CRT, ImTextureID 64 bits.
# /Brepro: no timestamps, the same tools give the same bytes. The headers: tools/fetch-reshade.sh.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/tools/pins.sh"
[ -n "$1" ] || { echo "usage: $0 <out.addon64>"; exit 1; }
mkdir -p "$(dirname "$1")"
OUT="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
SDK="$HERE/extern/minecraft-in-death-stranding/third_party/reshade-$RESHADE_VERSION-sdk"
[ -f "$SDK/include/reshade.hpp" ] && [ -f "$SDK/imgui/imgui.h" ] || { echo "no headers in $SDK: run tools/fetch-reshade.sh"; exit 1; }
X=${XWIN:-$HOME/.xwin}
inc=() lib=()
if [ -d "$X/crt/include" ]; then
	inc=(/imsvc "$X/crt/include" /imsvc "$X/sdk/include/ucrt" /imsvc "$X/sdk/include/um" /imsvc "$X/sdk/include/shared")
	lib=(/libpath:"$X/crt/lib/x86_64" /libpath:"$X/sdk/lib/um/x86_64" /libpath:"$X/sdk/lib/ucrt/x86_64")
elif [ -z "$INCLUDE" ] || [ -z "$LIB" ]; then
	echo "no MSVC CRT / Windows SDK at $X (xwin splat --output $X, or set XWIN), and no Visual Studio prompt's INCLUDE and LIB"
	exit 1
fi
# paths relative to a folder of its own: the file's bytes hold none of this machine's
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
cp "$HERE/generic-depth/generic_depth_addon.cpp" "$W/"
cp -r "$SDK/include" "$SDK/imgui" "$W/"
cd "$W"
# (Git Bash would turn /options into paths)
export MSYS2_ARG_CONV_EXCL='*'
clang-cl --target=x86_64-pc-windows-msvc /nologo /std:c++17 /O2 /EHsc /MT /LD /W3 /DWIN32_LEAN_AND_MEAN /DNOMINMAX /DImTextureID=ImU64 /DNDEBUG \
	/Brepro -fuse-ld=lld-link -Wno-unused-command-line-argument -Wno-missing-braces -Wno-switch \
	"${inc[@]}" /I include /I imgui generic_depth_addon.cpp /Fegeneric_depth.addon64 /link /Brepro "${lib[@]}"
mv generic_depth.addon64 "$OUT"
ls -la "$OUT"
