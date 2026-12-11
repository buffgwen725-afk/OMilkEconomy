// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Engine.h"

#include <cstdint>

namespace RE
{
    class Actor;
}

namespace OME::Info
{
    // Plain snapshot shared by the C API, the Papyrus bridge and the dialogue
    // Status action. No RE pointers leave the main thread.
    struct MilkMaidInfo
    {
        bool hasState{ false };
        bool isMilkMaid{ false };
        bool isMilkSource{ false };
        bool isPregnant{ false };
        bool isMale{ false };
        bool isFuta{ false };
        bool milkReady{ false };
        bool semenReady{ false };
        bool hasDenseJar{ false };
        bool hasJar{ false };
        double fullnessUnits{ 0.0 };
        double capacityUnits{ 0.0 };
        double fullnessPercent{ 0.0 };
        double semenUnits{ 0.0 };
        double semenCapacityUnits{ 0.0 };
        double semenPercent{ 0.0 };
        double milkAddiction{ 0.0 };  // 0-100
        double productionMultiplier{ 0.0 };
        double productionRatePerDay{ 0.0 };
        double nextMilkHours{ 0.0 };
        double nextSemenHours{ 0.0 };
        double milkQuality{ 1.0 };       // effect/price multiplier
        double milkQualityScore{ 0.0 };  // lifetime extracted liters
        std::uint32_t milkQualityTier{ 0 };
        double semenQuality{ 1.0 };
        double semenQualityScore{ 0.0 };
        std::uint32_t semenQualityTier{ 0 };
        std::uint64_t traits{ 0 };  // OME::Traits bitmask
    };

    // Captures the same integration/pregnancy/FHU flags used by the tick and
    // the dose boundary. Main thread only.
    [[nodiscard]] Engine::Context BuildContext(RE::Actor* a_actor);
    [[nodiscard]] MilkMaidInfo Build(RE::Actor* a_actor);
    // Lightweight readiness checks for API/condition hot paths: they avoid the
    // quality, inventory and production work of Build().
    [[nodiscard]] bool IsMilkReady(RE::Actor* a_actor);
    [[nodiscard]] bool IsSemenReady(RE::Actor* a_actor);

    [[nodiscard]] double NextMilkingTimeHours(RE::Actor* a_actor);
    [[nodiscard]] double MilkQuality(RE::Actor* a_actor);
    [[nodiscard]] double SemenQuality(RE::Actor* a_actor);
}
