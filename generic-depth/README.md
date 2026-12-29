# Generic depth, Astra's build

`generic_depth_addon.cpp` is `examples/09-depth/generic_depth_addon.cpp` of [ReShade](https://github.com/crosire/reshade)
at the tag **v6.9.1** (git blob `34059b1c50cae796e797e96002fcefbc390b5279`), Copyright (C) 2021 Patrick Mours,
BSD-3-Clause ([LICENSE.md](LICENSE.md), ReShade's own, unchanged). It is not ReShade's own build and is not endorsed by its
author. It finds the game's depth buffer and gives it to effects as `DEPTH`; ReShade64.dll has the same add-on built in.

## What is changed

1. **The view of the depth is kept when the pick moves.** An Unreal 5 game on Direct3D 12 can hand ReShade another depth
   buffer every frame, all of them backed up into one texture. Since 6.9.0 (upstream `fc8ce90cb`) a move zeroes the current
   view; the code then sees that the backup texture is the same, makes no new view, and binds none. The next frame makes
   one again. So effects had no depth on every other frame, and what stands in front of her hid her on half of them only.
   Now the view that shows that texture is used again.
2. **The depth is this frame's, not the last one's.** Upstream picks the buffer by the statistics of the last presented
   frame. That is right for effects drawn at Present, and hers are drawn in the middle of a frame, before the tonemapper.
   Unreal 5 on Direct3D 12 takes another buffer every frame (Satisfactory: three of the scene's size, two sets by turns),
   so she always got the depth of the frame before: right while the camera stands; as it turns, the grass before her was
   where it had been, and flickered; and once that memory was used again, nothing hid her for a frame. Now what the
   command lists have drawn into each buffer since the last run is counted as they are recorded, and the one of the same
   size and format drawn into the most is taken. Only on Direct3D 12, in the middle of a frame, without
   `DepthCopyBeforeClears`. Every 3000 frames ReShade.log says in how many the pick was the frame's own.
3. **The depth is bound at Present only.** On Direct3D 12 `update_texture_bindings` waits for the graphics queue, under
   the lock ReShade's Present holds all along. Upstream binds where the effects run; hers run on a thread that records
   command lists, and Present waits for them to end: each would wait for the other. Now a run there that finds another
   view (the depth has appeared, gone or changed size) reads the one bound before, and the new one is bound at the next
   Present, for the run after it.
4. **Its name is `Astra Generic Depth`**, so ReShade can tell it from the built-in `Generic Depth`.

`diff` against the upstream file shows them all, and a note at the top that says so.

## How it runs

It ships as `reshade/generic_depth.addon64`, beside `astra.addon64`. Two generic depths must not run at once: our loader
puts `Generic Depth` into `[ADDON] DisabledAddons` of the profile's `ReShade.ini` before it loads ReShade
(`loader/start_win.h::settle_generic_depth`), and takes it out again when our file is not there, so she is never left
without depth. ReShade compares whole names: that entry does not turn ours off. Both read the same `[DEPTH]` settings.

A ReShade installed by hand beside the game's exe keeps its built-in one.

## Building

`tools/fetch-reshade.sh` fetches ReShade 6.9.1's add-on headers and the Dear ImGui headers it is made with (commit
`144727fad6ded3055d388dadc4072c9c25ee1891`, 1.93.1), each checked against [headers.sha256](headers.sha256).
`tools/build-generic-depth.sh <out.addon64>` builds it; `./build.sh` runs it. The same compiler and SDK give the same bytes
(`/Brepro`).

When ReShade fixes this, drop this folder and what names it: the loader then has to take `Generic Depth` out of
`DisabledAddons` in the profiles that have it.
