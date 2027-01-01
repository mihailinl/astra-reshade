#!/bin/bash
# The tests that run on any machine, no game, no Windows:
#   1. the add-on's portable core (line protocol, provider state, camera math, frame ring, the tonemapper finder, the
#      tone mapping and its HLSL twin's constants) - native C++;
#   2. the AstraUE Lua mod's maths and its pipe lines, against a stub of UE4SS - plain Lua 5.4;
#   3. AstraPassthrough.fx through ReShade's own FX compiler front end (tools/fxcheck.sh), alone and with every game
#      hook (AstraGame.fxh) defined;
#   4. the HLSL ReShade makes of it through Wine's d3dcompiler_47 - what it compiles with under Proton when the game
#      ships none (tools/winecheck.sh; skipped without wine or the xwin SDK);
#   5. the WebSocket client (the link to her engine) against peers that misbehave, built for Windows and run under Wine
#      (tools/wstest.sh; skipped the same way);
#   6. the link and the provider pipe survive the device they started for being destroyed and a new one taking its
#      place (a game's device recreate: DS2's start-up reload, alt-tab/fullscreen toggles, a resolution change) -
#      tools/relinktest.sh, built and skipped the same way as tools/wstest.sh;
#   7. the game folder's dwmapi.dll (loader/): its decisions natively (tests/loader_tests.cpp), and the DLL itself under
#      Wine, beside a test exe that imports dwmapi (tools/proxytest.sh, skipped the same way as tools/wstest.sh);
#   8. UE4SS's per-game data (zCustomGameConfigs) staged with a full UE4SS-settings.ini per game folder
#      (tests/game_configs_test.py; on the real upstream data too once tools/package-unreal.sh has run);
#   9. the release packer (tools/gi-pack.py) refuses a game file without a digest: Astra's launcher checks every file
#      it placed beside the game's exe against its digest at each Play;
#  10. the REDengine providers' sun (runners/redengine/common/sun.hpp): The Witcher 3's marks measured from Geralt's
#      shadow, Cyberpunk's astronomical path; the world's rate (common/world_rate.hpp), V's health as raw facts
#      (common/health_rules.hpp), her walk beside the player (common/follow.hpp, asks.hpp), what she does while
#      he is away (common/rest.hpp, rest_places.hpp), the ground under her feet (common/feet_ground.hpp) and when Cyberpunk's prompt
#      «[F] Погладить» shows (common/pet_prompt.hpp), her walk under V's palm (common/pet_approach.hpp), the parts of his clip
#      (common/pet_clip.hpp) - native C++;
#  11. Astra Link, the game's side (src/gamelink_rules.h: the link file, hello and resume, rates, the context, events,
#      quiet), what the REDengine providers tell her AI (common/link_facts.hpp) and the tools they run for it
#      (common/link_tools.hpp, against Cyberpunk's astra-gi.toml) - native C++; then the add-on's real
#      Link thread and socket against a stand-in daemon (tools/link-mock.py), built and skipped as tools/wstest.sh
#      (tools/linktest.sh);
#  12. a game's end with the add-on's threads still running (src/process_end.h): no crash, and FreeLibrary still destroys
#      the statics - tools/exittest.sh, built and skipped as tools/wstest.sh.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT="$HERE/build/tests"
mkdir -p "$OUT"
CXX=${CXX:-clang++}
# UE4SS embeds Lua 5.4: test with that version when it is installed
LUA=$(command -v lua5.4 || command -v lua || true)
LINES=""
if [ -n "$LUA" ]; then
	"$LUA" "$HERE/tests/astraue_tests.lua" "$HERE/runners/unreal/AstraUE/Scripts/main.lua" "$OUT/astraue_lines.txt"
	LINES="$OUT/astraue_lines.txt" # ...and the add-on's parser must read every line the mod wrote
else
	echo "no lua: the AstraUE tests were skipped"
fi
$CXX -std=c++20 -O1 -Wall -Wextra -pthread -I"$HERE/src" -DASTRA_FX="\"$HERE/shaders/AstraPassthrough.fx\"" -DASTRA_SRC="\"$HERE/src\"" "$HERE/tests/core_tests.cpp" "$HERE/src/lines.cpp" "$HERE/src/ring.cpp" -o "$OUT/core_tests"
"$OUT/core_tests" $LINES
# the game folder's dwmapi.dll: its decisions natively, then the DLL itself under Wine (tools/proxytest.sh)
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/loader_tests.cpp" -o "$OUT/loader_tests"
"$OUT/loader_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/sun_tests.cpp" -o "$OUT/sun_tests"
"$OUT/sun_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/world_rate_tests.cpp" -o "$OUT/world_rate_tests"
"$OUT/world_rate_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/health_rules_tests.cpp" -o "$OUT/health_rules_tests"
"$OUT/health_rules_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/feet_ground_tests.cpp" -o "$OUT/feet_ground_tests"
"$OUT/feet_ground_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/pet_prompt_tests.cpp" -o "$OUT/pet_prompt_tests"
"$OUT/pet_prompt_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/follow_tests.cpp" -o "$OUT/follow_tests"
"$OUT/follow_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/early_tests.cpp" -o "$OUT/early_tests"
"$OUT/early_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/pet_approach_tests.cpp" -o "$OUT/pet_approach_tests"
"$OUT/pet_approach_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/pet_clip_tests.cpp" -o "$OUT/pet_clip_tests"
"$OUT/pet_clip_tests"
$CXX -std=c++20 -O1 -Wall -Wextra -pthread "$HERE/tests/gamelink_tests.cpp" -o "$OUT/gamelink_tests"
"$OUT/gamelink_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/link_facts_tests.cpp" -o "$OUT/link_facts_tests"
"$OUT/link_facts_tests"
$CXX -std=c++20 -O1 -Wall -Wextra "$HERE/tests/link_tools_tests.cpp" -o "$OUT/link_tools_tests"
"$OUT/link_tools_tests"
# her walk in every runner against the rules all games share (docs/walk-rules.json)
python3 "$HERE/tests/walk_rules_test.py" "$HERE"
# ...and the same player's ways walked past each of them, within the same limits (docs/walk-routes.json)
python3 "$HERE/tests/walk_routes.py" --plain "$OUT/routes.txt"
if [ -n "$LUA" ]; then
	"$LUA" "$HERE/tests/walk_routes.lua" "$HERE/runners/unreal/AstraUE/Scripts/main.lua" "$OUT/routes.txt" "$OUT/walk_unreal.txt"
	python3 "$HERE/tests/walk_routes.py" Unreal "$OUT/walk_unreal.txt"
fi
$CXX -std=c++20 -O2 -Wall -Wextra "$HERE/tests/walk_routes.cpp" -o "$OUT/walk_routes"
"$OUT/walk_routes" cyberpunk "$OUT/routes.txt" "$OUT/walk_cyberpunk.txt"
python3 "$HERE/tests/walk_routes.py" "Cyberpunk 2077" "$OUT/walk_cyberpunk.txt"
# ...the same through the library other games load (behaviour/astra_behaviour.h): the same walk to the last digit, and
# within the limits when the game answers three frames late
"$OUT/walk_routes" cyberpunk "$OUT/routes.txt" "$OUT/walk_library.txt" 10 library
cmp "$OUT/walk_cyberpunk.txt" "$OUT/walk_library.txt"
"$OUT/walk_routes" cyberpunk "$OUT/routes.txt" "$OUT/walk_library.txt" 10 library 3
python3 "$HERE/tests/walk_routes.py" "The library, 3 frames late" "$OUT/walk_library.txt"
# ...and as the Unity foundation carries it, a Windows DLL (skipped without the xwin SDK)
if [ -d "${XWIN:-$HOME/.xwin}/crt/include" ]; then bash "$HERE/behaviour/build.sh" "$OUT/astra_behaviour.dll"; else echo "behaviour/build.sh: skipped, no xwin SDK"; fi
"$OUT/walk_routes" witcher3 "$OUT/routes.txt" "$OUT/walk_witcher3.txt"
python3 "$HERE/tests/walk_routes.py" "The Witcher 3" "$OUT/walk_witcher3.txt"
"$HERE/tools/fxcheck.sh"
# ...and with every game hook defined (tests/hooks/AstraGame.fxh in place of the foundation's empty one)
mkdir -p "$OUT/hooks"
cp "$HERE/shaders/AstraPassthrough.fx" "$HERE/tests/hooks/AstraGame.fxh" "$OUT/hooks/"
"$HERE/tools/fxcheck.sh" "$OUT/hooks/AstraPassthrough.fx"
"$HERE/tools/winecheck.sh" "$HERE"/shaders/*.fx "$OUT/hooks/AstraPassthrough.fx"
"$HERE/tools/wstest.sh"
"$HERE/tools/linktest.sh"
"$HERE/tools/relinktest.sh"
"$HERE/tools/exittest.sh"
"$HERE/tools/proxytest.sh"
# UE4SS's per-game data merged into full settings files (tools/ue4ss-game-configs.py), and the real one when staged
python3 "$HERE/tests/game_configs_test.py" "$HERE"
GP="$OUT/gipack"
rm -rf "$GP" && mkdir -p "$GP/staged" && printf 'x' > "$GP/staged/a.dll"
printf 'schema = 1\n[[game_files]]\nfrom = "a.dll"\nto = "${game}/a.dll"\n' > "$GP/undigested.toml"
printf 'schema = 1\n[[game_files]]\nfrom = "a.dll"\nto = "${game}/a.dll"\nsha256 = "@sha256:a.dll@"\n' > "$GP/digested.toml"
python3 "$HERE/tools/gi-pack.py" "$GP/digested.toml" "$GP/staged" "$GP/ok.zip" >/dev/null
if python3 "$HERE/tools/gi-pack.py" "$GP/undigested.toml" "$GP/staged" "$GP/bad.zip" >/dev/null 2>&1; then
	echo "gi-pack: a game file without a digest was packed"
	exit 1
fi
echo "gi-pack: a game file without a digest is refused"
