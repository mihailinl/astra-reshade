# V pets Astra: the prompt, the clip and the device (stage D)

V stands by Astra and rests his right hand on her head. She stands under the palm and plays her own petted
reaction (`head_stroke_start` / `head_stroke_end`). The game plays the clip through a **workspot** on a small
device entity that the core spawns beside V.

It is ONE clip: V reaches out, strokes her three times, takes his hand back (5.3 s; the parts' lengths are in
`../../../common/pet_clip.hpp` too). The game's own doors are made this way. With an entry, a loop and an exit under
the game's auto-transition names the game played the loop only: his hand was on her and off her within 0.25 s.

The clip keeps V's camera at his own standing camera and turns it down to her and back. The game takes a workspot
clip's camera with no blend, so the clip starts and ends at exactly the standing view. The device's `freeCamera`
leaves the player his own look on top, no lower than 12.5 degrees down; the clip's 22 degrees go with that limit as it
sets in (the doors' `lockedCamera` takes his pitch to level: the view nodded up by 20 degrees and down again). The
camera's control joint sits 0.20 m behind the camera, as in the game's clips: at 0 the game lifted the picture by
0.2 m x sin(the player's pitch) at once.

## What may and may not go into git

- **Our files only.** The clips are keyed here from the rig's rest pose. The `.workspot`, the `.ent` and the
  empty animset are written from scratch as WolvenKit JSON. No game clip, mesh or rig goes into git or a
  release.
- **Game data stays on the user's machine.** That covers the rig glb that `bl_pet.py` reads for the armature,
  the rig JSON that `glb_extras_rig.py` reads for its reference tracks, and everything WolvenKit exports from
  the game's archives. `.gitignore` here refuses `*.glb`, `*.anims`, `*.ent`, `*.workspot`, `*.archive`
  and `*.json`.
- **The spawner is Codeware's `DynamicEntitySystem`.** The game has no entity spawner of its own. Codeware is
  never bundled. For now the player installs it (1.21.x); Astra's launcher is to download it from its author,
  pinned by version and sha256.

## The steps

Tools: Blender 5.3 (headless), WolvenKit.Console 9.1.1, the .NET 10 SDK and Python 3. Run each step from a
scratch folder outside the repo.

1. **Get the rig, read-only.** Export any clip of V's male rig with WolvenKit:
   `WolvenKit.CLI export <a player_male clip .anims> -o <dir> -gp <game dir>`. Only its armature is used.
2. **Key the clips:**
   `blender -b --factory-startup -P bl_pet.py -- <rig.glb> <pet.glb> [preview_dir]`.
   It writes one clip at 30 fps, `astra_pet__01`: the reach (1 s), three calm strokes left and right across her crown
   (+-3.5 cm, 1.1 s each; they start and end at rest), the way back (1 s). The palm rolls with her head's curve and
   turns a little with the motion. The hand is the rig's rest hand relaxed (fingers
   together, the thumb beside the index). Her head is a height map of her default body's hair, measured by
   `py -I vrm_dome.py <model.vrm> --grid --span 9` and kept in the script. It prints the fit to her head on
   every frame (knuckles about 2 cm above her hair, fingertips about 0.7 cm, the thumb off it).
3. **Add WolvenKit's per-animation extras.** Blender drops them:
   `py -I glb_extras_rig.py <rig.json> <pet.glb> <pet.x.glb>`. `<rig.json>` is the `.rig` serialized by
   WolvenKit. The script holds the rig's float tracks at the rig's own reference values.
   Then hand his right arm to the game's hand IK:
   `py -I glb_ikjnt.py <pet.x.glb> <pet_ik.x.glb> --keep-joints astra_pet__01`. It keys the rig's `rightHandWorldSpace`
   track to 1. The IK joints stay on the hand, as in the game's own clips. (Without `--keep-joints` it pins the two
   right-hand IK joints at one point C instead.)
4. **Make an empty animset:**
   `py -I make_prod_animset.py astra_pet.anims.json`, then
   `WolvenKit.CLI convert deserialize astra_pet.anims.json -o <dir>`.
5. **Import the clips into it.** `import_anims` calls WolvenKit's `ModTools.ImportAnims`:
   `dotnet run --project import_anims -- <WolvenKit dir> <pet.x.glb> <empty .anims> <out .anims>`.
   - Set `WK_GAME_EXE=<Cyberpunk2077.exe>` so the rig is found in the game's archives (read-only).
   - WolvenKit's `appsettings.json` must sit beside the built exe.
   Then write its **fallback frames** (the pose shown until the clip's data is streamed in): serialize the animset,
   `py -I fallback_frames.py <pet_ik.x.glb> <rig.json> <in.anims.json> <out.anims.json>`, deserialize it. WolvenKit's
   import writes none, and the game then shows the rig's reference pose for the clip's first frame: V's view jumped
   up by 14 cm for one frame when he looked down at her.
6. **Write the device:** `py -I make_prod.py <json dir>`, then
   `WolvenKit.CLI convert deserialize <json dir>\astra\pet -o <bin dir>`.
7. **Pack:** put the files in `astra\pet\` under a folder, then run `WolvenKit.CLI pack <folder> -o <dir>`. The
   archive goes to `archive\pc\mod`.

Checks:

- `blender -b -P bl_cmp.py -- <ours.glb> <read-back.glb>` exports the imported animset back and compares the
  wrist, a fingertip and the head on every frame. It measured 0.0 mm.
- `bl_sheet.py` tiles preview frames into one sheet.
- `blender -b -P bl_view.py -- <pet.glb> <dir>` renders the loop from V's eye and from her front-left: V's arm and
  fingers as tubes over her hair map. Judge the hand there, not in the bone previews.
- `py -I glb_fk.py <glb> RightHand Torso_World_RightArm_Hand_IK_JNT` prints where the IK joint sits against the hand.
  In every game clip it sits on the hand, as in `w`'s loop in the clip mode; in the core-swept mode it sits at C.

## The prompt

`[F] Погладить` is the game's own widget. The core writes our hub into the blackboard the widget reads
(`UIInteractions`: `InteractionChoiceHub`, `VisualizersInfo`), so the key drawn is the player's own binding.

- **When** (`../../../common/pet_prompt.hpp`): V stands within 1.6 m of her and looks at her. He is on foot, not
  crouched, not in a fight, a car, a menu or a scene, his right hand is empty, and the game shows no choice of its own.
  It is not offered without Codeware or without `archive\pc\mod\astra_pet*.archive`.
- **Where:** beside her. The widget's own place is where she is when V looks at her from so near. The core moves the
  widget's root aside and puts it back when the prompt goes.
- **The key** comes from Codeware's callback `Input/Key`, to the one function of `AstraPetInput`, a class the plugin
  registers. The game's `RegisterInputListener` is closed to a native class: the game runs the listener's script
  bytecode only (2.5).
- **The word** is ours, in the game's on-screen language (`choice()`); the game has no line of its own for it.
- `[her] Petting=0` turns it off. `[debug] PetLab=1` starts the pet without the prompt.

After the press she comes under his palm. The device is made when she is there, so V waits for nothing. V walking off, a
fight or a load cancels it.

## The hand on her head

The game's player graph has a hand IK aimed at a world point. The core sends that point every frame through the
`playerIK` AnimFeature. The graph uses it only while the clip keys `rightHandWorldSpace = 1`, and puts the hand at the
point PLUS the clip's own hand. So the clip carries the whole motion and the core only shifts it to her real head:
- while his arm hangs, the point is V's own place: the clip's hand as it is;
- as the hand goes out, the point is eased over to her head bone - the clip's head bone K = (0.10, 0.50, 1.15), and
  eased back once the hand has left her (`pet_clip::aim`).

Her head bone comes from the add-on (`astra_provider_head`, provider API 10), smoothed, so the hand follows her when she
leans into it. Without a head (an older add-on, a 2D character) the hand stays at the clip's own place, which she stands
under.

The core's keys (`[debug]`):
- `PetIK=1` turns the aim on. `PetIKHeadTau` (0.5 s) is the smoothing.
- `PetIKHeadUp` (-0.035 m) lays the hand lower than on the map in `bl_pet.py`: her head bows under the palm. Seen in the
  plain view: at 0 the palm hangs over her hair, at -0.06 the fingers sink into it (stumps, finger tips coming out of the
  hair), at -0.045 their tips still do. The add-on's contact view (`DebugView=9`) shows the distance in 2 cm bands.
- `PetIKCx/Cy/Cz` is K. The core logs `wrist from her head: right/fwd/up`; compare it with the clip's numbers that
  `bl_pet.py` prints.
- `PetTouchLead` (0.06 s) sends the touch that far ahead along the hand's velocity, for her picture coming back a few
  frames late.
- `PetCamTrace=<s>` logs V's camera every frame: no step of it may be a jump.

**Her side.** From V's first frame in the workspot to his hand off her, the core sends the parameter `petting` = 1.
The game pack (`../../animpack/animpack.toml`, 0.8.0) then holds her in a still state (`cp_petted`), so her own idles
do not turn her head out from under his palm. The clip's end lets V go; the same `PetLab` value does not start him again
until it changes.

Her head goes WITH his palm (game pack 0.9.0, `[effects.petted.recoil] touch_follow`, an engine with `touch_follow`):
her engine moves it by where the palm is on her crown, not by how fast it goes, so her give does not feed back through
his hand, which follows her head.

## The release archive

`astra_pet.archive` holds the petting device and nothing else: `astra\pet\astra_pet.anims` (our one clip on V's
rig), `astra_pet.ent` (one workspot component) and `astra_pet.workspot`. It is our work, MIT. Build it
only with `build_release.ps1`:

    .\build_release.ps1 -Rig <V's male rig .glb> -RigJson <player_man_skeleton.rig.json> -Out <new empty folder>

The script runs steps 2 to 7 in an empty folder from this folder's scripts as committed. It refuses to run on
uncommitted changes. `check_release.py` gates the files before packing and the unbundled archive after. It fails on:

- a file off the list;
- a clip that is not ours;
- fallback frames that are not our clip's own two;
- embedded files;
- an entity with more than its workspot component;
- a resource outside `astra\pet\` (V's two rigs aside).

`RELEASE.txt` beside the archive names the commit and every file's md5. Nothing from the lab archive goes in: the lab
pack also carried the game's handshake clips, which an import keeps from its input animset.

When it goes into `astra-gi.toml` (a `[[game_files]]` row to `archive/pc/mod/`), the manifest's description of what
ships names it as ours: the animation and the device, MIT.

## Open

- Codeware 1.21.x must be installed by the player: without it the prompt is not offered (the rest of Astra in the game
  works). The launcher does not download it yet.
- The upscaler built into the game (FSR 2.1) and no upscaler: she is drawn over the game's interface, so the prompt only
  stands beside her. Drawn under the interface she needs her pass before the game's HUD compute pass.
- The female rig has no clip of its own: a female V plays the male rig's clip, as the game's own q116 handshake does
  for her; the hand IK still aims her hand at Astra's head. Not yet checked in the game with a female V.
- The hand lies on her default body's crown (the hair map, `PetIKCx/Cy/Cz`). A body whose crown sits higher or lower
  above its head bone needs those keys moved; her engine could report the crown instead of the head bone.
