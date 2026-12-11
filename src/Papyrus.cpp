// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Papyrus.h"

#include "OME/Config.h"
#include "OME/Driver.h"
#include "OME/Economy.h"
#include "OME/Integrations.h"
#include "OME/OMania.h"
#include "OME/State.h"
#include "OME/SunHelm.h"

#include <RE/A/Actor.h>
#include <RE/A/AlchemyItem.h>
#include <RE/B/BSFixedString.h>
#include <RE/B/BSTSmartPointer.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESForm.h>
#include <RE/T/TypeInfo.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    // actorID helper removed: state lives in OME::OMania cache.

    // Native: Bool IsOManiaBridgeNeeded()
    bool Native_IsOManiaBridgeNeeded(RE::StaticFunctionTag*)
    {
        return OME::Integrations::IsActive(OME::Integrations::ID::OMania) &&
               !OME::Integrations::HasPregnancyConflict();
    }

    // Native: Int PushOManiaState(Actor, Bool, Bool, Bool, Bool, Float, Bool, Bool)
    std::int32_t Native_PushOManiaState(RE::StaticFunctionTag*,
        RE::Actor* a_actor,
        bool a_isPregnant, bool a_isCarrier, bool a_hasGestationForm,
        bool a_isGestatingBaby, float a_progress, bool a_isLactating, bool a_hasMilkForm)
    {
        if (!a_actor || !Native_IsOManiaBridgeNeeded(nullptr)) {
            return 0;
        }

        const auto now = OME::State::CurrentGameTime();
        OME::OMania::AcceptPush(a_actor, a_isPregnant, a_isCarrier, a_hasGestationForm,
            a_isGestatingBaby, a_progress, a_isLactating, a_hasMilkForm, now);
        return 1;
    }

    // Native: Float[] GetOManiaState(Actor) - debug/readback from C++ cache.
    std::vector<float> Native_GetOManiaState(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        std::vector<float> out(8, 0.0f);
        if (!a_actor) {
            return out;
        }
        const auto now = OME::State::CurrentGameTime();
        out[0] = OME::OMania::IsPregnant(a_actor) ? 1.0f : 0.0f;
        out[3] = OME::OMania::IsGestatingBaby(a_actor) ? 1.0f : 0.0f;
        out[4] = OME::OMania::GetProgress(a_actor);
        out[5] = OME::OMania::IsLactating(a_actor) ? 1.0f : 0.0f;
        out[7] = OME::OMania::HasFreshState(a_actor, now) ? 1.0f : 0.0f;
        return out;
    }

    RE::BSFixedString Native_GetVersion(RE::StaticFunctionTag*)
    {
        return RE::BSFixedString("0.0.1");
    }

    // Native: Bool SaveStateNow() - force a state.json write for diagnostics.
    bool Native_SaveStateNow(RE::StaticFunctionTag*)
    {
        return OME::State::Save(true);
    }

    // Native: Float[] GetActorStateDebug(Actor) - read-only OME state snapshot.
    // Layout: [hasState, fullness, produced, addiction, isMilkMaid,
    //          consumed, windowStart, lactacidUntil, vendorCooldownUntil]
    std::vector<float> Native_GetActorStateDebug(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        std::vector<float> out(9, 0.0f);
        if (!a_actor) {
            return out;
        }
        const auto key = std::format("0x{:08X}", a_actor->GetFormID());
        const auto state = OME::State::Find(key);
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
        out[7] = static_cast<float>(state->lactacidBoostUntil);
        out[8] = static_cast<float>(state->vendorCooldownUntil);
        return out;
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
        const auto fluid = (cause == "lactacid") ? OME::Fluid::Lactacid : OME::Fluid::Milk;
        return OME::Driver::ApplyDose(a_drinker, static_cast<double>(a_units), fluid, 0);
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

    bool Native_IsMilkMaid(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        const auto state = OME::State::Find(std::format("0x{:08X}", a_actor->GetFormID()));
        return state && state->isMilkMaid;
    }

    float Native_GetFullnessUnits(RE::StaticFunctionTag*, RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0f;
        }
        const auto state = OME::State::Find(std::format("0x{:08X}", a_actor->GetFormID()));
        return state ? static_cast<float>(state->fullnessUnits) : 0.0f;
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
    // Quote for dialogue conditions/UI; the seller is the player.
    std::int32_t Native_GetMilkJarPrice(RE::StaticFunctionTag*, RE::Actor* a_buyer,
        RE::TESForm* a_jar, std::int32_t a_count)
    {
        (void)a_buyer;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* jar = a_jar ? a_jar->As<RE::AlchemyItem>() : nullptr;
        return player && jar ? OME::Economy::PriceFor(player, jar, a_count) : 0;
    }

    // Native: Float[] GetSunHelmNeeds()
    // [thirst, hunger, fatigue, available]; zeros when SunHelm is absent.
    std::vector<float> Native_GetSunHelmNeeds(RE::StaticFunctionTag*)
    {
        const auto needs = OME::SunHelm::ReadNeeds();
        return { needs[0], needs[1], needs[2], needs[3] };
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

    // Native: Bool AddOStimMilkDose(Actor akTarget, Actor akDrinker, Int threadId, String sceneId, Int speed, Bool orgasm)
    // Applies an OStim breastfeed/suckling dose with C++-side cooldown/dedup.
    // Returns true only when this dose converts the drinker into a Milk Maid (Driver::ApplyDose contract).
    bool Native_AddOStimMilkDose(RE::StaticFunctionTag*, RE::Actor* a_target, RE::Actor* a_drinker,
        std::int32_t a_threadId, RE::BSFixedString a_sceneId, std::int32_t a_speed, bool a_orgasm)
    {
        if (!a_target || !a_drinker || a_target == a_drinker) {
            return false;
        }

        const auto sourceId = a_target->GetFormID();
        const auto drinkerId = a_drinker->GetFormID();
        const auto key = pairKey(sourceId, drinkerId);
        const auto sceneId = a_sceneId.c_str() ? std::string(a_sceneId.c_str()) : std::string{};
        const auto ms = nowMs();

        const auto& economy = OME::Config::Get().economy;
        double units = (std::max)(0.0, economy.ostimBaseDoseUnits);
        const auto speed = std::clamp<int>(a_speed, 0, 3);
        units *= (1.0 + ((std::max)(0.0, economy.ostimSpeedScalePerLevel) * static_cast<double>(speed)));
        if (a_orgasm) {
            units += (std::max)(0.0, economy.ostimOrgasmBonusUnits);
        }

        const auto sceneCooldownMs = static_cast<std::uint64_t>((std::max)(0, economy.ostimSceneCooldownMs));
        const auto minIntervalMs = static_cast<std::uint64_t>((std::max)(0, economy.ostimMinIntervalMs));
        const auto orgasmCooldownMs = static_cast<std::uint64_t>((std::max)(0, economy.ostimOrgasmCooldownMs));

        {
            std::lock_guard lock(g_ostimDoseMutex);
            auto& st = g_ostimDose[key];
            if (a_orgasm) {
                if (st.lastOrgasmMs != 0 && ms - st.lastOrgasmMs < orgasmCooldownMs) {
                    return false;
                }
                st.lastOrgasmMs = ms;
            } else {
                if (st.sceneId == sceneId && st.lastSceneMs != 0 && ms - st.lastSceneMs < sceneCooldownMs) {
                    return false;
                }
                if (st.lastSceneMs != 0 && ms - st.lastSceneMs < minIntervalMs) {
                    return false;
                }
                st.sceneId = sceneId;
                st.lastSceneMs = ms;
            }
        }

        SKSE::log::debug("OME: OStim dose src={:08X} drinker={:08X} tid={} scene={} speed={} orgasm={} units={:.2f}",
            sourceId, drinkerId, a_threadId, sceneId, speed, a_orgasm, units);
        return OME::Driver::ApplyDose(a_drinker, units, OME::Fluid::Milk, static_cast<std::uint32_t>(std::max<std::int32_t>(0, a_threadId)));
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

        a_vm->RegisterFunction("IsOManiaBridgeNeeded", "OMilkEconomyNative", Native_IsOManiaBridgeNeeded);
        a_vm->RegisterFunction("PushOManiaState", "OMilkEconomyNative", Native_PushOManiaState);
        a_vm->RegisterFunction("GetOManiaState", "OMilkEconomyNative", Native_GetOManiaState);
        a_vm->RegisterFunction("GetVersion", "OMilkEconomyNative", Native_GetVersion);
        a_vm->RegisterFunction("AddDose", "OMilkEconomyNative", Native_AddDose);
        a_vm->RegisterFunction("AddOStimMilkDose", "OMilkEconomyNative", Native_AddOStimMilkDose);
        a_vm->RegisterFunction("ExtractMilk", "OMilkEconomyNative", Native_ExtractMilk);
        a_vm->RegisterFunction("IsMilkMaid", "OMilkEconomyNative", Native_IsMilkMaid);
        a_vm->RegisterFunction("GetFullnessUnits", "OMilkEconomyNative", Native_GetFullnessUnits);
        a_vm->RegisterFunction("SellMilkJar", "OMilkEconomyNative", Native_SellMilkJar);
        a_vm->RegisterFunction("SellBestMilkJar", "OMilkEconomyNative", Native_SellBestMilkJar);
        a_vm->RegisterFunction("GetMilkJarPrice", "OMilkEconomyNative", Native_GetMilkJarPrice);
        a_vm->RegisterFunction("GetActorStateDebug", "OMilkEconomyNative", Native_GetActorStateDebug);
        a_vm->RegisterFunction("GetOStimDoseDebug", "OMilkEconomyNative", Native_GetOStimDoseDebug);
        a_vm->RegisterFunction("SaveStateNow", "OMilkEconomyNative", Native_SaveStateNow);
        SKSE::log::info("OME: registered OMilkEconomyNative Papyrus bridge");
        return true;
    }

    bool IsOManiaBridgeNeeded() noexcept
    {
        return OME::Integrations::IsActive(OME::Integrations::ID::OMania) &&
               !OME::Integrations::HasPregnancyConflict();
    }

    void ResetOStimDoseState()
    {
        std::lock_guard lock(g_ostimDoseMutex);
        g_ostimDose.clear();
    }
}