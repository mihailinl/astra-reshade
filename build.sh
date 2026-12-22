#!/bin/bash
# Cross-build the add-on on Linux: clang-cl + lld-link against the MSVC CRT / Windows SDK from xwin.
#   ./build.sh    ->  build/astra.addon64, build/generic_depth.addon64 (generic-depth/README.md),
#                     build/dwmapi.dll (the game folder's loader: loader/dwmapi_proxy.cpp)
# Shared code (the WebSocket client, fault containment) comes from Minecraft in Death Stranding, a git submodule:
#   git submodule update --init && extern/minecraft-in-death-stranding/tools/fetch_deps.sh   (ReShade's headers, imgui)
#   tools/fetch-reshade.sh   (the pinned ReShade and the headers of its generic depth)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
X=${XWIN:-$HOME/.xwin}
MC=${MC_DIR:-$HERE/extern/minecraft-in-death-stranding} # MC_DIR: a local checkout instead
TP="$MC/third_party"
[ -f "$MC/ds/src/ws.cpp" ] || { echo "the submodule is missing: git submodule update --init"; exit 1; }
[ -f "$TP/reshade-include/reshade.hpp" ] || { echo "run $MC/tools/fetch_deps.sh first"; exit 1; }
[ -d "$X/crt/include" ] || { echo "no MSVC CRT / Windows SDK at $X (xwin splat --output $X, or set XWIN)"; exit 1; }
mkdir -p "$HERE/build"
cat > "$HERE/compile_flags.txt" <<FLAGS
--driver-mode=cl
--target=x86_64-pc-windows-msvc
/std:c++20
/EHsc
/DNOMINMAX
/TP
-imsvc$X/crt/include
-imsvc$X/sdk/include/ucrt
-imsvc$X/sdk/include/um
-imsvc$X/sdk/include/shared
-I$(cd "$TP" && pwd)/reshade-include
-I$(cd "$TP" && pwd)/imgui
-I$HERE/include
-I$MC/ds/src
FLAGS
cd "$HERE/build"
clang-cl --target=x86_64-pc-windows-msvc /nologo /std:c++20 /O2 /EHsc /MT /LD /W3 /DNOMINMAX /DWIN32_LEAN_AND_MEAN -fuse-ld=lld-link \
	-Wno-unused-command-line-argument -Wno-missing-braces \
	/imsvc "$X/crt/include" /imsvc "$X/sdk/include/ucrt" /imsvc "$X/sdk/include/um" /imsvc "$X/sdk/include/shared" \
	/I "$TP/reshade-include" /I "$TP/imgui" /I "$HERE/include" /I "$HERE/src" /I "$MC/ds/src" \
	"$HERE"/src/*.cpp "$MC"/ds/src/{guard,ws}.cpp /Fe"astra.addon64" \
	/link /libpath:"$X/crt/lib/x86_64" /libpath:"$X/sdk/lib/um/x86_64" /libpath:"$X/sdk/lib/ucrt/x86_64"
rm -f ./*.obj ./*.lib ./*.exp
ls -la astra.addon64
XWIN="$X" "$HERE/tools/build-generic-depth.sh" "$HERE/build/generic_depth.addon64"

# The game folder's dwmapi.dll: UE4SS's own proxy, forwarding every export of System32's dwmapi.dll and loading
# ReShade + UE4SS from Astra's profile only on Astra's own launch (loader/dwmapi_proxy.cpp). Its forwarding half is
# generated from loader/dwmapi.exports, as UE4SS's proxy_generator generates it.
mkdir -p "$HERE/build/loader"
cd "$HERE/build/loader"
python3 "$HERE/loader/gen_proxy.py" "$HERE/loader/dwmapi.exports" . >/dev/null
clang --target=x86_64-pc-windows-msvc -c dwmapi_stubs.s -o dwmapi_stubs.o
# /Brepro (compiler and linker): no timestamps, so the same sources give the same dwmapi.dll - the digest the manifest
# pins does not change with the time of a rebuild
clang-cl --target=x86_64-pc-windows-msvc /nologo /std:c++20 /O2 /EHsc /MT /LD /W3 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Brepro -fuse-ld=lld-link \
	-Wno-unused-command-line-argument \
	/imsvc "$X/crt/include" /imsvc "$X/sdk/include/ucrt" /imsvc "$X/sdk/include/um" /imsvc "$X/sdk/include/shared" \
	/I "$HERE/build/loader" "$HERE/loader/dwmapi_proxy.cpp" dwmapi_stubs.o /Fe"dwmapi.dll" \
	/link /Brepro /DEF:dwmapi.def /libpath:"$X/crt/lib/x86_64" /libpath:"$X/sdk/lib/um/x86_64" /libpath:"$X/sdk/lib/ucrt/x86_64"
mv dwmapi.dll "$HERE/build/dwmapi.dll"
rm -f ./*.obj ./*.o ./*.lib ./*.exp
ls -la "$HERE/build/dwmapi.dll"
