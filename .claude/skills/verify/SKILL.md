---
name: verify
description: Check your own change before you open or merge a pull request - which checks fit which kind of change, what a pass looks like, and what only a run inside a game can show. Use after any edit to the add-on, the loaders, the Unreal or REDengine runners, the packages or the documents, before calling the work done.
---

# Verify your change

Rules live in `README.md`, `docs/` and each runner's own README; this file says which check answers which change and what a pass looks like. Take **every** section your diff touches.

- There is no CI here: what you did not run, nobody ran.
- Exit code 0 is not enough. The Wine and Lua parts print `no wine, skipped`, `skipped` or `skip` and still exit 0. A skipped part is **not run**.
- Report each check that did not run, with the reason. "Should work" is not a result.
- Commands run from the repository root; the `.sh` scripts need bash (Git Bash on Windows, with `PYTHON=py` where python is not on PATH).

## Without a game

### Shared C++ (`src/`), shaders, Lua
1. `./build.sh` (Linux tools, see [Build](../../../README.md)). Pass: exit 0 and fresh `build/astra.addon64`, `build/generic_depth.addon64`, `build/dwmapi.dll`.
2. `tests/run.sh`. Pass: exit 0, no `skipped` line, and the last check `gi-pack: a game file without a digest is refused` is reached. It runs the C++ suites, `tests/astraue_tests.lua`, the shader compile (`tools/fxcheck.sh`) and the Wine tests.
3. No full toolchain: compile the suite of the file you touched alone, for example `clang++ -std=c++20 -O1 -Wall -Wextra tests/sun_tests.cpp -o build/tests/sun_tests && build/tests/sun_tests`. Pass: exit 0. Say that the other suites did not run.

New logic that can be reached without a game goes into one of these suites with the change.

### Loaders
- `dwmapi.dll`: `tools/proxytest.sh` under Wine, or `tools/proxytest.ps1` on Windows. Pass: exit 0 and `proxytest: all cases passed`; name each `proxytest: skip` line.
- The Witcher 3 `dsound.dll`: `tools/w3loadertest.ps1` on Windows. Pass: exit 0 and `w3loadertest: ok`. The network share case is skipped without an admin share.

Neither starts a game or opens a window.

### REDengine runners (Windows, MSVC)
- Cyberpunk: `runners/redengine/cyberpunk/build-win.ps1`. Pass: exit 0 and a fresh `AstraRED4.dll` in `build/redengine`. `-CoreOnly` builds less: say so if you used it.
- The Witcher 3: `runners/redengine/witcher3/build-win.ps1`. Pass: exit 0, fresh `AstraW3.addon64` and `dsound.dll`.
- A build proves that it compiles. Hooks, addresses and scripts are proved only in the game.

### Link with Astra
`tools/linktest.sh` (the real link code against the stand-in `tools/link-mock.py`), `tools/relinktest.sh`, `tools/exittest.sh` under Wine (`tests/run.sh` calls them). Pass: exit 0 and no `skipped`.

### Game configs and packages
1. `python tests/game_configs_test.py`. Pass: exit 0. Needs neither Wine nor a compiler.
2. The package you touched: `tools/package-unreal.sh`, `tools/package-cyberpunk.sh` or `tools/package-witcher3.sh`. Pass: exit 0 and a fresh `build/astra-gi*.zip`. A download that changed needs its pin in `tools/pins.sh`; never loosen the digest check in `tools/gi-pack.py` to get through.
3. `gi-probe check --provenance first-party <zip>`. Pass: exit 0.
4. Unreal package, older launchers: `tools/oldlaunchertest.sh` with `LAUNCHER` and `V021_ZIP`. Without the launcher binary it exits 0 having checked nothing: not run.

### Documents
Search the repository for every path, flag, test name and heading your text mentions. Pass: each is found. If a known problem is solved or found, `docs/STATUS.md` says so in the same pull request.

## Only inside a game

Drawing, depth, light, ground, the camera, prompts and following are proved by a run, never by a build. Games start only in your turn: ask the `tg-relay` session for the screen slot and the profile, and tell it when you finish. No slot: report "not tried in a game".

Behaviour common to all games (`src/`, the shaders, the shared Lua) is tried in **every** supported game, Unreal and REDengine, not in one. A change inside one runner or one game's config is tried in the games it serves. List each game with its result.

1. Unreal: follow [LIVE-TEST](../../../docs/LIVE-TEST.md); `tools/ue-test-driver/README.md` moves the camera and the player from a file, so two runs can be compared. REDengine: the "Install by hand" and "Open" parts of the runner's README.
2. Logs in the game's profile. Pass: `astra-loader-status.json` says `loaded`; `reshade/ReShade.log` and `reshade/astra-reshade.log` have no error about our add-on; on Unreal `ue4ss/UE4SS.log` has no Lua error from ours.
3. The picture, in a screenshot or a short clip. Pass: feet on the ground, objects in front hide her, light and shade match the place, nothing left on screen after she goes, and the changed behaviour itself is seen.

A failure that fits "Likely failure modes" in LIVE-TEST is looked up there first.

## When a person has to look

- **Yes, once, after everything above is green**: her look, animation, size or place on screen, a new prompt or key, a trade-off between two behaviours. Bring the picture and one question.
- **No**: refactors, fixes proved by a test or a log line, documents, tools, pins. Decide and write what you ran in the pull request.
