# The Witcher 3's dsound.dll (runners/redengine/witcher3/src/loader.cpp) on Windows, beside a test exe that imports
# dsound.dll as the game does (tests/proxy/dsound_host.cpp), with a fake ReShade in a fake profile
# (tests/proxy/fake_module.cpp -DFAKE_RESHADE: it records what it saw as it loaded). No game, no window, no real
# profile: SteamAppId and SteamGameId are taken out of the runs' environment, so the loader finds a profile only
# through -AstraConfig; APPDATA is the case's own, so Astra's games root (the only place an -AstraConfig is taken from)
# is build\w3loadertest\<case>\appdata\astra\astra\data\games\. Nine starts:
#   plain      no -AstraConfig: every dsound export reaches System32's (ordinal 11, the game's import, too), nothing loaded
#   armed      -AstraConfig: the profile's ReShade loaded with its base path and loading check set, both put back
#              after; astra-loader.log and astra-loader-status.json say "loaded"
#   depth      armed, our generic depth in the profile: ReShade's built-in one is off in its ReShade.ini
#   foreign    armed, a ReShade of the player's own beside the exe (RESHADE_DLL as dxgi.dll): nothing of Astra's,
#              "foreign-reshade"
#   by-hand    armed, that ReShade with astra.addon64 beside it (the hand install): nothing from the profile, no status
#   no-reshade armed, the profile without ReShade: "load-failed", and the game still runs
#   share      -AstraConfig through this PC's admin share: refused, nothing loaded (skipped without the share)
#   outside    -AstraConfig of a profile outside Astra's games root (a Workshop item's folder could hold a reshade\
#              of its own): refused, nothing loaded
#   dotdot     the same profile named as <games root>\292030\..\..\..\..\..\..\elsewhere\...: refused
#   .\tools\w3loadertest.ps1 [-Loader <dsound.dll>] [-ReShade <ReShade64.dll>]
param(
	[string]$Loader = (Join-Path $PSScriptRoot '..\build\redengine\dsound.dll'),
	[string]$ReShade = $(if ($env:RESHADE_DLL) { $env:RESHADE_DLL } else { Join-Path $PSScriptRoot '..\extern\minecraft-in-death-stranding\third_party\reshade-6.9.1-addon\ReShade64.dll' })
)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..')
foreach ($f in $Loader, $ReShade) { if (-not (Test-Path $f)) { throw "missing $f" } }
$rsName = ([regex]::Match((Get-Content -Raw (Join-Path $root 'loader\loader_rules.h')), 'kOurReShadeFile = L"([^"]+)"')).Groups[1].Value
if (-not $rsName) { throw 'no kOurReShadeFile in loader/loader_rules.h' }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
$out = Join-Path $root 'build\w3loadertest'
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
$bin = Join-Path $out 'bin'
New-Item -ItemType Directory -Force $bin | Out-Null
$cl = '/nologo', '/O1', '/MT', '/EHsc', '/utf-8', '/D_CRT_SECURE_NO_WARNINGS', "/Fo$bin\"
& cl.exe @cl (Join-Path $root 'tests\proxy\dsound_host.cpp') "/Fe$bin\host.exe" *> (Join-Path $bin 'cl-host.log')
if ($LASTEXITCODE -ne 0) { Get-Content (Join-Path $bin 'cl-host.log') | Select-Object -Last 15; throw 'host build failed' }
& cl.exe @cl '/LD' '/DFAKE_RESHADE' (Join-Path $root 'tests\proxy\fake_module.cpp') "/Fe$bin\fake_reshade.dll" *> (Join-Path $bin 'cl-fake.log')
if ($LASTEXITCODE -ne 0) { Get-Content (Join-Path $bin 'cl-fake.log') | Select-Object -Last 15; throw 'fake ReShade build failed' }

$failed = 0
function Check([string]$case, [bool]$ok, [string]$what)
{
	if ($ok) { "  ok    $what" } else { "  FAIL  $what"; $script:failed++ }
}

function Start-Case([string]$case, [switch]$Armed, [switch]$Foreign, [switch]$ByHand, [switch]$NoReShade, [switch]$Share, [switch]$Outside, [switch]$DotDot, [switch]$Depth)
{
	$game = Join-Path $out "$case\game"
	$appdata = Join-Path $out "$case\appdata"
	$profile = if ($Outside -or $DotDot) { Join-Path $out "$case\elsewhere" } else { Join-Path $appdata 'astra\astra\data\games\292030' }
	New-Item -ItemType Directory -Force $game, (Join-Path $profile 'reshade') | Out-Null
	Copy-Item (Join-Path $bin 'host.exe') $game
	Copy-Item $Loader (Join-Path $game 'dsound.dll')
	if (-not $NoReShade) { Copy-Item (Join-Path $bin 'fake_reshade.dll') (Join-Path $profile "reshade\$rsName") }
	if ($Depth) { Set-Content -LiteralPath (Join-Path $profile 'reshade\generic_depth.addon64') -Value 'a stand-in' }
	if ($Foreign -or $ByHand) { Copy-Item $ReShade (Join-Path $game 'dxgi.dll') }
	if ($ByHand) { Set-Content -LiteralPath (Join-Path $game 'astra.addon64') -Value 'a stand-in' }
	$ini = Join-Path $profile 'astra-reshade.ini'
	Set-Content -LiteralPath $ini -Value "[bridge]`r`nPort=0"
	$psi = New-Object Diagnostics.ProcessStartInfo (Join-Path $game 'host.exe')
	# -Share: the same ini through this PC's admin share (\\localhost\E$\...), as a share's path would come on a
	# crafted steam://run/<appid>//-AstraConfig link
	if ($Share) { $ini = '\\localhost\' + $ini.Substring(0, 1) + '$' + $ini.Substring(2) }
	# -DotDot: that outside profile named through the games root, climbing out with `..` (the check is on the full path)
	if ($DotDot) { $ini = (Join-Path $appdata 'astra\astra\data\games\292030') + '\..\..\..\..\..\..\elsewhere\astra-reshade.ini' }
	if ($Armed) { $psi.Arguments = "-AstraConfig `"$ini`"" }
	$psi.UseShellExecute = $false
	$psi.RedirectStandardOutput = $true
	$psi.CreateNoWindow = $true
	$psi.WorkingDirectory = $game
	foreach ($v in 'SteamAppId', 'SteamGameId', 'RESHADE_BASE_PATH_OVERRIDE', 'RESHADE_DISABLE_LOADING_CHECK') { [void]$psi.EnvironmentVariables.Remove($v) }
	$psi.EnvironmentVariables['APPDATA'] = $appdata
	$p = [Diagnostics.Process]::Start($psi)
	$text = $p.StandardOutput.ReadToEnd()
	if (-not $p.WaitForExit(20000)) { $p.Kill(); throw "$case`: the host hung" }
	$r = @{}
	foreach ($line in $text -split "`r?`n") { $i = $line.IndexOf('='); if ($i -gt 0) { $r[$line.Substring(0, $i)] = $line.Substring($i + 1) } }
	$r['done'] = $text -match '(?m)^done\r?$'
	$log = Join-Path $profile 'astra-loader.log'
	$st = Join-Path $profile 'astra-loader-status.json'
	$r['log'] = if (Test-Path $log) { Get-Content -Raw $log } else { '' }
	$r['status'] = if (Test-Path $st) { Get-Content -Raw $st } else { '' }
	$r['profile'] = $profile
	return $r
}

"plain"
$r = Start-Case 'plain'
Check 'plain' ($r['done'] -and $r['ours_loaded'] -eq '1') 'the game ran, our dsound.dll loaded before main()'
Check 'plain' ($r['forwarded'] -eq '1') "DirectSoundCreate8 bound in System32's dsound.dll ($($r['bound_path']))"
Check 'plain' ($r['ordinal11'] -eq '1') 'ordinal 11 (the game imports it so) is that same function'
Check 'plain' ($r['reshade'] -eq '0') 'nothing of Astra loaded'
Check 'plain' ($r['log'] -eq '' -and $r['status'] -eq '') 'no profile named: nothing written'

"armed"
$r = Start-Case 'armed' -Armed
Check 'armed' ($r['done'] -and $r['forwarded'] -eq '1' -and $r['ordinal11'] -eq '1') 'the game ran, forwards as above'
Check 'armed' ($r['reshade'] -eq '1') "the profile's ReShade loaded"
$seen = "$($r['reshade_seen'])"
Check 'armed' ($seen -like "*$(Join-Path $r['profile'] 'reshade')*" -and ($seen -split '\|') -contains 'check=1') "it saw its base path and the loading check off ($seen)"
Check 'armed' ($r['after_base_override'] -eq '0' -and $r['after_loading_check'] -eq '0') 'both put back after it loaded'
$rsIni = Join-Path $r['profile'] 'reshade\ReShade.ini'
Check 'armed' (-not (Test-Path $rsIni)) "no generic depth of ours in the profile: ReShade's own stays on, no ReShade.ini written"
Check 'armed' ($r['log'] -match 'armed by argv: ReShade loaded from the profile' -and $r['status'] -match '"reason":"loaded"') 'log and status say loaded'

"depth"
$r = Start-Case 'depth' -Armed -Depth
$rsIni = Join-Path $r['profile'] 'reshade\ReShade.ini'
Check 'depth' ($r['done'] -and $r['reshade'] -eq '1' -and (Test-Path $rsIni) -and (Get-Content -Raw $rsIni) -eq "[ADDON]`r`nDisabledAddons=Generic Depth`r`n") "our generic depth beside ReShade: the built-in one off in ReShade.ini"

"foreign"
$r = Start-Case 'foreign' -Armed -Foreign
Check 'foreign' ($r['done'] -and $r['reshade'] -eq '0') "the game ran, nothing of Astra's loaded"
Check 'foreign' ($r['status'] -match '"reason":"foreign-reshade"' -and $r['log'] -match "player's own ReShade") 'status foreign-reshade, said in the log'

"by-hand"
$r = Start-Case 'by-hand' -Armed -ByHand
Check 'by-hand' ($r['done'] -and $r['reshade'] -eq '0') 'the game ran, nothing from the profile'
Check 'by-hand' ($r['log'] -match 'installed by hand' -and $r['status'] -eq '') 'the hand install carries her; no status file'

"no-reshade"
$r = Start-Case 'no-reshade' -Armed -NoReShade
Check 'no-reshade' ($r['done'] -and $r['reshade'] -eq '0') 'the game ran'
Check 'no-reshade' ($r['status'] -match '"reason":"load-failed"' -and $r['log'] -match 'ReShade did not load') 'status load-failed, said in the log'

"share"
$probe = Join-Path $out 'share-probe.txt'; Set-Content -LiteralPath $probe -Value 'x'
if (Test-Path -LiteralPath ('\\localhost\' + $probe.Substring(0, 1) + '$' + $probe.Substring(2))) {
	$r = Start-Case 'share' -Armed -Share
	Check 'share' ($r['done'] -and $r['reshade'] -eq '0') "an -AstraConfig on a share: the game ran, nothing loaded from there"
	Check 'share' ($r['log'] -eq '' -and $r['status'] -eq '') 'not armed, nothing written into that folder'
}
else { '  skipped: no admin share \\localhost\<drive>$ on this PC' }

"outside"
$r = Start-Case 'outside' -Armed -Outside
Check 'outside' ($r['done'] -and $r['reshade'] -eq '0') "an -AstraConfig outside Astra's games root: the game ran, nothing loaded from there"
Check 'outside' ($r['log'] -eq '' -and $r['status'] -eq '') 'not armed, nothing written into that folder'

"dotdot"
$r = Start-Case 'dotdot' -Armed -DotDot
Check 'dotdot' ($r['done'] -and $r['reshade'] -eq '0') "an -AstraConfig that climbs out of the games root with ..: nothing loaded"
Check 'dotdot' ($r['log'] -eq '' -and $r['status'] -eq '') 'not armed, nothing written into that folder'

if ($failed) { "w3loadertest: $failed FAILED"; exit 1 }
'w3loadertest: ok'
