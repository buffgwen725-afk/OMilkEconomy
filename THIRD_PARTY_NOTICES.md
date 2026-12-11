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
- **SKSE Menu Framework** — external header only, NOT vendored.
  Header `SKSEMenuFramework.h`, SHA-256
  `6a609bca79987661af133eaa0c9960f2fe645eb1`. License: to be confirmed.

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
`C:\se modding\desarrollo\vcpkg\packages\<pkg>_x64-windows-static-md\share\<pkg>\copyright`.

## Game / body / animation integrations (design-time)

- **OStim** (>= 7.2, `0x07020000`) — only scene backend.
- **XPMS SE**, **3BA**, **TNG**, **Pandora**, **RaceMenu / NiOverride**.
- **UBE 2.0** — optional, selected via FormList; may replace or accompany 3BA.

## Optional integrations (detected at runtime)

- **Fertility Mode Reloaded (FMR)** — mutually exclusive with OMania.
- **OMania** — mutually exclusive with FMR.
- **SLO Aroused NG** — `OSLArousedNative.GetArousal(Actor)` with key `OME`.
- **Skooma Whore Reforged** — `SLSW_OStim_End_<hook>` events.
- **Addiction Framework** — only when Skooma Whore is installed; category `milk`.
- **SLHH Expansion OStim** — `SLHHAnimationEnd_<meta>` events.
- **Defeat / Simple Slavery Plus Plus / FTC / SlaveTatsNG** — independent
  FOMOD checkboxes; SlaveTatsNG C++ interface v1.
- **Oninus Lactis NG** — `OLactis.*` events; requires RaceMenu/NiOverride.
- **Skyrim.net** — sale proposal and narration context.
- **OMind** — requires OStim; `OMind_Remember_v2`.

## Assets and translations

No MME, SkyUI or other mod assets are used. Translations for
en/es/ko/ru/zh-CN/fr/de were written from scratch for OMilkEconomy in F3; none
are reused from other mods. See `config\locale.ini`. No assets are copied.
