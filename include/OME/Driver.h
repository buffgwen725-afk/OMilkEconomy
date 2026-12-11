// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Fluid.h"
#include "OME/Lifecycle.h"

#include <RE/A/Actor.h>

#include <cstdint>
#include <string>

namespace OME::Driver
{
    // Dispatched by the single plugin-wide SKSE listener in Lifecycle.cpp.
    void OnMessage(SKSE::MessagingInterface::Message* a_message);

    // Kept for API compatibility; registration is centralized in Lifecycle.cpp.
    bool Register();

    // Stops the chain and clears the game-time baseline (used on load/new game).
    void Reset();

    // Lazy production heartbeat (F7-lite): applies the elapsed GAME-time delta
    // to every tracked actor using the same Engine::ApplyAdvance math as the
    // old tick, but only when a real event happens (dose, extraction, session
    // start, settings menu). No task queue, no hooks: the queue-based chain
    // wedged menu/fade transitions and stays suspended.
    void AdvanceProduction();

    // Starts (or refreshes) the tick chain. Called by the Lifecycle menu sink
    // when the HUD menu opens: with a session in progress only.
    void Start();

    [[nodiscard]] bool IsRunning() noexcept;

    // Inbound dosing boundary for OStim/dialogue/Lactacid hooks. Captures game
    // time on the main thread, delegates the atomic state change to the pure
    // engine, then publishes OME events/HUD exactly once. Returns true when the
    // dose converted the actor.
    [[nodiscard]] bool ApplyDose(const std::string& a_actorKey, double a_units,
        Fluid a_fluid = Fluid::Milk, std::uint32_t a_threadId = 0);

    // Convenience overload for Papyrus/native callers that already have an actor.
    [[nodiscard]] bool ApplyDose(RE::Actor* a_actor, double a_units,
        Fluid a_fluid = Fluid::Milk, std::uint32_t a_threadId = 0);

    // Addon-facing extraction boundary (armor/machine style, MME-like): drains
    // up to a_units from the source's current fullness, credits the extracted
    // amount to total production and publishes OME_MilkExtracted exactly once.
    // The ADDON owns the item, pacing and visuals; this owns the state.
    // Returns the units actually extracted (0 for unknown actors or empty
    // state). Main thread only (game-time capture for the event).
    [[nodiscard]] double ExtractMilk(RE::Actor* a_source, double a_units,
        std::string_view a_cause, std::uint32_t a_threadId = 0);
}
