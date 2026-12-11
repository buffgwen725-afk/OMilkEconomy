// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/MilkSelf.h"

#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Driver.h"
#include "OME/Engine.h"
#include "OME/Factions.h"
#include "OME/Items.h"
#include "OME/State.h"

#include <RE/A/Actor.h>
#include <RE/P/PlayerCharacter.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <random>

namespace
{
    // One animation pass extracts more jars as capacity grows: 1 bottle at
    // the base 3 L, 2 at 5 L, 3 at 10 L, and so on (+1 per 5 L), capped so a
    // single pass never dumps dozens of jars into the inventory.
    constexpr double kLitersPerExtraBottle{ 5.0 };
    constexpr int    kMaxBottlesPerExtraction{ 10 };

    [[nodiscard]] int bottlesPerExtraction(double a_capacityUnits,
        double a_unitsPerLiter)
    {
        if (a_capacityUnits <= 0.0 || a_unitsPerLiter <= 0.0) {
            return 1;
        }
        const auto liters = a_capacityUnits / a_unitsPerLiter;
        const auto extra = static_cast<int>(std::floor(liters / kLitersPerExtraBottle));
        return (std::clamp)(1 + extra, 1, kMaxBottlesPerExtraction);
    }

    [[nodiscard]] double unitsPerBottle()
    {
        const auto& production = OME::Config::Get().production;
        return OME::Config::Get().economy.jarLitersPerJar *
               static_cast<double>((std::max)(1, production.unitsPerLiter));
    }

    [[nodiscard]] bool rollDense(double a_totalLiters,
        const OME::State::ActorState& a_state, bool a_semen)
    {
        const auto& production = OME::Config::Get().production;
        const double capstone = a_semen ?
            OME::Bloodline::SemenDenseChance(a_state.bloodlinePath,
                a_state.bloodlineMaleRanks) :
            OME::Bloodline::MilkDenseChance(a_state.bloodlinePath,
                a_state.bloodlineRanks);
        if (capstone + 1e-6 >= 100.0) {
            return true;
        }
        const auto unlock = static_cast<double>((std::max)(0, production.denseUnlockLiters));
        if (a_totalLiters + 1e-6 < unlock) {
            return false;
        }
        const auto maxChance =
            (std::clamp)(static_cast<int>(production.denseChanceMaxPercent), 0, 100);
        const auto startChance =
            (std::clamp)(static_cast<int>(production.denseChanceAtUnlockPercent), 0, maxChance);
        const auto perLiter =
            static_cast<double>((std::max)(0, production.denseChancePerLiterPercent));
        const auto chance = (std::min)(100.0,
            static_cast<double>(startChance) +
                (a_totalLiters - unlock) * perLiter + capstone);
        if (chance <= 0.0) {
            return false;
        }
        static std::mt19937 rng{ std::random_device{}() };
        std::uniform_int_distribution<int> dist{ 0, 99 };
        return dist(rng) < chance;
    }

    void grantJar(RE::Actor* a_actor, int a_index)
    {
        if (auto* jar = OME::Items::FormAt(a_index)) {
            a_actor->AddObjectToContainer(jar, nullptr, 1, nullptr);
        }
    }
}

namespace OME::MilkSelf
{
    int NextBottle(RE::Actor* a_actor)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!a_actor || a_actor != player) {
            return 0;
        }

        OME::Driver::AdvanceProduction();
        const auto state = OME::State::Find(a_actor->GetFormID());
        const auto perBottle = unitsPerBottle();
        if (!state || perBottle <= 0.0) {
            return 0;
        }

        const bool male = OME::Factions::IsMale(a_actor);
        const bool futa = OME::Factions::IsFuta(a_actor);
        if (!male && state->fullnessUnits + 1e-6 >= perBottle) {
            return 1;
        }
        if ((male || futa) && state->semenUnits + 1e-6 >= perBottle) {
            return 2;
        }
        return 0;
    }

    int ExtractBottle(RE::Actor* a_actor)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!a_actor || a_actor != player) {
            return 0;
        }

        const int kind = NextBottle(a_actor);
        if (kind == 0) {
            return 0;
        }

        const auto& production = OME::Config::Get().production;
        const auto unitsPerLiter =
            static_cast<double>((std::max)(1, production.unitsPerLiter));
        const auto perBottle = unitsPerBottle();
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state || perBottle <= 0.0) {
            return 0;
        }

        const bool male = OME::Factions::IsMale(a_actor);
        const bool futa = OME::Factions::IsFuta(a_actor);
        const bool milk = kind == 1;
        const auto capacityUnits = milk ?
            OME::Engine::CapacityUnits(state->totalProducedUnits) :
            OME::Engine::SemenCapacityUnits(state->totalSemenProducedUnits);
        const auto available = milk ? state->fullnessUnits : state->semenUnits;
        const auto wholeAvailable = static_cast<int>(std::floor(
            (available + 1e-6) / perBottle));
        const auto bottles = (std::min)(
            bottlesPerExtraction(capacityUnits, unitsPerLiter),
            wholeAvailable);
        if (bottles <= 0) {
            return 0;
        }

        const auto requested = perBottle * static_cast<double>(bottles);
        const auto lifetimeBefore = milk ?
            state->totalProducedUnits : state->totalSemenProducedUnits;
        const auto extracted = milk ?
            OME::Driver::ExtractMilk(a_actor, requested, "self") :
            OME::Driver::ExtractSemen(a_actor, requested, "self");
        const auto granted = (std::min)(bottles,
            static_cast<int>(std::floor((extracted + 1e-6) / perBottle)));
        if (granted <= 0) {
            return 0;
        }

        // Roll Dense per jar, not once for the whole batch. The lifetime
        // total advances after every bottle exactly as it did when each
        // animation extracted a single litre, so batching never lowers the
        // chance of the later jars.
        const auto perJarExtracted = extracted / static_cast<double>(granted);
        for (int i = 0; i < granted; ++i) {
            const auto totalLiters =
                (lifetimeBefore + static_cast<double>(i + 2) * perJarExtracted) /
                unitsPerLiter;
            const bool dense = rollDense(totalLiters, *state, !milk);
            if (milk) {
                grantJar(a_actor, futa ? (dense ? 26 : 12) : (dense ? 14 : 0));
            } else if (male || futa) {
                grantJar(a_actor, male ? (dense ? 25 : 11) : (dense ? 27 : 13));
            }
        }

        SKSE::log::info(
            "OME: {} self extraction {:08X} bottles={} capacity={:.2f}L total={:.2f}L",
            milk ? "milk" : "semen", a_actor->GetFormID(), granted,
            capacityUnits / unitsPerLiter,
            (milk ? state->totalProducedUnits : state->totalSemenProducedUnits) /
                unitsPerLiter);
        return kind;
    }
}
