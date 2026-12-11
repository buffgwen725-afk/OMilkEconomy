// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::NpcSales
{
    // Background Milk Maid -> local NPC sales. Called from the lazy production
    // heartbeat: each tracked NPC Milk Maid above the configured fullness
    // threshold sells half of it to a nearby buyer with enough gold; the buyer
    // receives and drinks the jar and OME_MilkSold is published. If no buyer
    // exists, a configurable vendor cooldown is set and nothing is spammed.
    // Main thread only.
    void Process();

    // Off-screen catch-up: simulates abstract-buyer sales for the elapsed game
    // hours after production has been advanced on cell entry. Uses the same
    // MakeOffer volume/skill/variance rules, without creating a visible buyer.
    void CatchUp(RE::Actor* a_actor, double a_deltaHours);
}
