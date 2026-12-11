// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Config.h"
#include "OME/Fluid.h"
#include "OME/State.h"

#include <cstdint>
#include <optional>
#include <string>

namespace OME::Engine
{
    // Plain data captured on the main thread. No RE::* pointer ever reaches a
    // worker: pregnancy/integration flags are resolved by the caller (8.120).
    struct Context
    {
        double gameTime{ 0.0 };
        double deltaHours{ 0.0 };
        bool   isPregnant{ false };
        bool   isMale{ false };
        bool   isFuta{ false };
        bool   hasPregnancyMod{ false };
        // Fractional bonus from external retention systems (Fill Her Up).
        double externalProductionBonus{ 0.0 };
    };

    struct AdvanceResult
    {
        double capacityUnits{ 0.0 };
        double previousFullness{ 0.0 };
        double newFullness{ 0.0 };
        double producedUnits{ 0.0 };
        double speedPenalty{ 0.0 };
        double multiplier{ 1.0 };
        double conversionBonus{ 0.0 };
        bool   canProduce{ false };
        bool   stoppedAtFull{ false };
        std::optional<int> milestone;
    };

    // Result of one inbound dose. Everything needed by the main-thread boundary
    // to publish events/HUD is returned as plain data; the engine never resolves
    // an actor or sends a SKSE event itself.
    struct DoseResult
    {
        Fluid  fluid{ Fluid::Milk };
        double units{ 0.0 };
        double potency{ 1.0 };
        double previousAddiction{ 0.0 };
        double newAddiction{ 0.0 };
        double addictionDelta{ 0.0 };
        double previousFullness{ 0.0 };
        double newFullness{ 0.0 };
        bool   windowReset{ false };
        bool   isMilkMaid{ false };
        bool   converted{ false };
        std::string cause;  // "consumo" when converted
        std::optional<int> milestone;
    };

    // True only for a real gestation with a single active pregnancy source.
    [[nodiscard]] bool IsPregnancyActive(const State::ActorState& a_state, const Context& a_context);

    // Capacity actually available to this actor. A pregnant non-Milk-Maid is a
    // temporary, reduced-capacity producer: no permanent capacity growth.
    [[nodiscard]] double EffectiveCapacity(const State::ActorState& a_state, const Context& a_context);
    // Lightweight HUD overloads: no ActorState/strings copy.
    [[nodiscard]] double EffectiveCapacity(const State::HudInfo& a_state,
        const Context& a_context);
    [[nodiscard]] double ConversionProgress(const State::HudInfo& a_state,
        const Context& a_context, double a_now);

    // Pure formulas. All read Config::Get() only; they touch no game state and
    // can be called from any thread.
    [[nodiscard]] double CapacityUnits(double a_totalProducedUnits);
    // Futa/male semen reserve: starts at semenBaseCapacityUnits (1 L) and
    // grows with lifetime semen produced, like the milk capacity.
    [[nodiscard]] double SemenCapacityUnits(double a_totalSemenProducedUnits);
    [[nodiscard]] double ConversionBonus(const State::ActorState& a_state, const Context& a_context);
    // a_reduction is 0.0-1.0 from the Overflow capstone; 1.0 ignores slowdown.
    [[nodiscard]] double SpeedPenalty(double a_fullnessUnits,
        double a_capacityUnits, double a_reduction = 0.0);
    [[nodiscard]] double ProductionMultiplier(const State::ActorState& a_state, const Context& a_context);
    // Milk-production boosts (addiction, lactacid, pregnancy) also apply to
    // the semen reserve, plus any external retention bonus.
    [[nodiscard]] double SemenMultiplier(const State::ActorState& a_state, const Context& a_context);
    [[nodiscard]] int    ConsumptionThresholdPercent(const Context& a_context);
    [[nodiscard]] double MilkWeightKg(double a_fullnessUnits);
    [[nodiscard]] int    SaleGold(double a_liters, const FluidSetting& a_fluid);

    // Hours until the milk/semen reserve reaches capacity at the current
    // multiplier. Returns 0 when the actor cannot produce or is already full.
    [[nodiscard]] double HoursUntilMilkFull(const State::ActorState& a_state,
        const Context& a_context);
    [[nodiscard]] double HoursUntilSemenFull(const State::ActorState& a_state,
        const Context& a_context);

    // Computes one production step without mutating anything.
    [[nodiscard]] AdvanceResult Advance(const State::ActorState& a_state, const Context& a_context);

    // Futa/male semen production step (no pregnancy/slowdown coupling).
    [[nodiscard]] AdvanceResult AdvanceSemen(const State::ActorState& a_state, const Context& a_context);

    // Applies Advance() through State::Mutate (atomic dirty marking). A crossed
    // milestone raises a localized HUD notification via the F5 queue.
    AdvanceResult ApplyAdvance(std::uint32_t a_actorID, const Context& a_context);
    AdvanceResult ApplyAdvanceSemen(std::uint32_t a_actorID, const Context& a_context);

    // One lock-held production step: milk, optional semen, and consumption
    // conversion are computed on the live state, so the driver needs neither a
    // full snapshot copy nor a second State::Mutate. HUD/events stay in Driver.
    struct TickResult
    {
        AdvanceResult milk;
        AdvanceResult semen;
        bool          semenAdvanced{ false };
        bool          converted{ false };
        bool          isMilkMaid{ false };
        std::string   cause;
        // Compact post-tick values for morph/HUD consumers; avoids a second
        // State::Find copy after the mutation.
        double        fullnessUnits{ 0.0 };
        double        totalProducedUnits{ 0.0 };
        double        semenUnits{ 0.0 };
        double        totalSemenProducedUnits{ 0.0 };
    };
    [[nodiscard]] TickResult ApplyTick(std::uint32_t a_actorID, const Context& a_context,
        double a_now, bool a_includeSemen);

    // Extraction / consumption: reduces fullness 1:1, adds the extracted units
    // to totalProducedUnits (the only place the limit grows, P249/P305).
    void   Extract(std::uint32_t a_actorID, double a_units);
    double ExtractSemen(std::uint32_t a_actorID, double a_units);

    // True when the consumption window reaches the (possibly halved) threshold.
    // a_now is explicit so a stale Context::gameTime can never keep a window open.
    [[nodiscard]] bool ShouldConvert(const State::ActorState& a_state, const Context& a_context, double a_now);

    // 0-100 progress towards the conversion threshold, respecting the active
    // consumption window and the pregnancy threshold. 0 for permanent Maids.
    [[nodiscard]] double ConversionProgress(const State::ActorState& a_state,
        const Context& a_context, double a_now);

    // Marks an actor as Milk Maid and clears the consumption window. Used by the
    // production-driven conversion in the tick driver.
    bool Convert(std::uint32_t a_actorID, double a_now);

    // Pure inbound dose: one atomic State::Mutate handles window reset, consumed
    // units, addiction, the Lactacid boost and conversion. The caller (Driver)
    // captures game time and publishes the returned events/HUD on the main thread.
    [[nodiscard]] DoseResult ApplyDose(std::uint32_t a_actorID, double a_units,
        Fluid a_fluid, double a_now, const Context& a_context,
        double a_qualityMultiplier = 1.0);
}
