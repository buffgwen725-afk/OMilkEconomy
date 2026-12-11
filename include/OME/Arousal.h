// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::Arousal
{
    // Runtime-optional OSL Aroused integration. Modifies the consumer's
    // arousal through OSLArousedNative.ModifyArousal; inert without the mod.
    // Main thread only (consumption/sale boundaries).
    void Apply(RE::Actor* a_actor, int a_itemIndex, int a_count) noexcept;
    // Generic arousal bump used by the overfull discomfort ability.
    void Add(RE::Actor* a_actor, float a_amount) noexcept;

    // Relative boost: value 0.5 = +50% of the actor's current arousal. Fire and
    // forget through GetArousalNoSideEffects -> ModifyArousal; inert without OSL.
    void BoostPercent(RE::Actor* a_actor, float a_fraction) noexcept;

    // Cached OSL arousal (0-100) for synchronous dialogue/consent checks.
    // Returns -1 when unknown or OSL is unavailable. RefreshArousal() fills the
    // cache on the game thread (dialogue menu open); the TIF path only reads it.
    [[nodiscard]] float CachedArousal(RE::Actor* a_actor) noexcept;
    void RefreshArousal(RE::Actor* a_actor) noexcept;

    [[nodiscard]] bool Available() noexcept;
}
