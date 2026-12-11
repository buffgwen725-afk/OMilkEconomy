// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Market.h"

#include "OME/Config.h"
#include "OME/Factions.h"
#include "OME/State.h"
#include "OME/Traits.h"
#include "OME/VanillaSkills.h"

#include <RE/A/Actor.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESFaction.h>
#include <RE/T/TESNPC.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>

namespace
{
    constexpr double kPi = 3.14159265358979323846;

    [[nodiscard]] std::string lower(std::string_view a_text)
    {
        std::string out{ a_text };
        std::transform(out.begin(), out.end(), out.begin(),
            [](unsigned char a_char) {
                return static_cast<char>(std::tolower(a_char));
            });
        return out;
    }

    [[nodiscard]] bool contains(std::string_view a_text,
        std::string_view a_needle)
    {
        return a_text.find(a_needle) != std::string_view::npos;
    }

    template <std::size_t N>
    bool inAnyFaction(RE::Actor* a_actor,
        const std::array<RE::FormID, N>& a_ids)
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data || !a_actor) {
            return false;
        }
        for (const auto id : a_ids) {
            auto* faction = data->LookupForm<RE::TESFaction>(
                id, "Skyrim.esm");
            if (faction && a_actor->IsInFaction(faction)) {
                return true;
            }
        }
        return false;
    }

    // Vanilla job factions, ordered from the most specific profession to the
    // generic merchant faction.
    constexpr std::array<RE::FormID, 6> kCaravanFactions{
        0x000EB091,  // KhajiitCaravanFaction
        0x00074351,  // CaravanALeader
        0x00074352,  // CaravanBLeader
        0x00074354,  // CaravanCLeader
        0x00072FE8,  // CaravanMerchant
        0x00072FE9   // CaravanGuard
    };

    constexpr std::array<RE::FormID, 8> kAlchemistFactions{
        0x0005091C,  // JobApothecaryFaction
        0x00045F67,  // WindhelmApothecaryFaction
        0x000C6469,  // ServicesSpouseRiftenApothecary
        0x000C6464,  // ServicesSpouseWindhelmApothecary
        0x000C645F,  // ServicesSpouseSolitudeApothecary
        0x000C645A,  // ServicesSpouseWhiterunApothecary
        0x000C6458,  // ServicesSpouseMarkarthApothecary
        0x0009DA2E   // ServicesDawnstarUsefulThingsApothecary
    };

    constexpr std::array<RE::FormID, 8> kInnkeeperFactions{
        0x0005091B,  // JobInnkeeperFaction
        0x000C646B,  // ServicesSpouseRiftenInnkeeper
        0x000C6466,  // ServicesSpouseWindhelmInnkeeper
        0x000C6461,  // ServicesSpouseSolitudeInnkeeper
        0x000C645C,  // ServicesSpouseWhiterunInnkeeper
        0x000C6459,  // ServicesSpouseMarkarthInnkeeper
        0x00089977,  // KynesgroveBraidwoodInnkeeperFaction
        0x00045F63   // WindhelmCornerclubInnkeeperFaction
    };

    constexpr std::array<RE::FormID, 16> kBlacksmithFactions{
        0x0005091D,  // JobBlacksmithFaction
        0x000C646A,  // ServicesSpouseRiftenBlacksmith
        0x000C6465,  // ServicesSpouseWindhelmBlacksmith
        0x000C6460,  // ServicesSpouseSolitudeBlacksmith
        0x000C645B,  // ServicesSpouseWhiterunBlacksmith
        0x000C6455,  // ServicesSpouseMarkarthBlacksmith
        0x000A6C03,  // ServicesSolitudeBlacksmith
        0x000A3F1A,  // ServicesWindhelmBlacksmith
        0x0009E46C,  // ServicesMorKhazgurBlacksmith
        0x0009E12C,  // ServicesDushnikhYalBlacksmith
        0x00094390,  // ServicesMarkarthBlacksmith
        0x0007277B,  // ServicesFalkreathBlacksmith
        0x000647A1,  // ServicesMarkarthCastleBlacksmith
        0x000F9AB3,  // MarkarthCastleBlacksmithFaction
        0x000C13CD,  // SolitudeBlacksmithFaction
        0x0009C754   // WindhelmBlacksmithFaction
    };

    constexpr std::array<RE::FormID, 3> kFletcherFactions{
        0x00051592,  // JobFletcherFaction
        0x000C13E5,  // SolitudeFletcherFaction
        0x000B2037   // ServicesSolitudeFletcher
    };

    constexpr std::array<RE::FormID, 1> kTailorFactions{
        0x000806A8   // JobTailorFaction
    };

    constexpr std::array<RE::FormID, 2> kFoodFactions{
        0x0009437F,  // ServicesMarkarthFoodMerchant
        0x0007F6BE   // JobStreetVendorFaction
    };

    constexpr std::array<RE::FormID, 1> kGeneralMerchantFactions{
        0x00051596   // JobMerchantFaction
    };
}

namespace OME::Market
{
    City FromLocation(std::string_view a_location)
    {
        const auto text = lower(a_location);
        if (contains(text, "whiterun")) {
            return City::Whiterun;
        }
        if (contains(text, "solitude")) {
            return City::Solitude;
        }
        if (contains(text, "windhelm")) {
            return City::Windhelm;
        }
        if (contains(text, "riften")) {
            return City::Riften;
        }
        if (contains(text, "markarth")) {
            return City::Markarth;
        }
        if (contains(text, "falkreath")) {
            return City::Falkreath;
        }
        if (contains(text, "dawnstar")) {
            return City::Dawnstar;
        }
        if (contains(text, "winterhold")) {
            return City::Winterhold;
        }
        if (contains(text, "morthal")) {
            return City::Morthal;
        }
        return City::Unknown;
    }

    const char* CityName(City a_city)
    {
        switch (a_city) {
        case City::Whiterun:
            return "Whiterun";
        case City::Solitude:
            return "Solitude";
        case City::Windhelm:
            return "Windhelm";
        case City::Riften:
            return "Riften";
        case City::Markarth:
            return "Markarth";
        case City::Falkreath:
            return "Falkreath";
        case City::Dawnstar:
            return "Dawnstar";
        case City::Winterhold:
            return "Winterhold";
        case City::Morthal:
            return "Morthal";
        default:
            return "Unknown";
        }
    }

    double PriceMultiplier(City a_city)
    {
        switch (a_city) {
        case City::Solitude:
            return 1.15;
        case City::Whiterun:
            return 1.05;
        case City::Markarth:
            return 1.00;
        case City::Windhelm:
            return 0.95;
        case City::Riften:
            return 0.90;
        case City::Falkreath:
            return 0.90;
        case City::Dawnstar:
            return 0.85;
        case City::Winterhold:
            return 0.85;
        case City::Morthal:
            return 0.80;
        default:
            return 1.00;
        }
    }

    double SaturationMultiplier(City a_city, double a_now)
    {
        const auto& economy = OME::Config::Get().economy;
        if (!economy.marketSaturationEnabled || a_city == City::Unknown) {
            return 1.0;
        }
        const auto market = OME::State::InspectMarket(
            static_cast<int>(a_city));
        if (market.updatedAt <= 0.0 || a_now < market.updatedAt) {
            return 1.0;
        }

        double sold = market.soldUnits;
        if (economy.marketSaturationRecoveryHours > 0.0) {
            sold *= (std::max)(0.0,
                1.0 - (a_now - market.updatedAt) /
                          economy.marketSaturationRecoveryHours);
        }
        const double penalty = (std::min)(
            economy.marketSaturationMaxPenaltyPercent / 100.0,
            sold * economy.marketSaturationPenaltyPerLiterPercent / 100.0);
        return (std::clamp)(1.0 - penalty, 0.5, 1.0);
    }

    void RecordSale(City a_city, double a_liters, double a_now)
    {
        if (a_city == City::Unknown || a_liters <= 0.0 ||
            !OME::Config::Get().economy.marketSaturationEnabled) {
            return;
        }
        OME::State::AddMarketSale(
            static_cast<int>(a_city), a_liters, a_now);
    }

    VendorType VendorTypeOf(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return VendorType::Unknown;
        }
        if (inAnyFaction(a_actor, kCaravanFactions)) {
            return VendorType::Caravan;
        }
        if (inAnyFaction(a_actor, kAlchemistFactions)) {
            return VendorType::Alchemist;
        }
        if (inAnyFaction(a_actor, kInnkeeperFactions)) {
            return VendorType::Innkeeper;
        }
        if (inAnyFaction(a_actor, kBlacksmithFactions)) {
            return VendorType::Blacksmith;
        }
        if (inAnyFaction(a_actor, kFletcherFactions)) {
            return VendorType::Fletcher;
        }
        if (inAnyFaction(a_actor, kTailorFactions)) {
            return VendorType::Tailor;
        }
        if (inAnyFaction(a_actor, kFoodFactions)) {
            return VendorType::Food;
        }
        if (inAnyFaction(a_actor, kGeneralMerchantFactions)) {
            return VendorType::General;
        }
        return VendorType::Unknown;
    }

    const char* VendorTypeName(VendorType a_type)
    {
        switch (a_type) {
        case VendorType::Alchemist:
            return "alchemist";
        case VendorType::Innkeeper:
            return "innkeeper";
        case VendorType::Food:
            return "food vendor";
        case VendorType::General:
            return "general merchant";
        case VendorType::Fletcher:
            return "fletcher";
        case VendorType::Tailor:
            return "tailor";
        case VendorType::Blacksmith:
            return "blacksmith";
        case VendorType::Caravan:
            return "caravan trader";
        default:
            return "trader";
        }
    }

    double VendorTypePriceMultiplier(VendorType a_type)
    {
        const auto& economy = OME::Config::Get().economy;
        switch (a_type) {
        case VendorType::Alchemist:
            return economy.vendorPriceAlchemist;
        case VendorType::Innkeeper:
            return economy.vendorPriceInnkeeper;
        case VendorType::Food:
            return economy.vendorPriceFood;
        case VendorType::General:
            return economy.vendorPriceGeneral;
        case VendorType::Fletcher:
            return economy.vendorPriceFletcher;
        case VendorType::Tailor:
            return economy.vendorPriceTailor;
        case VendorType::Blacksmith:
            return economy.vendorPriceBlacksmith;
        case VendorType::Caravan:
            return economy.vendorPriceCaravan;
        default:
            return 1.0;
        }
    }

    double VendorTypePurchaseBonus(VendorType a_type)
    {
        switch (a_type) {
        case VendorType::Alchemist:
            return 10.0;
        case VendorType::Innkeeper:
            return 5.0;
        case VendorType::Food:
            return 5.0;
        case VendorType::General:
            return 0.0;
        case VendorType::Fletcher:
            return -5.0;
        case VendorType::Tailor:
            return -5.0;
        case VendorType::Blacksmith:
            return -10.0;
        case VendorType::Caravan:
            return 5.0;
        default:
            return 0.0;
        }
    }

    double DemandTrend(City a_city, bool a_milk, double a_now)
    {
        const auto& economy = OME::Config::Get().economy;
        const double period = static_cast<double>(
            (std::max)(1, economy.npcPurchaseTrendPeriodHours));
        const double cityPhase = static_cast<double>(
            static_cast<int>(a_city)) * 0.7;
        const double fluidPhase = a_milk ? 0.0 : kPi * 0.5;
        const double phase = a_now / period * 2.0 * kPi + cityPhase +
                             fluidPhase;
        return std::sin(phase) * economy.npcPurchaseTrendRangePercent;
    }

    double BuyerPreference(RE::Actor* a_buyer, bool a_milk)
    {
        if (!a_buyer) {
            return 0.0;
        }
        const bool futa = OME::Factions::IsFuta(a_buyer);
        const bool female = OME::Factions::IsFemale(a_buyer);
        const bool male = OME::Factions::IsMale(a_buyer);
        double base = 0.0;
        if (futa) {
            base = 5.0;
        } else if (female) {
            base = a_milk ? 8.0 : -4.0;
        } else if (male) {
            base = a_milk ? -4.0 : 8.0;
        }
        // Deterministic individual taste: -3..+3 percentage points.
        const int quirk = static_cast<int>(
            (a_buyer->GetFormID() >> 4) % 7) - 3;
        return base + static_cast<double>(quirk);
    }

    double PlayerSpeech()
    {
        const auto& dialogue = OME::Config::Get().dialogue;
        if (const int skill = OME::VanillaSkills::EffectiveSkill(
                OME::VanillaSkills::Skill::Speech);
            skill >= 0) {
            return (std::clamp)(static_cast<double>(skill), 0.0, 100.0);
        }
        return (std::clamp)(dialogue.speechValue, 0.0, 100.0);
    }

    double PurchaseChance(RE::Actor* a_seller, RE::Actor* a_buyer,
        const State::ActorState& a_state, std::string_view a_location,
        bool a_milk, std::uint32_t a_qualityTier, double a_now)
    {
        (void)a_seller;
        const auto& economy = OME::Config::Get().economy;
        double chance = static_cast<double>(
            economy.npcPurchaseBaseChancePercent);
        chance += static_cast<double>(a_state.vendorSkill) *
                  economy.npcPurchaseVendorSkillScale;
        chance += PlayerSpeech() * economy.npcPurchasePlayerSpeechScale;
        chance += DemandTrend(FromLocation(a_location), a_milk, a_now);
        chance += BuyerPreference(a_buyer, a_milk);
        if (a_buyer) {
            chance += VendorTypePurchaseBonus(VendorTypeOf(a_buyer));
        }
        chance += static_cast<double>(a_qualityTier) *
                  economy.npcPurchaseQualityBonusPerTier;
        chance += (a_state.managedMorale - 50.0) * 0.10;
        chance += OME::Traits::PurchaseChanceBonus(a_state.traits);
        if (a_buyer) {
            if (const auto buyerState =
                    OME::State::Find(a_buyer->GetFormID());
                buyerState) {
                chance += buyerState->milkAddiction * 100.0 *
                          economy.addictionSaleBonusPercent / 100.0;
            }
        }
        return (std::clamp)(chance, 5.0, 95.0);
    }
}

