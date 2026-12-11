# OMilkEconomy

OMilkEconomy (OME) is a SKSE plugin for Skyrim SE/AE/VR that adds a milk and
semen production/economy layer around OStim. It provides per-actor reserves,
capacity growth, quality tiers, NPC sales, contracts, a management roster, a
bloodline tree, traits and a Magelight UI, while keeping the simulation on the
main thread through SKSE's task queue.

Status: **0.1.0-dev**, Windows only until 1.0. Voices and dedicated VR testing
remain post-1.0 work.

## Requirements

Hard requirements:

- Skyrim Special Edition, Anniversary Edition or VR.
- SKSE64 and Address Library.
- OStim Standalone (`OStim.esp`).
- ZaZ Animation Pack (`ZaZAnimationPack.esm`) for Milk Self and conversion.

Optional UI/framework integrations:

- **MCM Helper** or **UIHOLD - Mod settings** for the MCM page.
- **Magelight UI** for the bloodline/management panel.
- **PrismaUI** for the optional HUD renderer.
- **UIHOLD** for The Hold look.
- **Mesh Rendering Framework** for generated NPC portraits.
- **SkyPatcher** for the optional distribution INI.

Runtime-detected gameplay integrations:

`OStimNPCs`, `OSLAroused`, `OninusLactis`, `FMR`, `UBE`, `SkyrimNet`,
`SunHelm`, `FHU`, `UIHOLD`.

The plugin activates an optional block only when it is both declared in
`SKSE/Plugins/OMilkEconomy/settings.json` and detected at runtime. Missing
optional mods disable only their own block.

Notes:

- Pregnancy uses FMR. OMania and the FMR/OMania conflict handling were removed.
- Addiction, compulsion and withdrawal are internal to OME. Addiction
  Framework is not required and is not used.
- Futa detection is independent of the specific penis addon: TNG female-addon
  keywords, SOS full's schlongified faction, then a worn genital-addon
  fallback.
- There is no OCreatures-specific integration and no creature exclusion; the
  OStim producer keeps its generic action-id behavior.
- Womb tattoos, SlaveTats/FadeTattoos and their settings were removed.

## Installation

Use the FOMOD archive from a release, or copy the contents of `dist/` into
`Data/`.

The FOMOD provides:

- **Full features (Recommended)**: Magelight page, bloodline/management UI,
  traits and the bundled GPL-3.0 Mesh Rendering Framework build.
- **Core only**: base production, economy, dialogue, HUD and integrations.
- **SkyPatcher Distribution (optional)**: leveled-list/container INI files;
  inert without SkyPatcher.

OStim Standalone is verified at install time. The installer no longer ships
OStim scene wrappers, a Nordic UI patch, an OMania bridge or files for removed
integrations.

## Repository layout

| Path | Contents |
|---|---|
| `src/`, `include/` | C++ plugin sources |
| `CMakeLists.txt`, `vcpkg*.json` | Build configuration |
| `config/` | Default `settings.json` and `locale.ini` |
| `papyrus/` | Papyrus sources, compiled PEX and compile-time stubs |
| `fomod/` | Installer descriptor |
| `dist/` | Runtime package: ESP, DLL, PEX, settings, locale, Magelight, MCM, Seq, assets |
| `esp/` | Source ESP copy |
| `assets/` | Legacy HUD DDS icons |
| `docs/` | Addon API documentation and public header |
| `tools/` | Packaging and setup scripts |
| `extern/` | Vendored API headers; large dependencies fetched separately |

`extern/CommonLibSSE-NG` and `extern/nifly` are not committed. Fetch them with:

```powershell
powershell -ExecutionPolicy Bypass -File tools/setup_extern.ps1
```

## Build

Prerequisites:

- Visual Studio 2022/2026 with the C++ workload (C++23).
- CMake 3.21+ and Ninja.
- vcpkg with the manifest dependencies from `vcpkg.json`.
- Git.

From a Visual Studio developer prompt:

```bat
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
set VCPKG_ROOT=C:\path\to\vcpkg
cmake -S . -B build/release -G Ninja ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake ^
  -DVCPKG_TARGET_TRIPLET=x64-windows-static-md ^
  -DVCPKG_HOST_TRIPLET=x64-windows-static-md
cmake --build build/release --config Release
```

The DLL is written to `build/release/OMilkEconomy.dll`. CommonLibSSE-NG is
built from source by default; see the comments at the top of `CMakeLists.txt`
for the pinned tag and prebuilt switch.

## Packaging

After updating `dist/` (and compiling the Papyrus sources when needed):

```powershell
powershell -ExecutionPolicy Bypass -File tools/package_fomod.ps1
```

The script rebuilds `OMilkEconomy_0.1.0-dev_fomod.zip` from `dist/` and
`fomod/`. The archive contains `00_Core`, `15_SecondaryFeatures` and
`50_SkyPatcherDistribution`.

## Addon API

The Papyrus and C exports are documented in:

- `docs/ADDON_API.md`
- `docs/OMilkEconomyApi.h`

The public C ABI is resolved through `GetProcAddress`; no link-time dependency
is required.

## License

GPL-3.0-or-later. See `LICENSE`.

Third-party notices, including CommonLibSSE-NG, nifly, Mesh Rendering
Framework, Live Portraits and the optional integration APIs, are in
`THIRD_PARTY_NOTICES.md`.
