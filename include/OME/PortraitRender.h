// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace RE
{
    class Actor;
}

namespace OME::PortraitRender
{
    // True when MeshRenderingFramework.dll is loaded and exposes the exports
    // needed to build and save a mesh. Optional dependency: everything keeps
    // working without it.
    [[nodiscard]] bool Available();

    // Queues a head-and-shoulders portrait for background rendering. Must be
    // called on the game thread (it reads the NPC record and FaceGen paths).
    // Returns true when the actor is queued or already being processed.
    bool Queue(RE::Actor* a_actor);

    // Adopts/saves at most one finished background job. Must be called on the
    // game thread. Returns true when a PNG was written and the roster should
    // refresh.
    bool Poll();

    [[nodiscard]] bool IsPending(std::uint32_t a_formID);
    [[nodiscard]] bool HasPending();

    // Stops queueing new work and discards finished-but-not-adopted jobs.
    // A render already in flight finishes and is discarded.
    void Cancel();

    // Clears pending jobs and retry timers (new game/load). Generated PNGs stay.
    void Clear();
}
