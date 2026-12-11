// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

namespace RE
{
    class Actor;
}

namespace OME::Fhu
{
    // Fill Her Up (OStim Edition) retention bridge. FHU exposes
    // sr_inflateQuest.GetTotalCum(Actor) on its main quest (local 0x000D63 in
    // sr_FillHerUp.esp). The value is tracked per actor (player and NPCs) and
    // used as a milk/semen production bonus for that actor.
    void OnGameLoaded();
    void Poll(RE::Actor* a_actor);
    // Forces the next Poll for this actor (used on OStim orgasm so the cached
    // retention bonus does not wait for the regular cadence).
    void Refresh(RE::Actor* a_actor);
    [[nodiscard]] double BonusFor(RE::Actor* a_actor);
    // Per-actor GetTotalCum readback (0 when FHU is absent or not polled yet).
    [[nodiscard]] float TotalCumFor(RE::Actor* a_actor);
    // Player readback, kept for the MCM.
    [[nodiscard]] float TotalCum();

    // Drops cached entries for actors that no longer have OME state.
    void Prune(const std::vector<std::uint32_t>& a_keep);
}
