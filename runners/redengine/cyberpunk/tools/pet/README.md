# V pets Astra: the clip and device pipeline (stage D, lab)

V stands by Astra and rests his right hand on her head. She stands under the palm and plays her own petted
reaction (`head_stroke_start` / `head_stroke_end`). The game plays the clip through a **workspot** on a small
device entity that the core spawns beside V.

The clip holds V's camera still at his own standing camera: the game takes a workspot clip's camera with no
blend, so any look of ours would be a jump on the first and the last frame. The look stays the player's
(`PetCamera=freeCamera`).

## What may and may not go into git

- **Our files only.** The clips are keyed here from the rig's rest pose. The `.workspot`, the `.ent` and the
  empty animset are written from scratch as WolvenKit JSON. No game clip, mesh or rig goes into git or a
  release.
- **Game data stays on the user's machine.** That covers the rig glb that `bl_pet.py` reads for the armature,
  the rig JSON that `glb_extras_rig.py` reads for its reference tracks, and everything WolvenKit exports from
  the game's archives. `.gitignore` here refuses `*.glb`, `*.anims`, `*.ent`, `*.workspot`, `*.archive`
  and `*.json`.
- **The spawner is Codeware's `DynamicEntitySystem`.** The game has no entity spawner of its own. Codeware is
  never bundled: the launcher downloads it from its author with a pinned version and sha256.

## The steps

Tools: Blender 5.3 (headless), WolvenKit.Console 9.1.1, the .NET 10 SDK and Python 3. Run each step from a
scratch folder outside the repo.

1. **Get the rig, read-only.** Export any clip of V's male rig with WolvenKit:
   `WolvenKit.CLI export <a player_male clip .anims> -o <dir> -gp <game dir>`. Only its armature is used.
2. **Key the clips:**
   `blender -b --factory-startup -P bl_pet.py -- <rig.glb> <pet.glb> [preview_dir]`.
   It writes three clips at 30 fps under the workspot's auto-transition names: the loop
   `stand__astra_pet__01` (1.1 s), the entry (0.53 s) and the exit (0.47 s). In the loop the palm strokes left
   and right across her crown (+-3.5 cm), rolls with her head's curve and turns a little with the motion. A short pet,
   a few strokes: the core's `PetSeconds` ends it. The hand is the rig's rest hand relaxed (fingers
   together, the thumb beside the index). Her head is a height map of her default body's hair, measured by
   `py -I vrm_dome.py <model.vrm> --grid --span 9` and kept in the script. It prints the fit to her head on
   every frame (knuckles about 2 cm above her hair, fingertips about 0.7 cm, the thumb off it).
3. **Add WolvenKit's per-animation extras.** Blender drops them:
   `py -I glb_extras_rig.py <rig.json> <pet.glb> <pet.x.glb>`. `<rig.json>` is the `.rig` serialized by
   WolvenKit. The script holds the rig's float tracks at the rig's own reference values.
   For the hand-on-her-head device (`w`), hand the loop to the game's hand IK:
   `py -I glb_ikjnt.py <pet.x.glb> <pet_w.x.glb> --keep-joints stand__astra_pet__01`. The script keys the rig's
   `rightHandWorldSpace` track to 1 in the loop and 0 in the entry and exit. The IK joints stay on the hand, as in
   the game's own clips (the clip mode, below). Without `--keep-joints` it also pins the two right-hand IK joints at
   one point C and prints C (the core-swept mode). Import the result into its own animset, `astra_pet_w.anims`.
4. **Make an empty animset:**
   `py -I make_prod_animset.py astra_pet.anims.json`, then
   `WolvenKit.CLI convert deserialize astra_pet.anims.json -o <dir>`.
5. **Import the clips into it.** `import_anims` calls WolvenKit's `ModTools.ImportAnims`:
   `dotnet run --project import_anims -- <WolvenKit dir> <pet.x.glb> <empty .anims> <out .anims>`.
   - Set `WK_GAME_EXE=<Cyberpunk2077.exe>` so the rig is found in the game's archives (read-only).
   - WolvenKit's `appsettings.json` must sit beside the built exe.
6. **Write the device:** `py -I make_prod.py <json dir> base|exits|soft|w`, then
   `WolvenKit.CLI convert deserialize <json dir>\astra\pet -o <bin dir>`. Three variants try different
   ways to leave the workspot; `w` is the hand on her head (see the script's header).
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

## The hand on her head

The game's player graph has a hand IK aimed at a world point. The core sets that point every frame through the
`playerIK` AnimFeature. The graph uses the point only while the clip keys `rightHandWorldSpace = 1`. It aims the
hand at the point PLUS the clip's IK joint. A game clip keeps that joint on the hand, which would add about 1.3 m.
So `w`'s loop holds the joint at C, and the core sends "the wrist it wants minus C". The wanted wrist is above her
head bone, which the add-on hands out (`astra_provider_head`, provider API 10). It sits a little back toward V and
sweeps left and right across her head. Her head is smoothed, so the hand follows her when she leans into it.

Seen live: the wrist stayed within 0.03 m of the target (median; 0.065 m at worst), with her 0.50 m ahead of V.
The core's keys:
- `[debug] PetIK=1` turns it on.
- `PetIKHeadUp` is the wrist's height above her head bone. `PetIKHeadTau` is the smoothing.
- `PetIKBack` moves the wrist back toward V. `PetIKSide` is half the sweep, and `PetIKHz` its rate.
- `PetIKCx/Cy/Cz` is C, as glb_ikjnt.py prints it.
- Without a head (an older add-on, a 2D character) the core uses `PetIKUp`, the wrist's height above V's feet.

**The clip mode** (2026-12-13, seen live; the core's defaults since then: `PetIK=1`, `PetIKHeadUp=0`, `PetIKBack=0`,
`PetIKSide=0`, `PetIKCx/Cy/Cz` = 0.10/0.50/1.15, `PetIKHeadTau=0.5`, `PetTouchLead=0.06`, `PetSeconds=3.6`,
`PetExitMode=1`, `PetHerRight/Ahead` = 0.10/0.50, `PetEnt=astra\pet\astra_pet_w.ent`; each key still overrides). The core-swept mode moves only the wrist: the hand keeps whatever
turn the clip has, and the palm leaves her head at the sweep's ends. In the clip mode the clip carries the whole stroke,
and the core only aims it at her real head. The loop keeps its IK joints on the hand, so the graph puts the hand at
point + the clip's hand. With `PetIKHeadUp=0`, `PetIKBack=0`, `PetIKSide=0` and `PetIKCx/Cy/Cz` = the clip's head bone
K = (0.10, 0.50, 1.15), the core sends point = her head bone - K. The hand then lies on her as it lies on the map in
`bl_pet.py`. The core logs `wrist from her head: right/fwd/up`; compare it with the clip's numbers that `bl_pet.py`
prints. A constant offset there goes into `PetIKCx/Cy/Cz`.

**Her side.** From V's first frame in the workspot to his hand off her, the core sends the parameter `petting` = 1.
The game pack (`../../animpack/animpack.toml`, 0.8.0) then holds her in a still state (`cp_petted`), so her own idles
do not turn her head out from under his palm. `PetSeconds` (lab key; 0 = no limit) makes V leave by himself after
that long; the same `PetLab` value does not start him again until it changes.

Her head goes WITH his palm (game pack 0.9.0, `[effects.petted.recoil] touch_follow`, an engine with `touch_follow`):
her engine moves it by where the palm is on her crown, not by how fast it goes, so her give does not feed back through
his hand, which follows her head. `PetTouchLead` (lab key, seconds) sends the touch that far ahead along the hand's
velocity, for her picture coming back a few frames late.

## The release archive

`astra_pet.archive` holds the hand-on-her-head device and nothing else: `astra\pet\astra_pet_w.anims` (our three
clips on V's rig), `astra_pet_w.ent` (one workspot component) and `astra_pet_w.workspot`. It is our work, MIT. Build it
only with `build_release.ps1`:

    .\build_release.ps1 -Rig <V's male rig .glb> -RigJson <player_man_skeleton.rig.json> -Out <new empty folder>

The script runs steps 2 to 7 in an empty folder from this folder's scripts as committed. It refuses to run on
uncommitted changes. `check_release.py` gates the files before packing and the unbundled archive after. It fails on:

- a file off the list;
- a clip that is not one of our three;
- the game's fallback animation data;
- embedded files;
- an entity with more than its workspot component;
- a resource outside `astra\pet\` (V's two rigs aside).

`RELEASE.txt` beside the archive names the commit and every file's md5. Nothing from the lab archive goes in: the lab
pack also carried the game's handshake clips, which an import keeps from its input animset.

The current release was built from `bc16914` (2026-12-13): `astra_pet.archive` md5 `24CBA2AE84D36A11AB654F815D3D057D`.
When it goes into `astra-gi.toml` (a `[[game_files]]` row to `archive/pc/mod/`), the manifest's description of what
ships names it as ours: the animation and the device, MIT.

## Open

- The exit clip is not played yet: the fast exit is a 0.2–0.5 s blend. `make_prod.py exits|soft` are the
  next tries.
- There is no `[F]` prompt yet. The core starts the pet from `[debug] PetLab`.
- The female rig has no clip of its own: a female V plays the male rig's clip, as the game's own q116 handshake does
  for her; the hand IK still aims her hand at Astra's head. Not seen live (no female V save on the test machine).
- The hand lies on her default body's crown (the hair map, `PetIKCx/Cy/Cz`). A body whose crown sits higher or lower
  above its head bone needs those keys moved; her engine could report the crown instead of the head bone.
