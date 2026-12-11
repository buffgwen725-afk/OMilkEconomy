# SPDX-License-Identifier: GPL-3.0-or-later
# Fetches the large build dependencies that are not vendored.
param(
    [string]$Root = (Split-Path $PSScriptRoot -Parent)
)

$ErrorActionPreference = "Stop"
$extern = Join-Path $Root "extern"
New-Item -ItemType Directory -Path $extern -Force | Out-Null

if (-not (Test-Path (Join-Path $extern "CommonLibSSE-NG\CMakeLists.txt"))) {
    Write-Host "Cloning CommonLibSSE-NG v17.0.0..."
    git clone --branch v17.0.0 --depth 1 --recurse-submodules --shallow-submodules `
        https://github.com/alandtse/CommonLibSSE-NG.git `
        (Join-Path $extern "CommonLibSSE-NG")
}

if (-not (Test-Path (Join-Path $extern "nifly\CMakeLists.txt"))) {
    Write-Host "Cloning nifly..."
    git clone --depth 1 https://github.com/ousnius/nifly.git `
        (Join-Path $extern "nifly")
}

Write-Host "extern dependencies ready."
