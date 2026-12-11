// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace OME::NpcSales
{
    // Background Milk Maid -> local NPC sales. Called from the lazy production
    // heartbeat: each tracked NPC Milk Maid above the configured fullness
    // threshold sells half of it to a nearby buyer with enough gold; the buyer
    // receives and drinks the jar and OME_MilkSold is published. If no buyer
    // exists, a configurable vendor cooldown is set and nothing is spammed.
    // Main thread only.
    void Process();
}
