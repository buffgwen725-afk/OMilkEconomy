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
        bool   hasPregnancyMod{ false };
        bool   pregnancyConflict{ false };
    };

    struct AdvanceResult
    {
        double capacityUnits{ 0.0 };
        double previousFullness{ 0.0 };
        double newFullness{ 0.0 };
        double producedUnits{ 0.0 };
        double speedPenalty{ 0.0 };
        double multiplier{ 1.0 };
        double addictionBonus{ 0.0 };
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
        bool   lactacidBoostApplied{ false };
        bool   windowReset{ false };
        bool   isMilkMaid{ false };
        bool   converted{ false };
        std::string cause;  // "lactacid" or "consumo" when converted
        std::optional<int> milestone;
    };

    // Pure formulas. All read Config::Get() only; they touch no game state and
    // can be called from any thread.
    [[nodiscard]] double CapacityUnits(double a_totalProducedUnits);
    [[nodiscard]] double AddictionBonus(double a_addictionLevel);
    [[nodiscard]] double SpeedPenalty(double a_fullnessUnits, double a_capacityUnits);
    [[nodiscard]] double ProductionMultiplier(const State::ActorState& a_state, const Context& a_context);
    [[nodiscard]] int    ConsumptionThresholdPercent(const Context& a_context);
    [[nodiscard]] double MilkWeightKg(double a_fullnessUnits);
    [[nodiscard]] int    SaleGold(double a_liters, const FluidSetting& a_fluid);

    // Computes one production step without mutating anything.
    [[nodiscard]] AdvanceResult Advance(const State::ActorState& a_state, const Context& a_context);

    // Applies Advance() through State::Mutate (atomic dirty marking). A crossed
    // milestone raises a localized HUD notification via the F5 queue.
    AdvanceResult ApplyAdvance(const std::string& a_actorKey, const Context& a_context);

    // Extraction / consumption: reduces fullness 1:1, adds the extracted units
    // to totalProducedUnits (the only place the limit grows, P249/P305).
    void Extract(const std::string& a_actorKey, double a_units);

    // True when the consumption window reaches the (possibly halved) threshold.
    // a_now is explicit so a stale Context::gameTime can never keep a window open.
    [[nodiscard]] bool ShouldConvert(const State::ActorState& a_state, const Context& a_context, double a_now);

    // Marks an actor as Milk Maid and clears the consumption window. Used by the
    // production-driven conversion in the tick driver.
    bool Convert(const std::string& a_actorKey, double a_now);

    // Pure inbound dose: one atomic State::Mutate handles window reset, consumed
    // units, addiction, the Lactacid boost and conversion. The caller (Driver)
    // captures game time and publishes the returned events/HUD on the main thread.
    [[nodiscard]] DoseResult ApplyDose(const std::string& a_actorKey, double a_units,
        Fluid a_fluid, double a_now, const Context& a_context);
}
