// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string_view>

namespace RE
{
    class Actor;
}

namespace OME::State
{
    struct ActorState;
}

namespace OME::Market
{
    enum class City : std::uint8_t
    {
        Unknown = 0,
        Whiterun,
        Solitude,
        Windhelm,
        Riften,
        Markarth,
        Falkreath,
        Dawnstar,
        Winterhold,
        Morthal
    };

    enum class VendorType : std::uint8_t
    {
        Unknown = 0,
        Alchemist,
        Innkeeper,
        Food,
        General,
        Fletcher,
        Tailor,
        Blacksmith,
        Caravan
    };

    [[nodiscard]] City        FromLocation(std::string_view a_location);
    [[nodiscard]] const char* CityName(City a_city);
    // Buyer profession from the vanilla job factions: alchemists pay more for
    // ingredients, innkeepers for drinks, blacksmiths/tailors less.
    [[nodiscard]] VendorType  VendorTypeOf(RE::Actor* a_actor);
    [[nodiscard]] const char* VendorTypeName(VendorType a_type);
    [[nodiscard]] double      VendorTypePriceMultiplier(VendorType a_type);
    // Small purchase-chance bonus in percentage points by buyer profession.
    [[nodiscard]] double      VendorTypePurchaseBonus(VendorType a_type);
    // Static city wealth: Solitude pays more, the poorer holds pay less.
    [[nodiscard]] double PriceMultiplier(City a_city);
    // Recent-sale saturation: 1.0 = no penalty, lower values reduce the price.
    // Each city tracks litres sold and recovers over the configured hours.
    [[nodiscard]] double SaturationMultiplier(City a_city, double a_now);
    void RecordSale(City a_city, double a_liters, double a_now);
    // Deterministic 7-day demand wave per city and fluid, in percentage
    // points. No save state is needed; the same game hour gives the same
    // trend on every load.
    [[nodiscard]] double DemandTrend(City a_city, bool a_milk, double a_now);
    // Buyer preference in percentage points: women prefer milk, men prefer
    // semen, futa are neutral-positive, plus a small deterministic quirk per
    // NPC so the player can learn individual tastes.
    [[nodiscard]] double BuyerPreference(RE::Actor* a_buyer, bool a_milk);
    // Player Speech from vanilla skills when available, otherwise the
    // configured dialogue Speech proxy.
    [[nodiscard]] double PlayerSpeech();
    // Chance (%) that a local buyer purchases the offer. Includes the maid's
    // salesmanship, the player's Speech, city demand, buyer preference,
    // quality and the buyer's milk addiction.
    [[nodiscard]] double PurchaseChance(RE::Actor* a_seller, RE::Actor* a_buyer,
        const State::ActorState& a_state, std::string_view a_location,
        bool a_milk, std::uint32_t a_qualityTier, double a_now);
}
