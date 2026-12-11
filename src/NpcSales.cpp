// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/NpcSales.h"

#include "OME/Arousal.h"
#include "OME/Config.h"
#include "OME/Engine.h"
#include "OME/Events.h"
#include "OME/Items.h"
#include "OME/Locale.h"
#include "OME/State.h"

#include <RE/A/Actor.h>
#include <RE/B/BSContainer.h>
#include <RE/I/ItemRemoveReason.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/P/ProcessLists.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESObjectMISC.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace
{
    RE::TESObjectMISC* GoldForm()
    {
        auto* form = RE::TESForm::LookupByID(0x0000000F);
        return form ? form->As<RE::TESObjectMISC>() : nullptr;
    }

    RE::Actor* ActorFromKey(const std::string& a_key)
    {
        try {
            const auto id = static_cast<RE::FormID>(std::stoul(a_key, nullptr, 16));
            auto*      form = RE::TESForm::LookupByID(id);
            return form ? form->As<RE::Actor>() : nullptr;
        } catch (...) {
            return nullptr;
        }
    }

    int JarIndexForRace(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0;
        }
        auto* race = a_actor->GetRace();
        if (!race) {
            return 0;
        }
        const char* id = race->GetFormEditorID();
        if (!id) {
            return 0;
        }
        const std::string_view raceID(id);
        if (raceID == "NordRace") return 1;
        if (raceID == "ImperialRace") return 2;
        if (raceID == "BretonRace") return 3;
        if (raceID == "RedguardRace") return 4;
        if (raceID == "AltmerRace") return 5;
        if (raceID == "BosmerRace") return 6;
        if (raceID == "DunmerRace") return 7;
        if (raceID == "OrsimerRace") return 8;
        if (raceID == "ArgonianRace") return 9;
        if (raceID == "KhajiitRace") return 10;
        return 0;
    }

    const OME::FluidSetting* MilkSetting()
    {
        const auto& fluids = OME::Config::Get().economy.fluids;
        const auto  it = std::find_if(fluids.begin(), fluids.end(), [](const auto& a_fluid) {
            return a_fluid.id == 0;
        });
        return it != fluids.end() ? &*it : nullptr;
    }

    RE::Actor* FindBuyer(RE::Actor* a_seller, int a_price, float a_radius)
    {
        auto* lists = RE::ProcessLists::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!lists || !player) {
            return nullptr;
        }

        RE::Actor* best = nullptr;
        float      bestDistance = a_radius;
        lists->ForAllActors([&](RE::Actor* a_actor) {
            if (!a_actor || a_actor == a_seller || a_actor == player || a_actor->IsDead()) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            if (!a_actor->GetParentCell() || a_actor->GetParentCell() != a_seller->GetParentCell()) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            const auto distance = a_actor->GetPosition().GetDistance(a_seller->GetPosition());
            if (distance > bestDistance) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            if (a_actor->GetGoldAmount() < a_price) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            best = a_actor;
            bestDistance = distance;
            return RE::BSContainer::ForEachResult::kContinue;
        });
        return best;
    }
}

namespace OME::NpcSales
{
    void Process()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->GetParentCell() || !OME::Items::IsAvailable()) {
            return;
        }

        const auto& economy = OME::Config::Get().economy;
        const auto* milk = MilkSetting();
        auto*       gold = GoldForm();
        if (!milk || !gold) {
            return;
        }

        const auto now = OME::State::CurrentGameTime();
        const auto keys = OME::State::Keys();
        for (const auto& key : keys) {
            const auto state = OME::State::Find(key);
            if (!state || !state->isMilkMaid) {
                continue;
            }
            auto* seller = ActorFromKey(key);
            if (!seller || seller == player || seller->IsDead() || !seller->GetParentCell()) {
                continue;
            }
            if (state->vendorCooldownUntil > now) {
                continue;
            }

            const auto capacity = OME::Engine::CapacityUnits(state->totalProducedUnits);
            if (capacity <= 0.0) {
                continue;
            }
            const auto fullnessPercent = state->fullnessUnits / capacity * 100.0;
            if (fullnessPercent < static_cast<double>(economy.npcSaleThresholdPercent)) {
                continue;
            }

            const auto unitsPerLiter = static_cast<double>((std::max)(1, OME::Config::Get().production.unitsPerLiter));
            const auto soldUnits = state->fullnessUnits * economy.npcSaleFractionOfFullness;
            if (soldUnits <= 0.0) {
                continue;
            }
            const auto liters = soldUnits / unitsPerLiter;
            const int  price = (std::max)(1, OME::Engine::SaleGold(liters, *milk));

            auto* buyer = FindBuyer(seller, price, static_cast<float>(economy.npcSaleRadius));
            if (!buyer) {
                OME::State::Mutate(key, [&](OME::State::ActorState& a_state) {
                    a_state.vendorCooldownUntil = now + static_cast<double>(economy.npcSaleCooldownHours);
                });
                SKSE::log::debug("OME: NPC sale skipped for {:08X}; no buyer/cooldown", seller->GetFormID());
                continue;
            }

            const int jarIndex = JarIndexForRace(seller);
            auto*     jar = OME::Items::FormAt(jarIndex);
            if (!jar) {
                continue;
            }

            // The buyer receives and drinks the jar. The seller's fullness
            // drops 1:1 with the sold units; it was already counted as produced.
            OME::State::Mutate(key, [&](OME::State::ActorState& a_state) {
                a_state.fullnessUnits = (std::max)(0.0, a_state.fullnessUnits - soldUnits);
            });
            buyer->AddObjectToContainer(jar, nullptr, 1, nullptr);
            if (!buyer->DrinkPotion(jar, nullptr)) {
                SKSE::log::warn("OME: NPC buyer {:08X} failed to drink '{}'",
                    buyer->GetFormID(), jar->GetName());
            }
            (void)buyer->RemoveItem(gold, price, RE::ITEM_REMOVE_REASON::kSelling, nullptr, seller);
            OME::Arousal::Apply(buyer, jarIndex, 1);

            OME::Events::MilkSold sold;
            sold.actor = seller;
            sold.seller = seller;
            sold.buyer = buyer;
            sold.liters = liters;
            sold.gold = price;
            sold.fluid = OME::Fluid::Milk;
            sold.reason = OME::Locale::Get("reason.sale");
            sold.threadId = 0;
            sold.gameTimestamp = now;
            OME::Events::Send(sold);

            SKSE::log::info(
                "OME: NPC milk sale '{}' -> '{}' ({:.2f} L, {} gold)",
                seller->GetName(), buyer->GetName(), liters, price);
        }
    }
}
