// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Fluid.h"

#include <cstdint>

namespace RE
{
    class Actor;
    class AlchemyItem;
}

namespace OME::Dialogue
{
    // True when the actor is a permanent Milk Maid or an integrated pregnant
    // actor (FMR).
    [[nodiscard]] bool IsMilkSource(RE::Actor* a_actor);

    // Chance the player sees in a dialogue check (0..100).
    [[nodiscard]] int MilkingChance(RE::Actor* a_target, bool a_playerIsSource);
    [[nodiscard]] int SaleChance(RE::Actor* a_buyer);

    // Rolls the player-initiated milking request. a_playerIsSource selects
    // "may I milk you?"; otherwise it is "will you milk me?". On failure the
    // target enters its configured refusal cooldown.
    bool MilkingCheck(RE::Actor* a_target, bool a_playerIsSource);

    // Rolls the sale proposal and, on success, performs the normal private sale
    // (jar + gold + buyer drinks). Returns true only when the sale completed.
    bool ProposeSale(RE::Actor* a_buyer, RE::AlchemyItem* a_jar, std::int32_t a_count);
    bool ProposeBestSale(RE::Actor* a_buyer);

    // Rents a room from the innkeeper: charges RoomCost and assigns a bed.
    bool RentRoom(RE::Actor* a_innkeeper);

    // Administer a Dense jar to an NPC by conversation. Dense is the
    // triple-potency fluid; it never converts instantly. On success the NPC
    // drinks the jar and receives the OME Dense dose + OSL arousal.
    [[nodiscard]] int DenseChance(RE::Actor* a_target);
    bool AdministerDense(RE::Actor* a_target);

    // Player milk-offer compulsion: at/above the configured addiction percent
    // the player cannot refuse an offered drink. TryPlayerCompelledMilk()
    // performs the extraction + dose; AcceptMilkOffer() is the normal accept
    // path for dialogue fragments when the player is still below the threshold.
    [[nodiscard]] bool IsPlayerMilkCompelled();
    bool TryPlayerCompelledMilk(RE::Actor* a_source);
    bool AcceptMilkOffer(RE::Actor* a_source, double a_units);
    // Correct fluid for the source actor: Milk/FutanariMilk for breast milk,
    // Semen/FutanariSemen for the semen reserve. units <= 0 uses the configured
    // offer dose for that fluid.
    bool AcceptFluidOffer(RE::Actor* a_source, double a_units, Fluid a_fluid);
    bool AcceptSemenOffer(RE::Actor* a_source, double a_units);

    // Periodic NPC -> player offer scan (called from the production driver).
    // Shows a native message box, or auto-drinks when the player is compelled.
    void TickMilkOffers();

    // Drops expired milk/sale/dense cooldown entries; call on cell load so a
    // long session does not retain one map entry per actor ever refused.
    void PruneExpiredCooldowns(double a_now);
}
