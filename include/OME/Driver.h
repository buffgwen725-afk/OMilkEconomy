// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Fluid.h"
#include "OME/Lifecycle.h"

#include <RE/A/Actor.h>

#include <cstddef>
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

    // Lazy production heartbeat: applies the elapsed GAME-time delta using the
    // same Engine::ApplyAdvance math as the old tick. AdvanceProduction is
    // called from real gameplay events (dose, extraction, session start,
    // settings menu); Heartbeat is the input/menu-event entry point.
    void AdvanceProduction();

    // Event-driven safe heartbeat. Called by the input sink and by menu-close
    // handlers; rejects loading/fader/main-menu/paused states and applies the
    // normal game-time delta gate. Never schedules a task chain.
    void Heartbeat();

    // True when any engine menu that should suppress the HUD/heartbeat is
    // open, including menus that do not pause the game. a_ignore lets a close
    // handler skip the menu that is currently closing. No menu mod is
    // required or detected.
    [[nodiscard]] bool IsBlockingMenuOpen(
        std::string_view a_ignore = {}) noexcept;

    // Cell-entry catch-up: advances the player and the new cell's NPCs using
    // their persisted lastProductionAt. Large NPC gaps are queued and spread
    // over later ticks.
    void CatchUpCellActors();

    // Registers the event-driven heartbeat once. Safe to call on every load.
    void Start();

    [[nodiscard]] bool IsRunning() noexcept;

    // Last production tick profiling (main thread, debug page/export).
    struct TickStats
    {
        double      lastTickMs{ 0.0 };
        std::size_t lastAdvanced{ 0 };
        std::size_t catchupQueued{ 0 };
        double      lastGameTime{ 0.0 };
    };
    [[nodiscard]] TickStats GetTickStats() noexcept;

    // Inbound dosing boundary for OStim/dialogue/Lactacid hooks. Captures game
    // time on the main thread, delegates the atomic state change to the pure
    // engine, then publishes OME events/HUD exactly once. Returns true when the
    // dose converted the actor.
    [[nodiscard]] bool ApplyDose(const std::string& a_actorKey, double a_units,
        Fluid a_fluid = Fluid::Milk, std::uint32_t a_threadId = 0,
        double a_qualityMultiplier = 1.0);

    // Convenience overload for Papyrus/native callers that already have an actor.
    [[nodiscard]] bool ApplyDose(RE::Actor* a_actor, double a_units,
        Fluid a_fluid = Fluid::Milk, std::uint32_t a_threadId = 0,
        double a_qualityMultiplier = 1.0);

    // Silent forced conversion for forced dense-jar outcomes.
    // Marks the actor as a permanent Milk Maid and syncs factions/morphs; it
    // never plays the conversion clip or queues the "converted" HUD message.
    // Returns true when this call converted the actor.
    [[nodiscard]] bool ForceMilkMaid(RE::Actor* a_actor, std::string_view a_cause);

    // Addon-facing extraction boundary (armor/machine style, MME-like): drains
    // up to a_units from the source's current fullness, credits the extracted
    // amount to total production and publishes OME_MilkExtracted exactly once.
    // The ADDON owns the item, pacing and visuals; this owns the state.
    // Returns the units actually extracted (0 for unknown actors or empty
    // state). Main thread only (game-time capture for the event).
    [[nodiscard]] double ExtractMilk(RE::Actor* a_source, double a_units,
        std::string_view a_cause, std::uint32_t a_threadId = 0,
        bool a_advanceProduction = true);

    // Futa semen equivalent: drains the semen reserve and credits the lifetime
    // semen total that drives capacity/morph growth.
    [[nodiscard]] double ExtractSemen(RE::Actor* a_source, double a_units,
        std::string_view a_cause, std::uint32_t a_threadId = 0,
        bool a_advanceProduction = true);
}
