# THIRD_PARTY_NOTICES — OMilkEconomy

F3 build notice. OMilkEconomy links against the projects below. No third-party
assets are copied into this repository; the vanilla in-game milk bottle is
referenced, not redistributed.

## Build / runtime dependencies

- **CommonLibSSE-NG** — `ng` branch, pinned to tag `v17.0.0`
  (commit `0048f73...`), built from source with Skyrim SE + AE + VR enabled.
  License: **GPL-3.0-or-later** (confirmed from the upstream manifest).
  Located at `extern/CommonLibSSE-NG/`; openvr submodule initialized.
- **OpenVR** (ValveSoftware/openvr, submodule of CommonLibSSE-NG) — required for
  the VR code path. License: to be confirmed from the upstream redistribution
  before release.
- **SKSE / SKSE64** — plugin ABI and loader. License and SDK terms: to be
  confirmed from the official distribution before release.
- **Magelight UI** — external C++ API headers only.
  Headers `MagelightUI_API.h` / `MagelightUI_Mod.h` (Severause/MagelightUI)
  stored at `extern/MagelightUI-API/`. License: **MIT**. Runtime-optional:
  the plugin resolves `Magelight.dll` dynamically, has no link dependency and
  keeps working without it (the bloodline tree page is disabled).
- **nifly** by ousnius and contributors - vendored static library at
  `extern/nifly/`, used only by the portrait worker to load FaceGen/skeleton
  NIFs and apply the same `NPC *` bone transforms as EasyNPC's MugPrep.
  License: **GPL-3.0** (upstream repository license).
- **SKSE Menu Framework** - external header only.
  Header `SKSEMenuFramework.h` (QTR-Modding/SKSE-Menu-Framework-3-API, commit
  blob `6a609bca79987661af133eaa0c9960f2fe645eb1`) stored at
  `extern/SKSEMenuFramework-API/` with its LICENSE file.
  License: **LGPL-2.1** (the upstream README states that mods using the header
  as a library are not required to be open source or share its license).
  Usage is header-only and fully dynamic: every ImGui/API call is resolved at
  runtime from `SKSEMenuFramework.dll` with `GetProcAddress`; the plugin has no
  link-time dependency and no exported-symbol dependency. When the framework
  is not installed, OMilkEconomy keeps working from `settings.json`.

## vcpkg manifest dependencies (x64-windows-static-md)

Installed through `vcpkg.json`; their licenses are reported by vcpkg as
**MIT** and **BSD-3-Clause**:

- `directxmath` 2026-06-12
- `directxtk` 2026-05-07#1
- `rapidcsv` 8.99
- `spdlog` 1.17.0#1 with `wchar`
- `nlohmann-json` 3.12.0#2 (MIT)
- host tools `vcpkg-cmake` and `vcpkg-cmake-config`

Exact per-package license texts are available in
`%VCPKG_ROOT%\packages\<pkg>_x64-windows-static-md\share\<pkg>\copyright`.

## Game / body / animation integrations (design-time)

- **OStim** (>= 7.2, `0x07020000`) — only scene backend.
- **XPMS SE**, **3BA**, **TNG**, **Pandora**, **RaceMenu / NiOverride**.
- **UBE 2.0** — optional, selected via FormList; may replace or accompany 3BA.

## Optional integrations (detected at runtime)

- **Mesh Rendering Framework (MRF)**: bundled optional portrait renderer.
  The Full-features component installs a **modified MRF 3.0.0.0 build**
  (`MeshRenderingFramework.dll`, SHA256
  `2CC2B2A873DBA70F98C6D3AA94D883CEF0A2E452DA9BDC17E35EB86B50619390`)
  from **Live Portraits 1.3.7** by TundraVII. Both MRF and Live Portraits are
  **GPL-3.0**; the complete corresponding source is included under
  `Source/MeshRenderingFramework` (see also
  `SKSE/Plugins/OMilkEconomy/Licenses/MRF-LivePortraits-SOURCE.txt`).
  Existing MRF exports are unchanged; the modified build adds portrait
  exports (prepare, face bounds, hair tint, shape visibility, MSAA, eye
  reflection, tone mapping, etc.). QTR Modding / SkyrimThiago authored MRF;
  TundraVII authored the patched build. The DLL is loaded with
  `GetModuleHandleW` + `GetProcAddress`; the public header is at
  `extern/MeshRenderingFramework-API/`. When MRF is absent (or the MCM toggle
  is off), the roster shows the packaged per-race fallback portrait.
  OME's portrait scene capture is a port of Live Portraits 1.3.7
  (`src/LiveOutfit.cpp`, `include/OME/LiveOutfit.h`, and the
  `FinishFromCapture` order in `src/PortraitRender.cpp`; source copy under
  `Source/OMilkEconomy`): displayed outfit
  and head parts, hidden/culled shapes, live material textures, dyes, shine,
  RaceMenu overlays and per-shape hair tints. Framing constants, the studio
  light rig, skin/hair shading, MSAA, eye reflection and the filmic tone
  curve also follow Live Portraits. The static build trims live pose,
  animation, blinking/lip-sync and GPU face-tint readback; NPC FaceGen tint
  DDS files and armor-addon textures are used instead. The NIF bone-transform
  fix follows the MugPrep workflow from **EasyNPC** by Focus (GPL-3.0). No
  EasyNPC assets are redistributed.
- **Fertility Mode Reloaded (FMR)** — the only supported pregnancy source.
- **OSL Aroused** — runtime-optional arousal via `OSLArousedNative.ModifyArousal(Actor, Float)`; no link dependency.
- **Oninus Lactis NG** — `OLactis.*` events; requires RaceMenu/NiOverride.
- **Skyrim.net** — sale proposal and narration context.

## Assets and translations

No MME, SkyUI or other mod assets are used. Translations for
en/es/ko/ru/zh-CN/fr/de were written from scratch for OMilkEconomy in F3; none
are reused from other mods. See `config\locale.ini`. No assets are copied.
