// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Engine.h"

#include "OME/Notifications.h"

#include <algorithm>
#include <cmath>

namespace
{
    [[nodiscard]] double clamp01(double a_value)
    {
        return (std::clamp)(a_value, 0.0, 1.0);
    }

    [[nodiscard]] int crossedMilestone(double a_previousRatio, double a_newRatio)
    {
        auto crossed = 0;
        for (const auto milestone : OME::Config::Get().production.noticeMilestonesPercent) {
            const auto threshold = static_cast<double>(milestone) / 100.0;
            if (a_previousRatio < threshold && a_newRatio >= threshold) {
                crossed = milestone;  // milestones are ascending: report the last one crossed
            }
        }
        return crossed;
    }

    [[nodiscard]] double potencyFor(OME::Fluid a_fluid)
    {
        for (const auto& fluid : OME::Config::Get().economy.fluids) {
            if (fluid.id == static_cast<int>(a_fluid)) {
                return fluid.potency;
            }
        }
        return 1.0;
    }

    void markConverted(OME::State::ActorState& a_state)
    {
        a_state.isMilkMaid = true;
        a_state.consumptionUnits = 0.0;
        a_state.consumptionWindowStart = 0.0;
    }
}

namespace OME::Engine
{
    double CapacityUnits(double a_totalProducedUnits)
    {
        const auto& production = Config::Get().production;
        const auto liters = a_totalProducedUnits / static_cast<double>(production.unitsPerLiter);
        return static_cast<double>(production.baseCapacityUnits) +
               liters * static_cast<double>(production.limitGainUnitsPerLiterProduced);
    }

    double AddictionBonus(double a_addictionLevel)
    {
        const auto& economy = Config::Get().economy;
        const auto base = economy.addictionBonusBasePercent / 100.0;
        if (!economy.addictionBonusLinear) {
            return a_addictionLevel >= 1.0 ? base : 0.0;
        }
        return base * clamp01(a_addictionLevel);
    }

    double SpeedPenalty(double a_fullnessUnits, double a_capacityUnits)
    {
        const auto& production = Config::Get().production;
        if (a_capacityUnits <= 0.0) {
            return 0.0;
        }

        const auto ratio = a_fullnessUnits / a_capacityUnits;
        const auto start = static_cast<double>(production.slowdownStartPercent) / 100.0;
        if (ratio <= start) {
            return 0.0;
        }

        const auto excessPercent = (ratio - start) * 100.0;
        const auto penaltyPercent = excessPercent * static_cast<double>(production.slowdownPercentPerExtraPercent);
        return (std::min)(penaltyPercent, static_cast<double>(production.slowdownCapPercent)) / 100.0;
    }

    double ProductionMultiplier(const State::ActorState& a_state, const Context& a_context)
    {
        const auto& production = Config::Get().production;
        const auto& economy = Config::Get().economy;

        if (!a_state.isMilkMaid && !a_context.isPregnant) {
            return 0.0;  // only Milk Maids and integrated pregnant NPCs produce
        }

        auto multiplier = 1.0 + AddictionBonus(a_state.milkAddiction);

        if (a_state.lactacidBoostUntil > a_context.gameTime) {
            multiplier *= economy.lactacidBoostMultiplier;
        }

        // P201/P256/P257: pregnancy effects are individual. They require a real
        // gestation AND a single active pregnancy mod. A pregnant Milk Maid gets
        // +50%; a pregnant non-Milk-Maid produces only 50% and never receives the
        // +50% bonus (8.61 and the numeric check in 8.125). A non-pregnant actor
        // stays at x1.0 even when FMR/OMania is installed.
        const bool pregnancyActive = a_context.isPregnant &&
                                     a_context.hasPregnancyMod &&
                                     !a_context.pregnancyConflict;
        if (pregnancyActive) {
            multiplier *= a_state.isMilkMaid ?
                              production.pregnancyProductionBonusMultiplier :
                              production.pregnancyProductionMultiplier;
        }

        multiplier *= (1.0 - SpeedPenalty(a_state.fullnessUnits, CapacityUnits(a_state.totalProducedUnits)));
        return (std::max)(0.0, multiplier);
    }

    int ConsumptionThresholdPercent(const Context& a_context)
    {
        const auto threshold = Config::Get().production.consumptionThresholdPercent;
        // P160/P163/P256: the halved threshold belongs to the pregnant actor,
        // not to everyone in a save where FMR/OMania happens to be installed.
        if (a_context.isPregnant && a_context.hasPregnancyMod && !a_context.pregnancyConflict) {
            return Config::Get().production.pregnancyConsumptionThresholdPercent;
        }
        return threshold;
    }

    double MilkWeightKg(double a_fullnessUnits)
    {
        const auto& production = Config::Get().production;
        return (a_fullnessUnits / static_cast<double>(production.unitsPerLiter)) *
               static_cast<double>(production.weightKgPerLiter);
    }

    int SaleGold(double a_liters, const FluidSetting& a_fluid)
    {
        return static_cast<int>(std::floor(a_liters * static_cast<double>(a_fluid.pricePerLiter)));
    }

    AdvanceResult Advance(const State::ActorState& a_state, const Context& a_context)
    {
        AdvanceResult result;
        result.capacityUnits = CapacityUnits(a_state.totalProducedUnits);
        result.previousFullness = a_state.fullnessUnits;
        result.newFullness = a_state.fullnessUnits;
        result.addictionBonus = AddictionBonus(a_state.milkAddiction);

        result.canProduce = a_state.isMilkMaid || a_context.isPregnant;
        result.multiplier = ProductionMultiplier(a_state, a_context);

        if (!result.canProduce || result.multiplier <= 0.0 || a_context.deltaHours <= 0.0) {
            return result;
        }

        const auto& production = Config::Get().production;
        const auto dailyRate = production.rateEqualsCapacity ?
                                   result.capacityUnits :
                                   static_cast<double>(production.baseCapacityUnits);

        result.producedUnits = dailyRate *
                               (a_context.deltaHours / 24.0) *
                               result.multiplier;

        if (a_state.fullnessUnits >= result.capacityUnits) {
            result.stoppedAtFull = true;
            result.producedUnits = 0.0;  // P249: no independent "excess" threshold
            return result;
        }

        result.newFullness = (std::min)(result.capacityUnits, a_state.fullnessUnits + result.producedUnits);
        result.producedUnits = result.newFullness - a_state.fullnessUnits;

        const auto previousRatio = a_state.fullnessUnits / result.capacityUnits;
        const auto newRatio = result.newFullness / result.capacityUnits;
        if (const auto milestone = crossedMilestone(previousRatio, newRatio); milestone != 0) {
            result.milestone = milestone;
        }
        return result;
    }

    AdvanceResult ApplyAdvance(const std::string& a_actorKey, const Context& a_context)
    {
        State::ActorState snapshot;
        if (const auto found = State::Find(a_actorKey); found) {
            snapshot = *found;
        }

        const auto result = Advance(snapshot, a_context);
        if (result.producedUnits > 0.0 || result.stoppedAtFull) {
            State::Mutate(a_actorKey, [&](State::ActorState& state) {
                state.fullnessUnits = result.newFullness;
            });
        }

        if (result.milestone) {
            Notifications::QueueLocalized(
                Notifications::Level::Info,
                "production.milestone",
                std::to_string(*result.milestone),
                false);  // one HUD message per actor/milestone, not once per process
        }
        return result;
    }

    void Extract(const std::string& a_actorKey, double a_units)
    {
        if (a_units <= 0.0) {
            return;
        }
        State::Mutate(a_actorKey, [&](State::ActorState& state) {
            const auto taken = (std::min)(a_units, state.fullnessUnits);
            state.fullnessUnits -= taken;
            state.totalProducedUnits += taken;
        });
    }

    bool ShouldConvert(const State::ActorState& a_state, const Context& a_context, double a_now)
    {
        if (a_state.isMilkMaid) {
            return false;
        }
        const auto capacity = CapacityUnits(a_state.totalProducedUnits);
        if (capacity <= 0.0) {
            return false;
        }
        const auto threshold = static_cast<double>(ConsumptionThresholdPercent(a_context)) / 100.0;
        const auto start = a_state.consumptionWindowStart;
        return a_state.consumptionUnits >= capacity * threshold &&
               start > 0.0 &&
               a_now >= start &&
               a_now - start <= static_cast<double>(Config::Get().production.consumptionWindowHours);
    }

    bool Convert(const std::string& a_actorKey, double a_now)
    {
        (void)a_now;
        bool changed = false;
        State::Mutate(a_actorKey, [&](State::ActorState& state) {
            changed = !state.isMilkMaid;
            markConverted(state);
        });
        return changed;
    }

    DoseResult ApplyDose(const std::string& a_actorKey, double a_units, Fluid a_fluid,
        double a_now, const Context& a_context)
    {
        DoseResult result;
        result.fluid = a_fluid;
        result.units = a_units;
        if (a_units <= 0.0) {
            return result;
        }

        const auto& production = Config::Get().production;
        const auto& economy = Config::Get().economy;
        const auto  unitsPerLiter = static_cast<double>((std::max)(1, production.unitsPerLiter));
        const auto  window = static_cast<double>(production.consumptionWindowHours);
        const auto  threshold = static_cast<double>(ConsumptionThresholdPercent(a_context)) / 100.0;
        const auto  litersPerLevel = (std::max)(0.1, economy.addictionLitersPerLevel);

        result.potency = potencyFor(a_fluid);
        const auto addictionGain = (std::min)(
            1.0, (a_units / unitsPerLiter) * result.potency / litersPerLevel);

        // One mutation: window, thresholds, addiction and conversion are atomic.
        State::Mutate(a_actorKey, [&](State::ActorState& state) {
            result.previousAddiction = state.milkAddiction;
            result.previousFullness = state.fullnessUnits;

            const bool resetWindow = state.consumptionWindowStart <= 0.0 ||
                                     a_now < state.consumptionWindowStart ||
                                     a_now - state.consumptionWindowStart > window;
            result.windowReset = resetWindow;
            if (resetWindow) {
                state.consumptionUnits = 0.0;
                state.consumptionWindowStart = a_now;
            }

            const auto capacity = CapacityUnits(state.totalProducedUnits);
            const auto thresholdUnits = capacity * threshold;
            const auto previousRatio = thresholdUnits > 0.0 ?
                                           state.consumptionUnits / thresholdUnits : 0.0;
            state.consumptionUnits += a_units;
            const auto newRatio = thresholdUnits > 0.0 ?
                                      state.consumptionUnits / thresholdUnits : 0.0;
            // P211 milestones are relative to the conversion threshold, not to
            // raw capacity (90% of a 90% threshold = 81% of capacity).
            result.milestone = crossedMilestone(previousRatio, newRatio);

            if (a_fluid == Fluid::Lactacid) {
                const auto until = a_now + static_cast<double>(economy.lactacidBoostHours);
                if (until > state.lactacidBoostUntil) {
                    state.lactacidBoostUntil = until;
                    result.lactacidBoostApplied = true;
                }
            }

            state.milkAddiction = clamp01(state.milkAddiction + addictionGain);
            result.newAddiction = state.milkAddiction;
            result.addictionDelta = result.newAddiction - result.previousAddiction;

            if (!state.isMilkMaid) {
                const bool lactacidConverts = a_fluid == Fluid::Lactacid && economy.lactacidConverts;
                const bool thresholdReached = thresholdUnits > 0.0 &&
                                              state.consumptionUnits >= thresholdUnits;
                if (lactacidConverts || thresholdReached) {
                    markConverted(state);
                    result.converted = true;
                    result.cause = lactacidConverts ? "lactacid" : "consumo";
                }
            }

            result.newFullness = state.fullnessUnits;
            result.isMilkMaid = state.isMilkMaid;
        });

        return result;
    }
}
