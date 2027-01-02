# astra-reshade

> **Experimental — phase 2.** First run in a game on 2026-10-14: Scarlet Skips (UE 5.6) under Proton, Astra in the game with its depth, glued on camera cuts, hidden on pause; then drawn before the game's tonemapper (its grade, bloom and UI over her), standing on the ground under her, lit by the game's sun — what was seen and what it took is in [docs/LIVE-TEST.md](docs/LIVE-TEST.md). Phase 2 as first run washed her out (a stand-in tone curve, not Unreal's); review 13's fixes (Unreal's own curve, pretone only in Unreal games, thread and lifetime races) are in [docs/LIVE-TEST.md](docs/LIVE-TEST.md) *Review 13*.

> **Before pushing this repo, push its submodule's branch.** `extern/minecraft-in-death-stranding` is pinned at a
> commit of that repo's branch `astra-reshade-fixes` that may exist only locally; a clone of this repo fails with
> "not our ref" until it is pushed. (Death Stranding's integration pins the branch `astra-ds2-shared-guard` the same way.)


Astra, the Astra companion's 3D avatar, inside **any D3D11/D3D12 game ReShade
runs in** — on Windows, and on Linux under Proton/vkd3d. Her own engine (the Astra avatar engine, a separate
native program) draws her from the game's camera; this ReShade add-on puts that picture into the game's picture
**with depth**: the game's walls hide her, she stands on its ground, her light and fog follow the game's.

The add-on knows nothing about any game. A small **provider** mod in the same process tells it, every frame,
where the game's camera is and where she stands. The first provider is **AstraUE**, a UE4SS Lua mod that does
this for any Unreal Engine 4/5 game (`runners/unreal/`).

```
the game's process (Proton or Windows)                       Astra avatar engine (native, game bridge)
  UE4SS ─ AstraUE (Lua)  camera + player, every frame
             │  \\.\pipe\astra-provider  (or the C API, include/astra_provider.h)
  ReShade ─ astra.addon64
             link.cpp   ─── WebSocket 127.0.0.1:25600 ──────>  hello, avatar (her feet, pace), cam (the camera)
                        <──────────────────────────────────    hello (where its frames are)
             layer.cpp  <── shared memory "MCPT" ───────────   her picture + linear depth (her rectangle only)
  AstraPassthrough.fx   re-projects her picture onto the presented camera, depth-tests it against the game
  pretone.cpp           ...right before the game's tonemapper, into its HDR scene colour (else at Present)
```

**Before the tonemapper — Unreal games only.** ReShade runs effects at Present, over the game's UI and past its tone
curve. In a game whose provider declares it Unreal (`astra_provider_engine("unreal")`, AstraUE's `E unreal` line) or
whose launcher ini says `[tone] Engine=unreal`, `src/pretone.cpp` finds the game's tonemapper in its Direct3D 11 or 12
command stream - a full-screen draw into an 8/10-bit target of exactly the presented size that reads an HDR texture
of that size (`src/passfind.h`; what a draw reads: on D3D12 the descriptors the game copied for it since the draw
before, on D3D11 what the context says is bound when a full-screen draw comes) - and runs the effects there, on the
game's recording thread (never while Present is inside ReShade), into a copy of that scene colour, copied back, the
game's state put back after (tracked and replayed on D3D12; read with Get* and written back with Set* on D3D11,
whose context hands its own state back on request - a deferred D3D11 context is not drawn into yet). A game that
renders below its output resolution (Unreal's screen percentage, TSR, DLSS, FSR) is drawn into at that lower render
resolution instead, once it has held steady for a while, then upscaled with the game's own picture. Her 8-bit
picture is mapped into the scene's
light by inverting **Unreal's default** tonemapping (`src/tone.h`: its film curve, desaturations, blue correction and
gamut expansion; a game's own film settings or colour LUT are not read - `[tone] Exposure` in the `-AstraConfig` ini,
the overlay's "her exposure", trims her). Every other game - Death Stranding, a Unity game, a provider that reads its
camera at presentation - and no tonemapper found, HDR output (but for the upscaler's input, below), another API or `[tone] Path=present`: at Present,
exactly as before pretone (its command-stream hooks return at once). Not quite "as before" in one case: a frame whose
pass at the tonemapper could not draw because ReShade was still compiling the effects for the scene colour has NO
effects at all (ReShade has marked the frame's effects drawn); after such a frame the Present path is held for a
while (1 s, then longer, given up after 8 tries), so it costs a frame or a few, not a stretch. And a frame where
the path changes may show her once in the wrong colour space (ReShade's one uniform buffer per effect: LIVE-TEST.md,
*Review 13*, known limit). The log and the overlay say which path is used and why (`pretone: ...`).

**Into the game's upscaler's input** (Direct3D 12; by itself in The Witcher 3 and Cyberpunk 2077 - a provider that
declares `redengine3` or `redengine4` - and with `[tone] Path=upscaler`, `ASTRA_TONE_PATH=upscaler` elsewhere;
`Path=present` turns it off; while the game evaluates no upscaler she is drawn at Present): the add-on hooks the game's imports of the upscalers' SDKs (Streamline's `slSetTagForFrame` /
`slEvaluateFeature`, FidelityFX's `ffxDispatch`, XeSS's `xessD3D12Execute`, `src/upscaler.cpp`) and draws her pass on
the command list the upscaler is evaluated on, into its input colour, before the game's antialiasing, grade, bloom and
UI. Each pixel there is ONE sample of the frame at its centre moved by the frame's jitter, so the effect samples her
picture at that very point and tests her against the one depth texel under it - the depth the upscaler is handed,
copied in step through the game's list (`ASTRAINPUTDEPTH`); the upscaler does the averaging over frames. Her colour
goes into the scene's light through the game's tone curve MEASURED from the game itself: scene colour cells (her own
pixels included) paired with the picture the game then presents (`ASTRASHOWN`, copied at Present), by their luma: an
exposure and a contrast of the film curve, fitted to all the pairs at once and eased. The game's grade tints her as it
tints everything. Frames the game generates (DLSS-G) hold her already and are left alone. The same where the game
presents HDR (scRGB or HDR10): the presented picture is decoded before the curve is measured (`ToneShownAs`), her white
comes out at 203 nits; a frame she is drawn into at Present after all
is blended in the same encoding. In one not read (HLG) she is drawn at Present, not mapped. Not yet seen on an HDR screen. The `pretone:`
line every 30 s says how many frames went each way: `N drawn before the upscaler, 0 at presentation, N generated` is
right, any steady count at presentation is not. Not yet: the frame's own camera (hers is a frame older). Measured 2026-12-08 (W3 5.02, DLSS Quality, 2560x1440, 30 s each, the
`pace:` log line): 122 fps with her against 119 at Present, 1 % lows 85-88 fps against 68-70.

## What is in here

| path | what |
|---|---|
| `src/` | the add-on (`astra.addon64`): the provider API (`provider.cpp`), its pipe (`pipe.cpp`), the engine link (`link.cpp`), Astra Link to her AI (`gamelink.cpp`, the rules in `gamelink_rules.h`), the frame ring reader and compositor (`layer.cpp`, `ring.cpp`), its settings (`config.cpp`, the rules in `config_rules.h`) |
| `include/astra_provider.h` | the provider API: a C ABI and the pipe's line protocol |
| `shaders/AstraPassthrough.fx` | the compositing effect |
| `runners/unreal/` | the Unreal runner: the AstraUE UE4SS mod, the UE4SS mod list, the `astra-gi.toml` manifest Astra's game launcher installs |
| `runners/redengine/` | the REDengine providers: Cyberpunk 2077 (a RED4ext plugin) and The Witcher 3 (a script mod + `AstraW3.addon64`), their shared follow brain; see its README |
| `tests/` | `tests/run.sh`: the core in native C++ (incl. the pass finder and pretone's rules over recorded sequences, the tone mapping through a port of Unreal's tonemapper), AstraUE against a stub of UE4SS, the effect through ReShade's own FX compiler and Wine's d3dcompiler, the WebSocket client under Wine |
| `docs/LIVE-TEST.md` | how to try it in a real game (Scarlet Skips, S.T.A.L.K.E.R. 2) and what proves each piece |

The add-on was lifted from the (private) Death Stranding add-on — its game-agnostic half: the frame-ring reader,
the re-projection with its timing fixes (the camera read at the START of Present, a bounded wait for the picture
of the camera being presented, an older picture moved along with her), the depth test and the fog/light match.
The WebSocket client and the fault guard are [Minecraft in Death Stranding](https://github.com/mihailinl/minecraft-in-death-stranding)'s,
used as a git submodule.

## Build (Linux)

```bash
git clone --recursive <this repo> && cd astra-reshade
extern/minecraft-in-death-stranding/tools/fetch_deps.sh   # ReShade 6.8.0's add-on API headers, ReShade.fxh, imgui
tools/fetch-reshade.sh                                     # the ReShade our packages carry (tools/pins.sh: 6.9.1 Addon)
./build.sh                                                # -> build/astra.addon64 (clang-cl + lld-link + xwin)
tests/run.sh                                              # no game, no Windows needed
tools/package-unreal.sh                                   # -> build/astra-gi.zip (the Unreal runner's release asset)
```

`build.sh` needs `clang-cl`, `lld-link` and the MSVC CRT + Windows SDK from [xwin](https://github.com/Jake-Shadle/xwin)
in `~/.xwin` (or `XWIN=`).

AstraUE (the Unreal provider) also traces the ground under her (`LineTraceSingle` down, 4-20 times a second) and
reads the game's sun (its main `DirectionalLightComponent`), sent as `astra_provider_light`: how much of her it reaches
is asked by eight rays from points up both her sides.

**Her light is one rule in every game.** Her engine is told a whole light (`src/light_rules.h`): the provider's sun while
it is over the horizon, over an even light (white; on a moonlit night, the moon's colour), so nothing of her light on the desktop is left in a game, and a game
with no sun to read is no exception. How dark the place is, lamps and all, comes from the game's own picture: the effect
measures what it shows around her and over all, the add-on reports it, and her engine decides what that does to her light,
by one rule for every game (`light.seen`). An engine from before the word is not told; for it the effect darkens and tints
her itself, as it did (`Match the game's lighting`, and further in a very dark scene, `Dark night`). `EngineLight=0` under
`[ASTRA]` in ReShade.ini keeps the effect's way, for comparing the two.

"Down" is the player's own: in a game whose player stands on a planet (his up more than 2 degrees off the world's +Z,
as in Astroneer) AstraUE works in a frame of his up, set at his feet and set again as he walks round the planet; her
feet, the camera and the sun are all given in that frame, which the add-on draws exactly as before (one rigid change
of axes for everything it is told). Her capsule sweep and the navmesh hint are off in such a frame: she takes the
straight step. A game whose player's up stays +Z never leaves the world's axes.

Her size follows the player's when his is far from a person's: a capsule outside 0.7..1.4 of a standard UE character's
(88 cm half height; Astroneer's astronauts are far taller) scales her by his height against that character's 176 cm,
within 0.3..3, as the last field of her `A` line. His height is his capsule's, or his skeletal mesh's (local bounds)
when that stands taller, up to 1.6 times the capsule. Closer to a person's she keeps her own size (her distances to
him are scaled either way).

## The provider API

A provider calls these once per game frame, from any thread (the add-on reads them at presentation behind
seqlocks — a writer never blocks it, it never sees half a write). Coordinates are **glTF's** (right-handed, +Y up,
metres), the game's absolute world position (AstraUE on a planet: its frame of the player's up, above); the add-on
keeps a floating origin near her.

```c
astra_provider_avatar(feet, fwd, up, vel, speed_m_s, airborne, scale);   // where she stands (first)
astra_provider_camera(frame, eye, fwd, up, fov_deg, fov_is_horizontal, aspect, near_m);   // the game's final camera
astra_provider_visible(0);   // menus, loading, pause: she is hidden (a silent provider hides her too, after 0.3 s)
astra_provider_light(toward_sun, color, intensity, visible);   // optional: the game's sun (her light, her shadow)
astra_provider_cue("play", "seat");   // optional: her animation set's states/triggers, like Astra's daemon
```

Native code finds them with `GetModuleHandleW(L"astra.addon64")` + `GetProcAddress`. Code that cannot call native
functions writes the same calls as text lines to `\\.\pipe\astra-provider` (`include/astra_provider.h`, PIPE
PROTOCOL) — AstraUE does, from UE4SS's Lua (`io.open(pipe, "r+b")`, one write per frame).

Her speed and `airborne` are raw facts: what they mean (walk, run, a jump) is her animation set's business.

Version 2 (`astra_provider_version() >= 2`; look each one up by name, an older add-on has none):

```c
astra_provider_camera2(frame, eye, fwd, up, fov_deg, fov_is_horizontal, aspect, near_m, far_m); // a depth buffer with a far plane
astra_provider_anchor("hips");          // her pos names her pelvis (a seat), not her feet; "feet" or NULL: back
astra_provider_param("seated", 1.0f);   // more raw facts for her animation set (sticky; NaN: back to its default)
astra_provider_log("...");              // a line in astra-reshade.log
astra_provider_on_present(fn, ctx);     // a provider that reads the camera from memory at presentation: fn runs at
                                        // the start of every Present, and the camera it writes IS the presented one
```

Version 3:

```c
astra_provider_engine("unreal");        // the game's engine, a raw fact: in an Unreal game she is drawn before its
                                        // tonemapper (pipe line "E unreal"); anything else, or nothing: at Present
```

Version 7 (4-6 are in `include/astra_provider.h`): **Astra Link**, what the game tells her AI (AstraPlugins
`spec/games/link-v1.md`). The add-on holds the Link socket itself when Astra wrote the integration a link file
(`ASTRA_LINK_FILE`, else `<profile>/link/astra-link.json`, else `<profile>/astra-link.json`; none: Link is off and
these calls do nothing); the provider only hands it facts, each a raw fact under the integration's schemas:

```c
astra_provider_link_context("{\"hour\":21,\"combat\":\"calm\"}");   // what the game is like now: a flat object, sent on a change
astra_provider_link_event("player_hurt", "{\"health_pct\":40}");  // once, a word of Link v1's list
astra_provider_link_quiet(1);           // a menu, a loading screen, a cutscene: she does not speak on her own
astra_provider_link_state();            // 0 off, 1 connecting, 2 live
```

No pipe line carries them (a pipe line is 1 KiB at most). The rates and sizes are the daemon's own (`gamelink_rules.h`
keeps under them); `tools/link-mock.py` is a stand-in daemon to try a provider against.

Version 9 (8 is in `include/astra_provider.h`):

```c
astra_provider_touch(hand, 0.08f);     // what touches her this frame (the player's hand on her head, a sphere of 8 cm);
                                       // NULL: nothing any more. A hand moving on her head strokes it: her head gives,
                                       // her hair swings. Returns 1 when her engine reads touches (it raises
                                       // head_stroke_start/end itself), 0 when not (then cue them, if you know)
```

Version 10:

```c
astra_provider_head(head);             // her head (the bone `head`) as her picture last showed it: where a hand that
                                       // pets her is held. 1 = written, 0 = not known (no picture of her, a 2D character)
```

Version 12 (11 is in `include/astra_provider.h`):

```c
astra_provider_look(head);             // the PLAYER's head, when the camera is not his eyes (third person): she looks at it,
                                       // and her engine knows where he is. NULL: none, she looks into the camera. Kept until
                                       // changed; astra_provider_rebase forgets it. On the pipe: G <x> <y> <z>, or G alone
```

Version 13:

```c
astra_provider_gather(pos, &age_ms);   // where her star flies while she comes back to a body (glTF metres): the gathering's
                                       // number, 0 = none. A new number: put her near that point ONCE and hold her there until
                                       // it is 0. Older than 500 ms: too late to act on. Calling it announces "gather"
astra_provider_cut();                  // the NEXT avatar puts her there, it is no way she went. On the pipe: D before the A,
                                       // and S <file> once, for the file the point is written into
```

Version 14 (`astra_provider_clock` and `astra_provider_draws` are in `include/astra_provider.h`):

```c
k = astra_provider_size();             // her size in this game, set by the player in Astra: 0.5 .. 2, 1 until her engine says it
astra_provider_sizes_her(1);           // "my avatars' scale has it already". Without it the add-on multiplies: every integration
                                       // has the slider, and one that fits her pace and distances too says this. On the pipe:
                                       // Z <file>, then Z 1
```

Version 15, for a provider that keeps the cameras of its last frames:

```c
astra_provider_camera_moved(rows, &aspect);  // in the present callback, where astra_provider_draws() says 1: how the game's camera
                                       // went from the picture before to the one about to be drawn (the game's clip space, four
                                       // rows). By it the provider finds which of its cameras the picture is of. 0: not known
```

A game whose integration needs more of the compositor (the game's UI laid back over her, another mod's world in front
of her, a tone curve steep at its top) ships its own `AstraGame.fxh` beside `AstraPassthrough.fx`, in place of the foundation's empty one: the hooks
are listed at the top of the effect.

## Install

### Through Astra's launcher (how a user gets it)

`tools/package-unreal.sh` builds `build/astra-gi.zip`, the release asset Astra's game launcher
(`astra-game-launcher`, driven by the Astra daemon's Games section) installs into any Unreal game the user picks:

- into the launcher's **profile** for that game: UE4SS whole (`ue4ss/`, with `AstraUE` in its `Mods/` and our
  `mods.txt` - AstraUE the one mod on, UE4SS's example mods and its Keybinds off - `AstraUE` again ALONE in `ue4ss/AstraChainMods/` for a UE4SS of the player's own (chain mode, below),
  and UE4SS's own per-game folders from upstream's `zCustomGameConfigs` - the vtable/member layouts of
  games whose engine was changed, Borderlands 3 among them - each with a full `UE4SS-settings.ini` made from ours by
  `tools/ue4ss-game-configs.py`; all of them, verbatim, a folder's `UE4SS_Signatures` included - UE4SS reads those
  from that game's working directory only), and `reshade/`: ReShade 6.9.1 Addon (its `ReShade64.dll`, unmodified, as
  `d3d_ReShade64.dll`), `astra.addon64` and `generic_depth.addon64` (our build of ReShade's generic depth, run in place
  of the built-in one: [generic-depth/](generic-depth/README.md)) beside it and
  `astra-reshade/Shaders/{AstraPassthrough.fx, AstraGame.fxh, ReShade.fxh}`;
- beside the game's **real** exe (`<Project>/Binaries/Win64/`, the `*-Win64-Shipping.exe` the launcher detects, never
  the root launcher stub): ONE file, `dwmapi.dll` - the loader (`loader/dwmapi_proxy.cpp`), digest-pinned;
- at every Play: the engine's port and this session's token into `<profile>/astra-reshade.ini` (`[bridge] Port=`,
  `Token=`), the Proton override `dwmapi` = `native,builtin` for the Shipping exe in the prefix's `user.reg`, and the
  launch `steam -applaunch <app> --ue4ss-path <profile>\ue4ss\UE4SS.dll -AstraConfig <profile>\astra-reshade.ini`
  (Windows paths, `Z:\...` under Proton; the token is never on the command line).

**The loader** is UE4SS's own generated proxy (its `proxy_generator`, MIT) changed in three ways: it forwards every
`dwmapi` export to System32's `dwmapi.dll` and loads ReShade and UE4SS **only on Astra's own launch** - our
arguments (`-AstraConfig` / `--ue4ss-path`) on the command line, or a fresh `<profile>/play-arm.json`
(`{"schema":1,"appid":<u32>,"started_unix_ms":<u64>}`, written by the launcher just before it asks Steam to start the
game; fresh for 15 min - Steam may update the game or show a dialog first - and only for the same `SteamAppId`: a game
whose own launcher drops our arguments). The start it arms DELETES it (a failed delete is logged and the start stays
armed), so a later plain Steam start is not taken for Astra's. A start armed by our arguments leaves it: GTA III DE's
`LibertyCity.exe`, started by Steam with our arguments, exits and the Rockstar launcher starts it again without them -
that second start is the one the file arms. Any other launch - a plain Steam Play - loads
nothing of ours. It never shows a dialog and never ends the game (UE4SS's own proxy showed "Failed to load UE4SS.dll"
and exited on every plain launch of a game with 0.2.1 installed). When armed it loads `<profile>/reshade/d3d_ReShade64.dll`
first, with `RESHADE_BASE_PATH_OVERRIDE=<profile>/reshade` and `RESHADE_DISABLE_LOADING_CHECK` set for ReShade's
DllMain (and unset again after it), then UE4SS - `<profile>/ue4ss/UE4SS.dll` (never a `--ue4ss-path`), with `UE4SS_MODS_PATHS` NEVER set (left as the
game had it: our root `Mods/` and every per-game folder's `Mods/` carry AstraUE themselves), or the player's own (chain
mode, below). A start armed by `-AstraConfig` that finds a fresh `play-arm.json` rewrites it as a restart-only arm
(`"restart_window_ms"`, 45 s, `loader_rules.h::kRestartWindowMs`) for the game's own restart without our arguments;
`--ue4ss-path` alone never arms (a player's own UE4SS may use it). On a start that is NOT Astra's, a UE4SS of the
player's own in the game folder (their `--ue4ss-path`, `override.txt`, `ue4ss/UE4SS.dll`, `UE4SS.dll` - upstream's
proxy's lookup, without its bare DLL-search rung) is loaded silently, as their own proxy would.

**Chain mode** - Astra with the player's own UE4SS mods. On Astra's start, when the first of those rungs is a UE4SS
that can carry AstraUE, THEIRS is loaded instead of ours, with `UE4SS_MODS_PATHS=<profile>/ue4ss/AstraChainMods`
followed by any value the game already had (kept whole, after ours: UE4SS lists the folders of that variable first,
in order, and its own `Mods/` last, and loads a mod name found twice once, from the first folder - so our AstraUE wins
over an AstraUE in their `Mods/` or in a folder they listed). Their mods, AstraUE, our ReShade and the add-on; nothing
is written into their folder. `AstraChainMods/` holds AstraUE alone, with its `enabled.txt` (UE4SS starts those from
every mods folder) and no `mods.txt`: UE4SS's example mods are not in it, because a copy of ours would replace theirs
of the same name, and none of their mods is switched on or off. UE4SS's root is then THEIR `ue4ss/`, so their
`UE4SS-settings.ini`, their per-game folder and their `UE4SS_Signatures` apply - ours do not (the GTA III package's
signatures included), and AstraUE's `require("UEHelpers")` comes from their `Mods/shared/`. "Can carry AstraUE" is
read from their `UE4SS.dll` itself: no RE-UE4SS build has a version resource (2.5.2, 3.0.0, 3.0.1, 3.0.1-1164 and
-1195 checked), so the rule is two names in the file - `UE4SS_MODS_PATHS` (read since 2025-11-11) and
`ControllingModsTxt` (2025-11-24, the same change that made UE4SS start mods from every folder of the variable, not
only its own `Mods/`). The released 3.0.0/3.0.1 and every 2.x have neither, and are not chained: AstraUE could not
load in them. A version resource, if a build ever has one, can only veto (a major below 3). Anything else - an older
UE4SS, a file that cannot be read, a profile without `AstraChainMods/AstraUE`, theirs failing to load, OUR OWN
UE4SS build we ship beside the exe (its digest - a 0.2.4-0.2.11 leftover, or a player's own upstream 1164, the same
bytes: `astra-build`), a path UE4SS could not read back (`path-not-ascii`), a value the shared UCRT does not give back
(`crt-unreachable`) - loads ours (`loader/loader_rules.h::kChainModsDir` and `judge_chain` have the details).

**Non-ASCII paths.** UE4SS decodes the variable's bytes as UTF-8, but `getenv` hands it bytes in the ANSI code page:
under ACP 1251 a Cyrillic Windows user name (the profile is under APPDATA: `C:\Users\Миша\...`) THROWS in UE4SS's
setup, and it then loads NO mod at all. v0.3.0 set the variable on every Astra start, so on native Windows with such a
user name it most likely loaded nothing. So ours never sets it - and drops from a value the game already had (the player's, or one inherited) every entry
UE4SS could not decode, in both copies - and chain mode sets it only when every entry reads
back as UE4SS needs (`loader_rules::ue4ss_reads_back`: ASCII, or anything under ACP 65001), trying an entry's 8.3
short name (`GetShortPathNameW`) when it is not; else ours, `path-not-ascii`. UE4SS reads the variable with
`std::getenv` from the shared UCRT, on a main-thread APC its DllMain queues (after every DllMain; on Windows before
the exe's own CRT start-up); that copy of the environment is not the process's (under Proton ucrtbase takes it when it
loads, before the loader): the loader also sets it there (`_wputenv_s`) and reads it back through that `getenv`
BEFORE loading UE4SS - a value that does not come back exactly is never chained (`crt-unreachable`). A start that is not Astra's which
inherited the variable (the game's own restart) has Astra's folders taken out of it, in both copies, before their
UE4SS loads (`loader_rules::strip_astra_mods_paths`). Under Proton, v0.3.0's variable never reached UE4SS (no
"Environment variable 'UE4SS_MODS_PATHS' present" in any of its live UE4SS.logs): AstraUE loaded from our UE4SS's
own `Mods/` only, so it NEVER loaded in a game whose per-game folder
(Borderlands 3, Satisfactory, Lies of P, Grounded, Psychonauts 2, ...) becomes UE4SS's working directory - that
folder's `Mods/` is UE4SS's first mods folder. Every staged per-game folder now carries its own `Mods/` (AstraUE,
`shared/` for its `require("UEHelpers")`, a `mods.txt` enabling AstraUE alone; `tools/ue4ss-game-configs.py`), so
AstraUE loads there whatever reaches UE4SS's environment. A ReShade beside the exe with `astra.addon64`
next to it is our own 0.2.x one: reason `stale-astra`, nothing loaded. ReShade's name starts with `d3d` because ReShade picks what to hook from its own file name: so named
it hooks DirectX only (as 0.2.x's `dxgi.dll` did); as `ReShade64.dll` it also hooked OpenGL, and under Proton that hook
recursed until the game's main thread overflowed its stack (Scarlet Skips, 2026-10-30). The name is no system DLL's,
so nothing else in the process loads it in place of System32's. A ReShade of the player's own beside the exe (`dxgi`/`d3d11`/`d3d12`/`d3d9`/
`opengl32`/`ReShade64.dll` whose version resource says ReShade) means neither is loaded. What it decided is one line
in `<profile>/astra-loader.log`; an armed launch also writes `<profile>/astra-loader-status.json`
(`loader/loader_rules.h::status_json`: `reason` = `loaded` | `foreign-reshade` | `stale-astra` | `load-failed`, `file`, `version`,
`error`, `reshade`, `ue4ss`, `their_ue4ss`, `ue4ss_source`, `their_ue4ss_version`, `their_ue4ss_chain`, `armed_by`,
`unix_ms`, `pid`, `exe`; `reason`'s set is unchanged - the 0.4.1 launcher reads it as an enum). `ue4ss_source` is `"theirs"` (chain mode: "with your mods"), `"ours"` ("Astra only": their
mods did not load) or `""` (no UE4SS loaded); with `their_ue4ss` true and `"ours"`, `their_ue4ss_chain` says why -
`too-old`, `unreadable`, `no-astra-mods`, `load-failed`, `astra-build`, `path-not-ascii`, `crt-unreachable` (`chained` when it was
theirs, `""` when they have none).
`their_ue4ss_version` is their UE4SS.dll's version resource, `""` for every RE-UE4SS build so far. `--disable-ue4ss` (upstream's own switch) loads
nothing. Tested under Wine by `tools/proxytest.sh`; the package through the launcher players already have by
`tools/oldlaunchertest.sh`.

**No `ReShade.ini` ships**: ReShade rewrites it while the game runs. Before each start our loader makes sure of one entry
in it, `[ADDON] DisabledAddons=Generic Depth` (added to the names already there), so ReShade's built-in generic depth does
not run beside ours. ReShade's defaults load the add-on (with no
`AddonPath`, add-ons are loaded from ReShade's base path, the profile's `reshade/`, where `astra.addon64` sits), and
the add-on sets at load, only where missing, what her effect needs and ReShade's defaults lack (`src/config_rules.h`):
`.\astra-reshade\Shaders\**` added to `EffectSearchPaths`, `PresetPath=.\astra-reshade\AstraPreset.ini`,
`TutorialProgress=4`, the depth seeds. It does so while ReShade loads add-ons at the game's first device, before the
effect runtime reads its config at the swap chain; ReShade then writes the file itself. Seen 2026-10-16 under Wine
11.19 (D3D12 through vkd3d, a hidden-window test program, no game): no `ReShade.ini` → `Loading add-on from
'...\astra.addon64'`, `Successfully compiled '...\astra-reshade\Shaders\AstraPassthrough.fx'`, and a `ReShade.ini`
written with the three keys; a second start sets nothing; a person's own `EffectSearchPaths` and `PresetPath` are
kept (ours appended). The technique needs no preset: it is `enabled = true`.

Uninstall removes what the launcher placed and puts back the Proton override. Everything ReShade and UE4SS write
(`ReShade.ini`, `ReShade.log`, the preset, `UE4SS.log`, crash dumps) is in the profile. An install of 0.2.x before
this layout left ReShade's own files beside the exe; they stay, inert (nothing loads ReShade from there any more).

### By hand (the developer path)

Lay `build/astra-gi/` out the same way, see `docs/LIVE-TEST.md` for the exact steps: `dwmapi.dll`, `dxgi.dll`,
`astra.addon64` and `astra-reshade/` beside the game's real exe, and for Unreal UE4SS's `ue4ss/` folder there too
(UE4SS finds it beside its proxy with no `--ue4ss-path`). Under Proton, the game's launch options:
`WINEDLLOVERRIDES="dwmapi=n,b;dxgi=n,b" %command%`. A manual install from before 2026-10-16 (a `ReShade.ini` with
`AddonPath=.\astra-reshade\`, the add-on inside `astra-reshade\`) must be removed first, or ReShade keeps loading the
old add-on from there.

The add-on logs to `astra-reshade.log` beside the ini it read (`-AstraConfig`'s, else the profile's found by
`SteamAppId`), else beside `astra.addon64` itself - never into the game's folder. ReShade's overlay
(Home) has an **Astra** tab: the engine link, the provider, "camera delay" and "wait for her picture".

The engine's port and token come from the first of: the ini named by `-AstraConfig <path>` (or `-AstraConfig=<path>`)
on the game's command line (`[bridge] Port=`, `Token=` — Astra's launcher writes it; by hand it is the developer's
override); `ASTRA_BRIDGE_PORT` / `ASTRA_BRIDGE_TOKEN`; `ReShade.ini`'s `[ASTRA] Port=` / `Token=`; else 25600 with no
token. The first source that is there decides both; a named ini that is missing or unreadable is skipped and the
load line says so. The token is never logged, only whether there is one. `ReShade.ini`'s other `[ASTRA]` keys are the
overlay's sliders, as before.

## The Unreal runner (`runners/unreal/`)

`astra-gi.toml` (schema 1 of `astra-bepinex/docs/GAME-INTEGRATION-MANIFEST.md`, as `astra-game-launcher` reads it)
installs what *Through Astra's launcher* lists. Upstream binaries are digest-pinned; `tools/package-unreal.sh` fills in
our files' digests, checks them all, and refuses a game file without one (`tools/gi-pack.py`).

Still open on the launcher's side:

1. **Files the tools write themselves** (ReShade's, UE4SS's) are in the profile; an install before the loader
   (0.2.1-0.2.11) left ReShade's `ReShade.ini`, `ReShade.log` and `astra-reshade/AstraPreset.ini` beside the exe, and
   the 0.3.1 launcher leaves the empty `astra-reshade/Shaders/` folder it made there (it prunes only the profile's).
2. **A rolling upstream**: UE 5.6+ needs RE-UE4SS's experimental line, whose release tag is replaced at every
   upstream commit; the zip must be mirrored as our own release asset (MIT allows it) for the pinned URL to live.
3. **A UE4SS of the player's own** (its `dwmapi.dll` beside the exe) is not on the launcher's loader list, so it is
   backed up and replaced by ours, which loads their UE4SS on every start that is not Astra's, as their proxy did, and
   on Astra's start too when it can carry AstraUE (chain mode, above); else ours runs (`ue4ss_source` and
   `their_ue4ss_chain` in the status). A UE4SS of theirs loaded by ANOTHER proxy name (`xinput1_3.dll`, `dinput8.dll`,
   ...) is not seen by the loader: on Astra's start ours loads beside it. A ReShade of the player's own is handled by the loader
   (above), not refused at install.
4. **The arm file** (`play-arm.json`) is written by the next launcher; the 0.3.1 launcher players have arms the
   loader by argv only, which every Steam launch it makes carries (a game whose own launcher drops argv - Poppy
   Playtime - loads nothing of Astra's with it).
5. **Booked with the launcher's owner** (the loader's half is done):
   - a reader of `<profile>/astra-loader-status.json` (`foreign-reshade`, `stale-astra`, `load-failed`, `their_ue4ss`,
     `ue4ss_source` - "with your mods" or "Astra only" - and `their_ue4ss_chain`)
     that tells the player in words, and deletes `play-arm.json` when the Play ends and when its crash guard fires;
   - the file set v0.2.x put beside the exe (`dxgi.dll`, `astra.addon64`, `astra-reshade/`, `ue4ss/`, ReShade's own
     files), so a game whose ledger was lost is still cleaned of it (today the loader reports `stale-astra` and loads
     nothing).

Still open on the data side:

- **Upstream game-folder names that are not the Steam install folder's name** never match, so those configs never
  fire: UE4SS matches the folder by the game's install-folder name, and upstream names some by another (`Wukong` for
  Black Myth: Wukong, `Stalker2`); `Stalker2` and `Halo Campaign Evolved` also keep their data only in `steam/` and
  `gamepass/` subfolders, which UE4SS never reads. The fix is an alias DATA table (install-folder name -> upstream
  folder, and which variant), read by `tools/ue4ss-game-configs.py` at package time - never code that names a game.

## Licence

MIT (`LICENSE`). The runner's zip also carries RE-UE4SS (MIT), ReShade (BSD-3-Clause) and ReShade.fxh (CC0-1.0)
unmodified, each with its licence in `LICENSES/`.
