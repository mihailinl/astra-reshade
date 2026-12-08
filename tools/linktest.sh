#!/bin/bash
# tests/gamelink_mock_test.py - the add-on's Astra Link (src/gamelink.cpp, its thread and the WebSocket client) against a
# stand-in daemon (tools/link-mock.py) - with tests/gamelink_driver.cpp built for Windows (clang-cl, the xwin CRT/SDK as
# tools/wstest.sh) and run under Wine. Without wine or xwin it says so and passes. On Windows, build the driver with cl
# (src/gamelink.cpp, src/provider.cpp, ws.cpp) and run the .py with it directly.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
X=${XWIN:-$HOME/.xwin}
MC=${MC_DIR:-$HERE/extern/minecraft-in-death-stranding}
command -v wine >/dev/null || { echo "linktest: no wine, skipped"; exit 0; }
[ -d "$X/crt/include" ] || { echo "linktest: no xwin CRT/SDK at $X, skipped"; exit 0; }
OUT="$HERE/build/linktest"
mkdir -p "$OUT"
(cd "$OUT" && clang-cl --target=x86_64-pc-windows-msvc /nologo /O1 /MT /EHsc /std:c++20 /DNOMINMAX /DWIN32_LEAN_AND_MEAN -fuse-ld=lld-link \
	-Wno-unused-command-line-argument /imsvc "$X/crt/include" /imsvc "$X/sdk/include/ucrt" /imsvc "$X/sdk/include/um" /imsvc "$X/sdk/include/shared" \
	/I "$HERE/include" /I "$HERE/src" /I "$MC/ds/src" "$HERE/tests/gamelink_driver.cpp" "$HERE/src/gamelink.cpp" "$HERE/src/provider.cpp" \
	"$MC/ds/src/ws.cpp" /Fe"gamelink_driver.exe" \
	/link /libpath:"$X/crt/lib/x86_64" /libpath:"$X/sdk/lib/um/x86_64" /libpath:"$X/sdk/lib/ucrt/x86_64" >/dev/null
	rm -f ./*.obj)
export WINEPREFIX="$HERE/build/winecheck/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml="
[ -d "$WINEPREFIX" ] || wineboot -i >/dev/null 2>&1
WINE=wine python3 "$HERE/tests/gamelink_mock_test.py" "$OUT/gamelink_driver.exe" "$OUT/run"
