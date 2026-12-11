// SPDX-License-Identifier: GPL-3.0-or-later
// OMilkEconomy addon API - stable C exports for other SKSE plugins.
//
// Addons resolve these with GetModuleHandleA("OMilkEconomy.dll") +
// GetProcAddress. The public contract lives in docs/OMilkEconomyApi.h and
// docs/ADDON_API.md.
//
// Thread contract: call from the main thread only. SKSEPlugin_Load-time calls
// are NOT supported.

#include "OME/Dialogue.h"
#include "OME/Driver.h"
#include "OME/Engine.h"
#include "OME/Config.h"
#include "OME/Extraction.h"
#include "OME/Factions.h"
#include "OME/Fhu.h"
#include "OME/Fluid.h"
#include "OME/Info.h"
#include "OME/Integrations.h"
#include "OME/Items.h"
#include "OME/Quality.h"
#include "OME/State.h"

#define OME_API __declspec(dllexport)
#include "../docs/OMilkEconomyApi.h"
#undef OME_API

#include <RE/A/Actor.h>
#include <RE/T/TESObjectREFR.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <optional>
#include <string>

namespace
{
    [[nodiscard]] bool isSemenFluid(int a_fluid)
    {
        return a_fluid == OME_Fluid_Semen ||
               a_fluid == OME_Fluid_FutanariSemen;
    }

    [[nodiscard]] bool isKnownFluid(int a_fluid)
    {
        return a_fluid >= OME_Fluid_Milk && a_fluid <= OME_Fluid_Semen;
    }

    [[nodiscard]] OME::Engine::Context engineContext(RE::Actor* a_actor)
    {
        return OME::Info::BuildContext(a_actor);
    }

    [[nodiscard]] std::optional<OME::State::ActorState> actorState(RE::Actor* a_actor)
    {
        return a_actor ? OME::State::Find(a_actor->GetFormID()) : std::nullopt;
    }
}

extern "C"
{
    __declspec(dllexport) unsigned int OME_GetApiVersion()
    {
        return 2;
    }

    // --- extraction / production -----------------------------------------

    __declspec(dllexport) double OME_ExtractMilk(
        RE::Actor* a_source, double a_units, const char* a_cause)
    {
        const auto cause = a_cause ? std::string(a_cause) : std::string{};
        return OME::Driver::ExtractMilk(a_source, a_units, cause, 0);
    }

    __declspec(dllexport) double OME_ExtractSemen(
        RE::Actor* a_source, double a_units, const char* a_cause)
    {
        const auto cause = a_cause ? std::string(a_cause) : std::string{};
        return OME::Driver::ExtractSemen(a_source, a_units, cause, 0);
    }

    __declspec(dllexport) bool OME_IsWearingExtractionArmor(
        RE::Actor* a_actor, int a_fluid)
    {
        return isKnownFluid(a_fluid) &&
               OME::Extraction::IsWearingExtractor(
                   a_actor, isSemenFluid(a_fluid));
    }

    __declspec(dllexport) bool OME_HasExtractionKeyword(
        RE::TESObjectREFR* a_ref, int a_fluid)
    {
        return isKnownFluid(a_fluid) &&
               OME::Extraction::HasExtractionKeyword(
                   a_ref, isSemenFluid(a_fluid));
    }

    __declspec(dllexport) double OME_ExtractFromArmor(
        RE::Actor* a_source, double a_units, int a_fluid, const char* a_cause)
    {
        if (!isKnownFluid(a_fluid)) {
            return 0.0;
        }
        return OME::Extraction::ExtractFromArmor(a_source, a_units,
            isSemenFluid(a_fluid), a_cause);
    }

    __declspec(dllexport) bool OME_AddDose(
        RE::Actor* a_drinker, double a_units, int a_fluid)
    {
        if (!a_drinker || a_units <= 0.0 ||
            a_fluid < static_cast<int>(OME::Fluid::Milk) ||
            a_fluid > static_cast<int>(OME::Fluid::Semen)) {
            return false;
        }
        return OME::Driver::ApplyDose(
            a_drinker, a_units, static_cast<OME::Fluid>(a_fluid), 0);
    }

    __declspec(dllexport) bool OME_ForceMilkMaid(
        RE::Actor* a_actor, const char* a_cause)
    {
        const std::string cause = a_cause ? a_cause : "api";
        return OME::Driver::ForceMilkMaid(a_actor, cause);
    }

    // --- read-only state ---------------------------------------------------

    __declspec(dllexport) bool OME_IsMilkMaid(RE::Actor* a_actor)
    {
        const auto state = actorState(a_actor);
        return state && state->isMilkMaid;
    }

    __declspec(dllexport) bool OME_IsMilkSource(RE::Actor* a_actor)
    {
        return OME::Dialogue::IsMilkSource(a_actor);
    }

    __declspec(dllexport) double OME_GetFullnessUnits(RE::Actor* a_actor)
    {
        const auto state = actorState(a_actor);
        return state ? state->fullnessUnits : 0.0;
    }

    __declspec(dllexport) double OME_GetSemenUnits(RE::Actor* a_actor)
    {
        const auto state = actorState(a_actor);
        return state ? state->semenUnits : 0.0;
    }

    __declspec(dllexport) double OME_GetCapacityUnits(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0;
        }
        const auto state = actorState(a_actor);
        if (!state) {
            return OME::Engine::CapacityUnits(0.0);
        }
        return OME::Engine::EffectiveCapacity(*state, engineContext(a_actor));
    }

    __declspec(dllexport) double OME_GetSemenCapacityUnits(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0;
        }
        const auto state = actorState(a_actor);
        return OME::Engine::SemenCapacityUnits(
            state ? state->totalSemenProducedUnits : 0.0);
    }

    __declspec(dllexport) double OME_GetMilkAddiction(RE::Actor* a_actor)
    {
        const auto state = actorState(a_actor);
        return state ? state->milkAddiction * 100.0 : 0.0;
    }

    __declspec(dllexport) bool OME_SetMilkAddiction(
        RE::Actor* a_actor, double a_percent)
    {
        if (!a_actor) {
            return false;
        }
        const auto value = (std::clamp)(a_percent / 100.0, 0.0, 1.0);
        OME::State::Mutate(a_actor->GetFormID(), [value](OME::State::ActorState& a_state) {
            a_state.milkAddiction = value;
        });
        return true;
    }

    __declspec(dllexport) double OME_GetProductionMultiplier(RE::Actor* a_actor)
    {
        const auto state = actorState(a_actor);
        return state ? OME::Engine::ProductionMultiplier(*state, engineContext(a_actor)) : 0.0;
    }

    __declspec(dllexport) double OME_GetProductionRatePerDay(RE::Actor* a_actor)
    {
        const auto state = actorState(a_actor);
        if (!state) {
            return 0.0;
        }
        const auto context = engineContext(a_actor);
        const auto capacity = OME::Engine::EffectiveCapacity(*state, context);
        const auto& production = OME::Config::Get().production;
        const auto dailyRate = production.rateEqualsCapacity ?
                                   capacity :
                                   static_cast<double>(production.baseCapacityUnits);
        return dailyRate * OME::Engine::ProductionMultiplier(*state, context);
    }

    // --- player offer / compulsion ----------------------------------------

    __declspec(dllexport) bool OME_IsPlayerMilkCompelled()
    {
        return OME::Dialogue::IsPlayerMilkCompelled();
    }

    __declspec(dllexport) bool OME_TryPlayerCompelledMilk(RE::Actor* a_source)
    {
        return OME::Dialogue::TryPlayerCompelledMilk(a_source);
    }

    __declspec(dllexport) bool OME_AcceptMilkOffer(RE::Actor* a_source, double a_units)
    {
        return OME::Dialogue::AcceptMilkOffer(a_source, a_units);
    }

    __declspec(dllexport) bool OME_AcceptSemenOffer(RE::Actor* a_source, double a_units)
    {
        return OME::Dialogue::AcceptSemenOffer(a_source, a_units);
    }

    __declspec(dllexport) bool OME_AcceptFluidOffer(
        RE::Actor* a_source, double a_units, int a_fluid)
    {
        if (a_fluid < static_cast<int>(OME::Fluid::Milk) ||
            a_fluid > static_cast<int>(OME::Fluid::Semen)) {
            return false;
        }
        return OME::Dialogue::AcceptFluidOffer(
            a_source, a_units, static_cast<OME::Fluid>(a_fluid));
    }

    // --- info snapshot / readiness ----------------------------------------

    __declspec(dllexport) bool OME_GetMilkMaidInfo(
        RE::Actor* a_actor, OME_MilkMaidInfo* a_out)
    {
        if (!a_actor || !a_out) {
            return false;
        }

        // Version 1 callers end at milkQuality; version 2 appends the quality
        // score/tier fields. Copy only the caller's structSize bytes so older
        // addons keep working.
        constexpr auto kMinimumSize = offsetof(OME_MilkMaidInfo, milkQualityScore);
        const auto requested = a_out->structSize == 0 ?
                                   sizeof(OME_MilkMaidInfo) :
                                   a_out->structSize;
        if (requested < kMinimumSize) {
            return false;
        }

        const auto info = OME::Info::Build(a_actor);
        OME_MilkMaidInfo out{};
        out.structSize = requested;
        out.version = 2;
        if (info.hasState) {
            out.flags |= OME_MILKMAID_FLAG_HAS_STATE;
        }
        if (info.isMilkMaid) {
            out.flags |= OME_MILKMAID_FLAG_IS_MILKMAID;
        }
        if (info.isMilkSource) {
            out.flags |= OME_MILKMAID_FLAG_IS_MILK_SOURCE;
        }
        if (info.isPregnant) {
            out.flags |= OME_MILKMAID_FLAG_IS_PREGNANT;
        }
        if (info.isMale) {
            out.flags |= OME_MILKMAID_FLAG_IS_MALE;
        }
        if (info.isFuta) {
            out.flags |= OME_MILKMAID_FLAG_IS_FUTA;
        }
        if (info.milkReady) {
            out.flags |= OME_MILKMAID_FLAG_MILK_READY;
        }
        if (info.semenReady) {
            out.flags |= OME_MILKMAID_FLAG_SEMEN_READY;
        }
        if (info.hasDenseJar) {
            out.flags |= OME_MILKMAID_FLAG_HAS_DENSE_JAR;
        }
        if (info.hasJar) {
            out.flags |= OME_MILKMAID_FLAG_HAS_JAR;
        }
        out.traits = static_cast<std::uint32_t>(info.traits);
        out.fullnessUnits = info.fullnessUnits;
        out.capacityUnits = info.capacityUnits;
        out.fullnessPercent = info.fullnessPercent;
        out.semenUnits = info.semenUnits;
        out.semenCapacityUnits = info.semenCapacityUnits;
        out.semenPercent = info.semenPercent;
        out.milkAddiction = info.milkAddiction;
        out.productionMultiplier = info.productionMultiplier;
        out.productionRatePerDay = info.productionRatePerDay;
        out.nextMilkHours = info.nextMilkHours;
        out.nextSemenHours = info.nextSemenHours;
        out.milkQuality = info.milkQuality;
        out.milkQualityScore = info.milkQualityScore;
        out.milkQualityTier = info.milkQualityTier;
        out.semenQuality = info.semenQuality;
        out.semenQualityScore = info.semenQualityScore;
        out.semenQualityTier = info.semenQualityTier;
        out.traitsHigh = static_cast<std::uint32_t>(info.traits >> 32);

        std::memcpy(a_out, &out,
            (std::min)(static_cast<std::size_t>(requested), sizeof(OME_MilkMaidInfo)));
        return true;
    }

    __declspec(dllexport) double OME_GetNextMilkingTime(RE::Actor* a_actor)
    {
        return OME::Info::NextMilkingTimeHours(a_actor);
    }

    __declspec(dllexport) double OME_GetMilkQuality(RE::Actor* a_actor)
    {
        return OME::Info::MilkQuality(a_actor);
    }

    __declspec(dllexport) int OME_GetMilkQualityTier(RE::Actor* a_actor)
    {
        return static_cast<int>(OME::Quality::TierIndex(
            OME::Quality::ForActor(a_actor, OME::Fluid::Milk).tier));
    }

    __declspec(dllexport) double OME_GetMilkQualityScore(RE::Actor* a_actor)
    {
        return OME::Quality::ForActor(a_actor, OME::Fluid::Milk).liters;
    }

    __declspec(dllexport) double OME_GetSemenQuality(RE::Actor* a_actor)
    {
        return OME::Info::SemenQuality(a_actor);
    }

    __declspec(dllexport) int OME_GetSemenQualityTier(RE::Actor* a_actor)
    {
        return static_cast<int>(OME::Quality::TierIndex(
            OME::Quality::ForActor(a_actor, OME::Fluid::Semen).tier));
    }

    __declspec(dllexport) double OME_GetSemenQualityScore(RE::Actor* a_actor)
    {
        return OME::Quality::ForActor(a_actor, OME::Fluid::Semen).liters;
    }

    __declspec(dllexport) bool OME_IsMilkReady(RE::Actor* a_actor)
    {
        return OME::Info::IsMilkReady(a_actor);
    }

    __declspec(dllexport) bool OME_IsSemenReady(RE::Actor* a_actor)
    {
        return OME::Info::IsSemenReady(a_actor);
    }

    __declspec(dllexport) bool OME_HasDenseJar(RE::Actor* a_actor)
    {
        return OME::Items::HasDenseJar(a_actor);
    }

    __declspec(dllexport) bool OME_HasJar(RE::Actor* a_actor)
    {
        return OME::Items::HasJar(a_actor);
    }
}
