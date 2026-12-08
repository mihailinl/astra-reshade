# Build AstraW3.addon64 (the Witcher 3 provider, a ReShade add-on in name only) on Windows with MSVC.
#   .\build-win.ps1 [-Out <folder>]
# It needs no SDK: the data comes from the script mod in mod\modAstra (copy that folder into <game>\mods).
param(
	[string]$Out = (Join-Path $PSScriptRoot '..\..\..\build\redengine')
)
$ErrorActionPreference = 'Stop'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
New-Item -ItemType Directory -Force $Out | Out-Null
$obj = Join-Path $Out 'obj-AstraW3'
New-Item -ItemType Directory -Force $obj | Out-Null
$log = Join-Path $Out 'cl-AstraW3.log'
$dll = Join-Path $Out 'AstraW3.addon64'
$args = '/nologo', '/std:c++20', '/O2', '/EHsc', '/MD', '/LD', '/W3', '/utf-8', '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN',
	(Join-Path $PSScriptRoot 'src\astra_w3.cpp'), "/Fo$obj\", "/Fe$dll", '/link', '/DLL', '/INCREMENTAL:NO'
& cl.exe @args *> $log
if ($LASTEXITCODE -ne 0) { Get-Content $log | Select-String 'error' | Select-Object -First 20 | ForEach-Object { Write-Host $_.Line }; throw 'cl AstraW3 failed' }
Get-Item $dll | Select-Object Name, Length, LastWriteTime
