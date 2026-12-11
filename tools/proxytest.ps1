# The game folder's dwmapi.dll (loader/dwmapi_proxy.cpp) on Windows itself: tools/proxytest.sh's cases that do not
# need Wine's locales, run natively, plus the ones that keep a steam:// link's arguments from loading anything (the
# stage B security review). Beside a test exe that imports dwmapi (tests/proxy/host.cpp), with a fake ReShade and a
# fake UE4SS.dll (tests/proxy/fake_module.cpp) in a fake profile; no game, no window, nothing of the real profile:
# each case gets its own APPDATA, so Astra's games root is <case>\appdata\astra\astra\data\games\ and the profile
# its 4242\. Without -Proxy the DLL is built first, as build.sh builds it (loader/gen_proxy.py, clang for the stubs,
# clang-cl + lld-link with /Brepro) but with this PC's LLVM and Windows SDK, into build\proxytest-win\.
#   plain / argv / argv-no-appid / arm / arm-again / argv-consumes / argv-restart / restart-then-plain / stale /
#   other-app / future / malformed / disable / foreign / noprofile / their-plain / their-override / their-armed /
#   chain / chain-none      as in proxytest.sh
#   not-our-flag      --ue4ss-path alone, naming a UE4SS in the game's folder: not armed, theirs loaded as upstream
#   ue4ss-outside     --ue4ss-path alone, naming the profile's UE4SS (outside the game's folder): nothing loaded
#   ue4ss-share       --ue4ss-path through this PC's admin share: nothing loaded (skipped without the share)
#   outside           Astra's argv with a profile outside the games root (a Workshop item's): refused, nothing loaded
#   share             Astra's argv through this PC's admin share: refused, nothing loaded (skipped without the share)
#   dotdot-out / dotdot-in   -AstraConfig that starts in the profile and climbs out with `..`: refused; one whose `..`
#                     stays in the profile: taken (the check is on the full path, not the string's start)
#   root-file         -AstraConfig of a file in the games root itself: refused (only <root>\<profile>\<file>)
#   ue4ss-dotdot      --ue4ss-path relative to the game's folder that climbs out of it: nothing loaded
#   ue4ss-not-ue4ss   --ue4ss-path naming another DLL in the game's folder: nothing loaded
#   dir-dotdot / dot-end   -AstraConfig ending in `..` (its string's folder a deeper profile) or `\.`: refused
#   slashes           -AstraConfig in forward slashes: loaded, the profile spelled as the games root (never the string)
# The chain cases with version resources, the /MD CRT cases and the non-ASCII code pages stay proxytest.sh's.
#   .\tools\proxytest.ps1 [-Proxy <dwmapi.dll>] [-ReShade <ReShade64.dll>]
param(
	[string]$Proxy = '',
	[string]$ReShade = $(if ($env:RESHADE_DLL) { $env:RESHADE_DLL } else { Join-Path $PSScriptRoot '..\extern\minecraft-in-death-stranding\third_party\reshade-6.8.0-addon\ReShade64.dll' })
)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..')
$rules = Get-Content -Raw (Join-Path $root 'loader\loader_rules.h')
$rsName = ([regex]::Match($rules, 'kOurReShadeFile = L"([^"]+)"')).Groups[1].Value
$chainDir = ([regex]::Match($rules, 'kChainModsDir = L"([^"]+)"')).Groups[1].Value
$windowMs = [int64]([regex]::Match($rules, 'kRestartWindowMs = (\d+);')).Groups[1].Value
if (-not $rsName -or -not $chainDir -or -not $windowMs) { throw 'loader/loader_rules.h: no kOurReShadeFile, kChainModsDir or kRestartWindowMs' }
if (-not (Test-Path $ReShade)) { throw "missing $ReShade" }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
$out = Join-Path $root 'build\proxytest-win'
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
$bin = Join-Path $out 'bin'
New-Item -ItemType Directory -Force $bin | Out-Null

function Invoke-Step([string]$what, [scriptblock]$step)
{
	$log = Join-Path $bin "$what.log"
	& $step *> $log
	if ($LASTEXITCODE -ne 0) { Get-Content $log | Select-Object -Last 20; throw "$what failed" }
}

if (-not $Proxy) {
	$llvm = if ($env:LLVM_BIN) { $env:LLVM_BIN } else { "$env:ProgramFiles\LLVM\bin" }
	$gen = Join-Path $out 'proxy'
	New-Item -ItemType Directory -Force $gen | Out-Null
	$py = if (Get-Command py -ErrorAction SilentlyContinue) { 'py' } else { 'python' }
	Invoke-Step 'gen-proxy' { & $py -I (Join-Path $root 'loader\gen_proxy.py') (Join-Path $root 'loader\dwmapi.exports') $gen }
	Invoke-Step 'stubs' { & "$llvm\clang.exe" --target=x86_64-pc-windows-msvc -c (Join-Path $gen 'dwmapi_stubs.s') -o (Join-Path $gen 'dwmapi_stubs.o') }
	Invoke-Step 'proxy' {
		& "$llvm\clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /std:c++20 /O2 /EHsc /MT /LD /W3 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Brepro `
			-fuse-ld=lld-link -Wno-unused-command-line-argument /I $gen (Join-Path $root 'loader\dwmapi_proxy.cpp') (Join-Path $gen 'dwmapi_stubs.o') `
			"/Fo$gen\" "/Fe$gen\dwmapi.dll" /link /Brepro "/DEF:$gen\dwmapi.def"
	}
	$Proxy = Join-Path $gen 'dwmapi.dll'
	"proxy built: $Proxy ($((Get-FileHash $Proxy).Hash.Substring(0, 16))...); warnings: $((Select-String -Path (Join-Path $bin 'proxy.log') -Pattern 'warning' | Measure-Object).Count)"
}
if (-not (Test-Path $Proxy)) { throw "missing $Proxy" }

$cl = '/nologo', '/O1', '/MT', '/EHsc', '/utf-8', '/D_CRT_SECURE_NO_WARNINGS', "/Fo$bin\"
Invoke-Step 'cl-host' { & cl.exe @cl (Join-Path $root 'tests\proxy\host.cpp') "/Fe$bin\host.exe" }
Invoke-Step 'cl-reshade' { & cl.exe @cl '/LD' '/DFAKE_RESHADE' (Join-Path $root 'tests\proxy\fake_module.cpp') "/Fe$bin\fake_reshade.dll" }
Invoke-Step 'cl-ue4ss' { & cl.exe @cl '/LD' (Join-Path $root 'tests\proxy\fake_module.cpp') "/Fe$bin\UE4SS.dll" }
Invoke-Step 'cl-chain' { & cl.exe @cl '/LD' '/DFAKE_CHAIN' (Join-Path $root 'tests\proxy\fake_module.cpp') "/Fe$bin\chain.dll" }

$appid = '4242'
$T = Join-Path $out 'run'
$GAME = Join-Path $T 'game\Proj\Binaries\Win64'
$APPDATA = Join-Path $T 'appdata'
$PROFILE = Join-Path $APPDATA "astra\astra\data\games\$appid"
$ARGV = "-AstraConfig `"$PROFILE\astra-reshade.ini`" --ue4ss-path `"$PROFILE\ue4ss\UE4SS.dll`""
$failed = 0
$script:r = @{}

function New-Profile([string]$dir)
{
	New-Item -ItemType Directory -Force (Join-Path $dir "ue4ss\$chainDir\AstraUE"), (Join-Path $dir 'reshade') | Out-Null
	Copy-Item (Join-Path $bin 'UE4SS.dll') (Join-Path $dir 'ue4ss')
	Copy-Item (Join-Path $bin 'fake_reshade.dll') (Join-Path $dir "reshade\$rsName")
	Set-Content -LiteralPath (Join-Path $dir 'astra-reshade.ini') -Value "[bridge]`r`nPort=0"
}

# a fresh game folder (the proxy and the exe only) and profile (the fakes) per case
function Reset-Case
{
	if (Test-Path $T) { Get-ChildItem -Recurse -File $T | ForEach-Object { $_.IsReadOnly = $false }; Remove-Item -Recurse -Force $T }
	New-Item -ItemType Directory -Force $GAME | Out-Null
	Copy-Item (Join-Path $bin 'host.exe') $GAME
	Copy-Item $Proxy (Join-Path $GAME 'dwmapi.dll')
	New-Profile $PROFILE
}

function Get-NowMs { [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() }
function Set-Arm([string]$app, [int64]$ms) { Set-Content -NoNewline -LiteralPath (Join-Path $PROFILE 'play-arm.json') -Value "{`"schema`":1,`"appid`":$app,`"started_unix_ms`":$ms}" }

# one start of the exe: its stdout's key=value lines in $script:r, with done, the log and the status beside them
function Start-Host([hashtable]$envs = @{}, [string]$arguments = '')
{
	$psi = New-Object Diagnostics.ProcessStartInfo (Join-Path $GAME 'host.exe')
	$psi.Arguments = $arguments
	$psi.UseShellExecute = $false
	$psi.RedirectStandardOutput = $true
	$psi.RedirectStandardError = $true
	$psi.CreateNoWindow = $true
	$psi.WorkingDirectory = $GAME
	foreach ($v in 'SteamAppId', 'SteamGameId', 'RESHADE_BASE_PATH_OVERRIDE', 'RESHADE_DISABLE_LOADING_CHECK', 'UE4SS_MODS_PATHS',
		'STEAM_COMPAT_DATA_PATH', 'XDG_DATA_HOME', 'WINEHOMEDIR', 'WINE_HOST_HOME', 'WINE_HOST_XDG_DATA_HOME') { [void]$psi.EnvironmentVariables.Remove($v) }
	$psi.EnvironmentVariables['APPDATA'] = $APPDATA
	foreach ($k in $envs.Keys) { $psi.EnvironmentVariables[$k] = $envs[$k] }
	$p = [Diagnostics.Process]::Start($psi)
	$err = $p.StandardError.ReadToEndAsync()
	$text = $p.StandardOutput.ReadToEnd()
	if (-not $p.WaitForExit(30000)) { $p.Kill(); throw 'the host hung' }
	$script:r = @{ exit = $p.ExitCode; text = ($text -replace "`r?`n", ' '); stderr = $err.Result }
	foreach ($line in $text -split "`r?`n") { $i = $line.IndexOf('='); if ($i -gt 0) { $script:r[$line.Substring(0, $i)] = $line.Substring($i + 1) } }
	$script:r['done'] = $text -match '(?m)^done\r?$'
}

function Read-Text([string]$path) { if (Test-Path -LiteralPath $path) { Get-Content -Raw -LiteralPath $path } else { '' } }
function Get-Log { Read-Text (Join-Path $PROFILE 'astra-loader.log') }
function Get-Status { $t = Read-Text (Join-Path $PROFILE 'astra-loader-status.json'); if ($t) { $t | ConvertFrom-Json } else { $null } }
function Test-Logged([string]$part) { (Get-Log).Contains($part) }
function Test-NoStatus { -not (Test-Path (Join-Path $PROFILE 'astra-loader-status.json')) }
function Test-Consumed { -not (Test-Path (Join-Path $PROFILE 'play-arm.json')) }
function Clear-Status { Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $PROFILE 'astra-loader-status.json') }

# nothing of ours loaded, the exe ran to its end and exited 0, the dwmapi call went through the forward
function Test-Vanilla { $r['exit'] -eq 0 -and $r['done'] -and $r['dwm_forwarded'] -eq '1' -and $r['reshade'] -eq '0' -and $r['ue4ss'] -eq '0' }
# ReShade then UE4SS from the profile, each with its environment, both variables put back; the status says loaded
function Test-Loaded([string]$by)
{
	$s = Get-Status
	$r['exit'] -eq 0 -and $r['done'] -and $r['reshade'] -eq '1' -and $r['ue4ss'] -eq '1' -and
		"$($r['reshade_seen'])".StartsWith("base=$PROFILE\reshade|check=1|") -and "$($r['ue4ss_seen'])".EndsWith('mods=<unset>|reshade_loaded=1') -and
		$r['after_base_override'] -eq '0' -and $r['after_loading_check'] -eq '0' -and
		$null -ne $s -and $s.schema -eq 1 -and $s.reason -eq 'loaded' -and $s.armed_by -eq $by -and $s.reshade -and $s.ue4ss
}
function Test-Stale([string]$verdict) { (Test-Vanilla) -and (Test-Logged "play-arm.json: $verdict") -and (Test-NoStatus) }
function Test-TheirPath([string]$tail) { "$($r['ue4ss_path'])".EndsWith("\Win64\$tail") }

function Expect([string]$case, [string]$what, [scriptblock]$check)
{
	if (& $check) { "proxytest: ok   $case - $what" }
	else {
		"proxytest: FAIL $case - $what"
		"    out: $($r['text'])"
		"    log: $((Get-Log) -replace "`r?`n", ' | ')"
		"    err: $("$($r['stderr'])" -replace "`r?`n", ' | ')"
		$script:failed++
	}
}
function Get-ShareOf([string]$path) { '\\localhost\' + $path.Substring(0, 1) + '$' + $path.Substring(2) }

Reset-Case; Start-Host @{ SteamAppId = $appid }
Expect plain "a plain Steam launch: nothing loaded, exit 0, forwarded, logged" { (Test-Vanilla) -and (Test-Logged 'not armed (no Astra argv; play-arm.json: no-file)') -and (Test-NoStatus) }
Reset-Case; Start-Host @{ SteamAppId = $appid } $ARGV
Expect argv "Astra's argv: ReShade, then UE4SS, from the profile, each with its environment; no WARN on stderr" {
	(Test-Loaded argv) -and -not "$($r['stderr'])".Contains('WARN')
}
Reset-Case; Start-Host @{} $ARGV
Expect argv-no-appid "Astra's argv with no SteamAppId: the profile from -AstraConfig" { Test-Loaded argv }

Reset-Case; Set-Arm $appid (Get-NowMs); Start-Host @{ SteamAppId = $appid }
Expect arm "no argv, a fresh play-arm.json: loaded, and the file consumed" { (Test-Loaded play-arm) -and (Test-Consumed) }
Clear-Status; Start-Host @{ SteamAppId = $appid }
Expect arm-again "a second plain start after it: the consumed file arms nothing" { Test-Stale no-file }
Reset-Case; Set-Arm $appid (Get-NowMs); Start-Host @{ SteamAppId = $appid } $ARGV
Expect argv-consumes "Astra's argv with a fresh play-arm.json: loaded by argv, the file rewritten as a restart-only arm" {
	$a = (Read-Text (Join-Path $PROFILE 'play-arm.json')) | ConvertFrom-Json
	(Test-Loaded argv) -and $a.schema -eq 1 -and $a.appid -eq [int]$appid -and $a.restart_window_ms -eq $windowMs -and [math]::Abs((Get-NowMs) - $a.started_unix_ms) -lt 60000
}
Clear-Status; Start-Host @{ SteamAppId = $appid }
Expect argv-restart "the game's own restart without argv inside the window: armed by that arm, which it consumes" { (Test-Loaded play-arm) -and (Test-Consumed) }
Clear-Status; Start-Host @{ SteamAppId = $appid }
Expect restart-then-plain "a plain start after that: nothing loaded" { Test-Stale no-file }

Reset-Case; Set-Arm $appid ((Get-NowMs) - 16 * 60000); Start-Host @{ SteamAppId = $appid }
Expect stale "no argv, a play-arm.json 16 min old: nothing loaded, the file left" { (Test-Stale 'stale, written') -and -not (Test-Consumed) }
Reset-Case; Set-Arm '4243' (Get-NowMs); Start-Host @{ SteamAppId = $appid }
Expect other-app "no argv, a play-arm.json of another appid: nothing loaded" { Test-Stale other-app }
Reset-Case; Set-Arm $appid ((Get-NowMs) + 600000); Start-Host @{ SteamAppId = $appid }
Expect future "no argv, a play-arm.json from the future: nothing loaded" { Test-Stale future }
Reset-Case; Set-Content -NoNewline -LiteralPath (Join-Path $PROFILE 'play-arm.json') -Value "{`"schema`":2,`"appid`":$appid,`"started_unix_ms`":$(Get-NowMs)}"; Start-Host @{ SteamAppId = $appid }
Expect malformed "no argv, a play-arm.json of another schema: nothing loaded" { Test-Stale malformed }

Reset-Case; Start-Host @{ SteamAppId = $appid } "-AstraConfig `"$PROFILE\astra-reshade.ini`" --disable-ue4ss"
Expect disable "--disable-ue4ss with Astra's argv: nothing loaded" { Test-Vanilla }
Reset-Case; Copy-Item $ReShade (Join-Path $GAME 'dxgi.dll'); Start-Host @{ SteamAppId = $appid } $ARGV
Expect foreign "the player's own ReShade as dxgi.dll, Astra's argv: nothing loaded, foreign-reshade in the status" {
	$s = Get-Status; (Test-Vanilla) -and $null -ne $s -and $s.reason -eq 'foreign-reshade' -and $s.file -eq 'dxgi.dll' -and -not $s.reshade -and -not $s.ue4ss
}
Reset-Case; Start-Host @{}
Expect noprofile "no SteamAppId, no argv: nothing loaded, nothing written" { (Test-Vanilla) -and (Get-Log) -eq '' -and (Test-NoStatus) }
# STEAM_COMPAT_DATA_PATH alone, on Windows (ntdll exports no wine_get_version): Wine's raw XDG_DATA_HOME and WINEHOMEDIR
# are not read, so there is no games root and no Astra - said in one WARN on stderr, with no profile to log into (the #5
# review, S3)
Reset-Case; Set-Arm $appid (Get-NowMs)
Start-Host @{ SteamAppId = $appid; STEAM_COMPAT_DATA_PATH = (Join-Path $T 'compat'); XDG_DATA_HOME = '/x/data'; WINEHOMEDIR = '\??\Z:\home\a' } $ARGV
Expect compat-only "STEAM_COMPAT_DATA_PATH alone, natively: no root, nothing loaded, the reason in one WARN on stderr" {
	$e = "$($r['stderr'])"
	(Test-Vanilla) -and (Get-Log) -eq '' -and (Test-NoStatus) -and -not (Test-Consumed) -and
		([regex]::Matches($e, 'WARN')).Count -eq 1 -and $e.Contains('wine_get_version') -and $e.Contains('host.exe')
}

# the player's own UE4SS: their proxy's lookup on a plain start, ours on Astra's
Reset-Case; New-Item -ItemType Directory -Force (Join-Path $GAME 'ue4ss') | Out-Null; Copy-Item (Join-Path $bin 'UE4SS.dll') (Join-Path $GAME 'ue4ss'); Start-Host @{ SteamAppId = $appid }
Expect their-plain "a plain start, the player's own ue4ss\UE4SS.dll: theirs loaded silently, nothing of Astra's" {
	$r['done'] -and $r['reshade'] -eq '0' -and $r['ue4ss'] -eq '1' -and (Test-TheirPath 'ue4ss\UE4SS.dll') -and (Test-NoStatus) -and $r['ue4ss_seen'] -eq 'base=<unset>|check=<unset>|mods=<unset>|reshade_loaded=0'
}
Reset-Case; New-Item -ItemType Directory -Force (Join-Path $GAME 'mine') | Out-Null; Copy-Item (Join-Path $bin 'UE4SS.dll') (Join-Path $GAME 'mine'); Set-Content -LiteralPath (Join-Path $GAME 'override.txt') -Value 'mine'; Start-Host @{ SteamAppId = $appid }
Expect their-override "a plain start, their override.txt naming their folder: theirs loaded from it" { $r['ue4ss'] -eq '1' -and $r['reshade'] -eq '0' -and (Test-TheirPath 'mine\UE4SS.dll') -and (Test-NoStatus) }
Reset-Case; New-Item -ItemType Directory -Force (Join-Path $GAME 'ue4ss') | Out-Null; Copy-Item (Join-Path $bin 'UE4SS.dll') (Join-Path $GAME 'ue4ss'); Start-Host @{ SteamAppId = $appid } $ARGV
Expect their-armed "Astra's start with their own (pre-chain) UE4SS beside the exe: OURS from the profile, their_ue4ss in the status" {
	(Test-Loaded argv) -and "$($r['ue4ss_path'])".EndsWith("\$appid\ue4ss\UE4SS.dll") -and (Get-Status).their_ue4ss
}
Reset-Case; New-Item -ItemType Directory -Force (Join-Path $GAME 'ue4ss') | Out-Null; Copy-Item (Join-Path $bin 'chain.dll') (Join-Path $GAME 'ue4ss\UE4SS.dll'); Start-Host @{ SteamAppId = $appid } $ARGV
Expect chain "Astra's start, their 2025-11-24+ UE4SS: THEIRS, with our AstraUE folder first" {
	$s = Get-Status
	$r['reshade'] -eq '1' -and $r['ue4ss'] -eq '1' -and (Test-TheirPath 'ue4ss\UE4SS.dll') -and "$($r['ue4ss_seen'])".EndsWith("|mods=$PROFILE\ue4ss\$chainDir|reshade_loaded=1") -and
		$s.reason -eq 'loaded' -and $s.ue4ss_source -eq 'theirs' -and $s.their_ue4ss_chain -eq 'chained'
}
Reset-Case; Start-Host @{ SteamAppId = $appid } $ARGV
Expect chain-none "no UE4SS of theirs: ours; status ours, their_ue4ss false" { $s = Get-Status; (Test-Loaded argv) -and $s.ue4ss_source -eq 'ours' -and -not $s.their_ue4ss }

# --ue4ss-path is the player's flag and a link's too: only a UE4SS in the game's own folder is taken
Reset-Case; New-Item -ItemType Directory -Force (Join-Path $GAME 'mine') | Out-Null; Copy-Item (Join-Path $bin 'UE4SS.dll') (Join-Path $GAME 'mine'); Start-Host @{ SteamAppId = $appid } "--ue4ss-path `"$GAME\mine\UE4SS.dll`""
Expect not-our-flag "--ue4ss-path alone, a UE4SS in the game's folder: not armed, no ReShade, theirs loaded as upstream would" {
	$r['done'] -and $r['reshade'] -eq '0' -and $r['ue4ss'] -eq '1' -and (Test-TheirPath 'mine\UE4SS.dll') -and (Test-NoStatus) -and (Test-Logged 'not armed (no Astra argv')
}
Reset-Case; Start-Host @{ SteamAppId = $appid } "--ue4ss-path `"$PROFILE\ue4ss\UE4SS.dll`""
Expect ue4ss-outside "--ue4ss-path alone, a UE4SS outside the game's folder: nothing loaded, said in the log" {
	(Test-Vanilla) -and (Test-Logged "a --ue4ss-path outside the game's folder") -and (Test-NoStatus)
}
Reset-Case
$probe = Join-Path $T 'share-probe.txt'; Set-Content -LiteralPath $probe -Value 'x'
$haveShare = Test-Path -LiteralPath (Get-ShareOf $probe)
if ($haveShare) {
	New-Item -ItemType Directory -Force (Join-Path $GAME 'mine') | Out-Null; Copy-Item (Join-Path $bin 'UE4SS.dll') (Join-Path $GAME 'mine')
	Start-Host @{ SteamAppId = $appid } "--ue4ss-path `"$(Get-ShareOf "$GAME\mine\UE4SS.dll")`""
	Expect ue4ss-share "--ue4ss-path through a share (even to a file in the game's folder): nothing loaded" { (Test-Vanilla) -and (Test-Logged "a --ue4ss-path outside the game's folder") }
}
else { 'proxytest: skip ue4ss-share and share (no admin share \\localhost\<drive>$ on this PC)' }

# -AstraConfig from anywhere but Astra's games root: refused, as if none was given
Reset-Case; $elsewhere = Join-Path $T 'elsewhere'; New-Profile $elsewhere
Start-Host @{ SteamAppId = $appid } "-AstraConfig `"$elsewhere\astra-reshade.ini`" --ue4ss-path `"$elsewhere\ue4ss\UE4SS.dll`""
Expect outside "Astra's argv with a profile outside the games root: nothing loaded, nothing written there, refused in the log" {
	(Test-Vanilla) -and -not (Test-Path (Join-Path $elsewhere 'astra-loader.log')) -and -not (Test-Path (Join-Path $elsewhere 'astra-loader-status.json')) -and
		(Test-Logged "an -AstraConfig outside Astra's games folder, refused") -and (Test-NoStatus)
}
if ($haveShare) {
	Reset-Case; Start-Host @{ SteamAppId = $appid } "-AstraConfig `"$(Get-ShareOf "$PROFILE\astra-reshade.ini")`" --ue4ss-path `"$(Get-ShareOf "$PROFILE\ue4ss\UE4SS.dll")`""
	Expect share "Astra's argv through a share (even to the real profile): nothing loaded, refused in the log" { (Test-Vanilla) -and (Test-Logged "an -AstraConfig outside Astra's games folder, refused") -and (Test-NoStatus) }
}
# the check is on the full path (GetFullPathNameW), never the string's start: `..` that leaves the root is refused
# though the string begins inside it, `..` that stays inside is taken; and only <root>\<profile>\<file>
Reset-Case; $elsewhere = Join-Path $T 'elsewhere'; New-Profile $elsewhere
Start-Host @{ SteamAppId = $appid } "-AstraConfig `"$PROFILE\..\..\..\..\..\..\elsewhere\astra-reshade.ini`""
Expect dotdot-out "-AstraConfig that starts in the profile and climbs out of the games root: nothing loaded, refused" {
	(Test-Vanilla) -and -not (Test-Path (Join-Path $elsewhere 'astra-loader.log')) -and (Test-Logged "an -AstraConfig outside Astra's games folder, refused")
}
Reset-Case; Start-Host @{ SteamAppId = $appid } "-AstraConfig `"$PROFILE\x\..\astra-reshade.ini`" --ue4ss-path `"$PROFILE\ue4ss\UE4SS.dll`""
Expect dotdot-in "-AstraConfig with a `.. that stays in the profile: taken, both loaded" {
	$s = Get-Status; $r['reshade'] -eq '1' -and $r['ue4ss'] -eq '1' -and $null -ne $s -and $s.reason -eq 'loaded' -and $s.armed_by -eq 'argv'
}
Reset-Case; $gamesRoot = Split-Path $PROFILE; New-Profile $gamesRoot
Start-Host @{ SteamAppId = $appid } "-AstraConfig `"$gamesRoot\astra-reshade.ini`""
Expect root-file "-AstraConfig of a file in the games root itself (the whole root as a profile): nothing loaded, refused" {
	(Test-Vanilla) -and (Test-Logged "an -AstraConfig outside Astra's games folder, refused")
}
Reset-Case; Start-Host @{ SteamAppId = $appid } "--ue4ss-path `"..\..\..\..\appdata\astra\astra\data\games\$appid\ue4ss\UE4SS.dll`""
Expect ue4ss-dotdot "--ue4ss-path relative to the game's folder, climbing out of it: nothing loaded" {
	(Test-Vanilla) -and (Test-Logged "a --ue4ss-path outside the game's folder")
}
Reset-Case; New-Item -ItemType Directory -Force (Join-Path $GAME 'mine') | Out-Null; Copy-Item (Join-Path $bin 'UE4SS.dll') (Join-Path $GAME 'mine\other.dll')
Start-Host @{ SteamAppId = $appid } "--ue4ss-path `"$GAME\mine\other.dll`""
Expect ue4ss-not-ue4ss "--ue4ss-path naming another DLL in the game's folder: nothing loaded" {
	$r['done'] -and $r['reshade'] -eq '0' -and -not (Get-Log).Contains('other.dll') -and (Test-Logged 'or not a UE4SS.dll, not taken')
}

# the profile is the games root and the one folder checked, never the folder of the string given (#3's review, S3):
# <profile>\x\y\.. is <profile>\x once full, a file in the profile, but its string's folder is <profile>\x\y\, with a
# ReShade of its own here; a string that ends in `..` or `.` is refused before it is made full
Reset-Case; $deep = Join-Path $PROFILE 'x\y'; New-Profile $deep
Start-Host @{ SteamAppId = $appid } "-AstraConfig `"$PROFILE\x\y\..`" --ue4ss-path `"$PROFILE\ue4ss\UE4SS.dll`""
Expect dir-dotdot "-AstraConfig ending in .. (its string's folder a profile of its own, deeper): nothing loaded, refused" {
	(Test-Vanilla) -and -not (Test-Path (Join-Path $deep 'astra-loader.log')) -and (Test-Logged "an -AstraConfig outside Astra's games folder, refused")
}
Reset-Case; Start-Host @{ SteamAppId = $appid } "-AstraConfig `"$PROFILE\astra-reshade.ini\.`""
Expect dot-end "-AstraConfig ending in \.: nothing loaded, refused" {
	(Test-Vanilla) -and (Test-Logged "an -AstraConfig outside Astra's games folder, refused")
}
Reset-Case; Start-Host @{ SteamAppId = $appid } "-AstraConfig `"$($PROFILE.Replace('\', '/'))/astra-reshade.ini`" --ue4ss-path `"$PROFILE\ue4ss\UE4SS.dll`""
Expect slashes "-AstraConfig in forward slashes: loaded, and the profile ReShade sees spelled as the games root" { Test-Loaded argv }

if ($failed) { "proxytest: $failed FAILED ($Proxy)"; exit 1 }
"proxytest: all cases passed ($Proxy)"
