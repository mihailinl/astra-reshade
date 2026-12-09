# Build The Witcher 3's two DLLs on Windows with MSVC:
#   AstraW3.addon64  the provider, a ReShade add-on in name only (src/astra_w3.cpp); it needs no SDK: the data comes
#                    from the script mod in mod\modAstra (copy that folder into <game>\mods)
#   dsound.dll       the game folder's loader (src/loader.cpp): every export forwarded to System32's dsound.dll
#                    (loader/gen_forwarders.py over loader/dsound.exports, run with PYTHON, default py), ReShade from
#                    Astra's profile on Astra's own start only
#   .\build-win.ps1 [-Out <folder>]
param(
	[string]$Out = (Join-Path $PSScriptRoot '..\..\..\build\redengine')
)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
$python = if ($env:PYTHON) { $env:PYTHON } else { 'py' }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
New-Item -ItemType Directory -Force $Out | Out-Null

function Build-Dll([string]$Name, [string]$File, [string[]]$Flags, [string[]]$Sources, [string[]]$Libs)
{
	$obj = Join-Path $Out "obj-$Name"
	New-Item -ItemType Directory -Force $obj | Out-Null
	$log = Join-Path $Out "cl-$Name.log"
	$dll = Join-Path $Out $File
	$args = '/nologo', '/std:c++20', '/O2', '/EHsc', '/LD', '/W3', '/utf-8', '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN' + $Flags +
		$Sources + "/Fo$obj\", "/Fe$dll", '/link', '/DLL', '/INCREMENTAL:NO' + $Libs
	& cl.exe @args *> $log
	if ($LASTEXITCODE -ne 0) { Get-Content $log | Select-String 'error' | Select-Object -First 20 | ForEach-Object { Write-Host $_.Line }; throw "cl $Name failed" }
	Get-Item $dll | Select-Object Name, Length, LastWriteTime
}

Build-Dll 'AstraW3' 'AstraW3.addon64' @('/MD') @((Join-Path $PSScriptRoot 'src\astra_w3.cpp')) @()

# the loader: its forwarders generated beside its objects; the CRT linked in (/MT), so nothing but System32 is needed
# before the game's own folder is even read
$gen = Join-Path $Out 'obj-loader-gen'
New-Item -ItemType Directory -Force $gen | Out-Null
& $python (Join-Path $root 'loader\gen_forwarders.py') (Join-Path $root 'loader\dsound.exports') (Join-Path $gen 'dsound_forwarders.h')
if ($LASTEXITCODE -ne 0) { throw 'gen_forwarders failed' }
# /IGNORE:4222: COM's two exports keep System32's ordinals (4, 5) on purpose
Build-Dll 'loader' 'dsound.dll' @('/MT', "/I$gen") @((Join-Path $PSScriptRoot 'src\loader.cpp')) @('kernel32.lib', '/IGNORE:4222')
