# OMilkEconomy

State: **SKSE plugin (C++, CommonLibSSE-NG, AE/SE/VR)** with config/locale, P276 guards, read-only integrations, FMR/OMania pregnancy bridge, HUD/message boxes, per-save state.json, native production/economy engine, main-thread task-queue driver, dose boundary, OME event registry, and minimal OStim producer bridge. No REL/UI hooks, no thread pool, no FOMOD installer, no game/MO2 install done.

Documentation/bitacora_sesion.txt is the design/source-of-truth log. This README reflects the current implementation state.

Created after the user explicitly authorized F1-F9. All design decisions live in
`..\Documentation\bitacora_sesion.txt`; sections 8.120-8.127 record the builds.
That file remains the source of truth.

## Toolchain

- Visual Studio 2026 Community 18.10.1 / MSVC 14.51.36231.
- CMake 4.3 and Ninja shipped with Visual Studio.
- vcpkg at `C:\se modding\desarrollo\vcpkg` (full clone). Manifest install:
  `directxmath`, `directxtk`, `rapidcsv`, `spdlog[wchar]` and `nlohmann-json`
  3.12.0 for `x64-windows-static-md`.
- CommonLibSSE-NG pinned to tag `v17.0.0` (`ng` branch), openvr submodule
  initialized. Built from source with SE+AE+VR enabled. The published prebuilt
  was rejected because it was built with MSVC 19.52 and this machine has 19.51.

## Files

- `CMakeLists.txt` â€” C++23 target via `add_commonlibsse_plugin`, produces
  `OMilkEconomy.dll` with auto-generated `SKSEPlugin_Version` /
  `SKSEPlugin_Query`. Links `nlohmann_json::nlohmann_json`.
- `src/PCH.h` â€” shared precompiled header; adds the global `std::literals`
  needed by the generated plugin-info source.
- `src/main.cpp` â€” `SKSEPlugin_Load`, AE/VR/SE runtime probe, config + locale
  loading, guards, notifications, persistence, engine summary, event and tick
  driver registration. No gameplay hooks.
- `include/OME/Config.h`, `src/Config.cpp` â€” compiled defaults plus tolerant
  `settings.json` reader. Missing or invalid values fall back to defaults;
  nothing is written to disk.
- `include/OME/Locale.h`, `src/Locale.cpp` â€” INI reader with seven languages,
  English fallback and built-in English strings.
- `include/OME/Events.h`, `src/Events.cpp` â€” four `OME_*` event names, typed
  payloads, `ToJson`, `Send` and the SKSE lifecycle listener. The fluid enum now
  lives in `include/OME/Fluid.h` so the engine and boundary layers share it.
- `include/OME/Engine.h`, `src/Engine.cpp` â€” pure production/economy formulas,
  a plain-data `Context`, `Advance`/`ApplyAdvance`, `Extract`, `Convert`, an
  atomic `ApplyDose` and conversion checks. No `RE::*` access and no SKSE calls.
- `include/OME/Driver.h`, `src/Driver.cpp` â€” main-thread tick driver built on
  SKSE's task queue, throttled by game time, with generation-guarded restart,
  per-actor FMR pregnancy context, the dosing boundary and all OME event/HUD
  emission. No REL/UI hooks.
- `include/OME/Pregnancy.h`, `src/Pregnancy.cpp` â€” read-only FMR boundary:
  resolves `ImmersiveEffectsFaction` (`0x02666B` in `Fertility Mode.esm`) and maps
  ranks 1-100/120 to `isPregnant`. No hooks, writes or ModEvent dependency.
- `include/OME/OMania.h`, `src/OMania.cpp` â€” read-only OMania VM bridge. OMania
  exports only SKSE symbols, so the DLL calls global Papyrus natives through
  `DispatchStaticCall`, waits briefly on the main thread for the async callback
  (`Update(0)` + 150 ms budget), and caches plain results per actor. If a fresh
  Papyrus-pushed state exists, C++ uses it and skips the VM wait.
- `include/OME/Papyrus.h`, `src/Papyrus.cpp` â€” minimal optional Papyrus bridge.
  Registers `OMilkEconomyNative` natives (`IsOManiaBridgeNeeded`,
  `PushOManiaState`, `GetOManiaState`). No C++ polling loop; Papyrus pushes state
  only when OMania is the selected source.
- `include/OME/Guards.h`, `src/Guards.cpp` â€” P276 startup guards (SKSE, OStim
  >= 7.2, `OMilkEconomy.esp`, settings) with Ready/Degraded/Blocked status.
- `include/OME/Integrations.h`, `src/Integrations.cpp` â€” read-only detection of
  15 optional integrations and declared/detected reconciliation. SkoomaWhore is
  detected by `SkoomaWhoreReforged.esp` or legacy `SexLabSkoomaWhore.esp`; FMR+OMania
  conflict defaults to `disableBoth` and can be set to `preferFMR`/`preferOMania`.
- `include/OME/Notifications.h`, `src/Notifications.cpp` â€” thread-safe queue,
  HUD notifications and message boxes drained on the main thread after
  `kDataLoaded` via `SKSE::TaskInterface`.
- `include/OME/State.h`, `src/State.cpp` â€” per-save `state.json` with a dirty
  flag, game-time timestamps, generation-guarded writes and SKSE save/load
  lifecycle listeners. Thread-safe API (`Mutate` applies changes under the lock),
  no game hooks.
- `config/settings.json` â€” settings template with the closed defaults,
  `integrations.optionalPlugins` (stand-in for future FOMOD flags),
  `persistence.immediateWrites` (false = dirty flag) and
  `addictionLitersPerLevel` (10 L of potency-1 milk per addiction level). No
  numeric cooldown defaults are included because the design left them
  configurable without a fixed value.
- `config/locale.ini` â€” UTF-8 translations for en/es/ko/ru/zh-CN/fr/de (39 keys
  per language, including `guard.*`, `integration.*`, `ui.messagebox.critical`,
  `state.*`, `production.milestone` and `production.converted`).
- `vcpkg.json`, `vcpkg-configuration.json` â€” manifest and overlay ports.
- `extern/CommonLibSSE-NG/` â€” pinned upstream dependency (not vendored code we
  authored).
- `esp/OMilkEconomy.esp` â€” header-only plugin (TES4 + HEDR/CNAM/SNAM), no
  records and no masters.
- `LICENSE` â€” GPL-3.0-or-later.
- `THIRD_PARTY_NOTICES.md` â€” dependency notices.

## Runtime paths

At load the DLL looks for:

```
<Documents>\My Games\Skyrim Special Edition\SKSE\Plugins\OMilkEconomy\settings.json
<Documents>\My Games\Skyrim Special Edition\SKSE\Plugins\OMilkEconomy\locale.ini
```

VR uses the `Skyrim VR` folder. If either file is missing, compiled defaults and
English strings are used. The files in `config\` are templates; they have NOT
been copied into the game or MO2.

Runtime state is written to:

```
<Documents>\My Games\Skyrim Special Edition\SKSE\Plugins\OMilkEconomy\state\<SaveName>\state.json
```

`current` is used until the first real save. No state file is shipped in the
repository.

## Event contract (F9)

Registered names:

- `OME_MilkDose`
- `OME_MilkSold`
- `OME_Converted`
- `OME_AddictionChanged`

`Send` emits an `SKSE::ModCallbackEvent` with `formArg = actor`,
`numArg = threadId` and `strArg` = one JSON object containing the common
envelope (`actor`, `motivo`, `threadId`, `gameTimestamp`) plus event-specific
fields. F9 emits `OME_Converted` (cause `consumo` or `lactacid`), `OME_MilkDose`
and `OME_AddictionChanged` from the dosing boundary, and keeps `OME_MilkSold`
available for future sale hooks. Per P270, dose events are published only for the
player or a Milk Maid.

## Startup guards (F4)

At load the DLL checks SKSE >= 2.0.0, OStim >= `0x07020000` and whether
`settings.json` was readable. At `kDataLoaded` it checks `OMilkEconomy.esp` and
reconciles declared vs detected optional integrations. A critical failure
(SKSE/OStim/ESP) sets `Blocked` and keeps the core inactive; an optional failure
sets `Degraded`. FMR + OMania together disables both blocks (bitÃ¡cora 8.83/8.84).

Warnings and errors are written to the SKSE log with localized text **and**
shown in game: optional problems use `RE::SendHUDMessage::ShowHUDMessage`, while
critical failures use `RE::DebugMessageBox` (an OK message box). Messages are
queued under a mutex and drained on the main thread one frame after
`kDataLoaded`, so no UI call happens during `SKSEPlugin_Load`. No own Papyrus or
UI hooks are involved. See bitÃ¡cora 8.123.

## State persistence (F6)

Each actor is keyed by its FormID string (`0xRRBBBBBB`). Persisted fields are
fullness, total produced units, milk addiction, Milk Maid flag, the consumption
window counter/start, the `OME_Womb` tattoo flag and fade time, the lactacid
boost expiry and the vendor cooldown expiry. Timestamps are Skyrim game-time
hours, so windows resume after a load (P285). Transient fields (preferred fluid,
OStim thread id, last tick, pregnancy) are not saved (P305).

`persistence.immediateWrites = false` uses the default dirty-flag mode: changes
are written on `kSaveGame` (deferred via `SKSE::TaskInterface`) and flushed on
`kPreLoadGame`. `Mutate(key, lambda)` is the thread-safe entry point that marks
the store dirty atomically; it is intended for the future worker pool. A missing
file initializes defaults silently (P284); an invalid file logs a localized
warning and raises a HUD notification. Deleting a save does not delete its state
folder.

## Production engine (F7)

All rules are native and pure: capacity grows by `limitGainUnitsPerLiterProduced`
per litre ever extracted, the daily rate equals capacity, fullness stops at 100%,
speed drops 1% per 1% above 75% (cap 25%), lactacid multiplies production by 3
for 6 game-hours, and a *pregnant* actor with one active pregnancy mod gets the
pregnancy effects (halved conversion threshold; +50% for a Milk Maid, 50% for a
non-Milk-Maid). Non-pregnant actors stay at x1.0 even when FMR is installed, and
FMR + OMania together disables the effects. Pregnancy alone never converts an
actor. Extraction reduces fullness 1:1 and increments `totalProducedUnits`. See
bitÃ¡cora 8.125 and the correction in 8.127.

`Context` carries only plain values captured on the main thread; the engine never
reads `RE::*`. `ApplyAdvance` writes through `State::Mutate`, so it is safe for a
future worker as long as results return via `SKSE::TaskInterface`.

`Engine::ApplyDose(key, units, fluid, now, context)` performs one atomic
mutation: it resets an expired window, accumulates consumed units, applies the
fluid potency to the 0..1 addiction level, refreshes the Lactacid Ã—3 boost,
reports threshold-relative milestones (25/50/75/90% of the threshold) and
converts by Lactacid (when `lactacidConverts` is true) or by accumulated
consumption. `Driver::ApplyDose(key, units, fluid, threadId)` is the real inbound
boundary: it captures game time, calls the engine and publishes the OME events
and HUD notices once. There is still **no gameplay hook calling it**; future
OStim/dialogue/Lactacid hooks are not installed in F9.

## Pregnancy detection (F9-F10 bridge)

On `kDataLoaded`, `Pregnancy::Detect()` resolves FMR's `ImmersiveEffectsFaction`
by local FormID `0x02666B` in `Fertility Mode.esm`, with `LookupByEditorID` as a
fallback. `OMania::Detect()` dispatches a Papyrus `GetVersion()` probe through
the game VM and only arms the bridge when it returns a non-empty string.

FMR: each tick reads the actor's rank on the main thread via `VisitFactions`;
rank 1-100 is pregnancy progress, 120 is labour, while 0, 101-115 (recovery) and
116-119 (cycle) are not pregnant. OMania: P161 counts a real gestation only when
`IsPregnant && !IsCarrier && GetGestationForm != None`; `IsInflated` is never
used. The bridge refreshes at most every 0.25 in-game hours. If the minimal Papyrus
bridge has pushed a fresh state (12 in-game minutes), C++ consumes it with no VM
wait. Otherwise it dispatches OMania probes as a batch and waits once on the main
thread with a bounded 150 ms budget (`Update(0)` + 1 ms sleep). If the batch
misses the budget, the previous cached/safe value remains until the next poll.

FMR+OMania conflict defaults to disabling both (P257). `settings.json` can set
`integrations.pregnancyConflictResolution` to `"preferFMR"` or `"preferOMania"`
to keep one source active while warning. The Papyrus scripts are optional/minimal
and only active when OMania is selected; C++ fallback remains.

## Tick driver (F8-F10 bridge)

A self-rescheduling `SKSE::TaskInterface` task runs on the main thread and
advances every tracked actor when 0.05 game-hours (3 in-game minutes) have
elapsed. Paused menus do not advance production. A generation counter restarts
the chain cleanly on load/new game, and a scheduling guard prevents recursion if
SKSE does not double-buffer its queue. Since F9 the `Context` is built per actor
so `isPregnant` is individual and may come from FMR or OMania depending on the
active integration. No REL or UI hook is involved. In-game validation on AE and
VR is still pending (bitÃ¡cora 8.126/8.127/8.128).

## Threading policy for F4+

Game state, SKSE/CommonLib calls, hooks and event emission stay on the main
thread. Pure CPU work and I/O that do not touch `RE::*` objects may run on a
bounded worker pool; results return to the main thread through
`SKSE::TaskInterface` before any game state is touched. No thread pool exists
in this phase: state serialization and file I/O are isolated in `State.cpp`, all
production/dose math is isolated in `Engine.cpp`, and only `Driver.cpp`,
`Pregnancy.cpp` and `OMania.cpp` touch `RE::*`/VM on the main thread. See bitÃ¡cora
8.120/8.127/8.129.

## Why C++ instead of Papyrus

C++ is the performance foundation: all hot rules live in the native DLL. There
are no OMilkEconomy Papyrus scripts and none are planned. Papyrus is only an
interop boundary for third-party consumers (for example Skyrim.net or OMind),
using one JSON payload per event and throttling by actor/tick. No Papyrus
polling, no per-frame events, no file reads per tick. See bitÃ¡cora 8.121.

## Build output

`build\release\OMilkEconomy.dll` (819,712 bytes, 2026-11-30 13:51:26 +01:00).
`dumpbin /EXPORTS` shows exactly:

- `SKSEPlugin_Load`
- `SKSEPlugin_Query`
- `SKSEPlugin_Version`

The binary contains the AE, VR and SE runtime-probe messages, the four OME
event names, `OMilkEconomy.esp`, `Fertility Mode.esm`, `UBE_AllRace.esp` and the
guard status messages, the localized message-box template, the HUD/MessageBox
log tags, the `state.*` keys, `production.milestone`, `production.converted`,
`OME_Converted`, `OME_MilkDose`, `OME_AddictionChanged`,
`ImmersiveEffectsFaction`, `addictionLitersPerLevel` and the OMania VM bridge
symbols/strings, confirming one DLL carries both AE and VR code paths (P294).

To rebuild:

```bat
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
set VCPKG_ROOT=C:\se modding\desarrollo\vcpkg
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake ^
  -DVCPKG_TARGET_TRIPLET=x64-windows-static-md ^
  -DVCPKG_HOST_TRIPLET=x64-windows-static-md
cmake --build build/release --config Release --parallel
```

`SKSEMenuFramework.h` remains external and is not vendored.

## Current boundaries (important)

- **OMania**: no C++ fallback VM-wait. C++ dispatches OME_OManiaPush.Push(actor) fire-and-forget; Papyrus reads OMania natives and pushes state via OMilkEconomyNative.PushOManiaState. If Papyrus/PEX is missing, OMania state stays safe/false until a push arrives.
- **OStim producer**: src/OStim.cpp listens to SKSE ModCallback events (ostim_thread_scenechanged/start, ostim_actor_orgasm/orgasm, end cleanup) and dispatches to global OME_OStimBridge.psc. The bridge applies OMilkEconomyNative.AddDose(source, drinker, 1.0, "ostim") only for direct nipple-sucking/breastfeeding/milking actions (suckingnipples/suckingnipple/breastfeeding/milk/milking), drinker!=source. This is MME-style direct consumption, not generic extraction. Dose is conservative and needs in-game tuning.
- **Dose boundary**: Driver::ApplyDose / OMilkEconomyNative.AddDose own atomic state changes/events/HUD. Future Lactacid/dialogue producers should use this boundary.
- **ESP**: esp/OMilkEconomy.esp is a clean TES4 header-only plugin (99 bytes), no broken VMAD/QUST. Needs xEdit GUI/CK/runtime confirmation.
- **Animations**: dist includes OStim scene JSON wrappers reusing existing animations (no fake HKX). OAR folders are disabled placeholders without HKX. Creature/threesome/custom self-milk assets need real HKX/scene packs.
- **Validation**: no AE/VR in-game validation and no MO2/game installation performed.
