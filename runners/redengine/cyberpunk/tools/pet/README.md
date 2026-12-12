# V pets Astra: the clip and device pipeline (stage D, lab)

V stands by Astra and rests his right hand on her head. In first person the camera follows the clip and looks
down at her. She stands under the palm and plays her own petted reaction (`head_stroke_start` /
`head_stroke_end`). The game plays the clip through a **workspot** on a small device entity that the core
spawns beside V.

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
   `stand__astra_pet__01` (2.2 s), the entry (1.2 s) and the exit (1 s). It prints the fit to her head on
   every frame (knuckles about 2 cm above her hair, fingertips about 0.7 cm).
3. **Add WolvenKit's per-animation extras.** Blender drops them:
   `py -I glb_extras_rig.py <rig.json> <pet.glb> <pet.x.glb>`. `<rig.json>` is the `.rig` serialized by
   WolvenKit. The script holds the rig's float tracks at the rig's own reference values.
   For the hand-on-her-head device (`w`), hand the loop to the game's hand IK:
   `py -I glb_ikjnt.py <pet.x.glb> <pet_w.x.glb> stand__astra_pet__01`. The script keys the rig's
   `rightHandWorldSpace` track to 1 in the loop and 0 in the entry and exit. It also pins the two right-hand IK joints
   at one point C, and prints C. Import the result into its own animset, `astra_pet_w.anims`.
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
- `py -I glb_fk.py <glb> RightHand Torso_World_RightArm_Hand_IK_JNT` prints where the IK joint sits against the hand.
  In every game clip it sits on the hand; in `w`'s loop it sits at C.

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

## Open

- The exit clip is not played yet: the fast exit is a 0.2–0.5 s blend. `make_prod.py exits|soft` are the
  next tries.
- `PetIKHeadUp` was set on one body: a model whose crown sits much higher above its head bone needs it raised.
- There is no `[F]` prompt yet. The core starts the pet from `[debug] PetLab`.
- The female rig has no clip of its own yet.
