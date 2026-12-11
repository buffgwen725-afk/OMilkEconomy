// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>

namespace RE
{
    class Actor;
}

namespace OME::SunHelm
{
    // Runtime-optional SunHelm Survival integration. Detection is read-only;
    // the needs globals are resolved by EditorID so load order does not matter.
    [[nodiscard]] bool Available() noexcept;

    // Applies thirst/hunger restoration to the player when a jar is consumed.
    // SunHelm tracks the player's needs only; NPC buyers are ignored.
    void ApplyJarNeeds(RE::Actor* a_actor, int a_itemIndex, int a_count) noexcept;

    // Debug readback: [thirst, hunger, fatigue, available].
    [[nodiscard]] std::array<float, 4> ReadNeeds() noexcept;
}
