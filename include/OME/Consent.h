// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::Consent
{
    // Light consent for milking interactions.
    // CanMilk() blocks the scene when combat consent is enabled and either the
    // player or the target is fighting. It does not roll chance.
    [[nodiscard]] bool CanMilk(RE::Actor* a_target);

    // Chance modifier in percentage points from relationship (static
    // BGSRelationship level), a recent milking and cached OSL arousal.
    [[nodiscard]] double ChanceModifier(RE::Actor* a_target);

    // Records that a milking scene started with this NPC, so the recent
    // milking penalty can apply on the next attempt.
    void OnMilkingStarted(RE::Actor* a_target);
}
