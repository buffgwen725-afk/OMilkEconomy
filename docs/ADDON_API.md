# OMilkEconomy addon API (ABI v2)

OMilkEconomy owns per-actor milk/semen state, production, addiction and
persistence. Addons (armor, milking machines, scripted producers, UI mods) own
their items, pacing and visuals and call OME only at the public boundary.

There is no link-time dependency. Resolve the exported functions at runtime
with `GetModuleHandleA("OMilkEconomy.dll")` + `GetProcAddress`; Papyrus addons
use the `OMilkEconomyNative` natives instead. The C header is shipped as
`docs/OMilkEconomyApi.h`.

## Versioning

- `OME_GetApiVersion()` returns **2**.
- v1 exports keep their signatures and semantics; v2 only adds functions.
- The ABI version is bumped for breaking signature/semantic changes. Additive
  exports keep the same version.
- Callers must check the version and degrade gracefully when the DLL is absent
  or older than expected.
- **Thread contract:** call from the main thread only. Calls during
  `SKSEPlugin_Load` are not supported.

## C exports

| Export | Returns | Notes |
|---|---|---|
| `OME_GetApiVersion()` | `unsigned int` | 2 |
| `OME_ExtractMilk(source, units, cause)` | `double` | Drains at most current fullness; credits lifetime production; emits `OME_MilkExtracted` once. |
| `OME_ExtractSemen(source, units, cause)` | `double` | Futa/male equivalent; credits lifetime semen; emits `OME_SemenExtracted` once. |
| `OME_IsWearingExtractionArmor(actor, fluid)` | `bool` | Keyword-gated check of worn armor. `fluid` follows `OME_Fluid`. |
| `OME_HasExtractionKeyword(ref, fluid)` | `bool` | Machine reference keyword check; actors also check worn armor. |
| `OME_ExtractFromArmor(actor, units, fluid, cause)` | `double` | Keyword-gated extraction; returns 0 when the armor/machine keyword is absent. |
| `OME_AddDose(drinker, units, fluid)` | `bool` | Applies a dose using `OME_Fluid`; returns true when it converted the drinker. |
| `OME_ForceMilkMaid(actor, cause)` | `bool` | Permanent conversion through the normal driver. |
| `OME_IsMilkMaid(actor)` | `bool` | Permanent Milk Maid flag. |
| `OME_IsMilkSource(actor)` | `bool` | Maid or integrated pregnant source. |
| `OME_GetFullnessUnits(actor)` | `double` | Current milk reserve. |
| `OME_GetSemenUnits(actor)` | `double` | Current semen reserve. |
| `OME_GetCapacityUnits(actor)` | `double` | Effective milk capacity (pregnancy-aware). |
| `OME_GetSemenCapacityUnits(actor)` | `double` | Semen capacity. |
| `OME_GetMilkAddiction(actor)` | `double` | 0–100 scale. |
| `OME_SetMilkAddiction(actor, percent)` | `bool` | Clamps to 0–100 and marks the state dirty. |
| `OME_GetProductionMultiplier(actor)` | `double` | Current milk multiplier (0 for non-producers). |
| `OME_GetProductionRatePerDay(actor)` | `double` | Current milk units/day. |
| `OME_GetMilkMaidInfo(actor, out)` | `bool` | Fills `OME_MilkMaidInfo`; returns false for null/incompatible size. |
| `OME_GetNextMilkingTime(actor)` | `double` | Hours until milk capacity is reached (0 when not producing/full). |
| `OME_GetMilkQuality(actor)` | `double` | Milk effect/price multiplier from lifetime extracted total. |
| `OME_GetMilkQualityTier(actor)` | `int` | 0 VeryLow, 1 Low, 2 Medium, 3 High, 4 Perfect. |
| `OME_GetMilkQualityScore(actor)` | `double` | Lifetime extracted milk liters. |
| `OME_GetSemenQuality(actor)` | `double` | Semen effect/price multiplier. |
| `OME_GetSemenQualityTier(actor)` | `int` | Semen tier 0–4. |
| `OME_GetSemenQualityScore(actor)` | `double` | Lifetime extracted semen liters. |
| `OME_IsMilkReady(actor)` | `bool` | Dialogue readiness faction mirror. |
| `OME_IsSemenReady(actor)` | `bool` | Semen readiness for futa/male actors. |
| `OME_HasDenseJar(actor)` | `bool` | Actor carries at least one Dense OME jar. |
| `OME_HasJar(actor)` | `bool` | Actor carries at least one OME jar. |
| `OME_IsPlayerMilkCompelled()` | `bool` | Player at/above the compulsion threshold. |
| `OME_TryPlayerCompelledMilk(source)` | `bool` | Extraction + dose for the compelled player. |
| `OME_AcceptMilkOffer(source, units)` | `bool` | Milk offer accept; `units <= 0` uses the configured dose and the source's Milk/FutanariMilk fluid. |
| `OME_AcceptSemenOffer(source, units)` | `bool` | Semen offer accept; uses Semen/FutanariSemen and the configured semen dose when `units <= 0`. |
| `OME_AcceptFluidOffer(source, units, fluid)` | `bool` | Generic milk/semen offer accept (`0/2/3/4`); Dense is rejected. |

`OME_Fluid` values: `Milk=0`, `Dense=1`, `FutanariMilk=2`, `FutanariSemen=3`,
`Semen=4`.

### `OME_MilkMaidInfo`

`OME_GetMilkMaidInfo` fills a versioned snapshot. Set `structSize` to
`sizeof(OME_MilkMaidInfo)` before calling; the function writes `version = 2`
(quality fields added) and the `OME_MILKMAID_FLAG_*` bits. The layout is:

| Field | Meaning |
|---|---|
| `fullnessUnits`, `capacityUnits`, `fullnessPercent` | Milk reserve, effective capacity and 0–100 fullness. |
| `semenUnits`, `semenCapacityUnits`, `semenPercent` | Semen reserve and 0–100 fullness. |
| `milkAddiction` | 0–100 addiction. |
| `productionMultiplier`, `productionRatePerDay` | Current milk multiplier and units/day. |
| `nextMilkHours`, `nextSemenHours` | Hours until full; 0 when not producing or already full. |
| `milkQuality` | Milk effect/price multiplier from lifetime extracted total. |
| `milkQualityScore`, `milkQualityTier` | Lifetime extracted milk liters and tier 0–4. |
| `semenQuality`, `semenQualityScore`, `semenQualityTier` | Same for semen. |
| `traits` | Low 32 bits of the `OME::Traits` bitmask (58 traits: generic, racial, vampire/werewolf bloodline, the 64-bit addiction/body/pregnancy/social expansion and the Legendary tier). Bits 0-29 match the original set; 30 Milkbound, 31 Craving, 32 Steady, 33 Pear-Shaped, 34 Hourglass, 35 Soft-Bellied, 36 Amazonian, 37 Milky, 38 Fertile, 39 Brood, 40 Silver Tongue, 41 Haggler, 42 Renowned, 43 Discreet, 44 Tease, 45 Resilient, 46 Freeflow, 47 Enduring, 48 Lacadict, 49 Clean, 50 Taskmaster, 51 Notorious. High half: 52 Alpha, 53 Milk Goddess, 54 Void-Touched, 55 World-Mother, 56 Fate-Breaker, 57 Seed Sovereign. |
| `traitsHigh` | Bits 32–63 of the same mask. Full mask = `traits + traitsHigh * 2^32`. Appended after the version-2 fields; old callers still receive the low half. |

Flags: `HAS_STATE`, `IS_MILKMAID`, `IS_MILK_SOURCE`, `IS_PREGNANT`, `IS_MALE`,
`IS_FUTA`, `MILK_READY`, `SEMEN_READY`, `HAS_DENSE_JAR`, `HAS_JAR`.

### Resolution example

```cpp
using GetApiVersion_t = unsigned int (*)();
using ExtractMilk_t   = double (*)(RE::Actor*, double, const char*);
using GetAddiction_t  = double (*)(RE::Actor*);

auto* module = GetModuleHandleA("OMilkEconomy.dll");
auto getVersion = reinterpret_cast<GetApiVersion_t>(
    GetProcAddress(module, "OME_GetApiVersion"));
auto extractMilk = reinterpret_cast<ExtractMilk_t>(
    GetProcAddress(module, "OME_ExtractMilk"));
auto getAddiction = reinterpret_cast<GetAddiction_t>(
    GetProcAddress(module, "OME_GetMilkAddiction"));

if (getVersion && getVersion() >= 1 && extractMilk) {
    const double got = extractMilk(actor, 100.0, "machine");
}
```

The full header declares every function and the `OME_Fluid` enum.

## Papyrus surface

`OMilkEconomyNative` exposes the same contract to script addons:

```papyrus
Float Function ExtractMilk(Actor akSource, Float afUnits, String asCause) Global Native
Float Function ExtractSemen(Actor akSource, Float afUnits, String asCause) Global Native
Bool  Function IsWearingExtractionArmor(Actor akActor, Int aiFluid) Global Native
Bool  Function HasExtractionKeyword(ObjectReference akRef, Int aiFluid) Global Native
Float Function ExtractFromArmor(Actor akSource, Float afUnits, Int aiFluid, String asCause) Global Native
Bool  Function AddDose(Actor akTarget, Actor akDrinker, Float units, String cause) Global Native
Bool  Function IsMilkMaid(Actor akActor) Global Native
Bool  Function IsMilkSource(Actor akActor) Global Native
Float Function GetFullnessUnits(Actor akActor) Global Native
Float Function GetSemenUnits(Actor akActor) Global Native
Float Function GetMilkCapacityUnits(Actor akActor) Global Native
Float Function GetSemenCapacityUnits(Actor akActor) Global Native
Float Function GetMilkAddiction(Actor akActor) Global Native
Bool  Function SetMilkAddiction(Actor akActor, Float afPercent) Global Native
Float Function GetProductionMultiplier(Actor akActor) Global Native
Float Function GetProductionRatePerDay(Actor akActor) Global Native
Bool  Function ForceMilkMaid(Actor akActor) Global Native
Float[] Function GetMilkMaidInfo(Actor akActor) Global Native
Float Function GetNextMilkingTime(Actor akActor) Global Native
Float Function GetMilkQuality(Actor akActor) Global Native
Float Function GetSemenQuality(Actor akActor) Global Native
Int   Function GetMilkQualityTier(Actor akActor) Global Native
Int   Function GetSemenQualityTier(Actor akActor) Global Native
Float Function GetMilkQualityScore(Actor akActor) Global Native
Float Function GetSemenQualityScore(Actor akActor) Global Native
String Function GetMilkQualityLabel(Actor akActor) Global Native
String Function GetSemenQualityLabel(Actor akActor) Global Native
String Function GetMilkQualityComment(Actor akActor) Global Native
String Function GetSemenQualityComment(Actor akActor) Global Native
Bool  Function IsMilkReady(Actor akActor) Global Native
Bool  Function IsSemenReady(Actor akActor) Global Native
Bool  Function HasDenseJar(Actor akActor) Global Native
Bool  Function HasJar(Actor akActor) Global Native
Bool  Function AcceptMilkOffer(Actor akSource, Float afUnits) Global Native
Bool  Function AcceptSemenOffer(Actor akSource, Float afUnits) Global Native
Bool  Function AcceptFluidOffer(Actor akSource, Float afUnits, Int aiFluid) Global Native
Bool  Function ShowMilkStatus(Actor akSpeaker) Global Native
```

`GetMilkMaidInfo` layout (31 floats): `[hasState, isMilkMaid, isMilkSource,
isPregnant, isMale, isFuta, milkReady, semenReady, hasDenseJar, hasJar,
fullnessUnits, capacityUnits, fullnessPercent, semenUnits, semenCapacityUnits,
semenPercent, milkAddiction, productionMultiplier, productionRatePerDay,
nextMilkHours, nextSemenHours, milkQuality, traitsLow16, milkQualityScore,
milkQualityTier, semenQuality, semenQualityScore, semenQualityTier,
traitsHigh16, traitsWord2, traitsWord3]`. Floats are exact only below 2^24, so
the 64-bit traits mask is split into four words: full mask =
`w0 + w1*2^16 + w2*2^32 + w3*2^48`; the JSON context exposes the full integer
as `traits`. The first 29 entries keep their old indices; new fields are
appended.

`ExtractMilk` returns the units actually drained. Extraction never feeds the
source: there is no consumption window, addiction or conversion. The event is
published once per call.

## Quality

Quality is per actor and derived from the **lifetime extracted total** already
persisted in `ActorState` (`totalProducedUnits` for milk,
`totalSemenProducedUnits` for semen). The default formula is:

```text
liters     = lifetime extracted units / production.unitsPerLiter
multiplier = clamp(quality.baseMultiplier + liters * quality.perLiter,
                   0.1, quality.maxMultiplier)
tier       = VeryLow/Low/Medium/High/Perfect from quality.tierLiters
```

Defaults: `baseMultiplier=0.75`, `perLiter=0.005`, `maxMultiplier=1.5`,
tiers at `5/15/30/50 L`. `quality.affectsPotency` and
`quality.affectsPrice` gate the multiplier. Because jars are single forms,
quality applies where the source actor is known (direct offers, OStim dose,
NPC/private sale prices); a stored jar consumed later keeps the fluid's base
potency unless item variants are added later.

`GetActorContextJson(Actor)` includes `milkQuality`, `milkQualityScore`,
`milkQualityTier`, `milkQualityLabel`, the same `semenQuality*` fields, and
`qualityAffectsPotency/Price` for SkyrimNet/OMind context. It also exposes the
management/deception state used by SkyrimNet interactions:
`milkMaidSource`, `deceivedConversion`, `forcedConversion`,
`honestConversion`, `conversionMethod`, `isDeceived`, `isShocked`, `isManaged`,
`managedLocation`, `managedPendingGold`, `isFollower`, `bestSocialSkill`,
`recruitDc` (75 normal, 50 after deception, 0 when not a Maid),
`managementShare` (the current player sale-share fraction), and `traits` /
`traitNames` / `traitDetails` (the persisted `OME::Traits` bitmask, readable
names and rarity/origin/effect lines; `GetMilkMaidInfo[22]`, `[28]`, `[29]`
and `[30]` expose the four 16-bit words). It also exposes `bloodline` / `race` (detected strings) and the
player tree state `bloodlinePath` (0 mortal, 1 vampire, 2 werewolf),
`bloodlineNodes` (bitmask), `bloodlinePoints`, `bloodlineProgress`,
`bloodlineEarned`, plus the internal `maidLevel` and `seedLevel` used for the
level-based gates and passives. The same JSON exposes `isNight`, `isDay`,
`weatherRain`, `weatherSnow`, `weatherClear`, `weatherCloudy`, `fullMoon`,
`traitConditionalProduction` and `traitConditionalQuality` for condition-aware
addons and QA.

## Readiness factions

The ESP mirrors state into dialogue-condition factions:

| Faction | Applied when |
|---|---|
| `OME_MilkReady` | Milk source with `fullness >= production.readyMilkPercent` (default 50%). |
| `OME_SemenReady` | Futa/male actor with `semen >= production.readySemenPercent` (default 50%). |
| `OME_HasJar` | Actor carries at least one OME jar. |
| `OME_HasDenseJar` | Actor carries at least one Dense OME jar. |

`Factions::SyncActor` refreshes them on cell load/activation; readiness is also
refreshed after production ticks, extraction, dosing and container changes.
The `Milk` dialogue branch uses them so only applicable suboptions appear.

## Semen offers and sales

- `Offer semen` is a branch child gated by `OME_SemenReady`.
- `dialogue.npcOfferPlayerSemenEnabled` (default true),
  `npcOfferPlayerSemenMinFullnessPercent` (50) and
  `npcOfferPlayerSemenUnits` (50) control the periodic NPC -> player offer.
- `economy.npcSemenSaleThresholdPercent` (75),
  `npcSemenSaleFractionOfFullness` (0.5) and `npcSemenSaleCooldownHours` (6)
  control background futa/male NPC sales.
- Sales use the correct jar: `Semen` (index 11) for male/non-futa and
  `FutanariSemen` (index 13) for futa; `OME_MilkSold.fluid` reports the fluid.

## Events

Existing ModCallback events (listen with the SKSE ModCallbackEvent source):

- `OME_MilkDose`
- `OME_MilkSold`
- `OME_MilkExtracted`
- `OME_SemenExtracted`
- `OME_Converted`
- `OME_AddictionChanged`
- `OME_MilkOffer`
- `OME_MilkRefused`
- `OME_MilkMaidAssigned`

`OME_MilkOffer` carries the source actor, `units`, `fluid`, `compelled` and
`autoAccepted` (the NPC -> player message-box offer path).

`OME_MilkRefused` carries the source actor, `units`, `fluid` and `cause`
(`declined`, `empty`).

`OME_MilkMaidAssigned` carries the actor, `cause` (`roll`, `rule`,
`conversion`, `force`) and `source` (`ActorState::milkMaidSource`).

`OME_MilkExtracted` carries:

- `actor` — source drained
- `reason` — localized description
- `cause` — addon string (`"machine"`, `"armor"`, ...)
- `unitsRequested`, `unitsExtracted`
- `threadId` (0 for addon calls) and `gameTimestamp`

`OME_SemenExtracted` carries the same fields for the semen reserve.

### Keyword extraction (armor/machine)

The plugin ships two keywords: `OME_ExtractionMilkKeyword` and
`OME_ExtractionSemenKeyword`. Attach one to an armor form (worn by the actor)
or to a machine reference. `extraction.milkKeywords` and
`extraction.semenKeywords` in `settings.json` accept custom EditorIDs, so a
third-party armor/machine can use its own keyword without editing the plugin.

Explicit mode: the armor/machine calls `OME_ExtractMilk` / `OME_ExtractSemen`
(or `ExtractFromArmor` for the keyword gate) whenever it wants to drain.
Automatic mode: enable `extraction.armorAutoEnabled`; OME then checks worn
keyword armor on each production tick, waits `armorIntervalHours` per actor,
and extracts `armorUnitsPerTick` units. Auto mode is off by default so a mod
that wants its own pacing keeps full control.

`GetActorContextJson(Actor)` on the Papyrus bridge returns extended JSON for
event consumers that need more state.

## Units and state

- `1 L = 100 units` by default (`production.unitsPerLiter`).
- Fullness is capped by current capacity; extraction never goes negative.
- Extracted units count toward `totalProducedUnits`, driving capacity and
  permanent morph growth. Pregnant non-Milk-Maids are temporary producers and
  do not grow permanent capacity.
- `state.json` is written by OME; addons must not write it.
- Prefer the read-only queries over parsing `state.json`.
