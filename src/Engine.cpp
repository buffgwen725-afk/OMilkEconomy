// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Engine.h"

#include "OME/Bloodline.h"
#include "OME/Management.h"
#include "OME/Notifications.h"
#include "OME/NpcTree.h"
#include "OME/Traits.h"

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
        a_state.milkMaidSource = 2;
        // Keep consumptionUnits/window: once converted, the same 0-100%
        // conversion value becomes the Milk Maid's production buff and the HUD
        // bar stays meaningful until the consumption window expires.
    }

    void decayAddiction(OME::State::ActorState& a_state, double a_now)
    {
        const auto& cfg = OME::Config::Get().addiction;
        if (a_state.lastAddictionAt <= 0.0 || a_now < a_state.lastAddictionAt) {
            a_state.lastAddictionAt = a_now;
            return;
        }
        const auto hours = a_now - a_state.lastAddictionAt;
        const auto decayPerHour = cfg.decayPercentPerDay / 100.0 / 24.0 *
                                  OME::Traits::AddictionDecayMultiplier(a_state.traits);
        if (hours > 0.0 && decayPerHour > 0.0) {
            const auto before = a_state.milkAddiction;
            a_state.milkAddiction = (std::max)(0.0,
                a_state.milkAddiction - decayPerHour * hours);
            // A full decay removes the withdrawal; reset the notice throttle so
            // a later relapse shows a fresh craving message.
            if (before > 0.0001 && a_state.milkAddiction <= 0.0001) {
                a_state.withdrawalNoticeAt = 0.0;
            }
        }
        a_state.lastAddictionAt = a_now;
    }

    // Capacity-aware helpers: the production tick computes EffectiveCapacity
    // once and reuses it for conversion, multiplier and threshold checks.
    [[nodiscard]] double conversionProgressForCapacity(
        const OME::State::ActorState& a_state, const OME::Engine::Context& a_context,
        double a_now, double a_capacity)
    {
        if (a_capacity <= 0.0) {
            return 0.0;
        }
        const auto thresholdPercent = OME::Engine::IsPregnancyActive(a_state, a_context) ?
                                          OME::Config::Get().production.pregnancyConsumptionThresholdPercent :
                                          OME::Engine::ConsumptionThresholdPercent(a_context);
        const auto threshold = a_capacity * static_cast<double>(thresholdPercent) / 100.0;
        if (threshold <= 0.0) {
            return 0.0;
        }
        const auto start = a_state.consumptionWindowStart;
        if (start <= 0.0 || a_now < start ||
            a_now - start > static_cast<double>(OME::Config::Get().production.consumptionWindowHours)) {
            return 0.0;
        }
        return (std::clamp)(a_state.consumptionUnits / threshold * 100.0, 0.0, 100.0);
    }

    [[nodiscard]] double conversionBonusForCapacity(
        const OME::State::ActorState& a_state, const OME::Engine::Context& a_context,
        double a_capacity)
    {
        const auto& economy = OME::Config::Get().economy;
        const auto base = economy.conversionBonusBasePercent / 100.0;
        if (!economy.conversionBonusLinear) {
            return conversionProgressForCapacity(
                       a_state, a_context, a_context.gameTime, a_capacity) >= 100.0 ?
                       base :
                       0.0;
        }
        const auto progress = conversionProgressForCapacity(
            a_state, a_context, a_context.gameTime, a_capacity) / 100.0;
        return base * clamp01(progress);
    }

    [[nodiscard]] double productionMultiplierForCapacity(
        const OME::State::ActorState& a_state, const OME::Engine::Context& a_context,
        double a_capacity, double a_conversionBonus)
    {
        const auto& production = OME::Config::Get().production;
        if (a_context.isMale) {
            return 0.0;
        }
        if (!a_state.isMilkMaid && !a_context.isPregnant) {
            return 0.0;
        }

        auto multiplier = 1.0 + a_conversionBonus;
        if (a_context.isFuta) {
            multiplier *= production.futaProductionMultiplier;
        }
        if (OME::Engine::IsPregnancyActive(a_state, a_context)) {
            multiplier *= a_state.isMilkMaid ?
                              production.pregnancyProductionBonusMultiplier :
                              production.pregnancyProductionMultiplier;
            multiplier *= OME::Traits::PregnancyMultiplier(a_state.traits);
        }
        const auto npcEffects = OME::NpcTree::MilkProductionEffects(a_state);
        const double slowdownReduction = (std::clamp)(
            OME::Bloodline::MilkSlowdownReduction(a_state.bloodlinePath,
                a_state.bloodlineRanks) + npcEffects.slowdown,
            0.0, 1.0);
        multiplier *= (1.0 - OME::Engine::SpeedPenalty(
                                 a_state.fullnessUnits, a_capacity,
                                 slowdownReduction));
        multiplier *= (1.0 + (std::max)(0.0, a_context.externalProductionBonus));
        multiplier *= OME::Traits::MilkProductionMultiplier(a_state.traits);
        multiplier *= OME::Traits::NightProductionMultiplier(a_state.traits);
        multiplier *= OME::Traits::DayProductionMultiplier(a_state.traits);
        multiplier *= OME::Traits::WeatherProductionMultiplier(a_state.traits);
        multiplier *= OME::Traits::MoonProductionMultiplier(a_state.traits);
        multiplier *= OME::Bloodline::LevelProductionMultiplier(
            OME::Bloodline::MaidLevel(a_state,
                OME::Bloodline::NodeSex::Female));
        multiplier *= OME::Bloodline::MilkProductionMultiplier(
            a_state.bloodlinePath, a_state.bloodlineRanks);
        multiplier *= npcEffects.production;
        multiplier *= OME::Management::RoleProductionMultiplier(a_state);
        return (std::max)(0.0, multiplier);
    }

    [[nodiscard]] double semenMultiplierForConversion(
        const OME::State::ActorState& a_state, const OME::Engine::Context& a_context,
        double a_conversionBonus)
    {
        auto multiplier = 1.0 + a_conversionBonus;
        if (a_context.isFuta) {
            multiplier *= OME::Config::Get().production.futaProductionMultiplier;
        }
        if (OME::Engine::IsPregnancyActive(a_state, a_context)) {
            multiplier *= a_state.isMilkMaid ?
                              OME::Config::Get().production.pregnancyProductionBonusMultiplier :
                              OME::Config::Get().production.pregnancyProductionMultiplier;
            multiplier *= OME::Traits::PregnancyMultiplier(a_state.traits);
        }
        multiplier *= (1.0 + (std::max)(0.0, a_context.externalProductionBonus));
        multiplier *= OME::Traits::SemenProductionMultiplier(a_state.traits);
        multiplier *= OME::Traits::NightProductionMultiplier(a_state.traits);
        multiplier *= OME::Traits::DayProductionMultiplier(a_state.traits);
        multiplier *= OME::Traits::WeatherProductionMultiplier(a_state.traits);
        multiplier *= OME::Traits::MoonProductionMultiplier(a_state.traits);
        multiplier *= OME::Bloodline::LevelProductionMultiplier(
            OME::Bloodline::MaidLevel(a_state,
                OME::Bloodline::NodeSex::Male),
            true);
        multiplier *= OME::Bloodline::SemenProductionMultiplier(
            a_state.bloodlinePath, a_state.bloodlineMaleRanks);
        multiplier *= OME::NpcTree::SemenProductionMultiplier(a_state);
        multiplier *= OME::Management::RoleProductionMultiplier(a_state);
        return (std::max)(0.0, multiplier);
    }

    [[nodiscard]] bool shouldConvertForCapacity(
        const OME::State::ActorState& a_state, const OME::Engine::Context& a_context,
        double a_now, double a_capacity)
    {
        if (a_state.isMilkMaid || a_capacity <= 0.0) {
            return false;
        }
        const auto thresholdPercent = OME::Engine::IsPregnancyActive(a_state, a_context) ?
                                          OME::Config::Get().production.consumptionThresholdPercent :
                                          OME::Engine::ConsumptionThresholdPercent(a_context);
        const auto threshold = static_cast<double>(thresholdPercent) / 100.0;
        const auto start = a_state.consumptionWindowStart;
        return a_state.consumptionUnits >= a_capacity * threshold &&
               start > 0.0 &&
               a_now >= start &&
               a_now - start <= static_cast<double>(OME::Config::Get().production.consumptionWindowHours);
    }
}

namespace OME::Engine
{
    bool IsPregnancyActive(const State::ActorState&, const Context& a_context)
    {
        return a_context.isPregnant && a_context.hasPregnancyMod;
    }

    double EffectiveCapacity(const State::ActorState& a_state, const Context& a_context)
    {
        const auto& production = Config::Get().production;
        if (!a_state.isMilkMaid && IsPregnancyActive(a_state, a_context)) {
            // Temporary reduced capacity: no totalProducedUnits growth.
            return static_cast<double>(production.baseCapacityUnits) *
                   production.pregnancyProductionMultiplier;
        }
        return CapacityUnits(a_state.totalProducedUnits);
    }

    double EffectiveCapacity(const State::HudInfo& a_state,
        const Context& a_context)
    {
        const auto& production = Config::Get().production;
        const bool pregnantActive = a_context.isPregnant &&
                                    a_context.hasPregnancyMod;
        if (!a_state.isMilkMaid && pregnantActive) {
            return static_cast<double>(production.baseCapacityUnits) *
                   production.pregnancyProductionMultiplier;
        }
        return CapacityUnits(a_state.totalProducedUnits);
    }

    double CapacityUnits(double a_totalProducedUnits)
    {
        const auto& production = Config::Get().production;
        const auto liters = a_totalProducedUnits / static_cast<double>(production.unitsPerLiter);
        return static_cast<double>(production.baseCapacityUnits) +
               liters * static_cast<double>(production.limitGainUnitsPerLiterProduced);
    }

    double ConversionBonus(const State::ActorState& a_state, const Context& a_context)
    {
        return conversionBonusForCapacity(
            a_state, a_context, EffectiveCapacity(a_state, a_context));
    }

    double SemenCapacityUnits(double a_totalSemenProducedUnits)
    {
        const auto& production = Config::Get().production;
        const auto liters = a_totalSemenProducedUnits /
                            static_cast<double>((std::max)(1, production.unitsPerLiter));
        return static_cast<double>(production.semenBaseCapacityUnits) +
               liters * static_cast<double>(production.semenLimitGainUnitsPerLiterProduced);
    }

    double SpeedPenalty(double a_fullnessUnits, double a_capacityUnits,
        double a_reduction)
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
        const auto raw = (std::min)(penaltyPercent,
            static_cast<double>(production.slowdownCapPercent)) / 100.0;
        return raw * (1.0 - (std::clamp)(a_reduction, 0.0, 1.0));
    }

    double ProductionMultiplier(const State::ActorState& a_state, const Context& a_context)
    {
        const auto capacity = EffectiveCapacity(a_state, a_context);
        return productionMultiplierForCapacity(
            a_state, a_context, capacity,
            conversionBonusForCapacity(a_state, a_context, capacity));
    }

    double SemenMultiplier(const State::ActorState& a_state, const Context& a_context)
    {
        return semenMultiplierForConversion(
            a_state, a_context,
            conversionBonusForCapacity(
                a_state, a_context, EffectiveCapacity(a_state, a_context)));
    }

    int ConsumptionThresholdPercent(const Context& a_context)
    {
        const auto threshold = Config::Get().production.consumptionThresholdPercent;
        // P160/P163/P256: the halved threshold belongs to the pregnant actor,
        // not to everyone in a save where FMR happens to be installed.
        if (a_context.isPregnant && a_context.hasPregnancyMod) {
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

    double HoursUntilMilkFull(const State::ActorState& a_state, const Context& a_context)
    {
        if (!a_state.isMilkMaid && !IsPregnancyActive(a_state, a_context)) {
            return 0.0;
        }
        const auto capacity = EffectiveCapacity(a_state, a_context);
        const auto remaining = capacity - a_state.fullnessUnits;
        if (capacity <= 0.0 || remaining <= 0.0) {
            return 0.0;
        }
        const auto& production = Config::Get().production;
        const auto dailyRate = production.rateEqualsCapacity ?
                                   capacity :
                                   static_cast<double>(production.baseCapacityUnits);
        const auto perHour = dailyRate * ProductionMultiplier(a_state, a_context) / 24.0;
        return perHour > 0.0 ? remaining / perHour : 0.0;
    }

    double HoursUntilSemenFull(const State::ActorState& a_state, const Context& a_context)
    {
        const auto capacity = SemenCapacityUnits(a_state.totalSemenProducedUnits);
        const auto remaining = capacity - a_state.semenUnits;
        if (capacity <= 0.0 || remaining <= 0.0) {
            return 0.0;
        }
        const auto& production = Config::Get().production;
        const auto dailyRate = production.semenRateEqualsCapacity ?
                                   capacity :
                                   static_cast<double>(production.semenBaseCapacityUnits);
        const auto perHour = dailyRate * SemenMultiplier(a_state, a_context) / 24.0;
        return perHour > 0.0 ? remaining / perHour : 0.0;
    }

    int SaleGold(double a_liters, const FluidSetting& a_fluid)
    {
        return static_cast<int>(std::floor(a_liters * static_cast<double>(a_fluid.pricePerLiter)));
    }

    AdvanceResult Advance(const State::ActorState& a_state, const Context& a_context)
    {
        AdvanceResult result;
        result.capacityUnits = EffectiveCapacity(a_state, a_context);
        result.previousFullness = a_state.fullnessUnits;
        result.newFullness = a_state.fullnessUnits;
        const auto conversionBonus = conversionBonusForCapacity(
            a_state, a_context, result.capacityUnits);
        result.conversionBonus = conversionBonus;

        result.canProduce = !a_context.isMale &&
                            (a_state.isMilkMaid || a_context.isPregnant);
        result.multiplier = productionMultiplierForCapacity(
            a_state, a_context, result.capacityUnits, conversionBonus);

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

    AdvanceResult AdvanceSemen(const State::ActorState& a_state, const Context& a_context)
    {
        AdvanceResult result;
        result.capacityUnits = SemenCapacityUnits(a_state.totalSemenProducedUnits);
        result.previousFullness = a_state.semenUnits;
        result.newFullness = a_state.semenUnits;
        result.canProduce = true;
        const auto conversionBonus = conversionBonusForCapacity(
            a_state, a_context, EffectiveCapacity(a_state, a_context));
        result.conversionBonus = conversionBonus;
        result.multiplier = semenMultiplierForConversion(a_state, a_context, conversionBonus);
        if (a_context.deltaHours <= 0.0) {
            return result;
        }

        const auto& production = Config::Get().production;
        const auto dailyRate = production.semenRateEqualsCapacity ?
                                   result.capacityUnits :
                                   static_cast<double>(production.semenBaseCapacityUnits);
        result.producedUnits = dailyRate * (a_context.deltaHours / 24.0) *
                               result.multiplier;
        if (a_state.semenUnits >= result.capacityUnits) {
            result.stoppedAtFull = true;
            result.producedUnits = 0.0;
            return result;
        }

        result.newFullness = (std::min)(
            result.capacityUnits, a_state.semenUnits + result.producedUnits);
        result.producedUnits = result.newFullness - a_state.semenUnits;
        return result;
    }

    AdvanceResult ApplyAdvance(std::uint32_t a_actorID, const Context& a_context)
    {
        State::ActorState snapshot;
        if (const auto found = State::Find(a_actorID); found) {
            snapshot = *found;
        }

        const auto result = Advance(snapshot, a_context);
        if (result.producedUnits > 0.0 || result.stoppedAtFull) {
            State::Mutate(a_actorID, [&](State::ActorState& state) {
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

    AdvanceResult ApplyAdvanceSemen(std::uint32_t a_actorID, const Context& a_context)
    {
        State::ActorState snapshot;
        if (const auto found = State::Find(a_actorID); found) {
            snapshot = *found;
        }

        const auto result = AdvanceSemen(snapshot, a_context);
        if (result.producedUnits > 0.0 || result.stoppedAtFull) {
            State::Mutate(a_actorID, [&](State::ActorState& state) {
                state.semenUnits = result.newFullness;
            });
        }
        return result;
    }

    TickResult ApplyTick(std::uint32_t a_actorID, const Context& a_context,
        double a_now, bool a_includeSemen)
    {
        TickResult out;
        State::Mutate(a_actorID, [&](State::ActorState& state) {
            decayAddiction(state, a_now);
            out.milk = Advance(state, a_context);
            if (out.milk.producedUnits > 0.0 || out.milk.stoppedAtFull) {
                state.fullnessUnits = out.milk.newFullness;
            }

            if (a_includeSemen) {
                out.semen = AdvanceSemen(state, a_context);
                out.semenAdvanced = true;
                if (out.semen.producedUnits > 0.0 || out.semen.stoppedAtFull) {
                    state.semenUnits = out.semen.newFullness;
                }
            }

            if (!state.isMilkMaid &&
                shouldConvertForCapacity(state, a_context, a_now, out.milk.capacityUnits)) {
                markConverted(state);
                out.converted = true;
                out.cause = "consumo";
            }
            out.isMilkMaid = state.isMilkMaid;
            // Persist the production anchor in the same critical section.
            state.lastProductionAt = a_now;
            out.fullnessUnits = state.fullnessUnits;
            out.totalProducedUnits = state.totalProducedUnits;
            out.semenUnits = state.semenUnits;
            out.totalSemenProducedUnits = state.totalSemenProducedUnits;
        });
        return out;
    }

    void Extract(std::uint32_t a_actorID, double a_units)
    {
        if (a_units <= 0.0) {
            return;
        }
        State::Mutate(a_actorID, [&](State::ActorState& state) {
            const auto taken = (std::min)(a_units, state.fullnessUnits);
            state.fullnessUnits -= taken;
            state.totalProducedUnits += taken;
        });
    }

    double ExtractSemen(std::uint32_t a_actorID, double a_units)
    {
        if (a_units <= 0.0) {
            return 0.0;
        }
        double taken = 0.0;
        State::Mutate(a_actorID, [&](State::ActorState& state) {
            taken = (std::min)(a_units, state.semenUnits);
            state.semenUnits -= taken;
            state.totalSemenProducedUnits += taken;
        });
        return taken;
    }

    bool ShouldConvert(const State::ActorState& a_state, const Context& a_context, double a_now)
    {
        return shouldConvertForCapacity(
            a_state, a_context, a_now, EffectiveCapacity(a_state, a_context));
    }

    double ConversionProgress(const State::ActorState& a_state, const Context& a_context, double a_now)
    {
        return conversionProgressForCapacity(
            a_state, a_context, a_now, EffectiveCapacity(a_state, a_context));
    }

    double ConversionProgress(const State::HudInfo& a_state,
        const Context& a_context, double a_now)
    {
        const auto capacity = EffectiveCapacity(a_state, a_context);
        if (capacity <= 0.0) {
            return 0.0;
        }
        const auto threshold = capacity *
            static_cast<double>(ConsumptionThresholdPercent(a_context)) / 100.0;
        if (threshold <= 0.0) {
            return 0.0;
        }
        const auto start = a_state.consumptionWindowStart;
        if (start <= 0.0 || a_now < start ||
            a_now - start >
                static_cast<double>(Config::Get().production.consumptionWindowHours)) {
            return 0.0;
        }
        return (std::clamp)(a_state.consumptionUnits / threshold * 100.0,
            0.0, 100.0);
    }

    bool Convert(std::uint32_t a_actorID, double a_now)
    {
        (void)a_now;
        bool changed = false;
        State::Mutate(a_actorID, [&](State::ActorState& state) {
            changed = !state.isMilkMaid;
            markConverted(state);
        });
        return changed;
    }

    DoseResult ApplyDose(std::uint32_t a_actorID, double a_units, Fluid a_fluid,
        double a_now, const Context& a_context, double a_qualityMultiplier)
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
        const auto  litersPerLevel = (std::max)(0.1, economy.addictionLitersPerLevel);

        result.potency = potencyFor(a_fluid) * (std::max)(0.0, a_qualityMultiplier);
        const auto gainMultiplier = (std::max)(0.0, Config::Get().addiction.gainMultiplier);
        const auto addictionGain = (std::min)(
            1.0, (a_units / unitsPerLiter) * result.potency / litersPerLevel *
                     gainMultiplier);

        // One mutation: window, thresholds, addiction and conversion are atomic.
        State::Mutate(a_actorID, [&](State::ActorState& state) {
            decayAddiction(state, a_now);
            // Milk-type doses reset the withdrawal timer; drinking clears the
            // penalties immediately (semen doses do not feed milk addiction).
            const bool milkLike = a_fluid == Fluid::Milk ||
                                  a_fluid == Fluid::Dense ||
                                  a_fluid == Fluid::FutanariMilk;
            if (milkLike) {
                state.lastMilkDoseAt = a_now;
                state.withdrawalNoticeAt = 0.0;
            }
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

            const auto capacity = EffectiveCapacity(state, a_context);
            const auto thresholdPercent = IsPregnancyActive(state, a_context) ?
                                              Config::Get().production.consumptionThresholdPercent :
                                              ConsumptionThresholdPercent(a_context);
            const auto thresholdUnits = capacity * (static_cast<double>(thresholdPercent) / 100.0);
            const auto previousRatio = thresholdUnits > 0.0 ?
                                           state.consumptionUnits / thresholdUnits : 0.0;
            state.consumptionUnits += a_units;
            const auto newRatio = thresholdUnits > 0.0 ?
                                      state.consumptionUnits / thresholdUnits : 0.0;
            // P211 milestones are relative to the conversion threshold, not to
            // raw capacity (90% of a 90% threshold = 81% of capacity).
            result.milestone = crossedMilestone(previousRatio, newRatio);

            state.milkAddiction = clamp01(
                state.milkAddiction + addictionGain *
                    OME::Traits::AddictionGainMultiplier(state.traits));
            result.newAddiction = state.milkAddiction;
            result.addictionDelta = result.newAddiction - result.previousAddiction;

            if (!state.isMilkMaid) {
                const bool thresholdReached = thresholdUnits > 0.0 &&
                                              state.consumptionUnits >= thresholdUnits;
                if (thresholdReached) {
                    markConverted(state);
                    result.converted = true;
                    result.cause = "consumo";
                }
            }

            result.newFullness = state.fullnessUnits;
            result.isMilkMaid = state.isMilkMaid;
        });

        return result;
    }
}
