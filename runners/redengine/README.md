# The REDengine runners: Cyberpunk 2077 (REDengine 4) and The Witcher 3 (REDengine 3)

Both are **providers** of the add-on's API (`include/astra_provider.h`): they hand `astra.addon64` the game's camera
and the player at every Present, and the follow brain they share (`common/follow.hpp`) walks her beside the player.
ReShade (the add-on build) and `astra.addon64` are installed as for any game (the repo's README, *Install*).

| | Cyberpunk 2077 (`cyberpunk/`) | The Witcher 3 (`witcher3/`) |
|---|---|---|
| game build | 2.3x, DX12, `bin\x64\Cyberpunk2077.exe` | Remastered 5.02, DX12, `bin\x64_dx12\witcher3.exe` |
| how the data is read | a RED4ext plugin (`AstraRED4.dll`) calls the game's RTTI: `GetCameraSystem`, the player's `GetWorldTransform`, blackboards (`UI_System.IsInMenu`), the mounting system | a script mod (`mod/modAstra`, one new `local` script, no Script Merger) writes 64 floats with a marker every tick; `AstraW3.addon64` finds that array in the game's memory once and reads it at every Present |
| needs | [RED4ext](https://github.com/WopsS/RED4ext) (MIT) in the game | nothing but ReShade |
| camera | position + orientation; the vertical FOV `GetActiveCameraFOV` (51 on foot, 69 in a car's third person) | the camera director's position + axes; the vertical FOV from the camera's own projection of a probe point (`WorldVectorToViewRatio`): `GetFov` disagrees with it on foot |
| near plane (measured) | 0.02 m | 0.2 m (the camera component's `nearPlane` enum reads 2) |
| depth | reversed-Z, infinite | reversed-Z, infinite |
| she hides | menus (`IsInMenu`), pause, a loading screen or the start screen (the simulation clock `GetSimTime` stands while frames go on; after a load she waits 1.5 s more, the clock runs before the screen lifts off black), a car whose front passenger seat is taken, a bike. In the photo mode (`PhotoMode.IsActive`) she stays and stands still (`[her] PhotoMode=0` hides her): the game's own photo never has her, a Steam or Game Bar screenshot does | a frame number that stops (pause, menus, inventory, popups), loading, dialogue or cutscene, free camera, horse (`[her] HideOnHorse`), boat, swimming |
| she rides | the passenger seat of V's car, `play seat` cue | - |
| her ground | a raycast under her | the navmesh (`NavigationComputeZ`) |
| her spot | behind and right of V (first person: the follow brain's FIRST_PERSON_SCALE); moved off parked cars (rays down through the `Vehicle` collision group) and walls (the human navmesh, `FindPointInSphereOnlyHumanNavmesh` - only where V himself stands on it) to the nearest free spot around him (the follow brain's `free_spot_around`); put inside a car, she steps out | beside Geralt (`[her] Back=0.2`, `Side=1.1`: the camera hangs ~2.5 m behind him); moved off fences and walls by `NavigationCircleTest` / `NavigationFindSafeSpot` |
| settings | `red4ext\plugins\AstraRED4\AstraRED4.ini` | `bin\x64_dx12\AstraW3.ini` |

Both read their ini every 2 s, so the knobs below can be tried in a running game:

- `[camera] Near`, `Far` (0: infinite), `FovScale`; W3 also `FovMode` (0: the probe, 1: `GetFov` as horizontal,
  2: `GetFov` as vertical)
- `[her] Follow` (0: she stays where she is), `Scale`, `Ground`, `FreeSpot`; Cyberpunk also `Ride`, `PhotoMode`; W3
  also `Back`, `Side`, `HideOnHorse`
- Cyberpunk `[debug] BlockProbe=1`: every 2 s, what stands at her spot (a ray per collision group, the navmesh)
- `[debug] PlaceAhead=<metres>`: puts her that far ahead of the camera, once per value: with `Follow=0`, the way to
  measure a game's near plane (too small a `Near` and the ground in front eats her feet, then her legs)

## Build (Windows, MSVC)

```powershell
runners\redengine\cyberpunk\build-win.ps1 -Sdk <RED4ext.SDK checkout> -Out <folder>   # AstraRED4.dll
runners\redengine\cyberpunk\build-win.ps1 -Sdk ... -Out ... -Hot                      # + AstraRED4Core.dll, reloaded live
runners\redengine\witcher3\build-win.ps1 -Out <folder>                                # AstraW3.addon64
```

`extern/RED4ext.SDK` is a submodule (Cyberpunk only). The Witcher 3 provider needs no SDK and no ReShade headers: it
registers itself through ReShade's `ReShadeRegisterAddon` export.

## Install by hand

- **Cyberpunk 2077**: RED4ext, then `AstraRED4.dll` into `red4ext\plugins\AstraRED4\`; ReShade + `astra.addon64` +
  `astra-reshade\` into `bin\x64\`.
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

- The Witcher 3: the sun (no script getter for its direction: the add-on's light comes from the picture), dialogue
  hiding checked only through the flag, not seen live; her path to her spot is not tested (she may cut through a
  fence on the way); a launcher manifest.
- Cyberpunk 2077: her way TO her spot is not checked (she may cut through a car); the road is navmesh like the
  pavement, so she may stand in traffic; she draws over the photo mode's panel (the add-on draws at Present, after the game's UI); the start screen
  before the main menu is covered by the stopped clock in theory, not yet seen; the sun.
