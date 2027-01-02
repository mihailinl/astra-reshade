#!/bin/bash
# astra_behaviour.dll (astra_behaviour.h), which the Unity foundation carries: astra-bepinex's tools/pack.sh builds it
# with this from the commit it pins.
#   behaviour/build.sh [<out.dll>]    (default: build/astra_behaviour.dll)
# CLANG_CL (default clang-cl): on Windows it finds Visual Studio's CRT and SDK itself; elsewhere they are xwin's (XWIN,
# as ../build.sh). /Brepro: no time in it, the same sources and compiler give the same file.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-$HERE/../build/astra_behaviour.dll}
CLANG_CL=${CLANG_CL:-clang-cl}
mkdir -p "$(dirname "$OUT")"
OUT=$(cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")
OBJ=$(mktemp -d); trap 'rm -rf "$OBJ"' EXIT
flags=(--target=x86_64-pc-windows-msvc -nologo -std:c++20 -O2 -EHsc -MT -LD -W3 -Brepro -fuse-ld=lld-link)
libs=(-link -Brepro -noimplib)
case "$(uname -s)" in
MINGW*|MSYS*) # its own paths, and Git Bash leaves the options as they are
	export MSYS2_ARG_CONV_EXCL='*'
	SRC=$(cygpath -m "$HERE"); TO=$(cygpath -m "$OUT"); TMPO=$(cygpath -m "$OBJ") ;;
*)
	SRC=$HERE; TO=$OUT; TMPO=$OBJ
	X=${XWIN:-$HOME/.xwin}
	[ -d "$X/crt/include" ] || { echo "${0##*/}: no MSVC CRT / Windows SDK at $X (xwin splat --output $X, or set XWIN)" >&2; exit 1; }
	for i in crt/include sdk/include/ucrt sdk/include/um sdk/include/shared; do flags+=("-imsvc$X/$i"); done
	for l in crt/lib/x86_64 sdk/lib/um/x86_64 sdk/lib/ucrt/x86_64; do libs+=("-libpath:$X/$l"); done ;;
esac
"$CLANG_CL" "${flags[@]}" "$SRC/astra_behaviour.cpp" "-Fo$TMPO/astra_behaviour.obj" "-Fe$TO" "${libs[@]}"
echo "wrote $OUT (version $(sed -n 's/^#define ASTRA_BEHAVIOUR_VERSION \([0-9]*\).*/\1/p' "$HERE/astra_behaviour.h"), sha256 $(sha256sum "$OUT" | cut -c1-16))"
