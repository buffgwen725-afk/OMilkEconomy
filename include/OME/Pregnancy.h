// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace RE
{
    class Actor;
    class TESFaction;
}

namespace OME::Pregnancy
{
    // Read-only FMR boundary. Resolves ImmersiveEffectsFaction once on the main
    // thread (kDataLoaded) and translates its rank into the plain bool consumed
    // by Engine::Context. No hooks, no writes and no ModEvent dependency.
    void Detect();

    [[nodiscard]] bool      IsAvailable() noexcept;
    [[nodiscard]] std::int8_t Rank(RE::Actor* a_actor);  // -1 when not in faction

    // FMR ranks: 1-100 = pregnancy progress, 120 = labour; 101-115 recovery,
    // 116-119 cycle phase and 0 cleared are NOT pregnant.
    [[nodiscard]] bool IsPregnant(RE::Actor* a_actor);
}
