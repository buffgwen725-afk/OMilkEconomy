// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Papyrus.h"

#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Consent.h"
#include "OME/AnimationBus.h"
#include "OME/Arousal.h"
#include "OME/Driver.h"
#include "OME/Dialogue.h"
#include "OME/Discomfort.h"
#include "OME/Economy.h"
#include "OME/Engine.h"
#include "OME/Extraction.h"
#include "OME/Factions.h"
#include "OME/Fhu.h"
#include "OME/FluidForActor.h"
#include "OME/Info.h"
#include "OME/Integrations.h"
#include "OME/Items.h"
#include "OME/Locale.h"
#include "OME/Management.h"
#include "OME/Market.h"
#include "OME/MilkSelf.h"
#include "OME/NpcTree.h"
#include "OME/Notifications.h"
#include "OME/Quality.h"
#include "OME/State.h"
#include "OME/SunHelm.h"
#include "OME/Traits.h"
#include "OME/Widgets.h"
#include "OME/Withdrawal.h"

#include <RE/A/Actor.h>
#include <RE/A/AlchemyItem.h>
#include <RE/B/BSFixedString.h>
#include <RE/B/BSTSmartPointer.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/S/SendHUDMessage.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESObjectREFR.h>
#include <RE/T/TypeInfo.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

namespace
{
    [[nodiscard]] OME::Engine::Context makeEngineContext(RE::Actor* a_actor)
    {
        OME::Engine::Context context;
        context.gameTime = OME::State::CurrentGameTime();
        context.isMale = OME::Factions::IsMale(a_actor);
        context.isFuta = OME::Factions::IsFuta(a_actor);
        context.hasPregnancyMod =
            OME::Integrations::IsActive(OME::Integrations::ID::FMR);
        context.isPregnant = context.hasPregnancyMod &&
                             OME::Factions::HasPregnancyFaction(a_actor);
        context.externalProductionBonus = OME::Fhu::BonusFor(a_actor);
        return context;
    }

    RE::BSFixedString Native_GetVersion(RE::StaticFunctionTag*)
    {
        return RE::BSFixedString("1.0.0");
    }

    // Native: Bool SaveStateNow() - force a state.json write for diagnostics.
    bool Native_SaveStateNow(RE::StaticFunctionTag*)
    {
        return OME::State::Save(true);
    }

    // Native: Float[] GetActorStateDebug(Actor) - read-only OME state snapshot.
    // Layout: [hasState, fullness, produced, addiction, isMilkMaid,
    //          consumed, windowStart, lactacidUntil, vendorCooldownUntil,\n    //          semenUnits, totalSemenProducedUnits]
    std::vector<float> Native_GetActorStateDebug(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        std::vector<float> out(11, 0.0f);
        if (!a_actor) {
            return out;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state) {
            return out;
        }
        out[0] = 1.0f;
        out[1] = static_cast<float>(state->fullnessUnits);
        out[2] = static_cast<float>(state->totalProducedUnits);
        out[3] = static_cast<float>(state->milkAddiction);
        out[4] = state->isMilkMaid ? 1.0f : 0.0f;
        out[5] = static_cast<float>(state->consumptionUnits);
        out[6] = static_cast<float>(state->consumptionWindowStart);
        out[7] = 0.0f;  // legacy lactacid slot kept for the debug array layout
        out[8] = static_cast<float>(state->vendorCooldownUntil);
        out[9] = static_cast<float>(state->semenUnits);
        out[10] = static_cast<float>(state->totalSemenProducedUnits);
        return out;
    }

    // Native: Bool SetActorStateDebug(Actor, fullness, semen, totalMilk,
    // totalSemen, isMilkMaid). Dev/test helper: seed the reserves so HUD,
    // morph and power tests can run without a full gameplay loop.
    bool Native_SetActorStateDebug(RE::StaticFunctionTag*, RE::Actor* a_actor,
        float a_fullness, float a_semen, float a_totalMilk, float a_totalSemen,
        bool a_isMilkMaid)
    {
        if (!a_actor) {
            return false;
        }
        const auto actorID = a_actor->GetFormID();
        SKSE::log::debug("OME: SetActorStateDebug {:08X} fullness={} totalMilk={} maid={}",
            actorID, a_fullness, a_totalMilk, a_isMilkMaid);
        OME::State::Mutate(actorID, [&](OME::State::ActorState& state) {
            state.fullnessUnits = (std::max)(0.0f, a_fullness);
            state.semenUnits = (std::max)(0.0f, a_semen);
            state.totalProducedUnits = (std::max)(0.0f, a_totalMilk);
            state.totalSemenProducedUnits = (std::max)(0.0f, a_totalSemen);
            state.isMilkMaid = a_isMilkMaid;
            state.milkMaidSource = a_isMilkMaid ? 2 : 0;
            state.initialMilkMaidRolled = false;
        });
        if (const auto stored = OME::State::Find(actorID); stored) {
            SKSE::log::debug("OME: SetActorStateDebug stored {:08X} fullness={}", actorID,
                stored->fullnessUnits);
        }
        if (a_isMilkMaid) {
            // Keep the debug path consistent with a real conversion: mirror the
            // Milk Maid factions and roll the first 1-3 traits (including the
            // player, who otherwise would stay traitless).
            OME::Factions::SyncActor(a_actor);
        }
        OME::Widgets::Refresh();
        return true;
    }

    // Native: Bool SetManagedPendingGold(Actor, Int). Dev/test helper: seeds
    // the player's pending cut so the collection dialogue can be tested
    // without waiting for NPC sales.
    bool Native_SetManagedPendingGold(RE::StaticFunctionTag*,
        RE::Actor* a_actor, std::int32_t a_gold)
    {
        if (!a_actor || a_gold < 0) {
            return false;
        }
        OME::State::Mutate(a_actor->GetFormID(),
            [a_gold](OME::State::ActorState& a_state) {
                a_state.managedPendingGold = static_cast<double>(a_gold);
                a_state.managedCutTalkUntil = 0.0;
                a_state.managedWorkTalkUntil = 0.0;
            });
        OME::Factions::SyncCut(a_actor);
        SKSE::log::info("OME: SetManagedPendingGold {:08X} = {}",
            a_actor->GetFormID(), a_gold);
        return true;
    }

    // Native: Bool RefusePaymentOK(Actor)
    bool Native_RefusePaymentOK(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Management::RefusePaymentOK(a_actor);
    }

    // Native: Bool IsPaymentRefused(Actor)
    bool Native_IsPaymentRefused(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Factions::IsPaymentRefused(a_actor);
    }

    // Native: Int TryCollectDialogue(Actor)
    std::int32_t Native_TryCollectDialogue(RE::StaticFunctionTag*,
        RE::Actor* a_actor)
    {
        return static_cast<std::int32_t>(
            OME::Management::TryCollectDialogue(a_actor));
    }

    // Native: Bool ClearCollectPaid(Actor)
    bool Native_ClearCollectPaid(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Management::ClearCollectPaid(a_actor);
    }

    // Native: Bool ScoldMaid(Actor)
    bool Native_ScoldMaid(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Management::ScoldMaid(a_actor);
    }

    // Native: Bool RewardMaid(Actor)
    bool Native_RewardMaid(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Management::RewardMaid(a_actor);
    }

    // Native: Bool AskMarketInfo(Actor)
    bool Native_AskMarketInfo(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Management::AskMarketInfo(a_actor);
    }

    // Native: Bool RefusePaymentCheck(Actor, Int skill)
    // 0 Persuasion, 1 Intimidation, 2 Deception, 3 Insight.
    bool Native_RefusePaymentCheck(RE::StaticFunctionTag*, RE::Actor* a_actor,
        std::int32_t a_skill)
    {
        return OME::Management::RefusePaymentCheck(a_actor, a_skill);
    }

    // Native: Bool AddDose(Actor akTarget, Actor akDrinker, Float units, String cause)
    // Target is the milk source; drinker receives the dose/addiction/consumption.
    // This is the C++-owned dosing boundary for OStim/dialogue/Lactacid producers.
    bool Native_AddDose(RE::StaticFunctionTag*, RE::Actor* a_target, RE::Actor* a_drinker,
        float a_units, RE::BSFixedString a_cause)
    {
        (void)a_target;  // reserved for future source-side extraction accounting
        if (!a_drinker || a_units <= 0.0f) {
            return false;
        }
        const auto cause = a_cause.c_str() ? std::string(a_cause.c_str()) : std::string{};
        const auto fluid = (cause == "dense" || cause == "lactacid") ?
                               OME::Fluid::Dense :
                               OME::Fluid::Milk;
        double qualityScale = 1.0;
        if (a_target && fluid != OME::Fluid::Dense) {
            qualityScale = OME::Quality::EffectMultiplier(
                OME::Quality::ForActor(a_target, fluid));
        }
        return OME::Driver::ApplyDose(
            a_drinker, static_cast<double>(a_units), fluid, 0, qualityScale);
    }

    // Addon API (Papyrus surface) ------------------------------------------------
    // Armor/machine milk extraction, MME-like: the ADDON owns the item, the
    // pacing and the visuals; OMilkEconomy owns the state. Extraction drains
    // up to afUnits from the source's current fullness, credits it to total
    // production and publishes OME_MilkExtracted once. Returns the units
    // actually extracted (0 when there is nothing to drain).
    float Native_ExtractMilk(RE::StaticFunctionTag*, RE::Actor* a_source,
        float a_units, RE::BSFixedString a_cause)
    {
        if (!a_source || a_units <= 0.0f) {
            return 0.0f;
        }
        const auto cause = a_cause.c_str() ? std::string(a_cause.c_str()) : std::string{};
        return static_cast<float>(OME::Driver::ExtractMilk(
            a_source, static_cast<double>(a_units), cause, 0));
    }

    float Native_ExtractSemen(RE::StaticFunctionTag*, RE::Actor* a_source,
        float a_units, RE::BSFixedString a_cause)
    {
        if (!a_source || a_units <= 0.0f) {
            return 0.0f;
        }
        const auto cause = a_cause.c_str() ? std::string(a_cause.c_str()) : std::string{};
        return static_cast<float>(OME::Driver::ExtractSemen(
            a_source, static_cast<double>(a_units), cause, 0));
    }

    bool Native_IsWearingExtractionArmor(
        RE::StaticFunctionTag*, RE::Actor* a_actor, std::int32_t a_fluid)
    {
        if (a_fluid < 0 || a_fluid > 4) {
            return false;
        }
        return OME::Extraction::IsWearingExtractor(
            a_actor, a_fluid == 3 || a_fluid == 4);
    }

    bool Native_HasExtractionKeyword(RE::StaticFunctionTag*,
        RE::TESObjectREFR* a_ref, std::int32_t a_fluid)
    {
        if (a_fluid < 0 || a_fluid > 4) {
            return false;
        }
        return OME::Extraction::HasExtractionKeyword(
            a_ref, a_fluid == 3 || a_fluid == 4);
    }

    float Native_ExtractFromArmor(RE::StaticFunctionTag*, RE::Actor* a_source,
        float a_units, std::int32_t a_fluid, RE::BSFixedString a_cause)
    {
        if (!a_source || a_units <= 0.0f || a_fluid < 0 || a_fluid > 4) {
            return 0.0f;
        }
        const auto cause = a_cause.c_str() ? std::string(a_cause.c_str()) : std::string{};
        return static_cast<float>(OME::Extraction::ExtractFromArmor(
            a_source, static_cast<double>(a_units),
            a_fluid == 3 || a_fluid == 4, cause.c_str()));
    }

    bool Native_IsMilkMaid(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        return state && state->isMilkMaid;
    }

    // Native: Bool IsFuta(Actor) - diagnostic/condition helper.
    bool Native_IsFuta(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Factions::IsFuta(a_actor);
    }

    // Native: Bool ResetActor(Actor) - dev/test helper. Clears every OME field
    // for the actor (Milk Maid, fullness, addiction, window) and re-syncs the
    // faction mirror, so a conversion test can be repeated without reloading.
    bool Native_ResetActor(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        OME::State::Mutate(a_actor->GetFormID(), [](OME::State::ActorState& state) {
            state = OME::State::ActorState{};
        });
        OME::Factions::SyncActor(a_actor);
        return true;
    }

    float Native_GetFullnessUnits(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0f;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        return state ? static_cast<float>(state->fullnessUnits) : 0.0f;
    }

    // --- Addon/query API v2 ------------------------------------------------
    float Native_GetSemenUnits(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0f;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        return state ? static_cast<float>(state->semenUnits) : 0.0f;
    }

    float Native_GetMilkCapacityUnits(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0f;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state) {
            return static_cast<float>(OME::Engine::CapacityUnits(0.0));
        }
        return static_cast<float>(
            OME::Engine::EffectiveCapacity(*state, makeEngineContext(a_actor)));
    }

    float Native_GetSemenCapacityUnits(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0f;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        return static_cast<float>(OME::Engine::SemenCapacityUnits(
            state ? state->totalSemenProducedUnits : 0.0));
    }

    float Native_GetMilkAddiction(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0f;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        return state ? static_cast<float>(state->milkAddiction * 100.0) : 0.0f;
    }

    bool Native_SetMilkAddiction(RE::StaticFunctionTag*, RE::Actor* a_actor, float a_percent)
    {
        if (!a_actor) {
            return false;
        }
        const auto value = (std::clamp)(static_cast<double>(a_percent) / 100.0, 0.0, 1.0);
        OME::State::Mutate(a_actor->GetFormID(), [value](OME::State::ActorState& state) {
            state.milkAddiction = value;
        });
        OME::Widgets::Refresh();
        return true;
    }

    // Native: Bool AddMilkAddiction(Actor akActor, Float afPercent)
    // Adds a fixed addiction percentage, applies the trait gain multiplier and
    // restarts the decay clock. Used by cooked-food effect scripts.
    bool Native_AddMilkAddiction(RE::StaticFunctionTag*, RE::Actor* a_actor, float a_percent)
    {
        if (!a_actor) {
            return false;
        }
        const auto now = OME::State::CurrentGameTime();
        const auto delta = (std::clamp)(static_cast<double>(a_percent) / 100.0, 0.0, 1.0);
        OME::State::Mutate(a_actor->GetFormID(),
            [delta, now](OME::State::ActorState& state) {
                state.milkAddiction = (std::clamp)(
                    state.milkAddiction +
                        delta * OME::Traits::AddictionGainMultiplier(state.traits),
                    0.0, 1.0);
                state.lastAddictionAt = now;
            });
        OME::Widgets::Refresh();
        return true;
    }

    // Native: Bool SetWithdrawalDebug(Actor akActor, Float afAddictionPercent,
    //     Float afHoursSinceLastMilk)
    // Test hook: seeds addiction and backdates the last milk dose so the
    // withdrawal window can be validated without waiting in real game time.
    bool Native_SetWithdrawalDebug(RE::StaticFunctionTag*, RE::Actor* a_actor,
        float a_addictionPercent, float a_hoursSinceLastMilk)
    {
        if (!a_actor) {
            return false;
        }
        const auto addiction =
            (std::clamp)(static_cast<double>(a_addictionPercent) / 100.0, 0.0, 1.0);
        const auto hours = (std::max)(0.0, static_cast<double>(a_hoursSinceLastMilk));
        const auto now = OME::State::CurrentGameTime();
        OME::State::Mutate(a_actor->GetFormID(),
            [addiction, hours, now](OME::State::ActorState& state) {
                state.milkAddiction = addiction;
                state.lastAddictionAt = now;
                state.lastMilkDoseAt = (std::max)(0.0, now - hours);
                state.withdrawalNoticeAt = 0.0;
            });
        OME::Widgets::Refresh();
        return true;
    }

    float Native_GetProductionMultiplier(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0f;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        return state ? static_cast<float>(
                           OME::Engine::ProductionMultiplier(*state, makeEngineContext(a_actor))) :
                       0.0f;
    }

    float Native_GetProductionRatePerDay(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0f;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state) {
            return 0.0f;
        }
        const auto context = makeEngineContext(a_actor);
        const auto capacity = OME::Engine::EffectiveCapacity(*state, context);
        const auto& production = OME::Config::Get().production;
        const auto dailyRate = production.rateEqualsCapacity ?
                                   capacity :
                                   static_cast<double>(production.baseCapacityUnits);
        return static_cast<float>(
            dailyRate * OME::Engine::ProductionMultiplier(*state, context));
    }

    bool Native_ForceMilkMaid(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Driver::ForceMilkMaid(a_actor, "native");
    }

    // Native: Int RerollInitialMilkMaids()
    std::int32_t Native_RerollInitialMilkMaids(RE::StaticFunctionTag*)
    {
        return OME::Factions::RerollInitialMilkMaids();
    }

    // Native: Bool AddMilkMaidRule(Form akForm)
    bool Native_AddMilkMaidRule(RE::StaticFunctionTag*, RE::TESForm* a_form)
    {
        return a_form && OME::Factions::AddMilkMaidRule(a_form->GetFormID());
    }

    // Native: Bool RemoveMilkMaidRule(Form akForm)
    bool Native_RemoveMilkMaidRule(RE::StaticFunctionTag*, RE::TESForm* a_form)
    {
        return a_form && OME::Factions::RemoveMilkMaidRule(a_form->GetFormID());
    }

    // Native: Int GetMilkMaidRollCount() / GetMilkMaidRollSelectedCount()
    std::int32_t Native_GetMilkMaidRollCount(RE::StaticFunctionTag*)
    {
        return static_cast<std::int32_t>(OME::State::MilkMaidRolls().size());
    }

    std::int32_t Native_GetMilkMaidRollSelectedCount(RE::StaticFunctionTag*)
    {
        const auto rolls = OME::State::MilkMaidRolls();
        return static_cast<std::int32_t>(std::count_if(rolls.begin(), rolls.end(),
            [](const OME::State::MilkMaidRoll& a_roll) { return a_roll.selected; }));
    }

    // Native: Int GetMilkMaidRuleCount()
    std::int32_t Native_GetMilkMaidRuleCount(RE::StaticFunctionTag*)
    {
        return static_cast<std::int32_t>(OME::State::MilkMaidRules().size());
    }

    // Native: none SetInitialMilkMaidConfig(Int aiPercent, Bool abSkipProtected)
    // Debug/MCM support: changes the live config without a restart.
    void Native_SetInitialMilkMaidConfig(RE::StaticFunctionTag*,
        std::int32_t a_percent, bool a_skipProtected)
    {
        auto& production = OME::Config::Mutable().production;
        production.initialMilkMaidPercent = (std::clamp)(a_percent, 0, 100);
        production.initialMilkMaidSkipProtected = a_skipProtected;
    }

    // Native: Bool SellMilkJar(Actor akBuyer, Form akJar, Int aiCount)
    // Private player->NPC sale used by dialogue fragments. Removes the jars
    // from the player, makes the buyer drink them, pays the Speech-scaled
    // price and publishes OME_MilkSold once.
    bool Native_SellMilkJar(RE::StaticFunctionTag*, RE::Actor* a_buyer,
        RE::TESForm* a_jar, std::int32_t a_count)
    {
        auto* jar = a_jar ? a_jar->As<RE::AlchemyItem>() : nullptr;
        return jar && OME::Economy::SellJarToNPC(a_buyer, jar, a_count);
    }

    // Native: Bool SellBestMilkJar(Actor akBuyer)
    // Convenience for dialogue fragments: sells the most valuable OME jar the
    // buyer can afford.
    bool Native_SellBestMilkJar(RE::StaticFunctionTag*, RE::Actor* a_buyer)
    {
        return OME::Economy::SellBestJarToNPC(a_buyer);
    }

    // Native: Int GetMilkJarPrice(Actor akBuyer, Form akJar, Int aiCount)
    // Quote for dialogue conditions/UI; the seller is the player. Mirrors the
    // final SellJarToNPC price (city, saturation and vendor type), so the
    // dialogue quote matches what the buyer actually pays.
    std::int32_t Native_GetMilkJarPrice(RE::StaticFunctionTag*, RE::Actor* a_buyer,
        RE::TESForm* a_jar, std::int32_t a_count)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* jar = a_jar ? a_jar->As<RE::AlchemyItem>() : nullptr;
        if (!player || !jar) {
            return 0;
        }
        const int basePrice = OME::Economy::PriceFor(player, jar, a_count);
        if (basePrice <= 0 || !a_buyer) {
            return basePrice;
        }
        const auto city = OME::Market::FromLocation(
            OME::Management::LocationName(a_buyer));
        const auto now = OME::State::CurrentGameTime();
        return (std::max)(1, static_cast<int>(std::floor(
            static_cast<double>(basePrice) *
            OME::Market::PriceMultiplier(city) *
            OME::Market::SaturationMultiplier(city, now) *
            OME::Market::VendorTypePriceMultiplier(
                OME::Market::VendorTypeOf(a_buyer)))));
    }

    // Native: Float[] GetSunHelmNeeds()
    // [thirst, hunger, fatigue, available]; zeros when SunHelm is absent.
    std::vector<float> Native_GetSunHelmNeeds(RE::StaticFunctionTag*)
    {
        const auto needs = OME::SunHelm::ReadNeeds();
        return { needs[0], needs[1], needs[2], needs[3] };
    }

    // Native: Bool IsMilkSource(Actor akActor)
    // True for a permanent Milk Maid or an integrated pregnant actor.
    bool Native_IsMilkSource(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Dialogue::IsMilkSource(a_actor);
    }

    // Native: Int GetMilkingChance(Actor akTarget, Bool abPlayerIsSource)
    std::int32_t Native_GetMilkingChance(
        RE::StaticFunctionTag*, RE::Actor* a_target, bool a_playerIsSource)
    {
        return OME::Dialogue::MilkingChance(a_target, a_playerIsSource);
    }

    // Native: Int GetSaleChance(Actor akBuyer)
    std::int32_t Native_GetSaleChance(RE::StaticFunctionTag*, RE::Actor* a_buyer)
    {
        return OME::Dialogue::SaleChance(a_buyer);
    }

    // Native: Bool RecruitMilkMaid(Actor akActor) - Speech check + recruit.
    bool Native_RecruitMilkMaid(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Management::RecruitMilkMaid(a_actor);
    }



    // Native: Bool ManageMilkMaid(Actor akSpeaker) - assigned-maid submenu.
    bool Native_ManageMilkMaid(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        OME::Management::Interact(a_actor);
        return true;
    }

    // Native: Bool CureMilkMaid(Actor akActor)
    // Removes the Milk Maid bond; lifetime totals and permanent morphs remain.
    bool Native_CureMilkMaid(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Management::CureMilkMaid(a_actor);
    }

    // Native: Bool DialogueMilkingCheck(Actor akTarget, Bool abPlayerIsSource)
    bool Native_DialogueMilkingCheck(
        RE::StaticFunctionTag*, RE::Actor* a_target, bool a_playerIsSource)
    {
        return OME::Dialogue::MilkingCheck(a_target, a_playerIsSource);
    }

    // Native: Bool DialogueSellMilk(Actor akBuyer, Form akJar, Int aiCount)
    bool Native_DialogueSellMilk(RE::StaticFunctionTag*, RE::Actor* a_buyer,
        RE::TESForm* a_jar, std::int32_t a_count)
    {
        auto* jar = a_jar ? a_jar->As<RE::AlchemyItem>() : nullptr;
        return jar && OME::Dialogue::ProposeSale(a_buyer, jar, a_count);
    }

    // Native: Bool DialogueSellBestMilk(Actor akBuyer)
    bool Native_DialogueSellBestMilk(RE::StaticFunctionTag*, RE::Actor* a_buyer)
    {
        return OME::Dialogue::ProposeBestSale(a_buyer);
    }

    // Native: Bool DialogueStartMilking(Actor akTarget, Bool abPlayerIsSource)
    bool Native_DialogueStartMilking(
        RE::StaticFunctionTag*, RE::Actor* a_target, bool a_playerIsSource)
    {
        if (!OME::Consent::CanMilk(a_target)) {
            OME::Notifications::QueueLocalized(
                OME::Notifications::Level::Warning,
                "dialogue.consentCombat", "", false);
            return false;
        }
        const bool started =
            OME::AnimationBus::StartMilkingScene(a_target, a_playerIsSource);
        if (started) {
            OME::Consent::OnMilkingStarted(a_target);
        }
        return started;
    }

    // Native: Float GetConsentModifier(Actor akTarget)
    // Percentage points from relationship, recent milking and cached arousal.
    float Native_GetConsentModifier(RE::StaticFunctionTag*, RE::Actor* a_target)
    {
        return static_cast<float>(OME::Consent::ChanceModifier(a_target));
    }

    // Native: Bool SetMilkedRecentlyDebug(Actor akActor, Float afHoursAgo)
    // Test hook for the recent-milking consent penalty.
    bool Native_SetMilkedRecentlyDebug(
        RE::StaticFunctionTag*, RE::Actor* a_actor, float a_hoursAgo)
    {
        if (!a_actor) {
            return false;
        }
        const auto hours = (std::max)(0.0, static_cast<double>(a_hoursAgo));
        const auto now = OME::State::CurrentGameTime();
        OME::State::Mutate(a_actor->GetFormID(),
            [hours, now](OME::State::ActorState& a_state) {
                a_state.lastMilkedAt = (std::max)(0.0, now - hours);
            });
        return true;
    }

    // Native: Int GetDenseChance(Actor akTarget)
    std::int32_t Native_GetDenseChance(RE::StaticFunctionTag*, RE::Actor* a_target)
    {
        return OME::Dialogue::DenseChance(a_target);
    }

    // Native: Bool DialogueAdministerDense(Actor akTarget)
    bool Native_DialogueAdministerDense(RE::StaticFunctionTag*, RE::Actor* a_target)
    {
        return OME::Dialogue::AdministerDense(a_target);
    }

    // Native: Bool IsPlayerMilkCompelled()
    // True when the player's milk addiction is at/above the configured
    // compulsion threshold. Used by dialogue fragments to skip the refusal
    // branch and auto-drink an NPC offer.
    bool Native_IsPlayerMilkCompelled(RE::StaticFunctionTag*)
    {
        return OME::Dialogue::IsPlayerMilkCompelled();
    }

    // Native: Bool TryPlayerCompelledMilk(Actor akSource)
    // Extracts the configured compulsion dose from akSource and feeds the
    // player. Returns false when the player is not compelled or the source
    // has no milk.
    bool Native_TryPlayerCompelledMilk(RE::StaticFunctionTag*, RE::Actor* a_source)
    {
        return OME::Dialogue::TryPlayerCompelledMilk(a_source);
    }

    // Native: Bool AcceptMilkOffer(Actor akSource, Float afUnits)
    // Normal accept path for a dialogue offer: extract afUnits from the NPC
    // source and apply the milk dose to the player.
    bool Native_AcceptMilkOffer(
        RE::StaticFunctionTag*, RE::Actor* a_source, float a_units)
    {
        return OME::Dialogue::AcceptMilkOffer(a_source, static_cast<double>(a_units));
    }

    bool Native_AcceptSemenOffer(
        RE::StaticFunctionTag*, RE::Actor* a_source, float a_units)
    {
        return OME::Dialogue::AcceptSemenOffer(a_source, static_cast<double>(a_units));
    }

    bool Native_AcceptFluidOffer(
        RE::StaticFunctionTag*, RE::Actor* a_source, float a_units, std::int32_t a_fluid)
    {
        if (a_fluid < static_cast<int>(OME::Fluid::Milk) ||
            a_fluid > static_cast<int>(OME::Fluid::Semen)) {
            return false;
        }
        return OME::Dialogue::AcceptFluidOffer(
            a_source, static_cast<double>(a_units), static_cast<OME::Fluid>(a_fluid));
    }

    // Native: Float[] GetMilkMaidInfo(Actor akActor)
    // Layout documented in OMilkEconomyNative.psc and docs/ADDON_API.md.
    std::vector<float> Native_GetMilkMaidInfo(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        std::vector<float> out(31, 0.0f);
        if (!a_actor) {
            return out;
        }
        const auto info = OME::Info::Build(a_actor);
        out[0] = info.hasState ? 1.0f : 0.0f;
        out[1] = info.isMilkMaid ? 1.0f : 0.0f;
        out[2] = info.isMilkSource ? 1.0f : 0.0f;
        out[3] = info.isPregnant ? 1.0f : 0.0f;
        out[4] = info.isMale ? 1.0f : 0.0f;
        out[5] = info.isFuta ? 1.0f : 0.0f;
        out[6] = info.milkReady ? 1.0f : 0.0f;
        out[7] = info.semenReady ? 1.0f : 0.0f;
        out[8] = info.hasDenseJar ? 1.0f : 0.0f;
        out[9] = info.hasJar ? 1.0f : 0.0f;
        out[10] = static_cast<float>(info.fullnessUnits);
        out[11] = static_cast<float>(info.capacityUnits);
        out[12] = static_cast<float>(info.fullnessPercent);
        out[13] = static_cast<float>(info.semenUnits);
        out[14] = static_cast<float>(info.semenCapacityUnits);
        out[15] = static_cast<float>(info.semenPercent);
        out[16] = static_cast<float>(info.milkAddiction);
        out[17] = static_cast<float>(info.productionMultiplier);
        out[18] = static_cast<float>(info.productionRatePerDay);
        out[19] = static_cast<float>(info.nextMilkHours);
        out[20] = static_cast<float>(info.nextSemenHours);
        out[21] = static_cast<float>(info.milkQuality);
        // Floats are exact only for 24-bit integers. Keep the legacy low word
        // at [22] and append the remaining 16-bit words at [28], [29] and [30].
        // Full 64-bit mask = w0 + w1*65536 + w2*2^32 + w3*2^48; the JSON
        // context exposes it as an integer.
        out[22] = static_cast<float>(info.traits & 0xFFFFu);
        out[23] = static_cast<float>(info.milkQualityScore);
        out[24] = static_cast<float>(info.milkQualityTier);
        out[25] = static_cast<float>(info.semenQuality);
        out[26] = static_cast<float>(info.semenQualityScore);
        out[27] = static_cast<float>(info.semenQualityTier);
        out[28] = static_cast<float>((info.traits >> 16) & 0xFFFFu);
        out[29] = static_cast<float>((info.traits >> 32) & 0xFFFFu);
        out[30] = static_cast<float>((info.traits >> 48) & 0xFFFFu);
        return out;
    }

    float Native_GetNextMilkingTime(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return static_cast<float>(OME::Info::NextMilkingTimeHours(a_actor));
    }

    float Native_GetMilkQuality(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return static_cast<float>(OME::Info::MilkQuality(a_actor));
    }

    float Native_GetSemenQuality(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return static_cast<float>(OME::Info::SemenQuality(a_actor));
    }

    std::int32_t Native_GetMilkQualityTier(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        const auto state = a_actor ? OME::State::Find(a_actor->GetFormID()) : std::nullopt;
        const auto info = state ? OME::Quality::ForMilk(*state) : OME::Quality::ForLiters(0.0);
        return static_cast<std::int32_t>(OME::Quality::TierIndex(info.tier));
    }

    std::int32_t Native_GetSemenQualityTier(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        const auto state = a_actor ? OME::State::Find(a_actor->GetFormID()) : std::nullopt;
        const auto info = state ? OME::Quality::ForSemen(*state) : OME::Quality::ForLiters(0.0);
        return static_cast<std::int32_t>(OME::Quality::TierIndex(info.tier));
    }

    float Native_GetMilkQualityScore(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        const auto state = a_actor ? OME::State::Find(a_actor->GetFormID()) : std::nullopt;
        return static_cast<float>((state ? OME::Quality::ForMilk(*state) :
                                           OME::Quality::ForLiters(0.0))
                                      .liters);
    }

    float Native_GetSemenQualityScore(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        const auto state = a_actor ? OME::State::Find(a_actor->GetFormID()) : std::nullopt;
        return static_cast<float>((state ? OME::Quality::ForSemen(*state) :
                                           OME::Quality::ForLiters(0.0))
                                      .liters);
    }

    std::string Native_GetMilkQualityLabel(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        const auto state = a_actor ? OME::State::Find(a_actor->GetFormID()) : std::nullopt;
        const auto info = state ? OME::Quality::ForMilk(*state) : OME::Quality::ForLiters(0.0);
        return OME::Quality::TierLabel(info.tier);
    }

    std::string Native_GetSemenQualityLabel(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        const auto state = a_actor ? OME::State::Find(a_actor->GetFormID()) : std::nullopt;
        const auto info = state ? OME::Quality::ForSemen(*state) : OME::Quality::ForLiters(0.0);
        return OME::Quality::TierLabel(info.tier);
    }

    std::string Native_GetMilkQualityComment(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        const auto state = a_actor ? OME::State::Find(a_actor->GetFormID()) : std::nullopt;
        const auto info = state ? OME::Quality::ForMilk(*state) : OME::Quality::ForLiters(0.0);
        return std::format("{}: {} ({:.1f} L)",
            OME::Locale::Get("status.milk"),
            OME::Quality::TierLabel(info.tier),
            info.liters);
    }

    std::string Native_GetSemenQualityComment(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        const auto state = a_actor ? OME::State::Find(a_actor->GetFormID()) : std::nullopt;
        const auto info = state ? OME::Quality::ForSemen(*state) : OME::Quality::ForLiters(0.0);
        return std::format("{}: {} ({:.1f} L)",
            OME::Locale::Get("status.semen"),
            OME::Quality::TierLabel(info.tier),
            info.liters);
    }

    bool Native_IsMilkReady(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Info::IsMilkReady(a_actor);
    }

    bool Native_IsSemenReady(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Info::IsSemenReady(a_actor);
    }

    bool Native_HasDenseJar(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Items::HasDenseJar(a_actor);
    }

    bool Native_HasJar(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Items::HasJar(a_actor);
    }

    // Native: Bool ShowMilkStatus(Actor akSpeaker)
    // Compact HUD line used by the "Status" dialogue suboption. Queues no
    // dialog/message box, so it never freezes the conversation.
    bool Native_ShowMilkStatus(RE::StaticFunctionTag*, RE::Actor* a_speaker)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return false;
        }
        const auto playerInfo = OME::Info::Build(player);
        std::string text;
        try {
            text = std::format("{}: {} {:.0f}% | {} {:.0f}% | {} {:.1f} h",
                OME::Locale::Get("status.you"),
                OME::Locale::Get("status.milk"),
                playerInfo.fullnessPercent,
                OME::Locale::Get("status.addiction"),
                playerInfo.milkAddiction,
                OME::Locale::Get("status.next"),
                playerInfo.nextMilkHours);
            text += std::format(" | {} {}",
                OME::Locale::Get("status.quality"),
                OME::Quality::TierLabel(
                    static_cast<OME::Quality::Tier>(playerInfo.milkQualityTier)));
            if (a_speaker && a_speaker != player) {
                const auto speaker = OME::Info::Build(a_speaker);
                if (speaker.isMilkSource) {
                    text += std::format(" | {}: {} {:.0f}% ({} {})",
                        OME::Locale::Get("status.speaker"),
                        OME::Locale::Get("status.milk"),
                        speaker.fullnessPercent,
                        OME::Locale::Get("status.quality"),
                        OME::Quality::TierLabel(
                            static_cast<OME::Quality::Tier>(speaker.milkQualityTier)));
                }
                if (speaker.isMale || speaker.isFuta) {
                    text += std::format(" | {} {:.0f}% ({} {})",
                        OME::Locale::Get("status.semen"),
                        speaker.semenPercent,
                        OME::Locale::Get("status.quality"),
                        OME::Quality::TierLabel(
                            static_cast<OME::Quality::Tier>(speaker.semenQualityTier)));
                }
                if (speaker.traits != 0) {
                    text += std::format(" | Traits: {}",
                        OME::Traits::Summary(speaker.traits));
                }
            }
        } catch (const std::format_error&) {
            text = "OMilkEconomy: status unavailable";
        }
        RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, false);
        return true;
    }

    // Native: Float GetDiscomfortPercent()
    float Native_GetDiscomfortPercent(RE::StaticFunctionTag*)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !OME::Config::Get().production.discomfortEnabled) {
            return 0.0f;
        }
        return static_cast<float>(OME::Discomfort::Percent(player));
    }

    // Native: Float GetMilkWeightKg()
    // 1 L of milk = 1 kg. The quest script applies it as a temporary negative
    // CarryWeight modifier; C++ never calls Actor::ModActorValue (the Papyrus
    // VM thread has no usable ActorValueOwner for that call).
    float Native_GetMilkWeightKg(RE::StaticFunctionTag*)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return 0.0f;
        }
        const auto state = OME::State::Find(player->GetFormID());
        return state ? static_cast<float>(
                           OME::Engine::MilkWeightKg(state->fullnessUnits) *
                           OME::Traits::MilkWeightMultiplier(state->traits)) :
                       0.0f;
    }

    // Native: Float GetFhuTotalCum(Actor akActor)
    // Per-actor FHU retention readback (debug/UI).
    float Native_GetFhuTotalCum(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return OME::Fhu::TotalCumFor(a_actor);
    }

    // Native: Float GetFhuBonusPercent(Actor akActor)
    // Per-actor FHU production bonus as a percentage (e.g. 4.0 = +4%).
    float Native_GetFhuBonusPercent(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        return static_cast<float>(OME::Fhu::BonusFor(a_actor) * 100.0);
    }

    float Native_GetDiscomfortDefensePercent(RE::StaticFunctionTag*)
    {
        return static_cast<float>(OME::Config::Get().production.discomfortDefensePercent);
    }

    float Native_GetDiscomfortHealthPercent(RE::StaticFunctionTag*)
    {
        return static_cast<float>(OME::Config::Get().production.discomfortHealthPercent);
    }

    // Native: Float GetWithdrawalPercent()
    // 0-100 severity. The quest tick adds/removes the withdrawal ability when
    // this crosses zero; drinking milk clears it immediately.
    float Native_GetWithdrawalPercent(RE::StaticFunctionTag*)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        return player ? static_cast<float>(OME::Withdrawal::Percent(player)) : 0.0f;
    }

    // Native: Float GetWithdrawalSpeechPenalty()
    // Scaled Speech penalty in points for the ability script.
    float Native_GetWithdrawalSpeechPenalty(RE::StaticFunctionTag*)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        return player ? static_cast<float>(OME::Withdrawal::SpeechPenalty(player)) : 0.0f;
    }

    // Native: none ApplyDiscomfortArousal()
    // Called by the ability script every 10 s. Only touches OSL arousal; the
    // script owns the actor-value modifiers.
    void Native_ApplyDiscomfortArousal(RE::StaticFunctionTag*)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }
        const auto& production = OME::Config::Get().production;
        const auto severity = OME::Discomfort::Percent(player) / 100.0;
        if (severity <= 0.0 || production.discomfortArousalPerMinute <= 0.0) {
            return;
        }
        OME::Arousal::Add(player, static_cast<float>(
            severity * production.discomfortArousalPerMinute * (10.0 / 60.0)));
    }

    // Native: none RefreshBodyEffects()
    // Diagnostic hook: the quest script owns the discomfort ability and milk
    // carry weight now, so this only refreshes the HUD after debug state edits.
    void Native_RefreshBodyEffects(RE::StaticFunctionTag*)
    {
        OME::Widgets::Refresh();
    }

    // Native: Int PeekMilkSelfBottle()
    std::int32_t Native_PeekMilkSelfBottle(RE::StaticFunctionTag*)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        return player ? OME::MilkSelf::NextBottle(player) : 0;
    }

    // Native: Int ExtractMilkSelfBottle()
    std::int32_t Native_ExtractMilkSelfBottle(RE::StaticFunctionTag*)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        return player ? OME::MilkSelf::ExtractBottle(player) : 0;
    }

    // Native: none NotifyMilkSelf(Int aiExtracted, Bool abCancelled)
    void Native_NotifyMilkSelf(RE::StaticFunctionTag*,
        std::int32_t a_extracted, bool a_cancelled)
    {
        if (a_cancelled) {
            OME::Notifications::QueueLocalized(OME::Notifications::Level::Info,
                "production.milk_self_cancelled", {}, false);
        } else if (a_extracted > 0) {
            OME::Notifications::QueueLocalized(OME::Notifications::Level::Info,
                "production.milk_self_complete", {}, false);
        } else {
            OME::Notifications::QueueLocalized(OME::Notifications::Level::Info,
                "production.milk_self_empty", {}, false);
        }
    }

    // Native: String GetActorContextJson(Actor akActor)
    // Expanded on-demand context for SkyrimNet and other event consumers.
    std::string Native_GetActorContextJson(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return "{}";
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        const auto& production = OME::Config::Get().production;
        const auto unitsPerLiter = static_cast<double>((std::max)(1, production.unitsPerLiter));

        nlohmann::json json;
        json["formId"] = std::format("0x{:08X}", a_actor->GetFormID());
        json["name"] = a_actor->GetName() ? a_actor->GetName() : "";
        json["isMilkMaid"] = state && state->isMilkMaid;
        json["milkMaidSource"] = state ? state->milkMaidSource : 0;
        json["traits"] = state ? state->traits : 0;
        json["traitNames"] = state ? OME::Traits::Summary(state->traits) : "";
        json["traitDetails"] = state ? OME::Traits::Details(state->traits) : "";
        json["isNight"] = OME::Traits::IsNight();
        json["isDay"] = OME::Traits::IsDay();
        json["weatherRain"] = OME::Traits::IsRaining();
        json["weatherSnow"] = OME::Traits::IsSnowing();
        json["weatherClear"] = OME::Traits::IsClearWeather();
        json["weatherCloudy"] = OME::Traits::IsCloudyWeather();
        json["fullMoon"] = OME::Traits::IsFullMoon();
        if (state) {
            json["traitConditionalProduction"] =
                OME::Traits::NightProductionMultiplier(state->traits) *
                OME::Traits::DayProductionMultiplier(state->traits) *
                OME::Traits::WeatherProductionMultiplier(state->traits) *
                OME::Traits::MoonProductionMultiplier(state->traits);
            json["traitConditionalQuality"] =
                OME::Traits::NightQualityMultiplier(state->traits) *
                OME::Traits::DayQualityMultiplier(state->traits) *
                OME::Traits::WeatherQualityMultiplier(state->traits) *
                OME::Traits::MoonQualityMultiplier(state->traits);
        }
        json["bloodline"] = OME::Bloodline::KindName(
            OME::Bloodline::DetectKind(a_actor));
        json["race"] = OME::Bloodline::RaceName(
            OME::Bloodline::DetectRace(a_actor));
        json["bloodlineSex"] = OME::Bloodline::SexName(
            OME::Bloodline::DetectSex(a_actor));
        json["bloodlinePath"] = state ? state->bloodlinePath : 0;
        json["bloodlineNodes"] = state ? state->bloodlineNodes : 0;
        json["bloodlineRanks"] = state ? state->bloodlineRanks : 0;
        json["bloodlinePoints"] = state ? state->bloodlinePoints : 0;
        json["bloodlineProgress"] = state ? state->bloodlineProgress : 0.0;
        json["bloodlineEarned"] = state ? state->bloodlineEarned : 0;
        json["bloodlineMaleNodes"] = state ? state->bloodlineMaleNodes : 0;
        json["bloodlineMaleRanks"] = state ? state->bloodlineMaleRanks : 0;
        json["bloodlineSemenPoints"] = state ? state->bloodlineSemenPoints : 0;
        json["bloodlineSemenProgress"] =
            state ? state->bloodlineSemenProgress : 0.0;
        json["bloodlineSemenEarned"] =
            state ? state->bloodlineSemenEarned : 0;
        json["npcTreePath"] = state ? state->npcTreePath : 0;
        json["npcTreeVersion"] = state ? state->npcTreeVersion : 0;
        json["npcMilkNodes"] = state ? state->npcMilkNodes : 0;
        json["npcMilkRanks"] = state ? state->npcMilkRanks : 0;
        json["npcMilkPoints"] = state ? state->npcMilkPoints : 0;
        json["npcMilkProgress"] = state ? state->npcMilkProgress : 0.0;
        json["npcMilkEarned"] = state ? state->npcMilkEarned : 0;
        json["npcSemenNodes"] = state ? state->npcSemenNodes : 0;
        json["npcSemenRanks"] = state ? state->npcSemenRanks : 0;
        json["npcSemenPoints"] = state ? state->npcSemenPoints : 0;
        json["npcSemenProgress"] = state ? state->npcSemenProgress : 0.0;
        json["npcSemenEarned"] = state ? state->npcSemenEarned : 0;
        if (state) {
            json["npcNextMilkCost"] = OME::NpcTree::NextMilkCost(*state);
            json["npcNextSemenCost"] = OME::NpcTree::NextSemenCost(*state);
        }
        if (state) {
            const int femaleEarned = OME::Bloodline::MaidLevel(
                *state, OME::Bloodline::NodeSex::Female);
            const int maleEarned = OME::Bloodline::MaidLevel(
                *state, OME::Bloodline::NodeSex::Male);
            json["maidLevel"] = femaleEarned;
            json["seedLevel"] = maleEarned;
            json["bloodlineNextMilkCost"] =
                OME::Bloodline::NextMilkPointCost(femaleEarned);
            json["bloodlineNextSemenCost"] =
                OME::Bloodline::NextSemenPointCost(maleEarned);
        }
        json["deceivedConversion"] = state && state->deceivedConversion;
        json["forcedConversion"] = state && state->forcedConversion;
        json["honestConversion"] = state && state->honestConversion;
        json["isDeceived"] = state && state->deceivedConversion;
        json["isShocked"] = OME::Factions::IsDeceived(a_actor);
        json["conversionMethod"] =
            state && state->deceivedConversion ? "deceived" :
            state && state->forcedConversion  ? "forced" :
            state && state->honestConversion  ? "honest" :
                                                "";
        json["isManaged"] = state && state->managedByPlayer;
        json["managedRole"] = state ? state->managedRole : 0;
        json["managedRoleName"] = state ?
            OME::Management::RoleLabel(
                OME::Management::RoleOf(*state)) :
            "";
        json["managedLocation"] = state ? state->managedLocation : "";
        json["managedPendingGold"] = state ? state->managedPendingGold : 0.0;
        json["isFollower"] = OME::Management::IsFollower(a_actor);
        json["bestSocialSkill"] = OME::Management::BestManagementSkill();
        json["recruitDc"] = state && state->isMilkMaid ?
                                (state->deceivedConversion ? 50 : 75) :
                                0;
        json["isFuta"] = OME::Factions::IsFuta(a_actor);
        json["isMale"] = OME::Factions::IsMale(a_actor);
        if (state) {
            const auto capacity = OME::Engine::CapacityUnits(state->totalProducedUnits);
            const auto semenCapacity =
                OME::Engine::SemenCapacityUnits(state->totalSemenProducedUnits);
            json["fullnessUnits"] = state->fullnessUnits;
            json["capacityUnits"] = capacity;
            json["fullnessPercent"] =
                capacity > 0.0 ? (state->fullnessUnits / capacity) * 100.0 : 0.0;
            json["totalProducedUnits"] = state->totalProducedUnits;
            json["milkLiters"] = state->totalProducedUnits / unitsPerLiter;
            json["semenUnits"] = state->semenUnits;
            json["semenCapacityUnits"] = semenCapacity;
            json["semenPercent"] =
                semenCapacity > 0.0 ? (state->semenUnits / semenCapacity) * 100.0 : 0.0;
            json["totalSemenProducedUnits"] = state->totalSemenProducedUnits;
            json["semenLiters"] = state->totalSemenProducedUnits / unitsPerLiter;
            json["milkAddiction"] = state->milkAddiction;
            json["withdrawal"] = OME::Withdrawal::Percent(a_actor);
            json["withdrawalSpeechPenalty"] =
                OME::Withdrawal::SpeechPenalty(a_actor);
            json["lastMilkDoseAt"] = state->lastMilkDoseAt;
            json["lastMilkedAt"] = state->lastMilkedAt;
                }

        const auto location = OME::Management::LocationName(a_actor);
        const auto city = OME::Market::FromLocation(location);
        const auto now = OME::State::CurrentGameTime();
        json["marketCity"] = OME::Market::CityName(city);
        json["marketPriceMultiplier"] = OME::Market::PriceMultiplier(city);
        json["marketSaturation"] =
            OME::Market::SaturationMultiplier(city, now);
        json["consentModifier"] = OME::Consent::ChanceModifier(a_actor);

        const auto milkQuality = state ? OME::Quality::ForMilk(*state) :
                                         OME::Quality::ForLiters(0.0);
        const auto semenQuality = state ? OME::Quality::ForSemen(*state) :
                                          OME::Quality::ForLiters(0.0);
        json["milkQuality"] = milkQuality.multiplier;
        json["milkQualityScore"] = milkQuality.liters;
        json["milkQualityTier"] = OME::Quality::TierIndex(milkQuality.tier);
        json["milkQualityLabel"] = OME::Quality::TierLabel(milkQuality.tier);
        json["semenQuality"] = semenQuality.multiplier;
        json["semenQualityScore"] = semenQuality.liters;
        json["semenQualityTier"] = OME::Quality::TierIndex(semenQuality.tier);
        json["semenQualityLabel"] = OME::Quality::TierLabel(semenQuality.tier);
        json["qualityAffectsPotency"] = OME::Config::Get().quality.affectsPotency;
        json["qualityAffectsPrice"] = OME::Config::Get().quality.affectsPrice;
        json["managementShare"] = OME::Management::PlayerShareFraction(
            OME::Quality::TierIndex(milkQuality.tier),
            state ? state->traits : 0);

        return json.dump();
    }

    struct OStimDoseState
    {
        std::string sceneId;
        std::uint64_t lastSceneMs{ 0 };
        std::uint64_t lastOrgasmMs{ 0 };
    };

    std::mutex g_ostimDoseMutex;
    std::unordered_map<std::uint64_t, OStimDoseState> g_ostimDose;

    [[nodiscard]] std::uint64_t nowMs() noexcept
    {
        using namespace std::chrono;
        return static_cast<std::uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
    }

    [[nodiscard]] std::uint64_t pairKey(RE::FormID a_source, RE::FormID a_drinker) noexcept
    {
        return (static_cast<std::uint64_t>(a_source) << 32) | static_cast<std::uint64_t>(a_drinker);
    }

    // Shared dedup/cooldown gate for OStim dose and extraction calls. State is
    // keyed by source/drinker pair; scene changes and orgasms have independent
    // windows so an orgasm is never suppressed by the preceding scene change.
    bool reserveOStimSlot(RE::FormID a_source, RE::FormID a_drinker,
        const std::string& a_sceneId, bool a_orgasm)
    {
        const auto& economy = OME::Config::Get().economy;
        const auto sceneCooldownMs = static_cast<std::uint64_t>((std::max)(0, economy.ostimSceneCooldownMs));
        const auto minIntervalMs = static_cast<std::uint64_t>((std::max)(0, economy.ostimMinIntervalMs));
        const auto orgasmCooldownMs = static_cast<std::uint64_t>((std::max)(0, economy.ostimOrgasmCooldownMs));
        const auto ms = nowMs();

        std::lock_guard lock(g_ostimDoseMutex);
        auto& st = g_ostimDose[pairKey(a_source, a_drinker)];
        if (a_orgasm) {
            if (st.lastOrgasmMs != 0 && ms - st.lastOrgasmMs < orgasmCooldownMs) {
                return false;
            }
            st.lastOrgasmMs = ms;
        } else {
            if (st.sceneId == a_sceneId && st.lastSceneMs != 0 && ms - st.lastSceneMs < sceneCooldownMs) {
                return false;
            }
            if (st.lastSceneMs != 0 && ms - st.lastSceneMs < minIntervalMs) {
                return false;
            }
            st.sceneId = a_sceneId;
            st.lastSceneMs = ms;
        }
        return true;
    }

    // Native: Bool AddOStimMilkDose(Actor akTarget, Actor akDrinker, Int threadId, String sceneId, Int speed, Bool orgasm)
    // Applies an OStim breastfeed/suckling dose with C++-side cooldown/dedup.
    // Returns true only when this dose converts the drinker into a Milk Maid (Driver::ApplyDose contract).
    bool Native_AddOStimMilkDose(RE::StaticFunctionTag*, RE::Actor* a_target, RE::Actor* a_drinker,
        std::int32_t a_threadId, RE::BSFixedString a_sceneId, std::int32_t a_speed, bool a_orgasm)
    {
        if (!a_target || !a_drinker || a_target == a_drinker) {
            return false;
        }

        // Breastfeeding/suckling only makes sense from a female or futa source.
        // Without this gate a male target in a mis-tagged scene could hand out
        // milk through the generic MilkFluid fallback.
        const bool futaSource = OME::Factions::IsFuta(a_target);
        if (OME::Factions::IsMale(a_target) && !futaSource) {
            return false;
        }

        const auto sourceId = a_target->GetFormID();
        const auto drinkerId = a_drinker->GetFormID();
        const auto sceneId = a_sceneId.c_str() ? std::string(a_sceneId.c_str()) : std::string{};

        const auto& economy = OME::Config::Get().economy;
        double units = (std::max)(0.0, economy.ostimBaseDoseUnits);
        const auto speed = std::clamp<int>(a_speed, 0, 3);
        units *= (1.0 + ((std::max)(0.0, economy.ostimSpeedScalePerLevel) * static_cast<double>(speed)));
        if (a_orgasm) {
            units += (std::max)(0.0, economy.ostimOrgasmBonusUnits);
        }

        if (!reserveOStimSlot(sourceId, drinkerId, sceneId, a_orgasm)) {
            return false;
        }

        const auto fluid = OME::FluidForActor::MilkFluid(a_target);
        const auto qualityScale = OME::Quality::EffectMultiplier(
            OME::Quality::ForActor(a_target, fluid));
        SKSE::log::debug("OME: OStim dose src={:08X} drinker={:08X} tid={} scene={} speed={} orgasm={} units={:.2f}",
            sourceId, drinkerId, a_threadId, sceneId, speed, a_orgasm, units);
        return OME::Driver::ApplyDose(a_drinker, units, fluid,
            static_cast<std::uint32_t>(std::max<std::int32_t>(0, a_threadId)),
            qualityScale);
    }

    // Native: Bool AddOStimSemenDose(Actor akSource, Actor akDrinker, Int threadId, String sceneId, Int speed, Bool orgasm)
    // OStim blowjob/fellatio dose. The source is the penis owner; the drinker
    // receives semen (futanari semen for a futa source).
    bool Native_AddOStimSemenDose(RE::StaticFunctionTag*, RE::Actor* a_target, RE::Actor* a_drinker,
        std::int32_t a_threadId, RE::BSFixedString a_sceneId, std::int32_t a_speed, bool a_orgasm)
    {
        if (!a_target || !a_drinker || a_target == a_drinker) {
            return false;
        }

        // Blowjob/fellatio doses only apply when the source actually owns a
        // penis with a semen reserve. The old fallback to Fluid::Milk could
        // make a mis-tagged female source hand out milk as semen.
        const bool futaSource = OME::Factions::IsFuta(a_target);
        const bool maleSource = OME::Factions::IsMale(a_target);
        if (!futaSource && !maleSource) {
            return false;
        }

        const auto sourceId = a_target->GetFormID();
        const auto drinkerId = a_drinker->GetFormID();
        const auto sceneId = a_sceneId.c_str() ? std::string(a_sceneId.c_str()) : std::string{};

        const auto& economy = OME::Config::Get().economy;
        double units = (std::max)(0.0, economy.ostimBaseDoseUnits);
        const auto speed = std::clamp<int>(a_speed, 0, 3);
        units *= (1.0 + ((std::max)(0.0, economy.ostimSpeedScalePerLevel) * static_cast<double>(speed)));
        if (a_orgasm) {
            units += (std::max)(0.0, economy.ostimOrgasmBonusUnits);
        }

        if (!reserveOStimSlot(sourceId, drinkerId, sceneId, a_orgasm)) {
            return false;
        }

        const auto fluid = OME::FluidForActor::SemenFluid(a_target);
        const auto qualityScale = OME::Quality::EffectMultiplier(
            OME::Quality::ForActor(a_target, fluid));
        SKSE::log::debug("OME: OStim semen dose src={:08X} drinker={:08X} tid={} scene={} speed={} orgasm={} units={:.2f}",
            sourceId, drinkerId, a_threadId, sceneId, speed, a_orgasm, units);
        return OME::Driver::ApplyDose(a_drinker, units, fluid,
            static_cast<std::uint32_t>(std::max<std::int32_t>(0, a_threadId)),
            qualityScale);
    }

    // Native: Bool AddOStimSemenExtract(Actor akSource, Actor akDrinker, Int threadId, String sceneId, Int speed, Bool orgasm)
    // Non-penetrative stimulation (handjob/boobjob/grinding/etc.). Only at the
    // source's orgasm: drains one jar from its semen reserve and gives the jar
    // to the actor who performed the action. Self is allowed.
    bool Native_AddOStimSemenExtract(RE::StaticFunctionTag*, RE::Actor* a_target, RE::Actor* a_drinker,
        std::int32_t a_threadId, RE::BSFixedString a_sceneId, std::int32_t a_speed, bool a_orgasm)
    {
        (void)a_speed;
        if (!a_target || !a_drinker || !a_orgasm) {
            return false;
        }
        if (!OME::Config::Get().economy.ostimSemenJarExtraction) {
            return false;
        }
        // The extracting source must own a penis with an OME semen reserve.
        const bool futa = OME::Factions::IsFuta(a_target);
        const bool male = OME::Factions::IsMale(a_target);
        if (!futa && !male) {
            return false;
        }

        const auto& production = OME::Config::Get().production;
        const auto& economy = OME::Config::Get().economy;
        const auto unitsPerJar = economy.jarLitersPerJar *
            static_cast<double>((std::max)(1, production.unitsPerLiter));
        if (unitsPerJar <= 0.0) {
            return false;
        }

        OME::Driver::AdvanceProduction();
        const auto sourceId = a_target->GetFormID();
        const auto sourceKey = std::format("0x{:08X}", sourceId);
        // NPCs met only through OStim may not have a state yet; create it so
        // their semen reserve fills over game time and can be extracted.
        (void)OME::State::GetOrCreate(sourceKey);
        const auto state = OME::State::Find(sourceKey);
        if (!state || state->semenUnits + 1e-6 < unitsPerJar) {
            return false;
        }

        auto* jar = OME::Items::FormAt(futa ? 13 : 11);
        if (!jar) {
            return false;
        }

        const auto drinkerId = a_drinker->GetFormID();
        const auto sceneId = a_sceneId.c_str() ? std::string(a_sceneId.c_str()) : std::string{};
        if (!reserveOStimSlot(sourceId, drinkerId, sceneId, true)) {
            return false;
        }

        const auto extracted = OME::Driver::ExtractSemen(a_target, unitsPerJar, "ostim",
            static_cast<std::uint32_t>(std::max<std::int32_t>(0, a_threadId)));
        if (extracted + 1e-6 < unitsPerJar) {
            return false;
        }

        // Prefer the player as the jar recipient so the collected semen is
        // usable in OME's economy when the player is either participant.
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* recipient = (player && (a_target == player || a_drinker == player)) ? player : a_drinker;
        recipient->AddObjectToContainer(jar, nullptr, 1, nullptr);
        if (recipient == player) {
            OME::Notifications::QueueLocalized(
                OME::Notifications::Level::Info, "production.ostim_semen", {}, false);
        }
        SKSE::log::info("OME: OStim semen jar src={:08X} drinker={:08X} recipient={:08X} tid={} scene={} futa={} units={:.1f}",
            sourceId, drinkerId, recipient ? recipient->GetFormID() : 0, a_threadId, sceneId, futa, extracted);
        return true;
    }

    // Native: Float[] GetOStimDoseDebug(Actor, Actor) - cooldown readback.
    // Layout: [found, lastSceneAgeSec, lastOrgasmAgeSec, trackedPairs]
    std::vector<float> Native_GetOStimDoseDebug(RE::StaticFunctionTag*,
        RE::Actor* a_target, RE::Actor* a_drinker)
    {
        std::vector<float> out(4, 0.0f);
        if (!a_target || !a_drinker) {
            return out;
        }
        const auto key = pairKey(a_target->GetFormID(), a_drinker->GetFormID());
        const auto ms = nowMs();
        std::lock_guard lock(g_ostimDoseMutex);
        out[3] = static_cast<float>(g_ostimDose.size());
        const auto it = g_ostimDose.find(key);
        if (it == g_ostimDose.end()) {
            return out;
        }
        out[0] = 1.0f;
        if (it->second.lastSceneMs != 0) {
            out[1] = static_cast<float>(ms - it->second.lastSceneMs) / 1000.0f;
        }
        if (it->second.lastOrgasmMs != 0) {
            out[2] = static_cast<float>(ms - it->second.lastOrgasmMs) / 1000.0f;
        }
        return out;
    }
}

namespace OME::Papyrus
{
    bool Register(RE::BSScript::IVirtualMachine* a_vm)
    {
        if (!a_vm) {
            return false;
        }
        a_vm->RegisterFunction("GetVersion", "OMilkEconomyNative", Native_GetVersion);
        a_vm->RegisterFunction("SetActorStateDebug", "OMilkEconomyNative", Native_SetActorStateDebug);
        a_vm->RegisterFunction("SetManagedPendingGold", "OMilkEconomyNative", Native_SetManagedPendingGold);
        a_vm->RegisterFunction("RefusePaymentOK", "OMilkEconomyNative", Native_RefusePaymentOK);
        a_vm->RegisterFunction("RefusePaymentCheck", "OMilkEconomyNative", Native_RefusePaymentCheck);
        a_vm->RegisterFunction("IsPaymentRefused", "OMilkEconomyNative", Native_IsPaymentRefused);
        a_vm->RegisterFunction("TryCollectDialogue", "OMilkEconomyNative", Native_TryCollectDialogue);
        a_vm->RegisterFunction("ClearCollectPaid", "OMilkEconomyNative", Native_ClearCollectPaid);
        a_vm->RegisterFunction("ScoldMaid", "OMilkEconomyNative", Native_ScoldMaid);
        a_vm->RegisterFunction("RewardMaid", "OMilkEconomyNative", Native_RewardMaid);
        a_vm->RegisterFunction("AskMarketInfo", "OMilkEconomyNative", Native_AskMarketInfo);
        a_vm->RegisterFunction("RerollInitialMilkMaids", "OMilkEconomyNative", Native_RerollInitialMilkMaids);
        a_vm->RegisterFunction("AddMilkMaidRule", "OMilkEconomyNative", Native_AddMilkMaidRule);
        a_vm->RegisterFunction("RemoveMilkMaidRule", "OMilkEconomyNative", Native_RemoveMilkMaidRule);
        a_vm->RegisterFunction("GetMilkMaidRollCount", "OMilkEconomyNative", Native_GetMilkMaidRollCount);
        a_vm->RegisterFunction("GetMilkMaidRollSelectedCount", "OMilkEconomyNative", Native_GetMilkMaidRollSelectedCount);
        a_vm->RegisterFunction("GetMilkMaidRuleCount", "OMilkEconomyNative", Native_GetMilkMaidRuleCount);
        a_vm->RegisterFunction("SetInitialMilkMaidConfig", "OMilkEconomyNative", Native_SetInitialMilkMaidConfig);
        a_vm->RegisterFunction("AddDose", "OMilkEconomyNative", Native_AddDose);
        a_vm->RegisterFunction("AddOStimMilkDose", "OMilkEconomyNative", Native_AddOStimMilkDose);
        a_vm->RegisterFunction("AddOStimSemenDose", "OMilkEconomyNative", Native_AddOStimSemenDose);
        a_vm->RegisterFunction("AddOStimSemenExtract", "OMilkEconomyNative", Native_AddOStimSemenExtract);
        a_vm->RegisterFunction("ExtractMilk", "OMilkEconomyNative", Native_ExtractMilk);
        a_vm->RegisterFunction("ExtractSemen", "OMilkEconomyNative", Native_ExtractSemen);
        a_vm->RegisterFunction("IsWearingExtractionArmor", "OMilkEconomyNative",
            Native_IsWearingExtractionArmor);
        a_vm->RegisterFunction("HasExtractionKeyword", "OMilkEconomyNative",
            Native_HasExtractionKeyword);
        a_vm->RegisterFunction("ExtractFromArmor", "OMilkEconomyNative",
            Native_ExtractFromArmor);
        a_vm->RegisterFunction("IsMilkMaid", "OMilkEconomyNative", Native_IsMilkMaid);
        a_vm->RegisterFunction("IsFuta", "OMilkEconomyNative", Native_IsFuta);
        a_vm->RegisterFunction("ResetActor", "OMilkEconomyNative", Native_ResetActor);
        a_vm->RegisterFunction("GetFullnessUnits", "OMilkEconomyNative", Native_GetFullnessUnits);
        a_vm->RegisterFunction("GetSemenUnits", "OMilkEconomyNative", Native_GetSemenUnits);
        a_vm->RegisterFunction("GetMilkCapacityUnits", "OMilkEconomyNative", Native_GetMilkCapacityUnits);
        a_vm->RegisterFunction("GetSemenCapacityUnits", "OMilkEconomyNative", Native_GetSemenCapacityUnits);
        a_vm->RegisterFunction("GetMilkAddiction", "OMilkEconomyNative", Native_GetMilkAddiction);
        a_vm->RegisterFunction("SetMilkAddiction", "OMilkEconomyNative", Native_SetMilkAddiction);
        a_vm->RegisterFunction("AddMilkAddiction", "OMilkEconomyNative", Native_AddMilkAddiction);
        a_vm->RegisterFunction("SetWithdrawalDebug", "OMilkEconomyNative", Native_SetWithdrawalDebug);
        a_vm->RegisterFunction("GetProductionMultiplier", "OMilkEconomyNative", Native_GetProductionMultiplier);
        a_vm->RegisterFunction("GetProductionRatePerDay", "OMilkEconomyNative", Native_GetProductionRatePerDay);
        a_vm->RegisterFunction("ForceMilkMaid", "OMilkEconomyNative", Native_ForceMilkMaid);
        a_vm->RegisterFunction("SellMilkJar", "OMilkEconomyNative", Native_SellMilkJar);
        a_vm->RegisterFunction("SellBestMilkJar", "OMilkEconomyNative", Native_SellBestMilkJar);
        a_vm->RegisterFunction("GetMilkJarPrice", "OMilkEconomyNative", Native_GetMilkJarPrice);
        a_vm->RegisterFunction("IsMilkSource", "OMilkEconomyNative", Native_IsMilkSource);
        a_vm->RegisterFunction("GetMilkingChance", "OMilkEconomyNative", Native_GetMilkingChance);
        a_vm->RegisterFunction("GetSaleChance", "OMilkEconomyNative", Native_GetSaleChance);
        a_vm->RegisterFunction("RecruitMilkMaid", "OMilkEconomyNative", Native_RecruitMilkMaid);
        a_vm->RegisterFunction("ManageMilkMaid", "OMilkEconomyNative", Native_ManageMilkMaid);
        a_vm->RegisterFunction("CureMilkMaid", "OMilkEconomyNative", Native_CureMilkMaid);
        a_vm->RegisterFunction("DialogueMilkingCheck", "OMilkEconomyNative", Native_DialogueMilkingCheck);
        a_vm->RegisterFunction("DialogueSellMilk", "OMilkEconomyNative", Native_DialogueSellMilk);
        a_vm->RegisterFunction("DialogueSellBestMilk", "OMilkEconomyNative", Native_DialogueSellBestMilk);
        a_vm->RegisterFunction("DialogueStartMilking", "OMilkEconomyNative", Native_DialogueStartMilking);
        a_vm->RegisterFunction("GetConsentModifier", "OMilkEconomyNative", Native_GetConsentModifier);
        a_vm->RegisterFunction("SetMilkedRecentlyDebug", "OMilkEconomyNative", Native_SetMilkedRecentlyDebug);
        a_vm->RegisterFunction("GetDenseChance", "OMilkEconomyNative", Native_GetDenseChance);
        a_vm->RegisterFunction("DialogueAdministerDense", "OMilkEconomyNative", Native_DialogueAdministerDense);
        a_vm->RegisterFunction("IsPlayerMilkCompelled", "OMilkEconomyNative", Native_IsPlayerMilkCompelled);
        a_vm->RegisterFunction("TryPlayerCompelledMilk", "OMilkEconomyNative", Native_TryPlayerCompelledMilk);
        a_vm->RegisterFunction("AcceptMilkOffer", "OMilkEconomyNative", Native_AcceptMilkOffer);
        a_vm->RegisterFunction("AcceptSemenOffer", "OMilkEconomyNative", Native_AcceptSemenOffer);
        a_vm->RegisterFunction("AcceptFluidOffer", "OMilkEconomyNative", Native_AcceptFluidOffer);
        a_vm->RegisterFunction("GetMilkMaidInfo", "OMilkEconomyNative", Native_GetMilkMaidInfo);
        a_vm->RegisterFunction("GetSunHelmNeeds", "OMilkEconomyNative",
            Native_GetSunHelmNeeds);
        a_vm->RegisterFunction("GetNextMilkingTime", "OMilkEconomyNative", Native_GetNextMilkingTime);
        a_vm->RegisterFunction("GetMilkQuality", "OMilkEconomyNative", Native_GetMilkQuality);
        a_vm->RegisterFunction("GetSemenQuality", "OMilkEconomyNative", Native_GetSemenQuality);
        a_vm->RegisterFunction("GetMilkQualityTier", "OMilkEconomyNative", Native_GetMilkQualityTier);
        a_vm->RegisterFunction("GetSemenQualityTier", "OMilkEconomyNative", Native_GetSemenQualityTier);
        a_vm->RegisterFunction("GetMilkQualityScore", "OMilkEconomyNative", Native_GetMilkQualityScore);
        a_vm->RegisterFunction("GetSemenQualityScore", "OMilkEconomyNative", Native_GetSemenQualityScore);
        a_vm->RegisterFunction("GetMilkQualityLabel", "OMilkEconomyNative", Native_GetMilkQualityLabel);
        a_vm->RegisterFunction("GetSemenQualityLabel", "OMilkEconomyNative", Native_GetSemenQualityLabel);
        a_vm->RegisterFunction("GetMilkQualityComment", "OMilkEconomyNative", Native_GetMilkQualityComment);
        a_vm->RegisterFunction("GetSemenQualityComment", "OMilkEconomyNative", Native_GetSemenQualityComment);
        a_vm->RegisterFunction("IsMilkReady", "OMilkEconomyNative", Native_IsMilkReady);
        a_vm->RegisterFunction("IsSemenReady", "OMilkEconomyNative", Native_IsSemenReady);
        a_vm->RegisterFunction("HasDenseJar", "OMilkEconomyNative", Native_HasDenseJar);
        a_vm->RegisterFunction("HasJar", "OMilkEconomyNative", Native_HasJar);
        a_vm->RegisterFunction("ShowMilkStatus", "OMilkEconomyNative", Native_ShowMilkStatus);
        a_vm->RegisterFunction("GetDiscomfortPercent", "OMilkEconomyNative", Native_GetDiscomfortPercent);
        a_vm->RegisterFunction("GetMilkWeightKg", "OMilkEconomyNative", Native_GetMilkWeightKg);
        a_vm->RegisterFunction("GetFhuTotalCum", "OMilkEconomyNative", Native_GetFhuTotalCum);
        a_vm->RegisterFunction("GetFhuBonusPercent", "OMilkEconomyNative", Native_GetFhuBonusPercent);
        a_vm->RegisterFunction("GetDiscomfortDefensePercent", "OMilkEconomyNative", Native_GetDiscomfortDefensePercent);
        a_vm->RegisterFunction("GetDiscomfortHealthPercent", "OMilkEconomyNative", Native_GetDiscomfortHealthPercent);
        a_vm->RegisterFunction("ApplyDiscomfortArousal", "OMilkEconomyNative", Native_ApplyDiscomfortArousal);
        a_vm->RegisterFunction("GetWithdrawalPercent", "OMilkEconomyNative", Native_GetWithdrawalPercent);
        a_vm->RegisterFunction("GetWithdrawalSpeechPenalty", "OMilkEconomyNative", Native_GetWithdrawalSpeechPenalty);
        a_vm->RegisterFunction("RefreshBodyEffects", "OMilkEconomyNative", Native_RefreshBodyEffects);
        a_vm->RegisterFunction("PeekMilkSelfBottle", "OMilkEconomyNative", Native_PeekMilkSelfBottle);
        a_vm->RegisterFunction("ExtractMilkSelfBottle", "OMilkEconomyNative", Native_ExtractMilkSelfBottle);
        a_vm->RegisterFunction("NotifyMilkSelf", "OMilkEconomyNative", Native_NotifyMilkSelf);
        a_vm->RegisterFunction("GetActorContextJson", "OMilkEconomyNative", Native_GetActorContextJson);
        a_vm->RegisterFunction("GetActorStateDebug", "OMilkEconomyNative", Native_GetActorStateDebug);
        a_vm->RegisterFunction("GetOStimDoseDebug", "OMilkEconomyNative", Native_GetOStimDoseDebug);
        a_vm->RegisterFunction("SaveStateNow", "OMilkEconomyNative", Native_SaveStateNow);
        SKSE::log::info("OME: registered OMilkEconomyNative Papyrus bridge");
        return true;
    }


    void ResetOStimDoseState()
    {
        std::lock_guard lock(g_ostimDoseMutex);
        g_ostimDose.clear();
    }
}





