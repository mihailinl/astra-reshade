# The REDengine runners: Cyberpunk 2077 (REDengine 4) and The Witcher 3 (REDengine 3)

Both are **providers** of the add-on's API (`include/astra_provider.h`): they hand `astra.addon64` the game's camera
and the player at every Present, and the follow brain they share (`common/follow.hpp`) walks her beside the player.

The follow brain is the Unity foundation's companion (astra-bepinex `Follower.cs`, PEAK 2026-12-02) with one GAIT in
every game (2026-12-06): while he stands she stays where she is however he looks round, now and then strolls to a spot
near him (more often where he looks) and turns back to him; when he walks off past `FollowStart` (or runs off) she comes
along BESIDE him, 50-105° off his heading, never in his back; she never comes nearer than `KeepDistance` on her own.
Her speed and heading change at a person's pace: up at 1.5-3 m/s² (2 toward a brisk walk, 3 after a sprinting V), down
at 4.5, the change ramping in (no jolt), turning in arcs; behind her place she goes at most 0.6 m/s + 25 % of his pace
faster than he does (the
old law took her from a stand to 7 m/s in 0.7 s). His pace and position are eased before she paces him (a sample
every 0.15 s made her twitch beside him). Too far, a floor apart or stuck, she is put near him IN A PUFF OF SMOKE: the
provider raises `teleport_out` where she stands, puts her 0.12 s later and raises `teleport_in`, then `teleport_done`;
her animation set throws the dress change's smoke on them (astra-companion `feat/teleport-puff`), and the add-on keeps
her old picture where it was across the jump (`carry.h`).
ReShade (the add-on build) and `astra.addon64` are installed as for any game (the repo's README, *Install*).

**Cyberpunk 2077 is made for DLSS only**: choose DLSS in the game's graphics settings. Only then is she drawn into the
upscaler's input and smoothed with the rest of the picture. The game links FSR 2.1 in and calls XeSS in a way the add-on
does not catch: with either, or with no upscaler, she is drawn over the finished picture, over the game's interface too,
and thin leaves in front of her may shimmer.

**In The Witcher 3 she is drawn with the camera of the picture she is in.** Which of the script's cameras that is, its
ticks do not say; the game does, to Streamline (`astra_provider_camera_moved`, `common/early.hpp`): with DLSS and XeSS from
inside the upscaler's own call, with FSR and with no upscaler at the Present, where the game has named one camera since the
Present before. So she stands where she stands while the camera turns. Where the game says nothing she goes by the ticks, and
may be a frame behind the picture.

**Her size** as the player sets it in Astra, 50 to 200 % (`astra_provider_size`; `Sized` in `common/follow.hpp`, the laws of
the other games). At 100 % nothing of the walk below changes. A small one's paces shrink with her, and far behind she
hurries, up to 1.5 times her run (at 50 %: 3.9 m/s, V's ordinary pace is 3.5), when that brings her back; beside him she
goes as fast as he does while that is enough. A big one's paces grow by the root of her size, and her distances with it - or
she keeps the usual ones where a wall is in the way. A change comes in at 1.5 a second. In a car's seat she is never
bigger than 100 % (the roof), and the prompt to pet her comes only at 80 to 130 %, where V's hand gets to her head.

**While he is away** from the keyboard (45 s without a step or a turn of his view; `common/rest.hpp`, the law and the
numbers of the other games) she now and then sits down or lies down on open floor, sits by a wall or leans on it, comes up
to the camera and knocks on it, or warms up where she stands: `rest_*` tokens, and only while her engine takes them. A step
away, a fight, a talk, a menu, a horse or a car ends it; a turn of his view sends her from the camera. The places
(`common/rest_places.hpp`) are looked for with straight lines the game casts: in Cyberpunk at once (32 a tick at most), in
The Witcher 3 through the script (8 a tick). Before the camera she stands where her face is in its picture (its
height over her, its tilt and its field of view), 0.4 m from it or more, and no farther than she knocks: 1.2 m from her
shoulder. So 1.0 m before V's eyes, and 0.85 m before the camera behind Geralt as it stands by itself (1.9 m up, 10° down);
where it looks level she would be under its picture, and there is no such visit. There the place lies between the camera
and Geralt, and she comes round him to it. The game says `own_rests` (a parameter of hers), so that
her engine starts no rest of its own. `[her] Rest=0`: none of it. `[debug] RestHaste=<n>`: her waits n times shorter;
`[debug] RestOnly`: always 1 floor, 2 lying, 3 wall, 4 leaning, 5 the camera, 6 the warm-up.

| | Cyberpunk 2077 (`cyberpunk/`) | The Witcher 3 (`witcher3/`) |
|---|---|---|
| game build | 2.51 (the measurements below are 2.5's), DX12, `bin\x64\Cyberpunk2077.exe` | Remastered 5.02, DX12, `bin\x64_dx12\witcher3.exe` |
| how the data is read | a RED4ext plugin (`AstraRED4.dll`) calls the game's RTTI: `GetCameraSystem`, the player's `GetWorldTransform`, blackboards (`UI_System.IsInMenu`), the mounting system | a script mod (`mod/modAstra`, one new `local` script, no Script Merger) writes 292 floats with a marker every tick (the marker's last value names the layout: a script from before her feet, 64 floats, is told apart in the log - install the mod and the provider from one release); `AstraW3.addon64` finds that array in the game's memory once and reads it at every Present |
| needs | [RED4ext](https://github.com/WopsS/RED4ext) (MIT) 1.32.0 or later in the game: the first for 2.51 | nothing but ReShade |
| camera | position + orientation; the vertical FOV `GetActiveCameraFOV` (51 on foot, 69 in a car's third person) | the camera director's position + axes; the vertical FOV from the camera's own projection of a probe point (`WorldVectorToViewRatio`): `GetFov` disagrees with it on foot |
| near plane (measured) | 0.02 m | 0.2 m (the camera component's `nearPlane` enum reads 2) |
| depth | reversed-Z, infinite | reversed-Z, infinite |
| she hides | menus (`IsInMenu`), pause, a loading screen or the start screen (the simulation clock `GetSimTime` stands while frames go on; after a load she waits 1.5 s more, the clock runs before the screen lifts off black), a car whose front passenger seat is taken, a bike. In the photo mode (`PhotoMode.IsActive`) she stays and stands still (`[her] PhotoMode=0` hides her): the game's own photo never has her, a Steam or Game Bar screenshot does | a frame number that stops (pause, menus, inventory, popups), loading, dialogue or cutscene, free camera, horse (`[her] HideOnHorse`), boat, swimming |
| she rides | the passenger seat of V's car, `play seat` cue | - |
| V's state | raw facts for her game pack, each when it changes: the player state machine's `Combat`, `Locomotion`, `HighLevel`, `Vision`, `Zones` (the game's own enum values) and V's health (`StatPoolsSystem`, read only while she is shown: the main menu's world has a V of its own at 0; `common/health_rules.hpp`: the `health` parameter, and the pack's own `hurt` token when it falls, one per burst) and `photo` (1 while the photo mode shows her). What they mean is the pack's (`cyberpunk/animpack`): on guard in a fight, crouched with V, quiet in a scene, a flinch, poses for a photo, crouched by V when he is down; a world slowed by a Sandevistan is her engine's `world_rate` (a trail of her own pictures) | - |
| what her AI hears (Astra Link) | `cyberpunk/astra/`: the context's schema (`context.json`), the events' (`events/`) and her skill for the game (`SKILL.md`), for the integration's manifest (AstraPlugins `spec/games/link-v1.md`). The add-on holds the Link socket (`src/gamelink.cpp`, its rules `src/gamelink_rules.h`); the provider hands it facts (provider API 7: `astra_provider_link_context`, `_event`, `_quiet`), each a raw fact, no free text. The context, handed on a change and at most every 500 ms (the add-on sends it at most every 1.25 s, the newest wins): `hour`, `health_pct` (steps of 5), `combat` (`calm` / `fighting` / `sneaking`, the PSM's `Combat`), `in_vehicle`, `raining`, `zone` (`public` / `safe` / `restricted` / `dangerous`, the PSM's `Zones`), `district` (26 ids, the district record's `Type` through `link_facts::district_id`), `wanted` (NCPD's heat stage 0..5, `PreventionSystem`). Events (`common/link_facts.hpp`): `session_started`, `player_hurt` (one per burst, as her `hurt` token), `player_died`, `player_revived` (only after a said death), `goal_reached` (the journal's tracked objective gone from active to done, `link_facts::Goals`). Quiet in a menu, the pause, a loading screen, the photo mode and a scene (`HighLevel` SceneTier3-5); V's world is told (the quiet lifted, `session_started`, the context) only once it has held 2 s (`link_facts::Steady`: the main menu's world and a load's start flicker). Off unless Astra wrote the integration a link file (a signed catalogue row) | `witcher3/astra/`, the same add-on. The script writes Link's slots every 3rd tick (`[86..90]`: Geralt's vitality, in combat + dead, his region's code, how many objectives he tracked it saw done, 1 = written); the provider hands on `hour`, `health_pct`, `combat` (`calm` / `fighting`), `on_horse`, `in_boat`, `foul_weather` (the sky clarity's rain, storm, fog, snow), `region` (9 ids: the journal's area, Velen told apart from Novigrad's No Man's Land; `link_facts::witcher3_region`), `indoors`. Events: `session_started`, `player_hurt`, `player_died`, `goal_reached` (`link_facts::Tally` over the script's count; none for a rise across a load); no `player_revived`: a death here ends in a load. Quiet while paused, loading, in a dialogue or a cutscene, under the free camera, and with no array (the main menu). A script from before Link (`[90]` 0) gives `session_started` and what the older slots say. `[debug] Integration` in `AstraW3.ini`, as `[debug] Integration` in `AstraRED4.ini`: the installed id when it is not `astra.witcher3` (a test release elsewhere: `reserved-id`) |
| the world's time | `common/world_rate.hpp`: the simulation clock (`GetSimTime`) against the wall over 0.25 s, in steps of 0.05 (the scanner slows it to 0.15 within half a second, measured live 2026-12-08), told to her engine through `astra_provider_time` (provider API 5): her body slows with the world, her voice does not | - |
| her ground | a raycast under her - and one under each of her feet (`trace_foot`: her feet as her picture last showed them, `astra_provider_feet`, from half a metre above each, ~30 times a second while she stands), sent back as `astra_provider_ground` (provider API 6): her legs put her feet on stairs, a kerb, a slope (`[her] FootGround=0`: she stands on one floor) | a ray down through the `Terrain` and `Static` groups (`StaticTrace`); the navmesh (`NavigationComputeZ`) only where the ray finds nothing: it floats 0.07-0.5 m over the drawn ground, and her shadow came off her feet. Under her feet the same ray, cast by the script every 3rd tick under the feet the provider wrote (`[64..85]`, a tick or a few late: an answer is taken for a foot still within 0.25 m of the point asked about) and handed on the same way (`[her] FootGround=0`: one floor). What both games share - which foot gets a ray, ground that cannot be under her foot, the pace, the debug step - is `common/feet_ground.hpp` |
| her spot | beside V (the follow brain above; she appears in front of him at a side, 30° off his look at 3.3 m); moved off parked cars (rays down through the `Vehicle` collision group) and walls (the human navmesh, `FindPointInSphereOnlyHumanNavmesh` - only where V himself stands on it) to the nearest free spot around him (the follow brain's `free_spot_around`); put inside a car, she steps out, or is put at her spot when the way out crosses another car or a wall | beside Geralt; she appears beside him (`[her] Back=0.2`, `Side=1.1`: the camera hangs ~2.5 m behind him); moved off fences and walls by `NavigationCircleTest` / `NavigationFindSafeSpot` |
| her way | the follow brain's `find_way`: straight if clear, else via a point of V's trail (never one he climbed to), a corner, or two; none for 2 s: she is put at her spot. Clear = rays at her knees and chest through `Static` and `Vehicle` | the same, clear = `NavigationLineTest` |
| the sun | `common/sun.hpp`: an arc from the game's clock (`[sun]` Latitude, Declination, Yaw, Noon, Cyberpunk's Tilt; `Hour` pins the hour), rays from points up her body toward it (`Static` + `Terrain`, and `Vehicle` while she is on foot) for her shade, the sky's clearness for the strength. Clearness: only the rain (`GetRainIntensity`): 2.5's `worldWeatherScriptInterface` has no weather state | the same; clearness from the weather's name (the HUD's "Clear" is `WT_Mid_Clouds`, 0.9: the game's own shadows are sharp in it); the ray is `StaticTrace` |
| settings | `red4ext\plugins\AstraRED4\AstraRED4.ini` | `AstraW3.ini` beside `AstraW3.addon64`: `bin\x64_dx12\` by hand, `<profile>\reshade\` through Astra's launcher |

Both read their ini every 2 s, so the knobs below can be tried in a running game:

- `[camera] Near`, `Far` (0: infinite), `FovScale`; W3 also `FovMode` (0: the probe, 1: `GetFov` as horizontal,
  2: `GetFov` as vertical)
- `[her] Follow` (0: she stays where she is), `Scale`, `Ground`, `FreeSpot`, the follow brain's `KeepDistance` (1.6),
  `FollowStart` (3.5), `RoamRadius` (Cyberpunk 4, W3 5; 0: no strolls), `MaxSpeed` (5.2), `RunOff` (4.5: the player
  faster than this runs off, she comes at once), `Calm` (1.6: how fast she walks after him while he has only just set
  off; 0: at his pace at once), `Jog` (4: her top speed beside him while he does not run and she is within 10 m),
  `FootGround` (0: no rays under her feet); Cyberpunk also `CrouchSpeed` (1.6: her top speed
  while V crouches), `Ride`, `WorldTime` (0: her body never slows
  with the world), `PhotoMode`; W3 also `Back`, `Side` (where she appears), `HideOnHorse`
- Cyberpunk `[camera] Present` (0, the default): the camera is handed over at the add-on's Present, from the newest game
  tick (-1: at the tick, the add-on picks by age). Ticks and presents run 1:1 here; picked by age the camera flipped
  between neighbouring ticks and she shook 9 px rms while the camera turned (0.9 px at the present, 2026-12-06).
  `[debug] PresentTiming=1` logs the tick-to-present gaps every 10 s
- Cyberpunk `[debug] BlockProbe=1`: every 2 s, what stands at her spot (a ray per collision group, the navmesh)
- `[debug] FootLift=<metres>`: the ground sent under her left foot raised that far - a step on flat ground, to see her
  leg take the ground the game names (`[her] FootGround`)
- `[debug] PlaceAhead=<metres>`: puts her that far ahead of the camera, once per value: with `Follow=0`, the way to
  measure a game's near plane (too small a `Near` and the ground in front eats her feet, then her legs)
- Cyberpunk `[debug] SetHour=<hour>`: sets the game's clock to the next such hour (always forward), once per value,
  through the time system's `SetGameTimeBySeconds`: the sun at any hour without waiting. A jump past midnight may
  bring other weather (an orange haze that hid the sun's disc for four days running, 2026-12-06)
- Cyberpunk `[sun] Lit=1`: counts her in the sun's light wherever she stands, so her shadow and the sun view are sent
  under a roof too (to see their direction against the game's own sun)

## Build (Windows, MSVC)

```powershell
runners\redengine\cyberpunk\build-win.ps1 -Sdk <RED4ext.SDK checkout> -Out <folder>   # AstraRED4.dll
runners\redengine\cyberpunk\build-win.ps1 -Sdk ... -Out ... -Hot                      # + AstraRED4Core.dll, reloaded live
runners\redengine\witcher3\build-win.ps1 -Out <folder>                                # AstraW3.addon64, dsound.dll
```

`extern/RED4ext.SDK` is a submodule (Cyberpunk only). The Witcher 3 provider needs no SDK and no ReShade headers: it
registers itself through ReShade's `ReShadeRegisterAddon` export.

## Through Astra's launcher (Cyberpunk 2077, in progress)

`cyberpunk/astra-gi.toml`, packed by `tools/package-cyberpunk.sh`. Decided 2026-12-09: the game folder
gets RED4ext and `AstraRED4.dll` only; ReShade (as `d3d_ReShade64.dll`), `astra.addon64` and her shaders stay in
Astra's profile (`reshade/`), and the plugin loads them at its load, early in the game's start, ONLY on Astra's own
start: `-AstraConfig` on the command line, or a fresh `play-arm.json` in the profile, consumed as the Unreal loader
consumes it (`loader/start_win.h`, the decision in `loader/start_rules.h`). A plain Steam Play: RED4ext loads, the
plugin registers nothing, the game runs as without her. A ReShade beside the exe WITH `astra.addon64` beside it (the
hand install below) carries her in any start; the player's own ReShade alone keeps her out, armed or not. What it
decided: `<profile>/astra-loader.log`, and for Astra's start `<profile>/astra-loader-status.json`.

The game's files name its install folder, `${game_root}` (launcher 0.9.0, Astra 0.2.9): RED4ext 1.32.3's loader
beside the exe and `red4ext/RED4ext.dll`, out of RED4ext's own release zip (pinned in `tools/pins.sh`), and
`red4ext/plugins/AstraRED4/AstraRED4.dll`. A RED4ext the player already has is shared: only the plugin is placed, and
RED4ext stays at uninstall while other plugins load through it. The plugin's folder is claimed: a hand-installed
`red4ext\plugins\AstraRED4\` is refused `game-folder-taken` until it is removed.

Her pack for the game (`cyberpunk/animpack/`: her glitches, her car seat, her moves by V) goes to the companion through
`${astra_pack_inbox}`: `tools/astrapack.py` packs it as a CONTENT BUNDLE, the only `.astrapack` the launcher and the
catalogue take (the pack's files, then `astrachar.json` last with every file's digest: the shape the companion's own
export writes), declared as the release's `[[integration.content]]` (MIT; the credit names the CC0 library its clips were made from, its licences are in the zip). It
carries `animpack.toml` and the files its rows name, and claims the pack for the release's own integration id (a test
release's `GI_ID` too: the companion holds an inbox archive to the integration whose folder it is in). The companion
imports it and deletes the file; a higher `version` replaces it in place, and an uninstall's tombstone trashes it.

## Through Astra's launcher (The Witcher 3, in progress)

`witcher3/astra-gi.toml`, packed by `tools/package-witcher3.sh`. Decided 2026-12-09, as Cyberpunk's: the
game folder gets two files of ours, our loader as `bin\x64_dx12\dsound.dll` and the script mod
(`${game_root}/mods/modAstra/`, launcher 0.9.0, Astra 0.2.9); ReShade (as `d3d_ReShade64.dll`), `astra.addon64`,
`AstraW3.addon64` and her shaders stay in the profile (`reshade/`). The game imports `dsound.dll` (DirectSoundCreate8,
by ordinal), and `dsound` is not one of Windows' KnownDLLs, so the copy beside the exe is the one loaded, before the
game's renderer starts. It forwards all twelve exports, ordinals kept, to System32's own
(`\\.\GLOBALROOT\SystemRoot\System32\dsound.dll`, a linker forwarder: no code of ours on the game's sound path;
`loader/dsound.exports`, `loader/gen_forwarders.py`), and from its `DllMain` makes the Cyberpunk plugin's decision
(`start_win::astra_runs`): ReShade from the profile on Astra's own start only (`-AstraConfig`, or a fresh
`play-arm.json`). A plain Steam Play: the loader only forwards, the script writes its array and nobody reads it, no
ReShade. The hand install below (a ReShade with `astra.addon64` beside the exe) still carries her in any start; the
player's own ReShade alone (their `dxgi.dll`) keeps her out, and the install goes through without touching it. A
`dsound.dll` of the player's (an ASI loader) is refused `foreign-loader`, never replaced. What it decided:
`<profile>/astra-loader.log`, and for Astra's start `<profile>/astra-loader-status.json`.

`tools/w3loadertest.ps1` (Windows, no game, no real profile) checks the loader beside a test exe that imports
`dsound.dll` as the game does: a plain start (the import bound in System32's `dsound.dll`, ordinal 11 the same
function, nothing loaded, nothing written), an armed one (a fake ReShade from a scratch profile, its base path and
loading check set and put back, status `loaded`), the player's ReShade beside it (`foreign-reshade`), the hand install
(no status), no ReShade in the profile (`load-failed`, the game runs). All five passed on 2026-12-09, and the loader
was then seen in the game itself (*Open*).

Both packers share `tools/redengine-pack.sh` (ReShade with our add-on and her shaders, the licences, the staged-file
checks) and take a release's own `[integration]` repo, version and id (`tools/gi-overrides.sh`). Both releases pass
`gi-probe check --provenance first-party` of launcher 0.9.1 (2026-12-09), and its CLI installed and uninstalled them
in fake game folders: Cyberpunk without RED4ext (all three files placed, then removed with their empty folders), with
the player's RED4ext and a plugin of theirs (shared: only ours placed and removed), with ours and a plugin the player
added later (ours kept), with a hand-installed `AstraRED4\` (`game-folder-taken`); The Witcher 3 clean (the loader
and the script mod in the game, six files in the profile; at uninstall both are removed with `mods\modAstra\`, another
mod's folder kept), with an ASI loader of the player's as `dsound.dll` (`foreign-loader`) and with their ReShade as
`dxgi.dll` (ours installed beside it, theirs untouched). A test release under another id is a community one, and 0.9.1
refuses its game files (a loader's name not declared, a file neither beside the exe nor below a folder named after its
id: `red4ext/`, `mods/`); launchers before 0.9.0 refuse
`${game_root}` itself. So `GI_ID` also drops the `[[game_files]]` from the release's copy of the manifest and `game/`
from its zip: a test release's game files stay the hand install below.

## Install by hand

- **Cyberpunk 2077**: RED4ext, then `AstraRED4.dll` into `red4ext\plugins\AstraRED4\`; ReShade + `astra.addon64` +
  `astra-reshade\` into `bin\x64\`. Her glitches (a game pack: she vanishes, arrives and changes in a glitch, and
  glitches now and then): `py -I tools/astrapack.py runners/redengine/cyberpunk/animpack glitch.astrapack
  --integration astra.cyberpunk2077`, and drop the file into `<Astra user root>\inbox\packs\astra.cyberpunk2077\`; the
  engine installs it at its next start, or at once while it runs. An edited pack needs a higher `version`.
- **The Witcher 3**: ReShade (as `dxgi.dll`) + `astra.addon64` + `astra-reshade\` + `AstraW3.addon64` into
  `bin\x64_dx12\`; `mod\modAstra` into `<game>\mods\`. The script compiles at the game's start ("Mods enabled." in
  the main menu).

## Why the Witcher 3 provider reads memory the way it does

Its memory scan once crashed the game at "Loading scripts": a plain read of a page freed under it, even inside
`__try`, raises an access violation that the game's own vectored crash handler sees first. Every read and write of
the game's memory therefore goes through `ReadProcessMemory` / `WriteProcessMemory` on our own process, which return
FALSE instead. The marker is never copied (a copy would be the next scan's false hit), and the scanner skips its own
stack and buffer.

## Open

- The Witcher 3: the sun's arc matches Geralt's shadow to ~15-20° (seen live 2026-12-06 in the afternoon at the
  Seven Cats inn; no script getter for the game's own sun direction to compare exactly). Dialogue hides her (seen
  live 2026-12-06 at the Seven Cats notice board: flag 4 through the whole scene).
- The Witcher 3, Astra Link: `goal_reached` is checked by its tests only (`AstraGoalWatch` in the script: an objective
  of the quest he tracks gone from active to done; the one tracked before is watched 300 ticks longer, as the game may
  highlight the next one first).
- Cyberpunk 2077: the sun's arc is the game's own (its environment says latitude 35, summer, no turn: declination
  23.44), and the higher the sun, the further the game turns it to the south about the east-west axis: `Tilt` 10.4
  degrees times (the sine of its height) to the power 3.7, 9.7 degrees at noon. Against the disc itself, 20 sightings
  from 8:32 to 17:02 (2026-12-06 and 2026-12-24): 0.31 degrees at worst. Clouds and fog are unseen
  (only the rain); her way past a parked car is one or two corners guessed at, not a path: in a tight yard there may
  be none, and after 2 s she is put at her spot; the road is navmesh like the pavement, so she may stand in traffic; she draws over the photo mode's
  panel (the add-on draws at Present, after the game's UI).
- Cyberpunk 2077, Astra Link: seen live through Astra on a test stand (2026-12-09: a test-signed catalogue, Play →
  Steam → `--launcher-skip`, the session's hello and its context, `district` and `wanted` included). Its quiet and
  context seen live against `tools/link-mock.py` (2026-12-10, the release plugin, a scratch profile): quiet over the
  main menu, a load and the pause menu, lifted in V's world 2 s after she appears there, the context as the screen
  showed it (04:30, in his car, Northside). The first run caught the main menu's world taken for V's for 0.5 s (its
  clock runs before the game calls it a menu: `session_started` in the menu) and a load's first 0.6 s unquiet:
  `link_facts::Steady` since. Her own visibility still has that 0.5 s in the main menu's world (no pre-game fact read
  yet: `inkISystemRequestsHandler.IsPreGame()` wants a handler). `player_hurt`, `player_died`, `player_revived` and
  `goal_reached` are checked by their tests only; her spoken line needs Astra's AI, not the mock. The money does not fit (the context's 8 keys are taken): a tool for it, not a key. A
  quest's or a place's name cannot reach her AI at all (Link v1 takes enums of ids only, no free text).
- Cyberpunk 2077, her tools (`astra-gi.toml`'s `[[integration.link.tools]]`, provider API 8): all six seen live against
  `tools/link-mock.py --calls-from` (2026-12-11, the release plugin, a scratch profile, the last save at 04:30 in V's
  car): `time` 4:31 with the sun up, `money` 451 eddies, `objective` 1443 m with the HUD at 1.4 km (the first run had
  none: the journal keeps a tracked objective's pins `inactive`, so the filter asks for inactive + active), `stop`,
  `radio` in the car (`next` to `dark_star`, `downtempo`, `aggro_industrial`; `off`; `on`; `loud` refused `bad_args`)
  and on foot `not_in_vehicle`, `call_car` `in_vehicle` in the car and `called` on foot. Not yet: `call_car` answers
  `called` with the car standing beside V too (the call is what the call button sends; whether the car came is the
  game's `vehicleSummonState`, unread); the radio's station is its music id (the game's own station names,
  `GetRadioReceiverStationName`, unread); V's pocket radio on foot is no tool; the refusals `not_in_world`,
  `player_dead`, `not_alone` and `busy` are checked by their tests only. Asking a door's key (`key_for`) and a map mark
  (`mark`) need another recon.
- Both games through the launcher: the `[[game_files]]` need launcher 0.9.0 (`${game_root}`, a shared RED4ext), so
  Astra 0.2.9, and each catalogue entry `min_astra = "0.2.9"`. Not yet installed by Astra itself: the test stand's
  releases are community ones (`knlce.*`), and 0.9.1 refuses their game files (the section above). The Witcher 3's
  loader is seen live (2026-12-09, the game folder laid out as the launcher lays it, a scratch profile, Steam's
  `-applaunch` with and without `-AstraConfig`): a plain start ran with our `dsound.dll` and no ReShade; Astra's start
  loaded ReShade, both add-ons and her effect from the profile, and she stood by Geralt in Velen, the Link's context
  sent. Cyberpunk's plugin is seen live too (2026-12-10, the release build, the same layout and starts): a plain start
  ran with RED4ext and our plugin idle (no ReShade, the core never ran, nothing written); Astra's start loaded ReShade
  and the add-on from the profile before the game created its D3D12 device and swap chain, the effect compiled there and
  the core registered as the provider, and after CONTINUE she sat beside V in V's car, her engine publishing to the game.
- Cyberpunk 2077, her pack through the launcher (`[[files]]` into `${astra_pack_inbox}`, 2026-12-10): `gi-probe check`
  of launcher 0.9.1 passes the release with it (first-party, and a `GI_ID` test release as community) and judges the
  pack as content (a pack with one file's digest changed is refused `bundle-file-digest`); the engine took the release's
  file from its inbox (`INSTALLED 'astra.cyberpunk2077/glitch' 0.7.0`, the file gone, the install marker written), the
  test release's in its own id's inbox, and refused that one in `astra.cyberpunk2077`'s (`not astra.cyberpunk2077's
  pack`, set aside in `.refused/`). The launcher's CLI put it into a fake companion root's inbox at install (with its
  hold) and, at uninstall, removed it unread and wrote `glitch.remove`; without a companion root the plan is
  `pack-inbox-unavailable` (Astra always names it: the daemon's `plan_as`). Not yet seen: an install by Astra itself
  (it needs Astra 0.2.9's launcher and a first-party release).
- After the stage B security review (2026-12-10), every loader - Cyberpunk's plugin, The Witcher 3's dsound.dll, the
  Unreal games' dwmapi.dll - and the add-on take `-AstraConfig` only as a file in one of Astra's profiles,
  `<games root>\<profile>\<file>` on a local drive, judged by its full path (`steam_env::astra_config_path`), and the
  Unreal proxy takes `--ue4ss-path` only as a `UE4SS.dll` inside the game's folder: a
  `steam://run/<appid>//-AstraConfig \\host\...` link loaded a DLL from that share (and handed the share the
  player's Windows login), one naming a Workshop item's folder loaded that folder's `reshade\`. The proxy now takes
  the helpers, `launch()`, `judge_start()` and `load_our_reshade()` from `loader/start_win.h` (its own copy had lacked
  the check). After #3's review: what is checked is what is used - the full path - and the profile is the games root
  and that one folder (`config_rules::profile_dir_of`), never the folder of the string given (`<profile>\x\y\..` had
  made `<profile>\x\y\` the profile); a string ending in `.` or `..` is refused. A profile's `[reshade]` sets only
  `DEPTH` keys to plain values (`config_rules::kReShadeSections`): never a `GENERAL`/`ADDON`/`SCREENSHOT` key, which
  names a folder ReShade loads from or writes into. Checked on Windows: `tools/proxytest.ps1` (the proxy built with
  this PC's LLVM; main's proxy before #3 fails the share and outside cases, the one after it `dir-dotdot`, `dot-end`
  and `slashes`) and `tools/w3loadertest.ps1` (`share`, `outside`, `dotdot`). Under Wine (2026-12-10, WineHQ's 11.0,
  clang 20, a plain user, C.UTF-8): `tools/proxytest.sh` passes on main 81983d8 with the DLL overrides below,
  `dir-dotdot` and the Cyrillic cases included; the proxy before #4 fails `dir-dotdot`. Not yet run: any loader with Astra itself launching the game (the
  live profile must now be Astra's own).
- Under Wine 10 and older - Proton 9 and 10, the Steam Deck's - no loader found Astra's games root: they read only
  `WINE_HOST_HOME` / `WINE_HOST_XDG_DATA_HOME`, the names ntdll gives the Unix `$HOME` / `$XDG_DATA_HOME` since
  wine-11.0; older ones pass `XDG_DATA_HOME` as it is and drop `HOME`, leaving `WINEHOMEDIR` (`\??\Z:\home\<user>`).
  Every Astra start ran the game without mods (seen: `tools/proxytest.sh` under Ubuntu's wine 9.0, every Astra case
  vanilla). Now `config_rules::wine_dirs`: the `WINE_HOST_` names, else `XDG_DATA_HOME`, else `WINEHOMEDIR` (on `Z:`
  only); still from the environment alone, the root's check unchanged. `tools/proxytest.sh`'s `home-*` cases find the
  root with no `XDG_DATA_HOME` (by `WINE_HOST_HOME` on Wine 11, `WINEHOMEDIR` on Wine 10), and its overrides make a
  ReShade's names native first, as Proton's are for DXVK: in a fresh prefix version.dll read Wine's own `dxgi.dll`
  for `<game>\dxgi.dll`, and `foreign`/`stale-astra` saw no ReShade. Run 2026-12-10 under WineHQ's 10.0 (the root by
  `XDG_DATA_HOME`, `home-*` by `WINEHOMEDIR`) and 11.0 (`WINE_HOST_XDG_DATA_HOME`, `WINE_HOST_HOME`): every case passes
  on both; main's proxy under 10.0 fails 49 of them. 2026-12-11, with their own Wines: GE-Proton11-17 (wine-11.0
  Staging) and Proton Experimental (wine-11.0) pass every case, by the `WINE_HOST_` names. Not run: Valve's Proton 9.0
  and 10.0 themselves (steamcmd gives them to no anonymous login: "No subscription"); their Wine 9/10 base is what
  WineHQ's 10.0 stands for.
- #5's review (S3), fixed: the Wine root is built only from a USABLE value - absolute, with no `.`, `..` or empty part
  (`config_rules::usable_unix_dir`, `plain_parts`; a `\` counts as a separator) - and a branch is picked by usability:
  a relative `WINE_HOST_XDG_DATA_HOME` no longer shuts `WINEHOMEDIR` out. Wine resolves `..` in `WINEHOMEDIR` itself and
  sets it anew in every process (a Windows parent cannot hand one down), but Wine 11+ passes `$HOME` on as it is: with
  a `..` in it, the root was spelled with that `..`, every `-AstraConfig` (a full path) was refused while a start with
  no argv found the profile through it; now the root comes from the resolved `WINEHOMEDIR`. `profile_file` refuses
  such parts in the path and the root. The raw `XDG_DATA_HOME` / `WINEHOMEDIR` are read only where ntdll exports
  `wine_get_version`: `STEAM_COMPAT_DATA_PATH` alone (a native Windows process) reads neither. With no root under
  Wine there is no profile to log into, so every loader writes ONE `WARN` with the reason to the game's stderr
  (`start_win::launch`; Proton's `steam-<appid>.log`), never a silent start without mods - as in a prefix with no `Z:`
  (`WINEHOMEDIR=\??\unix\...`). `steam_env::root_pieces` reads it all once for `games_root` and `profile_dir`.
  2026-12-11: `tools/proxytest.ps1` (its `compat-only`) on Windows, and `tools/proxytest.sh` under WineHQ's 10.0 and
  11.0 (its `home-dotdot` and `no-z-warn`): every case passes; main's proxy fails `compat-only`, `no-z-warn` on both
  Wines and `home-dotdot` on 11.0.
- #6's review (S3), fixed: a part ending in a dot or a space is refused like `.` and `..` - Windows drops them, so
  `HOME=/home/a.` gave the root `Z:/home/a./...` and the two starts two folders. One rule for a root's parts and an
  `-AstraConfig`'s last part (`config_rules::windows_stable_part`); one verdict for a root's base and the WARN's reason
  (`DirFault`); the root's pieces read once per start and handed to every look-up (`launch`, the add-on's settings).
- Not handled (the #6 review, "only if it is met"): a Wine-staging prefix with `HideWineExports=Y` hides
  `wine_get_version`, so under Wine 10 and older such a game finds no root - the WARN says so
  (`XDG_DATA_HOME and WINEHOMEDIR not read`). The cure, if it is ever met: count a process as Wine when `WINEHOMEDIR`
  is a `\??\` path and `STEAM_COMPAT_DATA_PATH` is set.
- The WebSocket client (the submodule's `ds/src/ws.cpp`) caps a whole message, not just a frame (Link: 64 KiB),
  drops a half message with its connection, and refuses a peer that does not answer the offered subprotocol
  (`tests/ws_tests.cpp`, built with cl: the old client fails the three new cases).
