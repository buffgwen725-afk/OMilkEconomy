// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace RE
{
    class Actor;
    class AlchemyItem;
}

namespace OME::Economy
{
    // Speech-scaled sell price for a_jar x a_count (vanilla-like 50%..100% of
    // the item value between Speech 0 and 100). 0 for invalid/valueless items.
    [[nodiscard]] int PriceFor(RE::Actor* a_seller, RE::AlchemyItem* a_jar, std::int32_t a_count);

    // Player -> NPC private sale (dialogue): removes the jars from the player,
    // the buyer receives and drinks them, the buyer pays the Speech-scaled
    // price and OME_MilkSold is published exactly once. Main thread only.
    // Exotic acceptance for merchant barter is enforced by the container hook;
    // this is a direct private sale to any NPC (P320/P324).
    bool SellJarToNPC(RE::Actor* a_buyer, RE::AlchemyItem* a_jar, std::int32_t a_count);

    // Sells one jar, choosing the most valuable OME jar the buyer can afford.
    // Used by dialogue fragments that should not ask the player to pick a form.
    bool SellBestJarToNPC(RE::Actor* a_buyer);
}
