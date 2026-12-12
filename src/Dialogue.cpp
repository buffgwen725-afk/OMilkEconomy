// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Dialogue.h"

#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Consent.h"
#include "OME/Economy.h"
#include "OME/Engine.h"
#include "OME/Events.h"
#include "OME/Factions.h"
#include "OME/FluidForActor.h"
#include "OME/Integrations.h"
#include "OME/Items.h"
#include "OME/Locale.h"
#include "OME/Notifications.h"
#include "OME/Pregnancy.h"
#include "OME/Quality.h"
#include "OME/Market.h"
#include "OME/State.h"
#include "OME/VanillaSkills.h"
#include "OME/Traits.h"
#include "OME/Withdrawal.h"
#include "OME/Arousal.h"
#include "OME/Driver.h"

#include <RE/A/Actor.h>
#include <RE/A/ActorValues.h>
#include <RE/B/BSContainer.h>
#include <RE/I/ItemRemoveReason.h>
#include <RE/M/MessageBoxMenu.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/P/ProcessLists.h>
#include <RE/S/SendHUDMessage.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESFurniture.h>
#include <RE/T/TESGlobal.h>
#include <RE/T/TESObjectCELL.h>
#include <RE/T/TESObjectMISC.h>
#include <RE/T/TESQuest.h>
#include <RE/U/UI.h>
#include <RE/U/UIDepthPriority.h>
#include <RE/V/VirtualMachine.h>
#include <RE/W/WarningTypes.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <format>
#include <random>
#include <string>
#include <unordered_map>
#include <string_view>
#include <utility>

namespace
{
    std::unordered_map<RE::FormID, double> g_milkCooldown;
    std::unordered_map<RE::FormID, double> g_saleCooldown;
    std::unordered_map<RE::FormID, double> g_denseCooldown;
    std::atomic<bool>                       g_denseOfferPending{ false };
    RE::FormID                              g_denseTargetID{ 0 };

    [[nodiscard]] bool isPregnantSource(RE::Actor* a_actor)
    {
        if (!a_actor || !OME::Integrations::IsActive(
                OME::Integrations::ID::FMR)) {
            return false;
        }
        return OME::Pregnancy::IsPregnant(a_actor);
    }

    [[nodiscard]] bool rollChance(int a_chance)
    {
        if (a_chance <= 0) {
            return false;
        }
        if (a_chance >= 100) {
            return true;
        }
        static std::mt19937 rng{ std::random_device{}() };
        std::uniform_int_distribution<int> dist{ 0, 99 };
        return dist(rng) < a_chance;
    }

    [[nodiscard]] int chanceFor(RE::Actor* a_speaker, RE::Actor* a_source,
        int a_base, double a_speechScale, int a_fullnessBonus)
    {
        const auto& dialogue = OME::Config::Get().dialogue;
        double speech = (std::clamp)(dialogue.speechValue, 0.0, 100.0);

        if (a_speaker == RE::PlayerCharacter::GetSingleton()) {
            if (const int speechSkill = OME::VanillaSkills::EffectiveSkill(
                    OME::VanillaSkills::Skill::Speech);
                speechSkill >= 0) {
                speech = (std::clamp)(static_cast<double>(speechSkill), 0.0, 100.0);
            }
        }

        double fullnessRatio = 0.0;
        if (a_source) {
            if (const auto state = OME::State::Find(a_source->GetFormID()); state) {
                const auto capacity = OME::Engine::CapacityUnits(state->totalProducedUnits);
                if (capacity > 0.0) {
                    fullnessRatio = (std::clamp)(state->fullnessUnits / capacity, 0.0, 1.0);
                }
            }
        }

        const double value = static_cast<double>(a_base) + speech * a_speechScale +
                             fullnessRatio * static_cast<double>(a_fullnessBonus) -
                             (a_speaker == RE::PlayerCharacter::GetSingleton() ?
                                     OME::Withdrawal::PenaltyPercent(a_speaker) :
                                     0.0);
        return static_cast<int>((std::clamp)(value, 5.0, 95.0));
    }
}

namespace OME::Dialogue
{
    bool IsMilkSource(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        if (const auto state = OME::State::Find(a_actor->GetFormID()); state && state->isMilkMaid) {
            return true;
        }
        return isPregnantSource(a_actor);
    }

    int MilkingChance(RE::Actor* a_target, bool a_playerIsSource)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_target || !OME::Consent::CanMilk(a_target)) {
            return 0;
        }
        auto* source = a_playerIsSource ? player : a_target;
        const auto& cfg = OME::Config::Get().dialogue;
        int chance = chanceFor(player, source, cfg.milkBaseChancePercent,
            cfg.milkSpeechScale, cfg.milkFullnessBonusPercent);
        chance += static_cast<int>(
            std::lround(OME::Consent::ChanceModifier(a_target)));
        if (const auto playerState = OME::State::Find(player->GetFormID());
            playerState) {
            chance += OME::Traits::MilkingChanceBonus(playerState->traits);
        }
        return (std::clamp)(chance, 5, 95);
    }

    int SaleChance(RE::Actor* a_buyer)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_buyer) {
            return 0;
        }
        const auto& cfg = OME::Config::Get().dialogue;
        const int base = chanceFor(player, nullptr, cfg.saleBaseChancePercent,
            cfg.saleSpeechScale, 0);
        double addictionPercent = 0.0;
        if (const auto state = OME::State::Find(a_buyer->GetFormID()); state) {
            addictionPercent = state->milkAddiction * 100.0;
        }
        const int bonus = static_cast<int>(
            addictionPercent * OME::Config::Get().economy.addictionSaleBonusPercent / 100.0 + 0.5);
        const auto playerState = OME::State::InspectBloodline(
            player->GetFormID());
        const int favor = playerState.exists ?
            static_cast<int>(std::lround((std::max)(
                OME::Bloodline::MilkMerchantFavor(playerState.path,
                    playerState.ranks),
                OME::Bloodline::SemenMerchantFavor(playerState.path,
                    playerState.maleRanks)))) :
            0;
        const auto vendorType = OME::Market::VendorTypeOf(a_buyer);
        const double vendorBonus =
            OME::Market::VendorTypePurchaseBonus(vendorType);
        if (favor >= 100) {
            return 100;
        }
        int traitBonus = 0;
        if (const auto pstate = OME::State::Find(player->GetFormID()); pstate) {
            traitBonus = OME::Traits::SaleChanceBonus(pstate->traits);
        }
        return static_cast<int>((std::clamp)(
            static_cast<double>(base + bonus + favor + traitBonus) + vendorBonus,
            5.0, 95.0));
    }

    bool MilkingCheck(RE::Actor* a_target, bool a_playerIsSource)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_target || a_target == player || a_target->IsDead() || a_target->IsChild()) {
            return false;
        }

        auto* source = a_playerIsSource ? player : a_target;
        if (!IsMilkSource(source)) {
            return false;
        }
        if (!OME::Consent::CanMilk(a_target)) {
            SKSE::log::info(
                "OME: dialogue milking blocked by consent target={:08X}",
                a_target->GetFormID());
            return false;
        }

        const auto now = OME::State::CurrentGameTime();
        const auto targetId = a_target->GetFormID();
        if (const auto it = g_milkCooldown.find(targetId);
            it != g_milkCooldown.end() && now < it->second) {
            return false;
        }

        const int chance = MilkingChance(a_target, a_playerIsSource);
        if (!rollChance(chance)) {
            const auto& cfg = OME::Config::Get().dialogue;
            g_milkCooldown[targetId] =
                now + static_cast<double>((std::max)(0, cfg.milkFailCooldownHours));
            SKSE::log::info("OME: dialogue milking check failed ({}%) target={:08X}",
                chance, targetId);
            return false;
        }
        SKSE::log::info("OME: dialogue milking check passed ({}%) target={:08X}",
            chance, targetId);
        return true;
    }

    bool ProposeSale(RE::Actor* a_buyer, RE::AlchemyItem* a_jar, std::int32_t a_count)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_buyer || a_buyer == player || !a_jar || a_count <= 0) {
            return false;
        }

        const auto now = OME::State::CurrentGameTime();
        const auto buyerId = a_buyer->GetFormID();
        if (const auto it = g_saleCooldown.find(buyerId);
            it != g_saleCooldown.end() && now < it->second) {
            return false;
        }

        const int chance = SaleChance(a_buyer);
        if (!rollChance(chance)) {
            const auto& cfg = OME::Config::Get().dialogue;
            g_saleCooldown[buyerId] =
                now + static_cast<double>((std::max)(0, cfg.saleFailCooldownHours));
            OME::Notifications::QueueLocalized(
                OME::Notifications::Level::Info, "dialogue.saleRefused",
                a_buyer->GetName(), false);
            SKSE::log::info("OME: dialogue sale check failed ({}%) buyer={:08X}",
                chance, buyerId);
            return false;
        }

        const bool sold = OME::Economy::SellJarToNPC(a_buyer, a_jar, a_count);
        SKSE::log::info("OME: dialogue sale check passed ({}%) buyer={:08X} sold={}",
            chance, buyerId, sold);
        return sold;
    }

    bool ProposeBestSale(RE::Actor* a_buyer)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_buyer || a_buyer == player) {
            return false;
        }

        const auto now = OME::State::CurrentGameTime();
        const auto buyerId = a_buyer->GetFormID();
        if (const auto it = g_saleCooldown.find(buyerId);
            it != g_saleCooldown.end() && now < it->second) {
            return false;
        }

        const int chance = SaleChance(a_buyer);
        if (!rollChance(chance)) {
            const auto& cfg = OME::Config::Get().dialogue;
            g_saleCooldown[buyerId] =
                now + static_cast<double>((std::max)(0, cfg.saleFailCooldownHours));
            OME::Notifications::QueueLocalized(
                OME::Notifications::Level::Info, "dialogue.saleRefused",
                a_buyer->GetName(), false);
            SKSE::log::info("OME: dialogue best-sale check failed ({}%) buyer={:08X}",
                chance, buyerId);
            return false;
        }

        const bool sold = OME::Economy::SellBestJarToNPC(a_buyer);
        SKSE::log::info("OME: dialogue best-sale check passed ({}%) buyer={:08X} sold={}",
            chance, buyerId, sold);
        return sold;
    }

    bool RentRoom(RE::Actor* a_innkeeper)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_innkeeper || a_innkeeper == player) {
            return false;
        }

        auto* costForm = RE::TESForm::LookupByID(0x0009CC98);
        auto* costGlobal = costForm ? costForm->As<RE::TESGlobal>() : nullptr;
        const int cost = costGlobal ?
            (std::max)(0, static_cast<int>(costGlobal->value)) : 10;

        auto* goldForm = RE::TESForm::LookupByID(0x0000000F);
        auto* gold = goldForm ? goldForm->As<RE::TESObjectMISC>() : nullptr;
        if (!gold) {
            return false;
        }
        if (player->GetItemCount(gold) < cost) {
            const auto text = OME::Locale::Get("dialogue.rentNoGold");
            RE::SendHUDMessage::ShowHUDMessage(
                text.empty() || text == "dialogue.rentNoGold" ?
                    "You don't have enough gold for a room." : text.c_str(),
                nullptr, false);
            return false;
        }

        RE::TESObjectREFR* bed = nullptr;
        if (auto* cell = player->GetParentCell()) {
            float best = 2500.0f;
            cell->ForEachReferenceInRange(player->GetPosition(), 2500.0f,
                [&](RE::TESObjectREFR* a_ref) {
                    if (!a_ref) {
                        return RE::BSContainer::ForEachResult::kContinue;
                    }
                    auto* base = a_ref->GetBaseObject();
                    auto* furniture =
                        base ? base->As<RE::TESFurniture>() : nullptr;
                    if (!furniture || !furniture->furnFlags.any(
                            RE::TESFurniture::ActiveMarker::kCanSleep)) {
                        return RE::BSContainer::ForEachResult::kContinue;
                    }
                    const auto distance = a_ref->GetDistance(player);
                    if (distance < best) {
                        best = distance;
                        bed = a_ref;
                    }
                    return RE::BSContainer::ForEachResult::kContinue;
                });
        }

        if (!bed) {
            const auto text = OME::Locale::Get("dialogue.rentNoBed");
            RE::SendHUDMessage::ShowHUDMessage(
                text.empty() || text == "dialogue.rentNoBed" ?
                    "There is no bed available here." : text.c_str(),
                nullptr, false);
            return false;
        }

        bed->SetOwner(player->GetActorBase());
        (void)player->RemoveItem(gold, cost, RE::ITEM_REMOVE_REASON::kRemove,
            nullptr, nullptr);

        const auto text = OME::Locale::Get("dialogue.rentRoom");
        RE::SendHUDMessage::ShowHUDMessage(
            text.empty() || text == "dialogue.rentRoom" ?
                "You rent a room for the night." : text.c_str(),
            nullptr, false);
        SKSE::log::info(
            "OME: rented room from {:08X} for {} gold (bed {:08X})",
            a_innkeeper->GetFormID(), cost, bed->GetFormID());
        return true;
    }

    int DenseChance(RE::Actor* a_target)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_target) {
            return 0;
        }
        // Legacy readback for GetDenseChance. The dialogue flow below uses
        // explicit Speech/Sneak/Speech/One-Handed checks.
        if (const int sneak = OME::VanillaSkills::EffectiveSkill(
                OME::VanillaSkills::Skill::Sneak);
            sneak >= 0) {
            return (std::clamp)(sneak, 0, 100);
        }
        const auto& cfg = OME::Config::Get().dialogue;
        return chanceFor(player, nullptr, cfg.denseBaseChancePercent,
            cfg.denseSpeechScale, 0);
    }

    namespace
    {
        enum class DenseMethod
        {
            Honest,
            Deceived,
            Forced
        };

        [[nodiscard]] int FindDenseJarIndex(RE::PlayerCharacter* a_player)
        {
            if (!a_player) {
                return -1;
            }
            // Dense family indices 14-27. Prefer 14 (Dense Milk) for stability.
            for (int i = 14; i <= 27; ++i) {
                auto* candidate = OME::Items::FormAt(i);
                if (candidate && a_player->GetItemCount(candidate) > 0) {
                    return i;
                }
            }
            return -1;
        }

        [[nodiscard]] RE::Actor* LookupActor(RE::FormID a_formID)
        {
            auto* form = a_formID != 0 ? RE::TESForm::LookupByID(a_formID) : nullptr;
            return form ? form->As<RE::Actor>() : nullptr;
        }

        [[nodiscard]] bool SkillCheck(int a_skill, int a_dc, int a_fallbackPercent)
        {
            if (const int skill = OME::VanillaSkills::EffectiveSkill(
                static_cast<OME::VanillaSkills::Skill>(a_skill));
                skill >= 0) {
                return skill >= a_dc;
            }
            return rollChance(a_fallbackPercent);
        }

        void DenseAckCallback(std::uint8_t) {}

        void ShowDenseResult(const std::string& a_text)
        {
            if (!RE::MessageBoxMenu::Create(a_text.c_str(), &DenseAckCallback, 0,
                    RE::WARNING_TYPES::kInGameMessage,
                    RE::UI_DEPTH_PRIORITY::kMessage, "Leave")) {
                RE::SendHUDMessage::ShowHUDMessage(a_text.c_str(), nullptr, false);
            }
        }

        bool PerformDenseConversion(RE::Actor* a_target, int a_index,
            DenseMethod a_method)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || !a_target || a_target == player ||
                a_target->IsDead() || a_target->IsChild()) {
                return false;
            }

            auto* jar = OME::Items::FormAt(a_index);
            if (!jar) {
                return false;
            }

            const auto targetId = a_target->GetFormID();
            {
                // The player is handing the jar to the NPC, not drinking it. The
                // generic container sink would otherwise apply a player dose/AF
                // when RemoveItem fires; suppress it exactly like the sale path.
                OME::Items::SuppressSaleEvents(true);
                (void)player->RemoveItem(jar, 1,
                    RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
                a_target->AddObjectToContainer(jar, nullptr, 1, nullptr);
                OME::Items::SuppressSaleEvents(false);
            }
            if (!a_target->DrinkPotion(jar, nullptr)) {
                SKSE::log::warn("OME: dense target {:08X} failed to drink '{}'",
                    targetId, jar->GetName());
            }

            OME::Arousal::Apply(a_target, a_index, 1);

            const auto now = OME::State::CurrentGameTime();
            OME::State::Mutate(targetId, [a_method](OME::State::ActorState& a_state) {
                a_state.honestConversion = a_method == DenseMethod::Honest;
                a_state.deceivedConversion = a_method == DenseMethod::Deceived;
                a_state.forcedConversion = a_method == DenseMethod::Forced;
            });

            bool forced = false;
            const auto targetState = OME::State::Find(targetId);
            if (!targetState || !targetState->isMilkMaid) {
                const char* cause = a_method == DenseMethod::Honest ?
                                        "honest" :
                                    a_method == DenseMethod::Deceived ?
                                        "deception" :
                                        "forced";
                forced = OME::Driver::ForceMilkMaid(a_target, cause);
                const auto after = OME::State::Find(targetId);
                if (a_method != DenseMethod::Honest &&
                    (forced || (after && after->isMilkMaid))) {
                    // Deceived/forced conversions leave the one-shot shock
                    // marker and surprised expression.
                    OME::Factions::MarkDeceived(a_target);
                }
                if (forced) {
                    // ForceMilkMaid is the silent path and only emits
                    // MilkMaidAssigned. Publish the standard Converted event too.
                    OME::Events::Converted event;
                    event.actor = a_target;
                    event.reason = OME::Locale::Get("reason.conversion");
                    event.threadId = 0;
                    event.gameTimestamp = now;
                    event.cause = cause;
                    event.moment = now;
                    OME::Events::Send(event);
                }
            }

            const auto& production = OME::Config::Get().production;
            const auto& economy = OME::Config::Get().economy;
            const auto units = economy.jarLitersPerJar *
                               static_cast<double>((std::max)(1, production.unitsPerLiter));
            (void)OME::Driver::ApplyDose(a_target, units, OME::Fluid::Dense, 0);

            SKSE::log::info(
                "OME: dialogue dense conversion target={:08X} item={} method={} forced={}",
                targetId, a_index, static_cast<int>(a_method), forced);
            return true;
        }

        void FailDenseForce(RE::Actor* a_target)
        {
            if (!a_target) {
                return;
            }
            const auto targetId = a_target->GetFormID();
            const auto now = OME::State::CurrentGameTime();
            const auto& cfg = OME::Config::Get().dialogue;
            g_denseCooldown[targetId] = now +
                static_cast<double>((std::max)(0, cfg.denseFailCooldownHours));

            const bool aggressive =
                rollChance(cfg.forceFailAggressiveChancePercent);
            if (aggressive) {
                // Doubled lockout: the NPC stays angry for another full
                // cooldown after an aggressive refusal.
                g_denseCooldown[targetId] +=
                    static_cast<double>((std::max)(0, cfg.denseFailCooldownHours));
                ShowDenseResult(
                    "She shoves you away.\n\n"
                    "\"Get out! Touch me again and you'll regret it!\"\n\n"
                    "Her voice rises; nearby heads turn.");
                SKSE::log::info(
                    "OME: aggressive dialogue after failed forced conversion target={:08X}",
                    targetId);
            } else {
                ShowDenseResult(
                    "She pulls back and shakes her head.\n\n\"No. Not that.\"");
            }
        }

        void DenseForceCallback(std::uint8_t a_button)
        {
            const auto targetID = g_denseTargetID;
            g_denseOfferPending.store(false, std::memory_order_release);
            g_denseTargetID = 0;

            if (a_button == 0) {
                return;
            }

            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* target = LookupActor(targetID);
            if (!player || !target) {
                return;
            }
            const int index = FindDenseJarIndex(player);
            if (index < 0) {
                return;
            }

            const bool ok = a_button == 1 ?
                                SkillCheck(static_cast<int>(OME::VanillaSkills::Skill::Speech), 50, 60) :
                                SkillCheck(static_cast<int>(OME::VanillaSkills::Skill::OneHanded), 50, 60);
            if (!ok) {
                FailDenseForce(target);
                return;
            }
            if (PerformDenseConversion(target, index, DenseMethod::Forced)) {
                ShowDenseResult(
                    "You force the jar to her lips... she drinks.\n\n"
                    "\"What have you done to me?\"");
            } else {
                FailDenseForce(target);
            }
        }

        void OpenDenseForceBox(RE::FormID a_targetID, const char* a_reason)
        {
            const auto text = std::format(
                "{}\n\nWhat do you do?\n\n"
                "Intimidation 50 or Athletics 50.",
                a_reason);
            if (!RE::MessageBoxMenu::Create(text.c_str(), &DenseForceCallback, 0,
                    RE::WARNING_TYPES::kInGameMessage,
                    RE::UI_DEPTH_PRIORITY::kMessage,
                    "Leave it", "Intimidate her", "Force it physically")) {
                g_denseOfferPending.store(false, std::memory_order_release);
                g_denseTargetID = 0;
                ShowDenseResult("She refuses and turns away.");
            }
        }

        void DenseChoiceCallback(std::uint8_t a_button)
        {
            const auto targetID = g_denseTargetID;
            if (a_button == 2) {
                g_denseOfferPending.store(false, std::memory_order_release);
                g_denseTargetID = 0;
                return;
            }

            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* target = LookupActor(targetID);
            if (!player || !target) {
                g_denseOfferPending.store(false, std::memory_order_release);
                g_denseTargetID = 0;
                return;
            }
            const int index = FindDenseJarIndex(player);
            if (index < 0) {
                g_denseOfferPending.store(false, std::memory_order_release);
                g_denseTargetID = 0;
                return;
            }

            const bool honest = a_button == 0;
            const bool ok = honest ?
                                SkillCheck(static_cast<int>(OME::VanillaSkills::Skill::Speech), 75, 50) :
                                SkillCheck(static_cast<int>(OME::VanillaSkills::Skill::Sneak), 50, 60);
            if (!ok) {
                OpenDenseForceBox(targetID,
                    honest ?
                        "She refuses to change." :
                        "She doesn't believe your lie.");
                return;
            }

            const auto method = honest ? DenseMethod::Honest :
                                         DenseMethod::Deceived;
            if (!PerformDenseConversion(target, index, method)) {
                g_denseOfferPending.store(false, std::memory_order_release);
                g_denseTargetID = 0;
                return;
            }

            g_denseOfferPending.store(false, std::memory_order_release);
            g_denseTargetID = 0;
            if (honest) {
                ShowDenseResult(
                    "You tell her the truth. She takes a breath and drinks.\n\n"
                    "\"I feel strange... but I agreed to this.\"");
            } else {
                ShowDenseResult(
                    "She drinks it... her eyes go wide.\n\n"
                    "\"What... what did you do to me?\"");
            }
        }
    }

    bool AdministerDense(RE::Actor* a_target)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_target || a_target == player ||
            a_target->IsDead() || a_target->IsChild()) {
            return false;
        }

        if (FindDenseJarIndex(player) < 0) {
            SKSE::log::info("OME: dialogue dense skipped; no Dense jar");
            return false;
        }

        const auto now = OME::State::CurrentGameTime();
        const auto targetId = a_target->GetFormID();
        if (const auto it = g_denseCooldown.find(targetId);
            it != g_denseCooldown.end() && now < it->second) {
            RE::SendHUDMessage::ShowHUDMessage(
                "She doesn't want your help right now.", nullptr, false);
            return false;
        }

        if (g_denseOfferPending.exchange(true, std::memory_order_acq_rel)) {
            return false;
        }
        g_denseTargetID = targetId;

        const std::string text =
            "She asks what it is.\n\nWhat do you tell her?";
        if (!RE::MessageBoxMenu::Create(text.c_str(), &DenseChoiceCallback, 0,
                RE::WARNING_TYPES::kInGameMessage,
                RE::UI_DEPTH_PRIORITY::kMessage,
                "The truth: it will change you",
                "A lie: it's just a drink",
                "Not now")) {
            g_denseOfferPending.store(false, std::memory_order_release);
            g_denseTargetID = 0;
            return false;
        }
        return true;
    }

    bool IsPlayerMilkCompelled()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return false;
        }
        const auto& cfg = OME::Config::Get().addiction;
        if (!cfg.playerCompulsionEnabled) {
            return false;
        }
        const auto state = OME::State::Find(player->GetFormID());
        if (!state) {
            return false;
        }
        const double percent = state->milkAddiction * 100.0;
        return percent + 1e-6 >= static_cast<double>(cfg.playerCompulsionThresholdPercent);
    }

    bool AcceptFluidOffer(RE::Actor* a_source, double a_units, Fluid a_fluid)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !a_source || a_source == player || a_source->IsDead() ||
            a_source->IsChild()) {
            return false;
        }

        const bool milkLike = a_fluid == Fluid::Milk || a_fluid == Fluid::FutanariMilk;
        const bool semenLike = a_fluid == Fluid::Semen || a_fluid == Fluid::FutanariSemen;
        if (!milkLike && !semenLike) {
            return false;
        }
        if (milkLike && !IsMilkSource(a_source)) {
            return false;
        }

        // Dialogue fragments call this with 0 to mean "use the configured
        // offer dose"; the native message box passes its own unit count.
        double units = a_units;
        if (units <= 0.0) {
            units = milkLike ?
                        OME::Config::Get().addiction.playerCompulsionDoseUnits :
                        OME::Config::Get().dialogue.npcOfferPlayerSemenUnits;
        }
        if (units <= 0.0) {
            return false;
        }

        const double extracted = milkLike ?
                                     OME::Driver::ExtractMilk(a_source, units, "offer", 0) :
                                     OME::Driver::ExtractSemen(a_source, units, "offer", 0);
        if (extracted <= 0.0) {
            return false;
        }
        const auto quality = OME::Quality::ForActor(a_source, a_fluid);
        const auto qualityScale = OME::Quality::EffectMultiplier(quality);
        (void)OME::Driver::ApplyDose(player, extracted, a_fluid, 0, qualityScale);
        return true;
    }

    bool AcceptMilkOffer(RE::Actor* a_source, double a_units)
    {
        return AcceptFluidOffer(a_source, a_units, OME::FluidForActor::MilkFluid(a_source));
    }

    bool AcceptSemenOffer(RE::Actor* a_source, double a_units)
    {
        return AcceptFluidOffer(a_source, a_units, OME::FluidForActor::SemenFluid(a_source));
    }

    namespace
    {
        bool TryPlayerCompelledOffer(RE::Actor* a_source, Fluid a_fluid)
        {
            if (!a_source || !IsPlayerMilkCompelled()) {
                return false;
            }
            const bool milkLike =
                a_fluid == Fluid::Milk || a_fluid == Fluid::FutanariMilk;
            const double units = milkLike ?
                                     OME::Config::Get().addiction.playerCompulsionDoseUnits :
                                     OME::Config::Get().dialogue.npcOfferPlayerSemenUnits;
            if (!AcceptFluidOffer(a_source, units, a_fluid)) {
                return false;
            }
            SKSE::log::info("OME: player compelled to drink fluid {} from {:08X}",
                static_cast<int>(a_fluid), a_source->GetFormID());
            return true;
        }
    }

    bool TryPlayerCompelledMilk(RE::Actor* a_source)
    {
        return TryPlayerCompelledOffer(
            a_source, OME::FluidForActor::MilkFluid(a_source));
    }

    namespace
    {
        std::atomic<bool> g_offerPending{ false };
        RE::FormID       g_offerSourceID{ 0 };
        double           g_offerUnits{ 0.0 };
        std::atomic<int> g_offerFluid{ static_cast<int>(Fluid::Milk) };

        void sendRefused(RE::Actor* a_actor, double a_units, Fluid a_fluid,
            std::string_view a_cause)
        {
            OME::Events::MilkRefused refused;
            refused.actor = a_actor;
            refused.reason = OME::Locale::Get("reason.offer");
            refused.threadId = 0;
            refused.gameTimestamp = OME::State::CurrentGameTime();
            refused.units = a_units;
            refused.fluid = a_fluid;
            refused.cause = std::string(a_cause);
            OME::Events::Send(refused);
        }

        void OfferMessageCallback(std::uint8_t a_button)
        {
            const auto sourceID = g_offerSourceID;
            const auto units = g_offerUnits;
            const auto fluid = static_cast<Fluid>(g_offerFluid.load(std::memory_order_acquire));
            g_offerPending.store(false, std::memory_order_release);
            auto* form = sourceID != 0 ? RE::TESForm::LookupByID(sourceID) : nullptr;
            auto* actor = form ? form->As<RE::Actor>() : nullptr;
            if (a_button != 0 || !actor) {
                if (actor) {
                    sendRefused(actor, units, fluid, "declined");
                }
                return;
            }
            if (!OME::Dialogue::AcceptFluidOffer(actor, units, fluid)) {
                sendRefused(actor, units, fluid, "empty");
            }
        }

        [[nodiscard]] std::string offerText(const char* a_name, Fluid a_fluid)
        {
            const bool milkLike = a_fluid == Fluid::Milk || a_fluid == Fluid::FutanariMilk;
            auto text = OME::Locale::Get(milkLike ? "dialogue.offer" : "dialogue.offerSemen");
            const auto pos = text.find("{0}");
            if (pos != std::string::npos) {
                text.replace(pos, 3, a_name && *a_name ? a_name : "NPC");
            }
            return text;
        }

        bool OfferFluidToPlayer(RE::Actor* a_source, double a_units, Fluid a_fluid)
        {
            if (!a_source || a_units <= 0.0) {
                return false;
            }
            const bool milkLike =
                a_fluid == Fluid::Milk || a_fluid == Fluid::FutanariMilk;
            if (milkLike && IsPlayerMilkCompelled()) {
                if (TryPlayerCompelledOffer(a_source, a_fluid)) {
                    OME::Events::MilkOffer event;
                    event.actor = a_source;
                    event.reason = OME::Locale::Get("reason.offer");
                    event.threadId = 0;
                    event.gameTimestamp = OME::State::CurrentGameTime();
                    event.units = a_units;
                    event.fluid = a_fluid;
                    event.compelled = true;
                    event.autoAccepted = true;
                    OME::Events::Send(event);
                    OME::Notifications::QueueLocalized(
                        OME::Notifications::Level::Info,
                        "production.compelled", {}, false);
                    return true;
                }
                sendRefused(a_source, a_units, a_fluid, "empty");
                return false;
            }
            if (g_offerPending.load(std::memory_order_acquire)) {
                return false;
            }
            g_offerSourceID = a_source->GetFormID();
            g_offerUnits = a_units;
            g_offerFluid.store(static_cast<int>(a_fluid), std::memory_order_release);
            g_offerPending.store(true, std::memory_order_release);
            const auto text = offerText(a_source->GetName(), a_fluid);
            const auto drink = OME::Locale::Get("dialogue.drink");
            const auto notNow = OME::Locale::Get("dialogue.notNow");
            SKSE::log::info("OME: fluid {} offer from {:08X} ({:.0f} u)",
                static_cast<int>(a_fluid), a_source->GetFormID(), a_units);
            if (!RE::MessageBoxMenu::Create(text.c_str(), OfferMessageCallback, 0,
                    RE::WARNING_TYPES::kInGameMessage,
                    RE::UI_DEPTH_PRIORITY::kMessage,
                    drink.c_str(), notNow.c_str())) {
                g_offerPending.store(false, std::memory_order_release);
                return false;
            }
            OME::Events::MilkOffer event;
            event.actor = a_source;
            event.reason = OME::Locale::Get("reason.offer");
            event.threadId = 0;
            event.gameTimestamp = OME::State::CurrentGameTime();
            event.units = a_units;
            event.fluid = a_fluid;
            event.compelled = false;
            event.autoAccepted = false;
            OME::Events::Send(event);
            return true;
        }

        bool OfferMilkToPlayer(RE::Actor* a_source, double a_units)
        {
            return OfferFluidToPlayer(
                a_source, a_units, OME::FluidForActor::MilkFluid(a_source));
        }
    }

    void TickMilkOffers()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* ui = RE::UI::GetSingleton();
        auto* lists = RE::ProcessLists::GetSingleton();
        if (!player || !ui || !lists || player->IsInCombat() ||
            g_offerPending.load(std::memory_order_acquire) ||
            ui->IsMenuOpen("Dialogue Menu") || ui->IsMenuOpen("BarterMenu") ||
            ui->IsMenuOpen("ContainerMenu")) {
            return;
        }
        auto* cell = player->GetParentCell();
        if (!cell) {
            return;
        }

        const auto& cfg = OME::Config::Get().dialogue;
        if (!cfg.npcOfferPlayerEnabled && !cfg.npcOfferPlayerSemenEnabled) {
            return;
        }
        const auto now = OME::State::CurrentGameTime();
        static double lastOffer = -1.0;
        if (lastOffer < 0.0 || now < lastOffer) {
            lastOffer = now;
        }
        if (cfg.npcOfferPlayerIntervalHours > 0.0 &&
            now - lastOffer < cfg.npcOfferPlayerIntervalHours) {
            return;
        }

        lastOffer = now;
        RE::Actor* best = nullptr;
        Fluid      bestFluid = Fluid::Milk;
        double     bestUnits = 0.0;
        double     bestScore = -1.0;
        const auto radius = static_cast<float>((std::max)(1.0, cfg.npcOfferPlayerRadius));
        float bestDistanceSq = radius * radius;
        const auto playerPos = player->GetPosition();
        lists->ForAllActors([&](RE::Actor* actor) {
            if (!actor || actor == player || actor->IsDead() || actor->IsChild() ||
                actor->GetParentCell() != cell) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            const auto distanceSq =
                (actor->GetPosition() - playerPos).SqrLength();
            if (distanceSq > radius * radius) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            const auto state = OME::State::Find(actor->GetFormID());
            if (!state) {
                return RE::BSContainer::ForEachResult::kContinue;
            }

            double score = -1.0;
            Fluid  fluid = Fluid::Milk;
            double units = 0.0;

            if (cfg.npcOfferPlayerEnabled &&
                (state->isMilkMaid || isPregnantSource(actor))) {
                const auto capacity = OME::Engine::CapacityUnits(state->totalProducedUnits);
                if (capacity > 0.0) {
                    const auto percent = state->fullnessUnits / capacity * 100.0;
                    if (percent >= static_cast<double>(cfg.npcOfferPlayerMinFullnessPercent)) {
                        score = percent;
                        fluid = OME::FluidForActor::MilkFluid(actor);
                        units = cfg.npcOfferPlayerUnits;
                    }
                }
            }

            if (cfg.npcOfferPlayerSemenEnabled &&
                (OME::Factions::IsFuta(actor) || OME::Factions::IsMale(actor))) {
                const auto capacity =
                    OME::Engine::SemenCapacityUnits(state->totalSemenProducedUnits);
                if (capacity > 0.0) {
                    const auto percent = state->semenUnits / capacity * 100.0;
                    if (percent >= static_cast<double>(cfg.npcOfferPlayerSemenMinFullnessPercent) &&
                        percent > score) {
                        score = percent;
                        fluid = OME::FluidForActor::SemenFluid(actor);
                        units = cfg.npcOfferPlayerSemenUnits;
                    }
                }
            }

            if (score < 0.0 || units <= 0.0) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            if (score > bestScore ||
                (score == bestScore && distanceSq < bestDistanceSq)) {
                best = actor;
                bestFluid = fluid;
                bestUnits = units;
                bestScore = score;
                bestDistanceSq = distanceSq;
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });

        if (best) {
            (void)OfferFluidToPlayer(best, bestUnits, bestFluid);
        }
    }

    void PruneExpiredCooldowns(double a_now)
    {
        const auto prune = [a_now](auto& a_map) {
            for (auto it = a_map.begin(); it != a_map.end();) {
                if (it->second <= a_now) {
                    it = a_map.erase(it);
                } else {
                    ++it;
                }
            }
        };
        prune(g_milkCooldown);
        prune(g_saleCooldown);
        prune(g_denseCooldown);
    }
}



