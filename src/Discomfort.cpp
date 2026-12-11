// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Discomfort.h"

#include "OME/Config.h"
#include "OME/Engine.h"
#include "OME/Factions.h"
#include "OME/State.h"

#include <RE/A/Actor.h>
#include <RE/P/PlayerCharacter.h>

#include <algorithm>
#include <format>

namespace
{
    [[nodiscard]] double ratio(double a_units, double a_total)
    {
        const auto capacity = OME::Engine::CapacityUnits(a_total);
        return capacity > 0.0 ? (std::clamp)(a_units / capacity, 0.0, 1.0) : 0.0;
    }

    [[nodiscard]] double semenRatio(double a_units, double a_total)
    {
        const auto capacity = OME::Engine::SemenCapacityUnits(a_total);
        return capacity > 0.0 ? (std::clamp)(a_units / capacity, 0.0, 1.0) : 0.0;
    }
}

namespace OME::Discomfort
{
    double Percent(RE::Actor* a_actor)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!a_actor || a_actor != player) {
            return 0.0;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state) {
            return 0.0;
        }

        const auto& production = OME::Config::Get().production;
        double highest = 0.0;

        if (!OME::Factions::IsMale(a_actor)) {
            highest = (std::max)(highest, ratio(state->fullnessUnits, state->totalProducedUnits));
        }
        if (production.discomfortUsesSemen &&
            (OME::Factions::IsMale(a_actor) || OME::Factions::IsFuta(a_actor))) {
            highest = (std::max)(highest,
                semenRatio(state->semenUnits, state->totalSemenProducedUnits));
        }

        const auto start = (std::clamp)(
            static_cast<double>(production.slowdownStartPercent) / 100.0, 0.0, 1.0);
        if (highest <= start) {
            return 0.0;
        }
        const auto span = 1.0 - start;
        if (span <= 0.001) {
            return 100.0;
        }
        return (std::clamp)(((highest - start) / span) * 100.0, 0.0, 100.0);
    }
}
