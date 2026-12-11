// SPDX-License-Identifier: GPL-3.0-or-later
// OMilkEconomy C addon API - ABI v2.
//
// Resolve these exports at runtime (GetModuleHandleA("OMilkEconomy.dll") +
// GetProcAddress); there is intentionally no link-time dependency. Calls must
// happen on the main thread. See docs/ADDON_API.md for the full contract.
#pragma once

#include <cstdint>

namespace RE
{
    class Actor;
    class TESObjectREFR;
}

// Snapshot returned by OME_GetMilkMaidInfo. The caller must set structSize to
// sizeof(OME_MilkMaidInfo); a zero structSize is treated as the current size.
// Additive fields are appended and gated by structSize/version. `traits` holds
// bits 0-31; `traitsHigh` (appended after the version-2 fields) holds 32-63.
struct OME_MilkMaidInfo
{
    std::uint32_t structSize;  // in: sizeof(OME_MilkMaidInfo)
    std::uint32_t version;     // out: 2 for this layout
    std::uint32_t flags;       // OME_MILKMAID_FLAG_*
    std::uint32_t traits;      // Traits bits 0-31 (low half)
    double fullnessUnits;
    double capacityUnits;
    double fullnessPercent;     // 0-100
    double semenUnits;
    double semenCapacityUnits;
    double semenPercent;        // 0-100
    double milkAddiction;       // 0-100
    double productionMultiplier;
    double productionRatePerDay;
    double nextMilkHours;       // hours until full, 0 if not producing/full
    double nextSemenHours;      // hours until full, 0 if not producing/full
    double milkQuality;         // effect/price multiplier
    double milkQualityScore;    // lifetime extracted liters
    std::uint32_t milkQualityTier;   // 0 VeryLow .. 4 Perfect
    double semenQuality;
    double semenQualityScore;
    std::uint32_t semenQualityTier;
    // Appended in v2 without changing the version: traits bits 32-63. Addons
    // compiled against the older layout simply receive the low 32 bits.
    std::uint32_t traitsHigh;
};

#define OME_MILKMAID_FLAG_HAS_STATE      (1u << 0)
#define OME_MILKMAID_FLAG_IS_MILKMAID    (1u << 1)
#define OME_MILKMAID_FLAG_IS_MILK_SOURCE (1u << 2)
#define OME_MILKMAID_FLAG_IS_PREGNANT    (1u << 3)
#define OME_MILKMAID_FLAG_IS_MALE        (1u << 4)
#define OME_MILKMAID_FLAG_IS_FUTA        (1u << 5)
#define OME_MILKMAID_FLAG_MILK_READY     (1u << 6)
#define OME_MILKMAID_FLAG_SEMEN_READY    (1u << 7)
#define OME_MILKMAID_FLAG_HAS_DENSE_JAR  (1u << 8)
#define OME_MILKMAID_FLAG_HAS_JAR        (1u << 9)

// Consumers keep this empty. The plugin defines it as __declspec(dllexport)
// before including this header so the declarations match its definitions.
#ifndef OME_API
#define OME_API
#endif

extern "C"
{
    enum OME_Fluid : int
    {
        OME_Fluid_Milk = 0,
        OME_Fluid_Dense = 1,
        OME_Fluid_FutanariMilk = 2,
        OME_Fluid_FutanariSemen = 3,
        OME_Fluid_Semen = 4
    };

    // Returns 2 for this header. Additive exports do not change the version;
    // breaking signature/semantic changes do.
    OME_API unsigned int OME_GetApiVersion();

    // Drains at most the source's current fullness. Returns units extracted.
    OME_API double OME_ExtractMilk(RE::Actor* source, double units, const char* cause);

    // Futa/male equivalent; drains the semen reserve and credits lifetime
    // semen. Returns units extracted.
    OME_API double OME_ExtractSemen(RE::Actor* source, double units, const char* cause);

    // Keyword detection/helpers for armor and machine addons. fluid follows
    // OME_Fluid; milk/dense/futa milk test milk, semen/futa semen test semen.
    // Keywords are matched by EditorID from extraction.milkKeywords and
    // extraction.semenKeywords (defaults ship with the plugin).
    OME_API bool   OME_IsWearingExtractionArmor(RE::Actor* actor, int fluid);
    OME_API bool   OME_HasExtractionKeyword(RE::TESObjectREFR* ref, int fluid);
    // Keyword-gated extraction: returns 0 when the actor is not wearing the
    // matching extractor armor. OME_ExtractMilk/Semen remain unconditional.
    OME_API double OME_ExtractFromArmor(
        RE::Actor* source, double units, int fluid, const char* cause);

    // Applies a dose to the drinker. The fluid follows OME_Fluid. Returns true
    // when the dose converted the drinker into a Milk Maid.
    OME_API bool OME_AddDose(RE::Actor* drinker, double units, int fluid);

    // Forces a permanent Milk Maid conversion. Returns false when invalid.
    OME_API bool OME_ForceMilkMaid(RE::Actor* actor, const char* cause);

    // Read-only state. Unknown actors return false/0.
    OME_API bool   OME_IsMilkMaid(RE::Actor* actor);
    OME_API bool   OME_IsMilkSource(RE::Actor* actor);
    OME_API double OME_GetFullnessUnits(RE::Actor* actor);
    OME_API double OME_GetSemenUnits(RE::Actor* actor);
    OME_API double OME_GetCapacityUnits(RE::Actor* actor);
    OME_API double OME_GetSemenCapacityUnits(RE::Actor* actor);
    // 0-100 scale.
    OME_API double OME_GetMilkAddiction(RE::Actor* actor);
    OME_API double OME_GetProductionMultiplier(RE::Actor* actor);
    OME_API double OME_GetProductionRatePerDay(RE::Actor* actor);

    // Full snapshot for UI/condition addons. Returns false for a null actor or
    // an incompatible structSize. Also available as the Papyrus array native
    // GetMilkMaidInfo(Actor); see docs/ADDON_API.md for the field order.
    OME_API bool   OME_GetMilkMaidInfo(RE::Actor* actor, OME_MilkMaidInfo* out);
    OME_API double OME_GetNextMilkingTime(RE::Actor* actor);  // hours until milk full
    OME_API double OME_GetMilkQuality(RE::Actor* actor);      // effect/price multiplier
    OME_API int    OME_GetMilkQualityTier(RE::Actor* actor);  // 0..4
    OME_API double OME_GetMilkQualityScore(RE::Actor* actor); // lifetime extracted L
    OME_API double OME_GetSemenQuality(RE::Actor* actor);     // effect/price multiplier
    OME_API int    OME_GetSemenQualityTier(RE::Actor* actor); // 0..4
    OME_API double OME_GetSemenQualityScore(RE::Actor* actor);// lifetime extracted L
    OME_API bool   OME_IsMilkReady(RE::Actor* actor);
    OME_API bool   OME_IsSemenReady(RE::Actor* actor);
    OME_API bool   OME_HasDenseJar(RE::Actor* actor);
    OME_API bool   OME_HasJar(RE::Actor* actor);

    // Sets the 0-100 addiction value. Returns true when the actor is valid.
    OME_API bool OME_SetMilkAddiction(RE::Actor* actor, double percent);

    // Player offer/compulsion. AcceptMilkOffer with units <= 0 uses the
    // configured offer dose.
    OME_API bool OME_IsPlayerMilkCompelled();
    OME_API bool OME_TryPlayerCompelledMilk(RE::Actor* source);
    OME_API bool OME_AcceptMilkOffer(RE::Actor* source, double units);
    OME_API bool OME_AcceptSemenOffer(RE::Actor* source, double units);
    OME_API bool OME_AcceptFluidOffer(RE::Actor* source, double units, int fluid);
}
