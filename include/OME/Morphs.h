// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/State.h"

#include <cstdint>
#include <vector>

namespace RE
{
    class Actor;
}

namespace OME::Morphs
{
    // Compact input for the hot production tick. Only the four values used by
    // the morph curves are needed; do not copy a full ActorState.
    struct Input
    {
        double fullnessUnits{ 0.0 };
        double totalProducedUnits{ 0.0 };
        double semenUnits{ 0.0 };
        double totalSemenProducedUnits{ 0.0 };
    };

    // Applies the OME morph layers to one actor:
    //   permanent: lifetime milk/semen production
    //   dynamic:   current milk/semen fullness (breasts, futa testicles)
    // 3BA/CBBE names and the "OME" NiOverride key are applied through the
    // OME_AnimationControl Papyrus bridge, which is safe outside the VM.
    void Apply(RE::Actor* a_actor, const State::ActorState& a_state, bool a_futa);
    void Apply(RE::Actor* a_actor, const Input& a_input, bool a_futa);

    // Queues Apply() on the next SKSE task. Safe from inside a Papyrus native
    // call, where dispatching NiOverride re-entrantly would fail.
    void QueueApply(RE::Actor* a_actor, const State::ActorState& a_state, bool a_futa);
    void QueueApply(RE::Actor* a_actor, const Input& a_input, bool a_futa);

    // Clears cached values for actor states that no longer exist.
    void Prune(const std::vector<std::uint32_t>& a_keep);

    // Clears the per-actor change cache (new game/load).
    void Reset();
}
