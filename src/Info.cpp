// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Info.h"

#include "OME/Config.h"
#include "OME/Dialogue.h"
#include "OME/Factions.h"
#include "OME/Fhu.h"
#include "OME/Integrations.h"
#include "OME/Items.h"
#include "OME/Quality.h"
#include "OME/State.h"

#include <RE/A/Actor.h>

#include <algorithm>

namespace OME::Info
{
    Engine::Context BuildContext(RE::Actor* a_actor)
    {
        Engine::Context context;
        context.gameTime = State::CurrentGameTime();
        context.isMale = Factions::IsMale(a_actor);
        context.isFuta = Factions::IsFuta(a_actor);
        context.hasPregnancyMod =
            Integrations::IsActive(Integrations::ID::FMR);
        context.isPregnant = context.hasPregnancyMod &&
                             Factions::HasPregnancyFaction(a_actor);
        context.externalProductionBonus = Fhu::BonusFor(a_actor);
        return context;
    }

    MilkMaidInfo Build(RE::Actor* a_actor)
    {
        MilkMaidInfo info;
        if (!a_actor) {
            return info;
        }

        const auto context = BuildContext(a_actor);
        const auto state = State::Find(a_actor->GetFormID());
        info.hasState = state.has_value();
        info.isPregnant = context.isPregnant;
        info.isMale = context.isMale;
        info.isFuta = Factions::IsFuta(a_actor);
        info.isMilkMaid = state && state->isMilkMaid;
        info.isMilkSource = Dialogue::IsMilkSource(a_actor);
        info.hasJar = Items::HasJar(a_actor);
        info.hasDenseJar = Items::HasDenseJar(a_actor);

        if (state) {
            const auto& production = Config::Get().production;
            const auto capacity = Engine::EffectiveCapacity(*state, context);
            info.capacityUnits = capacity;
            info.fullnessUnits = state->fullnessUnits;
            info.fullnessPercent = capacity > 0.0 ?
                                       (std::clamp)(state->fullnessUnits / capacity * 100.0, 0.0, 100.0) :
                                       0.0;
            info.milkReady = info.isMilkSource && capacity > 0.0 &&
                             state->fullnessUnits + 1e-6 >=
                                 capacity * static_cast<double>(production.readyMilkPercent) / 100.0;

            const auto semenCapacity = Engine::SemenCapacityUnits(state->totalSemenProducedUnits);
            info.semenCapacityUnits = semenCapacity;
            info.semenUnits = state->semenUnits;
            info.semenPercent = semenCapacity > 0.0 ?
                                    (std::clamp)(state->semenUnits / semenCapacity * 100.0, 0.0, 100.0) :
                                    0.0;
            info.semenReady = (info.isMale || info.isFuta) && semenCapacity > 0.0 &&
                              state->semenUnits + 1e-6 >=
                                  semenCapacity * static_cast<double>(production.readySemenPercent) / 100.0;

            info.milkAddiction = state->milkAddiction * 100.0;
            info.productionMultiplier = Engine::ProductionMultiplier(*state, context);
            const auto dailyRate = production.rateEqualsCapacity ?
                                       capacity :
                                       static_cast<double>(production.baseCapacityUnits);
            info.productionRatePerDay = dailyRate * info.productionMultiplier;
            info.nextMilkHours = Engine::HoursUntilMilkFull(*state, context);
            info.nextSemenHours = (info.isMale || info.isFuta) ?
                                      Engine::HoursUntilSemenFull(*state, context) :
                                      0.0;

            const auto milkQuality = Quality::ForMilk(*state);
            info.milkQuality = milkQuality.multiplier;
            info.milkQualityScore = milkQuality.liters;
            info.milkQualityTier = Quality::TierIndex(milkQuality.tier);

            const auto semenQuality = Quality::ForSemen(*state);
            info.semenQuality = semenQuality.multiplier;
            info.semenQualityScore = semenQuality.liters;
            info.semenQualityTier = Quality::TierIndex(semenQuality.tier);
        } else {
            const auto quality = Quality::ForLiters(0.0);
            info.milkQuality = quality.multiplier;
            info.milkQualityTier = Quality::TierIndex(quality.tier);
            info.semenQuality = quality.multiplier;
            info.semenQualityTier = Quality::TierIndex(quality.tier);
        }

        info.traits = state ? state->traits : 0;
        return info;
    }

    double NextMilkingTimeHours(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0;
        }
        const auto state = State::Find(a_actor->GetFormID());
        if (!state) {
            return 0.0;
        }
        return Engine::HoursUntilMilkFull(*state, BuildContext(a_actor));
    }

    bool IsMilkReady(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        const auto state = State::Find(a_actor->GetFormID());
        if (!state || !Dialogue::IsMilkSource(a_actor)) {
            return false;
        }
        const auto& production = Config::Get().production;
        const auto context = BuildContext(a_actor);
        const auto capacity = Engine::EffectiveCapacity(*state, context);
        return capacity > 0.0 &&
               state->fullnessUnits + 1e-6 >=
                   capacity * static_cast<double>(production.readyMilkPercent) /
                       100.0;
    }

    bool IsSemenReady(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        const auto state = State::Find(a_actor->GetFormID());
        if (!state) {
            return false;
        }
        if (!Factions::IsMale(a_actor) && !Factions::IsFuta(a_actor)) {
            return false;
        }
        const auto& production = Config::Get().production;
        const auto capacity =
            Engine::SemenCapacityUnits(state->totalSemenProducedUnits);
        return capacity > 0.0 &&
               state->semenUnits + 1e-6 >=
                   capacity * static_cast<double>(production.readySemenPercent) /
                       100.0;
    }

    double MilkQuality(RE::Actor* a_actor)
    {
        return Quality::ForActor(a_actor, Fluid::Milk).multiplier;
    }

    double SemenQuality(RE::Actor* a_actor)
    {
        return Quality::ForActor(a_actor, Fluid::Semen).multiplier;
    }
}

