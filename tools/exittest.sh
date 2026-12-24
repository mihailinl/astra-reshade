#!/bin/bash
# tests/exit_tests.cpp - a game's end with a thread of the add-on still running (src/process_end.h) - built for Windows
# (clang-cl, the xwin CRT/SDK as build.sh) and run under Wine, in tools/winecheck.sh's prefix. Without wine or xwin it
# says so and passes.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
X=${XWIN:-$HOME/.xwin}
command -v wine >/dev/null || { echo "exittest: no wine, skipped"; exit 0; }
[ -d "$X/crt/include" ] || { echo "exittest: no xwin CRT/SDK at $X, skipped"; exit 0; }
OUT="$HERE/build/exittest"
mkdir -p "$OUT"
build()
{
	clang-cl --target=x86_64-pc-windows-msvc /nologo /O1 /MT /EHsc /std:c++20 /DNOMINMAX /DWIN32_LEAN_AND_MEAN -fuse-ld=lld-link \
		-Wno-unused-command-line-argument /imsvc "$X/crt/include" /imsvc "$X/sdk/include/ucrt" /imsvc "$X/sdk/include/um" /imsvc "$X/sdk/include/shared" \
		/I "$HERE/src" "$HERE/tests/exit_tests.cpp" "$@" \
		/link /libpath:"$X/crt/lib/x86_64" /libpath:"$X/sdk/lib/um/x86_64" /libpath:"$X/sdk/lib/ucrt/x86_64" >/dev/null
}
(cd "$OUT" && build /LD /DEXIT_DLL /Fe"exit_module.dll" && build /Fe"exit_tests.exe" && rm -f ./*.obj ./*.lib ./*.exp)
export WINEPREFIX="$HERE/build/winecheck/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml="
[ -d "$WINEPREFIX" ] || wineboot -i >/dev/null 2>&1
cd "$OUT" && wine ./exit_tests.exe
