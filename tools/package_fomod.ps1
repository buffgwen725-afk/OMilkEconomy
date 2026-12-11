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

# 00_Core: ESP, DLL, scripts, settings, locale, docs.
New-Item -ItemType Directory -Path (Join-Path $build "00_Core") | Out-Null
Copy-Item (Join-Path $Src "LICENSE"), (Join-Path $Src "THIRD_PARTY_NOTICES.md"), (Join-Path $Src "dist\OMilkEconomy.esp"), (Join-Path $Src "dist\OMilkEconomy_DESC.ini") (Join-Path $build "00_Core") -Force
Copy-Item (Join-Path $Src "dist\README_DIST.txt") (Join-Path $build "00_Core\README.txt") -Force
if (Test-Path (Join-Path $Src "docs\ADDON_API.md")) {
    New-Item -ItemType Directory -Path (Join-Path $build "00_Core\docs") -Force | Out-Null
    Copy-Item (Join-Path $Src "docs\ADDON_API.md") (Join-Path $build "00_Core\docs") -Force
}
if (Test-Path (Join-Path $Src "docs\OMilkEconomyApi.h")) {
    New-Item -ItemType Directory -Path (Join-Path $build "00_Core\docs") -Force | Out-Null
    Copy-Item (Join-Path $Src "docs\OMilkEconomyApi.h") (Join-Path $build "00_Core\docs") -Force
}
New-Item -ItemType Directory -Path (Join-Path $build "00_Core\Scripts") -Force | Out-Null
Get-ChildItem (Join-Path $Src "dist\Scripts") -Filter "*.pex" |
    ForEach-Object { Copy-Item $_.FullName (Join-Path $build "00_Core\Scripts") -Force }
New-Item -ItemType Directory -Path (Join-Path $build "00_Core\Source\Scripts") -Force | Out-Null
Get-ChildItem (Join-Path $Src "dist\Source\Scripts") -Filter "*.psc" |
    ForEach-Object { Copy-Item $_.FullName (Join-Path $build "00_Core\Source\Scripts") -Force }
New-Item -ItemType Directory -Path (Join-Path $build "00_Core\SKSE\Plugins") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\SKSE\Plugins\OMilkEconomy.dll") (Join-Path $build "00_Core\SKSE\Plugins") -Force
Copy-Item (Join-Path $Src "dist\SKSE\Plugins\OMilkEconomy") (Join-Path $build "00_Core\SKSE\Plugins\OMilkEconomy") -Recurse -Force
# The secondary-feature marker must only ship in 15_SecondaryFeatures.
$coreFeatures = Join-Path $build "00_Core\SKSE\Plugins\OMilkEconomy\features"
if (Test-Path $coreFeatures) { Remove-Item $coreFeatures -Recurse -Force }

# 15_SecondaryFeatures: Magelight page + marker for the bloodline tree,
# traits and management. Core-only installs do not select this component.
$secondary = Join-Path $build "15_SecondaryFeatures"
New-Item -ItemType Directory -Path (Join-Path $secondary "SKSE\Plugins\OMilkEconomy\features") -Force | Out-Null
Set-Content -Path (Join-Path $secondary "SKSE\Plugins\OMilkEconomy\features\secondary.enabled") -Value "" -NoNewline -Encoding ASCII
if (Test-Path (Join-Path $Src "dist\Magelight")) {
    Copy-Item (Join-Path $Src "dist\Magelight") $secondary -Recurse -Force
}
if (Test-Path (Join-Path $Src "dist\PrismaUI")) {
    Copy-Item (Join-Path $Src "dist\PrismaUI") $secondary -Recurse -Force
}
# Bundled GPL-3.0 patched Mesh Rendering Framework. It ships only with the
# Full-features component because core-only installs do not use portraits.
# The source is included beside the binary for GPL compliance.
if (Test-Path (Join-Path $Src "dist\SKSE\Plugins\MeshRenderingFramework.dll")) {
    New-Item -ItemType Directory -Path (Join-Path $secondary "SKSE\Plugins") -Force | Out-Null
    Copy-Item (Join-Path $Src "dist\SKSE\Plugins\MeshRenderingFramework.dll") (Join-Path $secondary "SKSE\Plugins") -Force
    if (Test-Path (Join-Path $Src "dist\SKSE\Plugins\MeshRenderingFramework.ini")) {
        Copy-Item (Join-Path $Src "dist\SKSE\Plugins\MeshRenderingFramework.ini") (Join-Path $secondary "SKSE\Plugins") -Force
    }
    if (Test-Path (Join-Path $Src "dist\Source\MeshRenderingFramework")) {
        New-Item -ItemType Directory -Path (Join-Path $secondary "Source") -Force | Out-Null
        Copy-Item (Join-Path $Src "dist\Source\MeshRenderingFramework") (Join-Path $secondary "Source") -Recurse -Force
    }
    if (Test-Path (Join-Path $Src "dist\Source\OMilkEconomy")) {
        New-Item -ItemType Directory -Path (Join-Path $secondary "Source") -Force | Out-Null
        Copy-Item (Join-Path $Src "dist\Source\OMilkEconomy") (Join-Path $secondary "Source") -Recurse -Force
    }
}

# SEQ entry for the start-game-enabled animation dialogue quest.
New-Item -ItemType Directory -Path (Join-Path $build "00_Core\Seq") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\Seq\OMilkEconomy.seq") (Join-Path $build "00_Core\Seq\OMilkEconomy.seq") -Force

# HUD widget icons (jug states) for the iWant HUD; inert without iWant.
New-Item -ItemType Directory -Path (Join-Path $build "00_Core\Interface\exported\OMilkEconomy") -Force | Out-Null
Copy-Item (Join-Path $Src "dist\Interface\exported\OMilkEconomy\*.dds") (Join-Path $build "00_Core\Interface\exported\OMilkEconomy") -Force

# Tween Menu Overhaul / TABHOLD quick entry. TABHOLD reads TMO JSON files from
# Interface/tweenoptions; the papyrus_event opens the Magelight page. Only the
# full-features component installs the page, so core-only installs must not
# advertise an entry that would do nothing.
if (Test-Path (Join-Path $Src "dist\Interface\tweenoptions")) {
    New-Item -ItemType Directory -Path (Join-Path $secondary "Interface\tweenoptions") -Force | Out-Null
    Copy-Item (Join-Path $Src "dist\Interface\tweenoptions\*.json") (Join-Path $secondary "Interface\tweenoptions") -Force
}

# Optional MCM Helper / UIHOLD - Mod settings page. The config is inert
# without either reader; the SMF menu remains the fallback.
if (Test-Path (Join-Path $Src "dist\MCM")) {
    Copy-Item (Join-Path $Src "dist\MCM") (Join-Path $build "00_Core") -Recurse -Force
}

# Optional OAR data: fused futa Milk Self clip. Inert when OAR is absent.
if (Test-Path (Join-Path $Src "dist\Meshes")) {
    # Copy the Meshes folder itself into 00_Core so the archive has
    # 00_Core\Meshes\Actors\..., not 00_Core\Meshes\Meshes\...
    Copy-Item (Join-Path $Src "dist\Meshes") (Join-Path $build "00_Core") -Recurse -Force
}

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

