// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace OME::AnimationPlayback
{
    // Registers the TESSpellCastEvent sink. Called once at kDataLoaded.
    bool Register();

    // Adds the optional animation powers to the player's spellbook. Called on
    // kPostLoadGame / kNewGame; safe to call repeatedly.
    void OnGameLoaded();

    // Starts the same per-bottle Milk Self sequence as the power, for the
    // controller/extraction API. Returns false when the player cannot play it.
    [[nodiscard]] bool StartMilkSelf();

    // Restores a paired target moved by the previous cast, if any.
    void RestorePreviousTarget();
}
