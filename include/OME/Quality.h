// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Fluid.h"
#include "OME/State.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace RE
{
    class Actor;
}

namespace OME::Quality
{
    enum class Tier : std::uint8_t
    {
        VeryLow = 0,
        Low,
        Medium,
        High,
        Perfect
    };

    struct Info
    {
        double liters{ 0.0 };       // lifetime extracted liters
        double multiplier{ 1.0 };   // effect/price multiplier
        Tier   tier{ Tier::VeryLow };
    };

    // Historical total is the lifetime extracted total already persisted in
    // ActorState: totalProducedUnits for milk, totalSemenProducedUnits for
    // semen. New actors start at the base multiplier / VeryLow tier.
    [[nodiscard]] Info ForLiters(double a_liters);
    [[nodiscard]] Info ForMilk(const State::ActorState& a_state);
    [[nodiscard]] Info ForSemen(const State::ActorState& a_state);
    [[nodiscard]] Info ForActor(RE::Actor* a_actor, Fluid a_fluid);

    // Config gates: 1.0 when quality.affectsPotency/affectsPrice is false.
    [[nodiscard]] double EffectMultiplier(const Info& a_info);
    [[nodiscard]] double PriceMultiplier(const Info& a_info);

    [[nodiscard]] std::uint32_t TierIndex(Tier a_tier) noexcept;
    [[nodiscard]] std::string_view TierKey(Tier a_tier) noexcept;
    [[nodiscard]] std::string TierLabel(Tier a_tier);
}
