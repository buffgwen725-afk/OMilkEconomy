// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Economy.h"
#include "OME/Management.h"
#include "OME/Market.h"

#include "OME/Arousal.h"
#include "OME/Config.h"
#include "OME/Driver.h"
#include "OME/Events.h"
#include "OME/Items.h"
#include "OME/Locale.h"
#include "OME/Notifications.h"
#include "OME/Quality.h"
#include "OME/State.h"
#include "OME/Traits.h"

#include <RE/A/Actor.h>
#include <RE/A/AlchemyItem.h>
#include <RE/I/ItemRemoveReason.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESFaction.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESObjectMISC.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
    RE::TESObjectMISC* GoldForm()
    {
        auto* form = RE::TESForm::LookupByID(0x0000000F);
        return form ? form->As<RE::TESObjectMISC>() : nullptr;
    }

    // Factions that qualify as alchemist / Khajiit-caravan buyers for exotic
    // jars. Keep this in sync with the merchant-chest whitelist in Items.cpp.
    constexpr std::array<RE::FormID, 14> kExoticVendorFactions{
        0x0005091C, // JobApothecaryFaction
        0x00045F67, // WindhelmApothecaryFaction
        0x000C6469, // ServicesSpouseRiftenApothecary
        0x000C6464, // ServicesSpouseWindhelmApothecary
        0x000C645F, // ServicesSpouseSolitudeApothecary
        0x000C645A, // ServicesSpouseWhiterunApothecary
        0x000C6458, // ServicesSpouseMarkarthApothecary
        0x0009DA2E, // ServicesDawnstarUsefulThingsApothecary
        0x000EB091, // KhajiitCaravanFaction
        0x00074351, // CaravanALeader
        0x00074352, // CaravanBLeader
        0x00074354, // CaravanCLeader
        0x00072FE8, // CaravanMerchant
        0x00072FE9  // CaravanGuard
    };

    bool IsExoticVendorNPC(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        auto* handler = RE::TESDataHandler::GetSingleton();
        if (!handler) {
            return false;
        }
        for (const auto id : kExoticVendorFactions) {
            auto* faction = handler->LookupForm<RE::TESFaction>(id, "Skyrim.esm");
            if (faction && a_actor->IsInFaction(faction)) {
                return true;
            }
        }
        return false;
    }

    // Merchants keep their spendable gold in the vendor chest instead of the
    // actor inventory. Private dialogue sales must count and debit both so
    // innkeepers and shopkeepers can actually buy.
    RE::TESObjectREFR* MerchantGoldContainer(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return nullptr;
        }
        RE::TESObjectREFR* container = nullptr;
        // Alias factions (innkeepers, modded vendors) are not always returned
        // by GetVendorFaction, so scan every faction with a merchant chest.
        a_actor->VisitFactions(
            [&](RE::TESFaction* a_faction, std::int8_t a_rank) -> bool {
                if (a_rank < 0 || !a_faction) {
                    return false;
                }
                auto* candidate = a_faction->vendorData.merchantContainer;
                if (candidate && candidate != a_actor) {
                    container = candidate;
                    return true;
                }
                return false;
            });
        if (!container) {
            auto* vendor = a_actor->GetVendorFaction();
            auto* candidate =
                vendor ? vendor->vendorData.merchantContainer : nullptr;
            if (candidate && candidate != a_actor) {
                container = candidate;
            }
        }
        return container;
    }

    std::int32_t ContainerGold(RE::TESObjectREFR* a_container,
        RE::TESBoundObject* a_gold)
    {
        if (!a_container || !a_gold) {
            return 0;
        }
        const auto counts = a_container->GetInventoryCounts();
        const auto it = counts.find(a_gold);
        return it != counts.end() ? static_cast<std::int32_t>(it->second) : 0;
    }

    std::int32_t AvailableGold(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0;
        }
        auto* gold = GoldForm();
        if (!gold) {
            return 0;
        }
        std::int32_t total = a_actor->GetGoldAmount();
        if (auto* container = MerchantGoldContainer(a_actor)) {
            total += ContainerGold(container, gold);
        }
        return total;
    }

    std::int32_t DebitGold(RE::Actor* a_actor, std::int32_t a_amount,
        RE::PlayerCharacter* a_player)
    {
        auto* gold = GoldForm();
        if (!a_actor || !gold || a_amount <= 0) {
            return 0;
        }
        std::int32_t paid = 0;
        std::int32_t remaining = a_amount;
        if (auto* container = MerchantGoldContainer(a_actor)) {
            const auto stored = ContainerGold(container, gold);
            const auto take = (std::min)(remaining, stored);
            if (take > 0) {
                (void)container->RemoveItem(gold, take,
                    RE::ITEM_REMOVE_REASON::kSelling, nullptr, a_player);
                remaining -= take;
                paid += take;
            }
        }
        if (remaining > 0) {
            const auto stored = a_actor->GetGoldAmount();
            const auto take = (std::min)(remaining, stored);
            if (take > 0) {
                (void)a_actor->RemoveItem(gold, take,
                    RE::ITEM_REMOVE_REASON::kSelling, nullptr, a_player);
                paid += take;
            }
        }
        return paid;
    }

    // The generic container sink must not publish a second OME_MilkSold for
    // the items moved by the private-sale transaction.
    struct SaleSuppression
    {
        SaleSuppression() { OME::Items::SuppressSaleEvents(true); }
        ~SaleSuppression() { OME::Items::SuppressSaleEvents(false); }
    };
}

namespace OME::Economy
{
    int PriceFor(RE::Actor* a_seller, RE::AlchemyItem* a_jar, std::int32_t a_count)
    {
        if (!a_jar || a_count <= 0) {
            return 0;
        }
        const auto base = a_jar->GetGoldValue() * a_count;
        if (base <= 0) {
            return 0;
        }

        // Quality is derived from the seller's lifetime extracted total and
        // uses the jar's fluid (milk/futanari milk/semen/futanari semen).
        double qualityMultiplier = 1.0;
        if (const auto index = OME::Items::IndexOf(a_jar); index) {
            const auto fluid = OME::Items::FluidAt(*index);
            qualityMultiplier = OME::Quality::PriceMultiplier(
                OME::Quality::ForActor(a_seller, fluid));
        }

        // Speech scaling is temporarily disabled: reading ActorValue from the
        // Papyrus-native path crashed on a null value owner in live testing.
        // Keep the vanilla base sell factor (50%) until the read is moved to a
        // safe main-thread boundary.
        double traitMultiplier = 1.0;
        if (a_seller) {
            if (const auto state =
                    OME::State::Find(a_seller->GetFormID());
                state) {
                traitMultiplier =
                    OME::Traits::SalePriceMultiplier(state->traits);
            }
        }
        constexpr double kBaseSellFactor = 0.5;
        return (std::max)(1, static_cast<int>(std::floor(
            static_cast<double>(base) * kBaseSellFactor * qualityMultiplier *
            traitMultiplier)));
    }

    bool SellJarToNPC(RE::Actor* a_buyer, RE::AlchemyItem* a_jar, std::int32_t a_count)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_buyer || !a_jar || a_count <= 0 || a_buyer == player) {
            return false;
        }
        if (!OME::Items::IsAvailable()) {
            SKSE::log::info("OME: sale aborted: jar items unavailable");
            return false;
        }
        const auto index = OME::Items::IndexOf(a_jar);
        if (!index) {
            SKSE::log::info("OME: sale aborted: jar '{}' not indexed",
                a_jar->GetName());
            return false;
        }
        // Exotic fluids are only traded by alchemists and Khajiit caravans,
        // including private dialogue sales (user rule; stricter than P320 for
        // exotics, while plain milk remains available to any NPC).
        if (OME::Items::IsExoticAt(*index) && !IsExoticVendorNPC(a_buyer)) {
            SKSE::log::info(
                "OME: exotic jar '{}' private sale refused (buyer {:08X} is not an alchemist/caravan)",
                a_jar->GetName(), a_buyer->GetFormID());
            return false;
        }
        const auto held = player->GetItemCount(a_jar);
        if (held < a_count) {
            SKSE::log::info("OME: sale aborted: player holds {} < {} of '{}'",
                held, a_count, a_jar->GetName());
            return false;
        }

        auto* gold = GoldForm();
        if (!gold) {
            SKSE::log::error("OME: Septim form unavailable; NPC sale aborted");
            return false;
        }

        const int basePrice = PriceFor(player, a_jar, a_count);
        if (basePrice <= 0) {
            SKSE::log::info("OME: sale aborted: base price 0 for '{}' (value {})",
                a_jar->GetName(), a_jar->GetGoldValue());
            return false;
        }
        const auto city = OME::Market::FromLocation(
            OME::Management::LocationName(a_buyer));
        const auto vendorType = OME::Market::VendorTypeOf(a_buyer);
        const auto now = OME::State::CurrentGameTime();
        const int price = (std::max)(1, static_cast<int>(std::floor(
            static_cast<double>(basePrice) *
            OME::Market::PriceMultiplier(city) *
            OME::Market::SaturationMultiplier(city, now) *
            OME::Market::VendorTypePriceMultiplier(vendorType))));
        const auto available = AvailableGold(a_buyer);
        SKSE::log::info(
            "OME: sale price {} for '{}' x{} to {:08X} (buyer gold {})",
            price, a_jar->GetName(), a_count, a_buyer->GetFormID(), available);

        {
            SaleSuppression guard;
            // Remove first (newContainer = 0, ignored by the generic sink) and
            // add to the buyer separately. This stays correct even if the
            // engine queues the container-changed event.
            (void)player->RemoveItem(a_jar, a_count, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
            a_buyer->AddObjectToContainer(a_jar, nullptr, a_count, nullptr);
        }
        OME::Market::RecordSale(city,
            static_cast<double>(a_count) *
                OME::Config::Get().economy.jarLitersPerJar,
            now);

        // The buyer receives and drinks the jars; potion/food effects apply.
        for (std::int32_t i = 0; i < a_count; ++i) {
            if (!a_buyer->DrinkPotion(a_jar, nullptr)) {
                SKSE::log::warn("OME: buyer {:08X} failed to drink '{}'",
                    a_buyer->GetFormID(), a_jar->GetName());
            }
        }

        // The drink stirs the buyer's blood when OSL Aroused is present.
        OME::Arousal::Apply(a_buyer, *index, a_count);

        // Dialogue sales do not gate on the buyer's purse. Debit whatever the
        // buyer/merchant chest actually holds and cover any shortfall so the
        // player always receives the advertised price.
        const auto paid = DebitGold(a_buyer, price, player);
        if (paid < price) {
            if (gold) {
                player->AddObjectToContainer(
                    gold, nullptr, price - paid, nullptr);
            }
            SKSE::log::info(
                "OME: dialogue sale shortfall {} gold covered for buyer {:08X}",
                price - paid, a_buyer->GetFormID());
        }

        // OME fluid state for the drinker, separate from the ALCH effects.
        const double unitsPerLiter =
            static_cast<double>((std::max)(1, OME::Config::Get().production.unitsPerLiter));
        const double units = static_cast<double>(a_count) *
            OME::Config::Get().economy.jarLitersPerJar * unitsPerLiter;
        (void)OME::Driver::ApplyDose(a_buyer, units, OME::Items::FluidAt(*index), 0);

        OME::Events::MilkSold sold;
        sold.seller = player;
        sold.buyer = a_buyer;
        sold.liters = static_cast<double>(a_count) * OME::Config::Get().economy.jarLitersPerJar;
        sold.gold = price;
        sold.fluid = OME::Items::FluidAt(*index);
        sold.reason = OME::Locale::Get("reason.sale");
        sold.threadId = 0;
        sold.gameTimestamp = OME::State::CurrentGameTime();
        OME::Events::Send(sold);

        SKSE::log::info(
            "OME: OME_MilkSold (NPC dialogue sale): '{}' x{} to {:08X} ({:.1f} L, {} gold)",
            a_jar->GetName(), a_count, a_buyer->GetFormID(), sold.liters, price);
        return true;
    }

    bool SellBestJarToNPC(RE::Actor* a_buyer)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_buyer || a_buyer == player || !OME::Items::IsAvailable()) {
            return false;
        }

        RE::AlchemyItem* best = nullptr;
        int              bestPrice = 0;
        for (int i = 0; i < static_cast<int>(OME::Items::ItemCount()); ++i) {
            auto* jar = OME::Items::FormAt(i);
            if (!jar || player->GetItemCount(jar) <= 0) {
                continue;
            }
            if (OME::Items::IsExoticAt(i) && !IsExoticVendorNPC(a_buyer)) {
                continue;
            }
            const int price = PriceFor(player, jar, 1);
            if (price > bestPrice) {
                best = jar;
                bestPrice = price;
            }
        }
        if (!best) {
            OME::Notifications::QueueLocalized(
                OME::Notifications::Level::Info, "dialogue.saleRefused",
                a_buyer->GetName(), false);
            SKSE::log::info(
                "OME: no sellable jar for buyer {:08X}",
                a_buyer->GetFormID());
            return false;
        }
        return SellJarToNPC(a_buyer, best, 1);
    }
}

