// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::Conversion
{
    // Called exactly once when an actor becomes a Milk Maid. Plays the collapse
    // clip, starts the breast VFX, grants +50% arousal and blocks player/NPC
    // movement until the clip returns to IdleForceDefaultState.
    void OnConverted(RE::Actor* a_actor);

    // Clears pending conversion state on a new game/load (controls are normally
    // reset by the engine at that boundary; this prevents a stale block).
    void OnGameLoaded();
}
