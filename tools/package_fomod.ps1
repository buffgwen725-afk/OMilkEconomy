# SPDX-License-Identifier: GPL-3.0-or-later
# Rebuilds OMilkEconomy_0.1.0-dev_fomod.zip from dist/ + fomod/.
# Run from the repository root (or pass -Src). Requires dist/ to be current.
param(
    [string]$Src = (Split-Path $PSScriptRoot -Parent),
    [string]$Version = "0.1.0-dev"
)

$ErrorActionPreference = "Stop"
$zip = Join-Path $Src "OMilkEconomy_$($Version)_fomod.zip"
$build = Join-Path $env:TEMP "ome_fomod_package"

if (Test-Path $build) { Remove-Item $build -Recurse -Force }
New-Item -ItemType Directory -Path $build | Out-Null

# Installer descriptor from the project, not from any previous package.
Copy-Item (Join-Path $Src "fomod") (Join-Path $build "fomod") -Recurse -Force

# 00_Core: ESP, DLL, scripts, settings, locale, docs. The OMania bridge
# scripts are EXCLUDED: they are the "OMania Push Bridge" FOMOD option.
New-Item -ItemType Directory -Path (Join-Path $build "00_Core") | Out-Null
Copy-Item (Join-Path $Src "LICENSE"), (Join-Path $Src "THIRD_PARTY_NOTICES.md"), (Join-Path $Src "dist\OMilkEconomy.esp"), (Join-Path $Src "dist\OMilkEconomy_DESC.ini") (Join-Path $build "00_Core") -Force
Copy-Item (Join-Path $Src "dist\README_DIST.txt") (Join-Path $build "00_Core\README.txt") -Force
New-Item -ItemType Directory -Path (Join-Path $build "00_Core\Scripts") -Force | Out-Null
Get-ChildItem (Join-Path $Src "dist\Scripts") -Filter "*.pex" |
    Where-Object { $_.Name -ne "OME_OManiaPush.pex" } |
    ForEach-Object { Copy-Item $_.FullName (Join-Path $build "00_Core\Scripts") -Force }
New-Item -ItemType Directory -Path (Join-Path $build "00_Core\Source\Scripts") -Force | Out-Null
Get-ChildItem (Join-Path $Src "dist\Source\Scripts") -Filter "*.psc" |
    Where-Object { $_.Name -ne "OME_OManiaPush.psc" } |
    ForEach-Object { Copy-Item $_.FullName (Join-Path $build "00_Core\Source\Scripts") -Force }
New-Item -ItemType Directory -Path (Join-Path $build "00_Core\SKSE\Plugins") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\SKSE\Plugins\OMilkEconomy.dll") (Join-Path $build "00_Core\SKSE\Plugins") -Force
Copy-Item (Join-Path $Src "dist\SKSE\Plugins\OMilkEconomy") (Join-Path $build "00_Core\SKSE\Plugins\OMilkEconomy") -Recurse -Force

# HUD widget icons (jug states) for the iWant HUD; inert without iWant.
New-Item -ItemType Directory -Path (Join-Path $build "00_Core\Interface\exported\OMilkEconomy") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\Interface\exported\OMilkEconomy\*.dds") (Join-Path $build "00_Core\Interface\exported\OMilkEconomy") -Force

# 10_OStimScenes / 20_OARPlaceholders: optional components.
New-Item -ItemType Directory -Path (Join-Path $build "10_OStimScenes") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\SKSE\Plugins\OStim") (Join-Path $build "10_OStimScenes\SKSE\Plugins\OStim") -Recurse -Force
New-Item -ItemType Directory -Path (Join-Path $build "20_OARPlaceholders") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\meshes") (Join-Path $build "20_OARPlaceholders\meshes") -Recurse -Force

# 30_OManiaBridge: OMania push bridge scripts (optional integration files).
New-Item -ItemType Directory -Path (Join-Path $build "30_OManiaBridge\Scripts") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\Scripts\OME_OManiaPush.pex") (Join-Path $build "30_OManiaBridge\Scripts") -Force
New-Item -ItemType Directory -Path (Join-Path $build "30_OManiaBridge\Source\Scripts") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\Source\Scripts\OME_OManiaPush.psc") (Join-Path $build "30_OManiaBridge\Source\Scripts") -Force

# 40_NordicStylePatch: Nordic UI style patch for the HUD widgets.
# Installer-time choice only; the plugin never auto-detects Nordic UI.
New-Item -ItemType Directory -Path (Join-Path $build "40_NordicStylePatch\SKSE\Plugins\OMilkEconomy") -Force | Out-Null
Copy-Item (Join-Path $Src "config\style-nordic.txt") (Join-Path $build "40_NordicStylePatch\SKSE\Plugins\OMilkEconomy\style-nordic.txt") -Force

# 50_SkyPatcherDistribution: optional distribution (bandit camps + alchemist
# stock via leveled lists, Khajiit caravans via merchant chests). Inert
# without SkyPatcher; gated on this ESP.
New-Item -ItemType Directory -Path (Join-Path $build "50_SkyPatcherDistribution\SKSE\Plugins\SkyPatcher\leveledList\OMilkEconomy") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\SKSE\Plugins\SkyPatcher\leveledList\OMilkEconomy\OMilkEconomy.esp.ini") (Join-Path $build "50_SkyPatcherDistribution\SKSE\Plugins\SkyPatcher\leveledList\OMilkEconomy\OMilkEconomy.esp.ini") -Force
New-Item -ItemType Directory -Path (Join-Path $build "50_SkyPatcherDistribution\SKSE\Plugins\SkyPatcher\container\OMilkEconomy") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\SKSE\Plugins\SkyPatcher\container\OMilkEconomy\OMilkEconomy.esp.ini") (Join-Path $build "50_SkyPatcherDistribution\SKSE\Plugins\SkyPatcher\container\OMilkEconomy\OMilkEconomy.esp.ini") -Force

if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $build "*") -DestinationPath $zip -CompressionLevel Optimal

Write-Host "Packaged: $zip"
Get-Item $zip | Select-Object FullName, Length, LastWriteTime | Format-List
