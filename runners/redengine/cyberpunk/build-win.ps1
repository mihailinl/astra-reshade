# Build AstraRED4 (the Cyberpunk 2077 provider, a RED4ext plugin) on Windows with MSVC.
#   .\build-win.ps1 [-Sdk <RED4ext.SDK checkout>] [-Out <folder>] [-Hot] [-CoreOnly]
# Release: one AstraRED4.dll (plugin + core). -Hot: AstraRED4.dll (the plugin, ASTRA_HOT) + AstraRED4Core.dll, which a
# running game reloads when the file changes; -CoreOnly rebuilds just the core.
# The SDK is header-only (C++20). Default: extern\RED4ext.SDK of this repo.
param(
	[string]$Sdk = (Join-Path $PSScriptRoot '..\..\..\extern\RED4ext.SDK'),
	[string]$Out = (Join-Path $PSScriptRoot '..\..\..\build\redengine'),
	[switch]$Hot,
	[switch]$CoreOnly
)
$ErrorActionPreference = 'Stop'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
New-Item -ItemType Directory -Force $Out | Out-Null
$src = Join-Path $PSScriptRoot 'src'
$inc = Join-Path $Sdk 'include'
$common = '/nologo', '/std:c++20', '/O2', '/EHsc', '/MD', '/LD', '/W3', '/utf-8', '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN', "/I$inc"

function Invoke-Cl([string]$Name, [string[]]$Sources, [string[]]$Defines) {
	$obj = Join-Path $Out "obj-$Name"
	New-Item -ItemType Directory -Force $obj | Out-Null
	$log = Join-Path $Out "cl-$Name.log"
	$args = $common + ($Defines | ForEach-Object { "/D$_" }) + $Sources + "/Fo$obj\", "/Fe$(Join-Path $Out "$Name.dll")", '/link', '/DLL', '/INCREMENTAL:NO', 'user32.lib'
	& cl.exe @args *> $log
	if ($LASTEXITCODE -ne 0) { Get-Content $log | Select-String 'error' | Select-Object -First 20 | ForEach-Object { Write-Host $_.Line }; throw "cl $Name failed" }
	Get-Item (Join-Path $Out "$Name.dll") | Select-Object Name, Length, LastWriteTime
}

if ($Hot) {
	Invoke-Cl 'AstraRED4Core' @("$src\core.cpp") @('ASTRA_CORE_DLL')
	if (-not $CoreOnly) { Invoke-Cl 'AstraRED4' @("$src\plugin.cpp") @('ASTRA_HOT') }
} else {
	Invoke-Cl 'AstraRED4' @("$src\plugin.cpp", "$src\core.cpp") @()
}
