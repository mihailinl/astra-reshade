# The release archive of V petting Astra, built from scratch in a clean folder by this folder's scripts only:
# astra_pet.archive = astra\pet\astra_pet.{anims,ent,workspot} (our clip on V's rig, our device). Nothing from a lab
# folder goes in; check_release.py gates the files before packing and the archive after it (unbundled again).
#
#   .\build_release.ps1 -Rig <V's male rig .glb> -RigJson <player_man_skeleton.rig.json> -Out <new empty folder>
#       [-Blender <blender.exe>] [-WolvenKit <WolvenKit.CLI.exe>] [-Game <Cyberpunk 2077 folder>]
#
# The rig .glb and .rig.json are exported from the developer's own game, read-only (README, step 1); they stay out of
# git and out of the archive. Refuses to run with uncommitted changes in this folder: RELEASE.txt in -Out names the
# commit the archive was built from, which goes into the README.
param(
	[Parameter(Mandatory)][string]$Rig,
	[Parameter(Mandatory)][string]$RigJson,
	[Parameter(Mandatory)][string]$Out,
	[string]$Blender = 'blender',
	[string]$WolvenKit = 'WolvenKit.CLI.exe',
	[string]$Game = 'C:\Program Files (x86)\Steam\steamapps\common\Cyberpunk 2077'
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
function Step([string]$what) { Write-Host "== $what" }
function Must([string]$what) { if ($LASTEXITCODE -ne 0) { throw "$what failed (exit $LASTEXITCODE)" } }

# 0. the scripts as committed
$dirty = git -C $here status --porcelain -- .
if ($dirty) { throw "uncommitted changes in $here - commit them first:`n$dirty" }
$commit = git -C $here rev-parse HEAD
foreach ($p in $Rig, $RigJson) { if (-not (Test-Path -LiteralPath $p)) { throw "missing $p" } }
if ((Test-Path -LiteralPath $Out) -and (Get-ChildItem -LiteralPath $Out -Force | Select-Object -First 1)) { throw "$Out is not empty" }
$wkDir = Split-Path -Parent (Get-Command $WolvenKit).Source
$exe = Join-Path $Game 'bin\x64\Cyberpunk2077.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "no game at $Game" }
New-Item -ItemType Directory -Force $Out, "$Out\work", "$Out\pack\astra\pet", "$Out\json", "$Out\archive", "$Out\check" | Out-Null
$w = "$Out\work"

# 1. the clip (bl_pet.py), the rig's float tracks, his right hand handed to the game's hand IK
Step 'clip'
& $Blender -b --factory-startup -P "$here\bl_pet.py" -- $Rig "$w\pet.glb" | Select-String '^PET(2 wrote| clearance)' | ForEach-Object { $_.Line }
Must 'bl_pet.py'
if (-not (Test-Path "$w\pet.glb")) { throw 'bl_pet.py wrote no pet.glb' }
py -I "$here\glb_extras_rig.py" $RigJson "$w\pet.glb" "$w\pet.x.glb" | Select-Object -Last 1; Must 'glb_extras_rig.py'
py -I "$here\glb_ikjnt.py" "$w\pet.x.glb" "$w\pet_ik.x.glb" --keep-joints astra_pet__01 | Select-Object -Last 2; Must 'glb_ikjnt.py'

# 2. an empty animset of our own, the clip imported into it
Step 'animset'
New-Item -ItemType Directory -Force "$w\json-empty", "$w\empty" | Out-Null
py -I "$here\make_prod_animset.py" "$w\json-empty\astra_pet.anims.json"; Must 'make_prod_animset.py'
& $WolvenKit convert deserialize "$w\json-empty\astra_pet.anims.json" -o "$w\empty" | Select-Object -Last 1; Must 'deserialize the empty animset'
$imp = "$w\import_anims"
dotnet build "$here\import_anims\import_anims.csproj" -c Release -o $imp --nologo -v q | Select-Object -Last 2; Must 'build import_anims'
Copy-Item -LiteralPath (Join-Path $wkDir 'appsettings.json') -Destination $imp -Force
$env:WK_GAME_EXE = $exe
& "$imp\import_anims.exe" $wkDir "$w\pet_ik.x.glb" "$w\empty\astra_pet.anims" "$Out\pack\astra\pet\astra_pet.anims" | Select-String 'total|ok=' | ForEach-Object { $_.Line }
Must 'import_anims'
# the pose shown until the clip's data is streamed in: the clip's own first and last (WolvenKit's import writes none)
$a = "$Out\pack\astra\pet\astra_pet.anims"
New-Item -ItemType Directory -Force "$w\fallback\in", "$w\fallback\out" | Out-Null
& $WolvenKit convert serialize $a -o "$w\fallback\in" | Select-Object -Last 1; Must 'serialize the animset'
py -I "$here\fallback_frames.py" "$w\pet_ik.x.glb" $RigJson "$w\fallback\in\astra_pet.anims.json" "$w\fallback\out\astra_pet.anims.json" | Select-Object -Last 1; Must 'fallback_frames.py'
Remove-Item -LiteralPath $a
& $WolvenKit convert deserialize "$w\fallback\out\astra_pet.anims.json" -o "$Out\pack\astra\pet" | Select-Object -Last 1; Must 'deserialize the animset'

# 3. the device (make_prod.py): the workspot and the entity, written from scratch
Step 'device'
py -I "$here\make_prod.py" "$w\json-device" | Select-Object -Last 1; Must 'make_prod.py'
$dev = Get-ChildItem -Recurse -File "$w\json-device" -Filter '*.json' | Where-Object { $_.Name -like 'astra_pet.*' }
foreach ($f in $dev) {
	& $WolvenKit convert deserialize $f.FullName -o "$Out\pack\astra\pet" | Select-Object -Last 1; Must "deserialize $($f.Name)"
}
Get-ChildItem "$Out\pack\astra\pet" -Filter '*.json' -ErrorAction SilentlyContinue | Remove-Item -Force

# 4. the gate on the files, the pack, the gate on the archive
Step 'check the files'
& $WolvenKit convert serialize "$Out\pack" -o "$Out\json" | Select-Object -Last 1; Must 'serialize the files'
py -I "$here\check_release.py" "$Out\pack" "$Out\json"; Must 'release check (files)'
Step 'pack'
& $WolvenKit pack "$Out\pack" -o "$Out\archive" | Select-Object -Last 1; Must 'pack'
Move-Item -LiteralPath "$Out\archive\pack.archive" -Destination "$Out\archive\astra_pet.archive" -Force
Step 'check the archive'
New-Item -ItemType Directory -Force "$Out\check\files", "$Out\check\json" | Out-Null
& $WolvenKit unbundle "$Out\archive\astra_pet.archive" -o "$Out\check\files" | Select-Object -Last 1; Must 'unbundle'
& $WolvenKit convert serialize "$Out\check\files" -o "$Out\check\json" | Select-Object -Last 1; Must 'serialize the archive'
py -I "$here\check_release.py" "$Out\check\files" "$Out\check\json"; Must 'release check (archive)'

# RELEASE.txt, as it is copied beside the archive into pet/: what it is, from which commit; no date (git has it)
$a = "$Out\archive\astra_pet.archive"
$sha = (Get-FileHash -Algorithm SHA256 $a).Hash.ToLower()
$md5 = (Get-FileHash -Algorithm MD5 $a).Hash
$wk = (Get-Item (Get-Command $WolvenKit).Source).VersionInfo.ProductVersion
$files = Get-ChildItem -Recurse -File "$Out\pack" | Sort-Object FullName | ForEach-Object {
	"  {0,-30} {1}" -f $_.FullName.Substring("$Out\pack\".Length), (Get-FileHash -Algorithm MD5 $_.FullName).Hash }
$lines = @("astra_pet.archive  sha256 $sha  md5 $md5",
	"built by runners/redengine/cyberpunk/tools/pet/build_release.ps1 from astra-reshade $commit",
	"with WolvenKit $wk, gated by check_release.py. Our work (MIT): the petting clip on V's rig and its device.",
	'files:') + $files
[IO.File]::WriteAllText("$Out\RELEASE.txt", (($lines -join "`n") + "`n"), (New-Object Text.UTF8Encoding $false))
Get-Content -LiteralPath "$Out\RELEASE.txt"
