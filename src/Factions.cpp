// SPDX-License-Identifier: GPL-3.0-or-later
//
// Faction bridge for the Milk Maid variants and the temporary pregnancy state.
//
// Permanent Milk Maid is OME state (ActorState::isMilkMaid). Pregnancy comes
// from the already-detected FMR source. It is mirrored into ESP
// factions so dialogue INFO conditions and the Oninus VFX can use them:
//   - permanent milk maid: base + female/futa/male variant
//   - pregnant non-milk-maid: base + variant temporarily, plus OME_Pregnant
//     (engine remains non-milk-maid: 0.5 production, reduced capacity, no
//      permanent capacity growth, no automatic conversion)
//   - no longer pregnant and not permanent: base/variants/pregnant removed

#include "OME/Factions.h"

#include "OME/Config.h"
#include "OME/Engine.h"
#include "OME/Events.h"
#include "OME/Integrations.h"
#include "OME/Items.h"
#include "OME/Bloodline.h"
#include "OME/Pregnancy.h"
#include "OME/State.h"
#include "OME/Traits.h"
#include "OME/Widgets.h"

#include <RE/A/Actor.h>
#include <RE/A/ActorEquipManager.h>
#include <RE/A/ActorValues.h>
#include <RE/B/BGSBipedObjectForm.h>
#include <RE/B/BGSKeyword.h>
#include <RE/B/BSContainer.h>
#include <RE/B/BSFaceGenAnimationData.h>
#include <RE/B/BSTEvent.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/P/ProcessLists.h>
#include <RE/S/ScriptEventSourceHolder.h>
#include <RE/T/TESActivateEvent.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESFaction.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESNPC.h>
#include <RE/T/TESObjectARMO.h>
#include <RE/T/TESRace.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/API.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <format>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    constexpr std::string_view kPluginName{ "OMilkEconomy.esp" };
    constexpr std::uint32_t    kBaseMilkMaid{ 0x356F };
    constexpr std::uint32_t    kFemaleMilkMaid{ 0x3570 };
    constexpr std::uint32_t    kFutaMilkMaid{ 0x3572 };
    constexpr std::uint32_t    kPregnant{ 0x3573 };
    constexpr std::uint32_t    kMaleMilkMaid{ 0x3577 };
    constexpr std::uint32_t    kMilkReady{ 0x3582 };
    constexpr std::uint32_t    kSemenReady{ 0x3583 };
    constexpr std::uint32_t    kHasDenseJar{ 0x3584 };
    constexpr std::uint32_t    kHasJar{ 0x3585 };
    constexpr std::uint32_t    kDeceived{ 0x3598 };
    constexpr std::uint32_t    kPaymentRefused{ 0x35A0 };
    constexpr std::uint32_t    kHasCut{ 0x35B3 };
    constexpr std::uint32_t    kCollectPaid{ 0x35B4 };
    constexpr std::uint32_t    kWorkReady{ 0x35B9 };
    constexpr std::uint32_t    kManaged{ 0x3620 };

    struct FutaCacheEntry
    {
        RE::FormID                        id{ 0 };
        std::chrono::steady_clock::time_point until{};
        bool                              value{ false };
    };
    constexpr std::size_t kFutaCacheSize = 64;
    thread_local std::array<FutaCacheEntry, kFutaCacheSize> g_futaCache{};

    void invalidateFutaCache(RE::FormID a_id)
    {
        auto& entry = g_futaCache[a_id % kFutaCacheSize];
        if (entry.id == a_id) {
            entry.id = 0;
        }
    }

    RE::TESFaction*   g_base{ nullptr };
    RE::TESFaction*   g_female{ nullptr };
    RE::TESFaction*   g_futa{ nullptr };
    RE::TESFaction*   g_pregnant{ nullptr };
    RE::TESFaction*   g_male{ nullptr };
    RE::TESFaction*   g_milkReady{ nullptr };
    RE::TESFaction*   g_semenReady{ nullptr };
    RE::TESFaction*   g_hasDenseJar{ nullptr };
    RE::TESFaction*   g_hasJar{ nullptr };
    RE::TESFaction*   g_deceived{ nullptr };
    RE::TESFaction*   g_paymentRefused{ nullptr };
    RE::TESFaction*   g_hasCut{ nullptr };
    RE::TESFaction*   g_collectPaid{ nullptr };
    RE::TESFaction*   g_workReady{ nullptr };
    RE::TESFaction*   g_managed{ nullptr };
    RE::TESObjectARMO* g_trxFutaArmor{ nullptr };
    RE::BGSKeyword*    g_tngPenisKeyword{ nullptr };
    RE::BGSKeyword*    g_tngFemaleAddonKeyword{ nullptr };
    RE::TESFaction*    g_sosSchlongifiedFaction{ nullptr };
    bool               g_anatomyLookupDone{ false };

    // TNG can keep a female addon selected while the visible slot-52 cover is
    // equipped. In that state the worn-armor scan cannot see the addon, so ask
    // TNG's own Papyrus API for the actor's current addon. This is a soft
    // integration: no TNG plugin is required and the query is only attempted
    // when TNG's keywords resolved.
    std::atomic<bool> g_tngPlayerAddon{ false };
    std::atomic<bool> g_tngQueryPending{ false };
    std::chrono::steady_clock::time_point g_tngLastQuery{};

    bool HasTngFunction(RE::BSScript::Internal::VirtualMachine* a_vm,
        const char* a_name)
    {
        if (!a_vm || !a_name) {
            return false;
        }
        RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type;
        if (!a_vm->GetScriptObjectType1(
                RE::BSFixedString("TNG_PapyrusUtil"), type) ||
            !type) {
            return false;
        }
        const auto  count = type->GetNumGlobalFuncs();
        const auto* funcs = type->GetGlobalFuncIter();
        for (std::uint32_t i = 0; i < count; ++i) {
            if (funcs[i].func) {
                const auto& name = funcs[i].func->GetName();
                if (name.c_str() && std::strcmp(name.c_str(), a_name) == 0) {
                    return true;
                }
            }
        }
        return false;
    }

    bool HasTngAddonFunction(RE::BSScript::Internal::VirtualMachine* a_vm)
    {
        return HasTngFunction(a_vm, "GetActorAddon");
    }

    bool LooksLikeFutaAddon(const RE::TESObjectARMO* a_armor)
    {
        if (!a_armor) {
            return false;
        }
        std::string text;
        if (const char* name = a_armor->GetName(); name && *name) {
            text = name;
        }
        if (const char* editor = a_armor->GetFormEditorID();
            editor && *editor) {
            if (!text.empty()) {
                text += ' ';
            }
            text += editor;
        }
        std::transform(text.begin(), text.end(), text.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const auto has = [&text](std::string_view a_needle) {
            return text.find(a_needle) != std::string::npos;
        };
        if (has("pubic") || has("pubhair") || has("cover") ||
            has("underwear") || has("no_futa") || has("no futanari") ||
            has("nofuta") || has("tng_tnt") || has("tng_trs") ||
            has("no genital") || has("nogenital") || has("no_genital")) {
            return false;
        }
        // GetActorAddon returns the active TNG addon for the actor. For a
        // female that is a penis addon; custom addons may have no marker in
        // their name, so a non-excluded addon counts as futa.
        return true;
    }

    class TngAddonCallback final : public RE::BSScript::IStackCallbackFunctor
    {
    public:
        void operator()(RE::BSScript::Variable a_result) override
        {
            bool has = false;
            if (a_result.IsObject()) {
                auto* armor = a_result.Unpack<RE::TESObjectARMO*>();
                if (armor) {
                    SKSE::log::debug(
                        "OME: TNG player addon armor {} ({:08X})",
                        armor->GetName() ? armor->GetName() : "",
                        armor->GetFormID());
                }
                has = LooksLikeFutaAddon(armor);
            } else {
                SKSE::log::debug("OME: TNG player addon none");
            }
            const bool changed =
                g_tngPlayerAddon.exchange(has, std::memory_order_acq_rel);
            g_tngQueryPending.store(false, std::memory_order_release);
            if (changed) {
                SKSE::log::info("OME: TNG player addon {}",
                    has ? "detected" : "cleared");
                if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                    invalidateFutaCache(player->GetFormID());
                }
                OME::Widgets::Refresh();
            }
        }

        void SetObject(
            const RE::BSTSmartPointer<RE::BSScript::Object>&) override
        {
        }
    };

    void QueryTngPlayerAddon(RE::Actor* a_actor)
    {
        if (!a_actor || a_actor != RE::PlayerCharacter::GetSingleton()) {
            return;
        }
        if (!g_tngPenisKeyword && !g_tngFemaleAddonKeyword) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (g_tngQueryPending.load(std::memory_order_acquire)) {
            if (now - g_tngLastQuery < std::chrono::seconds(10)) {
                return;
            }
            g_tngQueryPending.store(false, std::memory_order_release);
        }
        if (g_tngLastQuery.time_since_epoch().count() != 0 &&
            now - g_tngLastQuery < std::chrono::seconds(15)) {
            return;
        }
        g_tngLastQuery = now;
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !HasTngAddonFunction(vm)) {
            // The script may not be attached yet during the load fade. Retry
            // in about two seconds instead of waiting a full poll interval.
            g_tngLastQuery = now - std::chrono::seconds(13);
            return;
        }
        g_tngQueryPending.store(true, std::memory_order_release);
        auto* actor = a_actor;
        auto* args = RE::MakeFunctionArguments<RE::Actor*>(std::move(actor));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback(
            new TngAddonCallback());
        if (!vm->DispatchStaticCall(RE::BSFixedString("TNG_PapyrusUtil"),
                RE::BSFixedString("GetActorAddon"), args, callback)) {
            g_tngQueryPending.store(false, std::memory_order_release);
            SKSE::log::debug("OME: TNG GetActorAddon dispatch failed");
        }
    }

    class TngSetAddonCallback final : public RE::BSScript::IStackCallbackFunctor
    {
    public:
        explicit TngSetAddonCallback(RE::FormID a_actorID) :
            actorID(a_actorID)
        {
        }

        void operator()(RE::BSScript::Variable a_result) override
        {
            int result = -1;
            if (a_result.IsInt()) {
                result = a_result.GetSInt();
            }
            if (result >= 0) {
                SKSE::log::info(
                    "OME: Futa Bloom applied TNG addon for {:08X} ({})",
                    actorID, result);
            } else {
                SKSE::log::warn(
                    "OME: Futa Bloom TNG addon failed for {:08X} ({})",
                    actorID, result);
            }
            // The actor is futa logically even when no visual addon could be
            // applied; do not retry the conversion every cell sync.
            OME::State::Mutate(actorID,
                [](OME::State::ActorState& a_state) {
                    a_state.futaBloomApplied = true;
                });
        }

        void SetObject(
            const RE::BSTSmartPointer<RE::BSScript::Object>&) override
        {
        }

    private:
        RE::FormID actorID;
    };

    // Futa Bloom is the conversion trait: it makes a female actor count as
    // futa everywhere in OME and, when an anatomy addon is available, applies
    // a visible penis. TNG is the generic path (its "Default" choice selects
    // the race's configured addon); the resolved TRX armor is a fallback.
    bool ApplyFutaBloom(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        auto* base = a_actor->GetActorBase();
        if (!base || base->GetSex() != RE::SEX::kFemale) {
            // Futa Bloom only applies to female actors; a legacy male roll
            // is treated as handled without touching his anatomy.
            return true;
        }
        // Never overwrite a visible addon the actor already has (including
        // the player's TNG selection hidden behind a slot-52 cover).
        const auto wornAddon = [](RE::TESObjectARMO* a_armor) {
            return a_armor && LooksLikeFutaAddon(a_armor);
        };
        auto* pelvis = a_actor->GetWornArmor(
            RE::BGSBipedObjectForm::BipedObjectSlot::kModPelvisSecondary,
            false);
        auto* body = a_actor->GetWornArmor(
            RE::BGSBipedObjectForm::BipedObjectSlot::kBody, false);
        if (wornAddon(pelvis) || wornAddon(body) ||
            (a_actor == RE::PlayerCharacter::GetSingleton() &&
                g_tngPlayerAddon.load(std::memory_order_acquire))) {
            return true;
        }
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (vm && HasTngFunction(vm, "SetActorAddon")) {
            auto* actor = a_actor;
            // -2 is TNG's Common::def ("Default addon" for this actor's race).
            auto* args = RE::MakeFunctionArguments<RE::Actor*, int>(
                std::move(actor), -2);
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback(
                new TngSetAddonCallback(a_actor->GetFormID()));
            if (vm->DispatchStaticCall(
                    RE::BSFixedString("TNG_PapyrusUtil"),
                    RE::BSFixedString("SetActorAddon"), args, callback)) {
                return true;
            }
            SKSE::log::warn(
                "OME: Futa Bloom SetActorAddon dispatch failed for {:08X}",
                a_actor->GetFormID());
        }
        if (g_trxFutaArmor) {
            a_actor->AddObjectToContainer(g_trxFutaArmor, nullptr, 1, nullptr);
            if (auto* equip = RE::ActorEquipManager::GetSingleton()) {
                equip->EquipObject(a_actor, g_trxFutaArmor, nullptr, 1,
                    nullptr, true, true, true, false);
            }
            SKSE::log::info("OME: Futa Bloom equipped TRX addon on {:08X}",
                a_actor->GetFormID());
            return true;
        }
        SKSE::log::warn(
            "OME: Futa Bloom on {:08X}: no TNG/TRX addon available; the "
            "actor is still treated as futa",
            a_actor->GetFormID());
        // Handled logically; do not retry the visual search every sync.
        return true;
    }

    bool Resolve()
    {
        const bool hadFactions =
            g_base && g_female && g_futa && g_pregnant && g_male && g_deceived &&
            g_hasCut && g_collectPaid && g_workReady && g_managed;
        if (hadFactions && g_anatomyLookupDone) {
            return true;
        }
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            return false;
        }
        g_base = data->LookupForm<RE::TESFaction>(kBaseMilkMaid, kPluginName);
        g_female = data->LookupForm<RE::TESFaction>(kFemaleMilkMaid, kPluginName);
        g_futa = data->LookupForm<RE::TESFaction>(kFutaMilkMaid, kPluginName);
        g_pregnant = data->LookupForm<RE::TESFaction>(kPregnant, kPluginName);
        g_male = data->LookupForm<RE::TESFaction>(kMaleMilkMaid, kPluginName);
        g_deceived = data->LookupForm<RE::TESFaction>(kDeceived, kPluginName);
        g_paymentRefused = data->LookupForm<RE::TESFaction>(
            kPaymentRefused, kPluginName);
        g_hasCut = data->LookupForm<RE::TESFaction>(kHasCut, kPluginName);
        g_collectPaid = data->LookupForm<RE::TESFaction>(
            kCollectPaid, kPluginName);
        g_workReady = data->LookupForm<RE::TESFaction>(
            kWorkReady, kPluginName);
        g_managed = data->LookupForm<RE::TESFaction>(kManaged, kPluginName);

        // Futa anatomy detection is addon-independent: TNG exposes generic
        // keywords on every female addon (including TRX and custom ones), so
        // OME never needs to know which penis mod the player installed.
        if (!g_anatomyLookupDone) {
            g_anatomyLookupDone = true;
            g_trxFutaArmor = data->LookupForm<RE::TESObjectARMO>(
                0x000D77, "SOS - TRX - Futanari Addon_NG.esp");
            if (!g_trxFutaArmor) {
                g_trxFutaArmor = RE::TESForm::LookupByEditorID<RE::TESObjectARMO>(
                    "SOS_Addon_TRX_Futa_Genitals");
            }
            g_tngPenisKeyword = data->LookupForm<RE::BGSKeyword>(
                0x000FF7, "TheNewGentleman.esp");
            if (!g_tngPenisKeyword) {
                g_tngPenisKeyword = RE::TESForm::LookupByEditorID<RE::BGSKeyword>(
                    "TNG_SkinWithPenis");
            }
            g_tngFemaleAddonKeyword = data->LookupForm<RE::BGSKeyword>(
                0x000FFA, "TheNewGentleman.esp");
            if (!g_tngFemaleAddonKeyword) {
                g_tngFemaleAddonKeyword =
                    RE::TESForm::LookupByEditorID<RE::BGSKeyword>(
                        "TNG_AddonFemale");
            }
            g_sosSchlongifiedFaction =
                RE::TESForm::LookupByEditorID<RE::TESFaction>(
                    "SOS_SchlongifiedFaction");
            SKSE::log::info(
                "OME: anatomy detection: TNG penis keyword={} addon={} TRX armor={} SOS faction={}",
                g_tngPenisKeyword != nullptr, g_tngFemaleAddonKeyword != nullptr,
                g_trxFutaArmor != nullptr, g_sosSchlongifiedFaction != nullptr);
        }

        if (!g_base || !g_female || !g_futa || !g_pregnant || !g_male ||
            !g_deceived || !g_managed) {
            SKSE::log::warn("OME factions: Milk Maid/Pregnant/Deceived/Managed factions not resolved in {}",
                kPluginName);
            return false;
        }
        if (!hadFactions) {
            SKSE::log::info("OME factions: Milk Maid base/3 variants + Pregnant resolved");
        }
        return true;
    }

    bool ResolveReadiness()
    {
        if (g_milkReady && g_semenReady && g_hasDenseJar && g_hasJar) {
            return true;
        }
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            return false;
        }
        g_milkReady = data->LookupForm<RE::TESFaction>(kMilkReady, kPluginName);
        g_semenReady = data->LookupForm<RE::TESFaction>(kSemenReady, kPluginName);
        g_hasDenseJar = data->LookupForm<RE::TESFaction>(kHasDenseJar, kPluginName);
        g_hasJar = data->LookupForm<RE::TESFaction>(kHasJar, kPluginName);
        if (!g_milkReady || !g_semenReady || !g_hasDenseJar || !g_hasJar) {
            static bool warned = false;
            if (!warned) {
                warned = true;
                SKSE::log::warn(
                    "OME factions: readiness factions missing in {}; dialogue conditions disabled",
                    kPluginName);
            }
            return false;
        }
        SKSE::log::info("OME factions: MilkReady/SemenReady/HasJar/HasDenseJar resolved");
        return true;
    }

    bool IsPregnantNow(RE::Actor* a_actor)
    {
        if (!a_actor || !OME::Integrations::IsActive(
                OME::Integrations::ID::FMR)) {
            return false;
        }
        return OME::Pregnancy::IsPregnant(a_actor);
    }

    RE::BGSKeyword* actorTypeNPC()
    {
        static RE::BGSKeyword* keyword = []() -> RE::BGSKeyword* {
            auto* data = RE::TESDataHandler::GetSingleton();
            return data ? data->LookupForm<RE::BGSKeyword>(0x00013794, "Skyrim.esm") : nullptr;
        }();
        return keyword;
    }

    bool IsRuleMilkMaid(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        if (OME::State::IsMilkMaidRule(a_actor->GetFormID())) {
            return true;
        }
        auto* base = a_actor->GetActorBase();
        return base && OME::State::IsMilkMaidRule(base->GetFormID());
    }

    bool IsHostileToPlayer(RE::Actor* a_actor)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        return a_actor && player && a_actor != player &&
            a_actor->IsHostileToActor(player);
    }

    bool IsNamedNpc(RE::Actor* a_actor)
    {
        const auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
        return base && base->IsUnique();
    }

    void ClearAutoMaidState(OME::State::ActorState& a_state)
    {
        a_state.isMilkMaid = false;
        a_state.milkMaidSource = 0;
        a_state.traits = 0;
        a_state.initialMilkMaidRolled = false;
        a_state.consumptionUnits = 0.0;
        a_state.consumptionWindowStart = 0.0;
        // Drop any NPC-tree footprint too; otherwise the pruned generic actor
        // would still appear in the roster as a "known" independent maid.
        a_state.npcTreeVersion = 0;
        a_state.npcTreePath = 0;
        a_state.npcMilkEarned = 0;
        a_state.npcMilkNodes = 0;
        a_state.npcMilkPoints = 0;
        a_state.npcMilkProgress = 0.0;
        a_state.npcMilkRanks = 0;
        a_state.npcSemenEarned = 0;
        a_state.npcSemenNodes = 0;
        a_state.npcSemenPoints = 0;
        a_state.npcSemenProgress = 0.0;
        a_state.npcSemenRanks = 0;
    }

    bool EligibleForInitialMilkMaid(RE::Actor* a_actor)
    {
        if (!a_actor || a_actor == RE::PlayerCharacter::GetSingleton()) {
            return false;
        }
        if (a_actor->IsDead() || a_actor->IsChild()) {
            return false;
        }
        // Only placed, named NPCs. Generic bandits, guards and other
        // auto-generated actors have no unique base and cannot be managed.
        if (!IsNamedNpc(a_actor)) {
            return false;
        }
        // Bandits and other actors that are hostile to the player cannot be
        // talked to or managed, so an automatic roll would only create dead
        // entries in the roster.
        if (IsHostileToPlayer(a_actor)) {
            return false;
        }
        auto* base = a_actor->GetActorBase();
        if (!base || base->GetSex() != RE::SEX::kFemale) {
            return false;
        }
        const auto& production = OME::Config::Get().production;
        if (production.initialMilkMaidSkipProtected &&
            (a_actor->IsEssential() || a_actor->IsProtected() ||
             a_actor->IsPlayerTeammate())) {
            return false;
        }
        auto* npc = actorTypeNPC();
        auto* race = base->GetRace();
        return !npc || (race && race->HasKeyword(npc));
    }

    void emitAssigned(RE::Actor* a_actor, std::string_view a_cause, std::uint8_t a_source)
    {
        if (!a_actor) {
            return;
        }
        OME::Events::MilkMaidAssigned event;
        event.actor = a_actor;
        event.reason = std::string(a_cause);
        event.threadId = 0;
        event.gameTimestamp = OME::State::CurrentGameTime();
        event.cause = std::string(a_cause);
        event.source = a_source;
        OME::Events::Send(event);
    }

    void MaybeAssignInitialMilkMaid(RE::Actor* a_actor)
    {
        if (!a_actor || a_actor == RE::PlayerCharacter::GetSingleton()) {
            return;
        }
        const auto actorID = a_actor->GetFormID();
        auto       state = OME::State::Find(actorID);

        if (IsRuleMilkMaid(a_actor)) {
            if (!state || !state->isMilkMaid || state->milkMaidSource != 3) {
                OME::State::Mutate(actorID, [](OME::State::ActorState& a_state) {
                    a_state.isMilkMaid = true;
                    a_state.milkMaidSource = 3;
                    a_state.initialMilkMaidRolled = false;
                });
                emitAssigned(a_actor, "rule", 3);
            }
            return;
        }

        if (state && state->milkMaidSource == 3) {
            OME::State::Mutate(actorID, [](OME::State::ActorState& a_state) {
                a_state.isMilkMaid = false;
                a_state.milkMaidSource = 0;
                a_state.traits = 0;
                a_state.consumptionUnits = 0.0;
                a_state.consumptionWindowStart = 0.0;
            });
            state->isMilkMaid = false;
            state->milkMaidSource = 0;
            state->traits = 0;
        }
        if (state && state->milkMaidSource == 2) {
            return;
        }
        const bool hostile = IsHostileToPlayer(a_actor);
        const bool named = IsNamedNpc(a_actor);
        const bool dead = a_actor->IsDead();
        const bool child = a_actor->IsChild();
        if (hostile || !named || dead || child) {
            // A previous save may already have an automatic roll on a bandit,
            // guard or other generic actor. Drop it so the roster does not keep
            // a maid that can never be reached through dialogue or management.
            if (state && state->milkMaidSource == 1) {
                OME::State::Mutate(actorID, [](OME::State::ActorState& a_state) {
                    ClearAutoMaidState(a_state);
                });
                SKSE::log::info(
                    "OME: cleared auto Milk Maid {:08X}; {}",
                    actorID,
                    hostile ? "hostile to player" :
                    !named ? "not a unique named NPC" :
                    dead ? "dead" : "child");
            }
            bool selected = false;
            if (OME::State::GetMilkMaidRoll(actorID, selected) && selected) {
                OME::State::SetMilkMaidRoll(actorID, false);
            }
            return;
        }

        bool selected = false;
        auto* base = a_actor->GetActorBase();
        const auto baseID = base ? base->GetFormID() : 0;
        if ((baseID != 0 && OME::State::GetMilkMaidRoll(baseID, selected)) ||
            OME::State::GetMilkMaidRoll(actorID, selected)) {
            if (selected) {
                if (!state || !state->isMilkMaid || state->milkMaidSource == 0) {
                    OME::State::Mutate(actorID, [](OME::State::ActorState& a_state) {
                        a_state.isMilkMaid = true;
                        if (a_state.milkMaidSource == 0) {
                            a_state.milkMaidSource = 1;
                        }
                    });
                }
            }
            return;
        }

        if (!EligibleForInitialMilkMaid(a_actor)) {
            return;
        }
        if (state && state->isMilkMaid) {
            return;  // legacy/manual maid; do not overwrite with a random roll
        }

        const auto percent = (std::clamp)(OME::Config::Get().production.initialMilkMaidPercent, 0, 100);
        static std::mt19937 rng{ std::random_device{}() };
        std::uniform_int_distribution<int> dist{ 0, 99 };
        const bool rollSelected = percent > 0 && (percent >= 100 || dist(rng) < percent);
        OME::State::SetMilkMaidRoll(actorID, rollSelected);
        SKSE::log::debug("OME: initial Milk Maid roll {:08X}: {}",
            actorID, rollSelected ? "selected" : "not selected");
        if (rollSelected) {
            OME::State::Mutate(actorID, [](OME::State::ActorState& a_state) {
                a_state.isMilkMaid = true;
                a_state.milkMaidSource = 1;
                a_state.initialMilkMaidRolled = true;
            });
            emitAssigned(a_actor, "roll", 1);
            SKSE::log::info("OME: initial random Milk Maid assigned to {:08X}", a_actor->GetFormID());
        }
    }

    // Global initial roll, spread over frames. The old implementation only
    // covered ProcessLists (the current cell); this walks every placed actor
    // reference once and processes a small chunk per game-thread task so the
    // game never stalls on a large save.
    constexpr std::size_t kGlobalRollChunk = 32;
    std::vector<RE::FormID> g_globalRollQueue;
    std::size_t g_globalRollIndex = 0;
    std::atomic<bool> g_globalRollActive{ false };
    std::atomic<std::uint32_t> g_globalRollGeneration{ 0 };
    std::atomic<bool> g_startingCellEnsured{ false };
    int g_globalRollScanned = 0;
    int g_globalRollSelected = 0;

    constexpr std::size_t kCellSyncChunk = 8;
    std::vector<RE::FormID> g_cellSyncQueue;
    std::size_t g_cellSyncIndex = 0;
    std::atomic<bool> g_cellSyncActive{ false };
    std::atomic<std::uint32_t> g_cellSyncGeneration{ 0 };

    void ProcessGlobalInitialRollChunk(std::uint32_t a_generation)
    {
        if (a_generation !=
                g_globalRollGeneration.load(std::memory_order_acquire) ||
            !g_globalRollActive.load(std::memory_order_acquire)) {
            return;
        }
        const auto percent = (std::clamp)(
            OME::Config::Get().production.initialMilkMaidPercent, 0, 100);
        static std::mt19937 rng{ std::random_device{}() };
        std::uniform_int_distribution<int> dist{ 0, 99 };

        std::size_t processed = 0;
        while (g_globalRollIndex < g_globalRollQueue.size() &&
               processed < kGlobalRollChunk) {
            const auto baseID = g_globalRollQueue[g_globalRollIndex++];
            ++processed;
            auto* base = RE::TESForm::LookupByID<RE::TESNPC>(baseID);
            if (!base) {
                continue;
            }
            ++g_globalRollScanned;
            const bool selected =
                percent > 0 && (percent >= 100 || dist(rng) < percent);
            OME::State::SetMilkMaidRoll(baseID, selected);
            if (selected) {
                ++g_globalRollSelected;
            }
        }
        if (g_globalRollIndex < g_globalRollQueue.size()) {
            if (auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([a_generation]() {
                    ProcessGlobalInitialRollChunk(a_generation);
                });
            } else {
                g_globalRollActive.store(false, std::memory_order_release);
            }
            return;
        }
        SKSE::log::info(
            "OME: global Milk Maid roll scanned {} unique NPC bases, selected {}",
            g_globalRollScanned, g_globalRollSelected);
        g_globalRollActive.store(false, std::memory_order_release);
        g_globalRollQueue.clear();
        g_globalRollIndex = 0;
    }

    void ResetGlobalInitialRoll()
    {
        g_globalRollGeneration.fetch_add(1, std::memory_order_acq_rel);
        g_globalRollActive.store(false, std::memory_order_release);
        g_startingCellEnsured.store(false, std::memory_order_release);
        g_globalRollQueue.clear();
        g_globalRollIndex = 0;
        g_globalRollScanned = 0;
        g_globalRollSelected = 0;
    }

    void StartGlobalInitialRoll()
    {
        if (g_globalRollActive.load(std::memory_order_acquire)) {
            return;
        }
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            return;
        }
        const auto generation =
            g_globalRollGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
        g_globalRollQueue.clear();
        g_globalRollIndex = 0;
        g_globalRollScanned = 0;
        g_globalRollSelected = 0;
        // ACHR records are cell children, not top-level forms, so they are not
        // in the data handler's Actor or cell-reference arrays while unloaded.
        // Roll unique NPC bases instead: the rule is stored by base FormID and
        // applied when any placed reference of that base loads. This gives the
        // whole game an initial roll without loading every cell.
        auto& npcs = data->GetFormArray<RE::TESNPC>();
        g_globalRollQueue.reserve(1024);
        auto* npcKeyword = actorTypeNPC();
        const auto& production = OME::Config::Get().production;
        for (auto* base : npcs) {
            if (!base || base->IsPlayer() || !base->IsUnique() ||
                base->GetSex() != RE::SEX::kFemale) {
                continue;
            }
            auto* race = base->GetRace();
            if (!race || race->IsChildRace() ||
                (npcKeyword && !race->HasKeyword(npcKeyword))) {
                continue;
            }
            if (production.initialMilkMaidSkipProtected &&
                (base->IsEssential() || base->IsProtected())) {
                continue;
            }
            g_globalRollQueue.push_back(base->GetFormID());
        }
        SKSE::log::info(
            "OME: global Milk Maid roll queued {} unique NPC bases",
            g_globalRollQueue.size());
        if (g_globalRollQueue.empty()) {
            return;
        }
        g_globalRollActive.store(true, std::memory_order_release);
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([generation]() {
                ProcessGlobalInitialRollChunk(generation);
            });
        } else {
            g_globalRollActive.store(false, std::memory_order_release);
        }
    }

    void ProcessCellSyncChunk(std::uint32_t a_generation)
    {
        if (a_generation !=
                g_cellSyncGeneration.load(std::memory_order_acquire) ||
            !g_cellSyncActive.load(std::memory_order_acquire)) {
            return;
        }
        std::size_t processed = 0;
        while (g_cellSyncIndex < g_cellSyncQueue.size() &&
               processed < kCellSyncChunk) {
            const auto actorID = g_cellSyncQueue[g_cellSyncIndex++];
            ++processed;
            if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorID)) {
                OME::Factions::SyncActor(actor);
            }
        }
        if (g_cellSyncIndex < g_cellSyncQueue.size()) {
            if (auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([a_generation]() {
                    ProcessCellSyncChunk(a_generation);
                });
            } else {
                g_cellSyncActive.store(false, std::memory_order_release);
            }
            return;
        }
        g_cellSyncActive.store(false, std::memory_order_release);
        g_cellSyncQueue.clear();
        g_cellSyncIndex = 0;
    }

    void StartCellSync(const std::vector<RE::Actor*>& a_actors)
    {
        const auto generation =
            g_cellSyncGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
        g_cellSyncQueue.clear();
        g_cellSyncQueue.reserve(a_actors.size());
        for (auto* actor : a_actors) {
            if (actor) {
                g_cellSyncQueue.push_back(actor->GetFormID());
            }
        }
        g_cellSyncIndex = 0;
        if (g_cellSyncQueue.empty()) {
            g_cellSyncActive.store(false, std::memory_order_release);
            return;
        }
        g_cellSyncActive.store(true, std::memory_order_release);
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([generation]() {
                ProcessCellSyncChunk(generation);
            });
        } else {
            g_cellSyncActive.store(false, std::memory_order_release);
        }
    }

    void SetFaction(RE::Actor* a_actor, RE::TESFaction* a_faction, bool a_present)
    {
        if (!a_actor || !a_faction) {
            return;
        }
        const bool has = a_actor->GetFactionRank(a_faction, false) >= 0;
        if (a_present && !has) {
            a_actor->AddToFaction(a_faction, 1);
        } else if (!a_present && has) {
            a_actor->RemoveFromFaction(a_faction);
        }
    }

    RE::FormID g_lastActivated{ 0 };

    class ActivateSink final : public RE::BSTEventSink<RE::TESActivateEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const RE::TESActivateEvent* a_event,
            RE::BSTEventSource<RE::TESActivateEvent>*) override
        {
            if (a_event) {
                if (auto* ref = a_event->objectActivated.get()) {
                    if (auto* actor = ref->As<RE::Actor>()) {
                        g_lastActivated = actor->GetFormID();
                        OME::Factions::SyncActor(actor);
                    }
                }
                if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                    OME::Factions::SyncActor(player);
                }
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    ActivateSink g_sink;
    bool         g_registered{ false };
}

namespace OME::Factions
{
    bool Register()
    {
        if (g_registered) {
            return true;
        }
        auto* holder = RE::ScriptEventSourceHolder::GetSingleton();
        if (!holder) {
            SKSE::log::warn("OME factions: ScriptEventSourceHolder unavailable");
            return false;
        }
        holder->AddEventSink<RE::TESActivateEvent>(&g_sink);
        g_registered = true;
        SKSE::log::info("OME factions: activate sink ready");
        return true;
    }

    void PruneInvalidAutoMilkMaids()
    {
        int cleared = 0;
        for (const auto actorID : OME::State::ActorIDs()) {
            const auto state = OME::State::Find(actorID);
            if (!state || !state->isMilkMaid || state->milkMaidSource != 1) {
                continue;
            }
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorID);
            if (!actor) {
                SKSE::log::debug(
                    "OME: auto Milk Maid {:08X} not loaded; left for cell sync",
                    actorID);
                continue;
            }
            const bool named = IsNamedNpc(actor);
            const bool hostile = actor->Is3DLoaded() && IsHostileToPlayer(actor);
            SKSE::log::debug(
                "OME: auto Milk Maid {:08X} named={} hostile={}",
                actorID, named, hostile);
            if (named && !hostile) {
                continue;
            }
            OME::State::Mutate(actorID, [](OME::State::ActorState& a_state) {
                ClearAutoMaidState(a_state);
            });
            OME::State::SetMilkMaidRoll(actorID, false);
            ++cleared;
        }
        if (cleared > 0) {
            SKSE::log::info("OME: pruned {} invalid auto Milk Maids", cleared);
        }
    }

    void OnGameLoaded()
    {
        ResetGlobalInitialRoll();
        Resolve();
        // Clear automatic maids that were rolled on generic or hostile actors
        // by an older build. The current cell sync below covers loaded actors;
        // this pass also reaches saved references outside the cell.
        PruneInvalidAutoMilkMaids();
        // Only the player's current cell is synced here. Off-cell NPCs sync
        // when their cell loads or when they are activated; the global initial
        // roll below fills the rest of the world in small chunks.
        OnCellLoaded();
        if (OME::State::MilkMaidRolls().size() < 100) {
            StartGlobalInitialRoll();
        }
    }

    void OnCellLoaded()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }
        auto* cell = player->GetParentCell();
        if (!cell) {
            return;
        }

        // Collect the new cell once, then prune idle off-cell states before
        // syncing. This keeps the save and the state map bounded while the
        // player visits many cells in the same session.
        std::vector<RE::Actor*> actors;
        // ProcessLists only exposes high-process actors; a small inn can have
        // one high-process innkeeper and several low-process patrons. Walk the
        // loaded cell references so every actor gets an initial roll.
        cell->ForEachReference([&](RE::TESObjectREFR* a_ref) {
            auto* actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
            if (actor && actor != player) {
                actors.push_back(actor);
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });

        std::vector<std::uint32_t> keep;
        keep.reserve(actors.size() + 1);
        keep.push_back(player->GetFormID());
        for (auto* actor : actors) {
            keep.push_back(actor->GetFormID());
        }
        if (const auto pruned = OME::State::PruneIdleExcept(keep); pruned > 0) {
            SKSE::log::info("OME: pruned {} off-cell idle actor states", pruned);
        }

        SyncActor(player);
        // The player's cell can be crowded; spread the per-actor sync over
        // game-thread tasks instead of doing every faction/trait update in the
        // cell-load frame.
        StartCellSync(actors);

        // The global roll can legitimately leave a small starting cell with
        // no maid at all. Guarantee one eligible maid in the first cell after
        // load so the system is visible immediately; later cells keep the
        // configured percentage.
        if (!g_startingCellEnsured.exchange(true, std::memory_order_acq_rel) &&
            OME::Config::Get().production.initialMilkMaidPercent > 0) {
            bool anyMaid = false;
            for (auto* actor : actors) {
                if (const auto state = OME::State::Find(actor->GetFormID());
                    state && state->isMilkMaid) {
                    anyMaid = true;
                    break;
                }
            }
            if (!anyMaid) {
                for (auto* actor : actors) {
                    if (!EligibleForInitialMilkMaid(actor)) {
                        continue;
                    }
                    OME::State::SetMilkMaidRoll(actor->GetFormID(), true);
                    OME::State::Mutate(actor->GetFormID(),
                        [](OME::State::ActorState& a_state) {
                            a_state.isMilkMaid = true;
                            a_state.milkMaidSource = 1;
                            a_state.initialMilkMaidRolled = true;
                        });
                    emitAssigned(actor, "cell-fallback", 1);
                    SyncActor(actor);
                    SKSE::log::info(
                        "OME: starting cell fallback Milk Maid assigned to {:08X}",
                        actor->GetFormID());
                    break;
                }
            }
        }
    }

    // Who the actor is shapes the trait roll: race/bloodline, sex, body
    // weight and the vanilla personality values (Speech, Aggression,
    // Confidence, Morality, Assistance).
    OME::Traits::RollContext TraitRollContext(RE::Actor* a_actor)
    {
        OME::Traits::RollContext context;
        // The player/NPC can be half-constructed during a load or a
        // conversion: the primary vtable or the ActorValueOwner vtable may
        // still be null. Field reads are safe; virtual calls are not.
        if (!a_actor ||
            *reinterpret_cast<const void* const*>(a_actor) == nullptr) {
            return context;
        }
        context.bloodline = OME::Bloodline::DetectKind(a_actor);
        context.race = OME::Bloodline::DetectRace(a_actor);
        const bool player = a_actor->IsPlayerRef();
        context.player = player;
        context.male = IsMale(a_actor);
        context.futa = IsFuta(a_actor);
        if (auto* npc = a_actor->GetActorBase()) {
            context.weight = (std::clamp)(
                static_cast<float>(npc->weight) / 100.0f, 0.0f, 1.0f);
        }
        // Some converted actors are synced before the engine has finished
        // building their ActorValueOwner subobject (off-screen or just-loaded
        // references). Reading through a null vtable would crash the game;
        // fall back to the neutral 0.5 defaults instead.
        const auto* actorValues =
            a_actor ? a_actor->AsActorValueOwner() : nullptr;
        const bool hasActorValues = actorValues &&
            *reinterpret_cast<const void* const*>(actorValues) != nullptr;
        if (hasActorValues) {
            const auto value = [actorValues](RE::ActorValue a_actorValue) {
                return actorValues->GetActorValue(a_actorValue);
            };
            context.speech = (std::clamp)(
                value(RE::ActorValue::kSpeech) / 100.0f, 0.0f, 1.0f);
            const float aggression = (std::clamp)(
                value(RE::ActorValue::kAggression) / 3.0f, 0.0f, 1.0f);
            const float confidence = (std::clamp)(
                value(RE::ActorValue::kConfidence) / 4.0f, 0.0f, 1.0f);
            const float morality = (std::clamp)(
                value(RE::ActorValue::kMorality) / 3.0f, 0.0f, 1.0f);
            const float assistance = (std::clamp)(
                value(RE::ActorValue::kAssistance) / 2.0f, 0.0f, 1.0f);
            // The player has no AI aggression/confidence/morality personality;
            // use a neutral profile so only Speech and body build shape the roll.
            context.boldness =
                player ? 0.5f : (aggression + confidence) * 0.5f;
            context.morality =
                player ? 0.5f : (morality + assistance) * 0.5f;
        } else {
            SKSE::log::warn(
                "OME: trait roll for {:08X}: actor values unavailable; "
                "using neutral personality",
                a_actor ? a_actor->GetFormID() : 0);
        }
        return context;
    }

    void SyncActor(RE::Actor* a_actor)
    {
        if (!a_actor || !Resolve()) {
            return;
        }
        invalidateFutaCache(a_actor->GetFormID());

        MaybeAssignInitialMilkMaid(a_actor);

        if (a_actor != RE::PlayerCharacter::GetSingleton()) {
            // Clear stale player-only jar mirrors once, not on every tick.
            if (g_hasJar) {
                SetFaction(a_actor, g_hasJar, false);
            }
            if (g_hasDenseJar) {
                SetFaction(a_actor, g_hasDenseJar, false);
            }
        }

        const auto actorID = a_actor->GetFormID();
        const auto state = OME::State::Find(actorID);
        if (g_managed) {
            SetFaction(a_actor, g_managed,
                state && state->managedByPlayer);
        }
        const bool permanent = state && state->isMilkMaid;
        std::uint64_t traits = state ? state->traits : 0;
        if (permanent && traits == 0) {
            SKSE::log::info(
                "OME: rolling traits for {:08X} (player={}, 3d={})",
                actorID, a_actor->IsPlayerRef(), a_actor->Is3DLoaded());
            const auto context = TraitRollContext(a_actor);
            const auto rolled = OME::Traits::Roll(actorID, context);
            OME::State::Mutate(actorID,
                [rolled](OME::State::ActorState& a_state) {
                    if (a_state.traits == 0) {
                        a_state.traits = rolled;
                    }
                });
            traits = rolled;
            invalidateFutaCache(actorID);
            SKSE::log::info(
                "OME: rolled traits {:016X} ({}) for {:08X} "
                "[bloodline={}, race={}, {}, weight={:.2f}, speech={:.2f}, "
                "bold={:.2f}, moral={:.2f}, futa={}]",
                rolled, OME::Traits::Names(rolled), actorID,
                OME::Bloodline::KindName(context.bloodline),
                OME::Bloodline::RaceName(context.race),
                context.player ? "player" : "npc", context.weight,
                context.speech, context.boldness, context.morality,
                context.futa);
        }

        // Futa Bloom is the trait that converts a female actor into a futa:
        // it applies the anatomy addon once and then counts as futa in every
        // OME system even if no addon is installed.
        if ((traits & OME::Traits::kFutaBloom) != 0 &&
            (!state || !state->futaBloomApplied)) {
            if (ApplyFutaBloom(a_actor)) {
                OME::State::Mutate(actorID,
                    [](OME::State::ActorState& a_state) {
                        a_state.futaBloomApplied = true;
                    });
            }
            invalidateFutaCache(actorID);
        }
        const bool pregnant = IsPregnantNow(a_actor);
        const bool milkLike = permanent || pregnant;
        const bool futaActor = IsFuta(a_actor);
        const bool maleActor = IsMale(a_actor);

        SetFaction(a_actor, g_base, milkLike);

        bool female = false;
        bool futa = false;
        bool male = false;
        if (milkLike) {
            auto* base = a_actor->GetActorBase();
            const bool isFemale = base && base->GetSex() == RE::SEX::kFemale;
            if (!isFemale) {
                male = true;
            } else if (futaActor) {
                futa = true;
            } else {
                female = true;
            }
        }
        SetFaction(a_actor, g_female, female);
        SetFaction(a_actor, g_futa, futa);
        SetFaction(a_actor, g_male, male);
        SetFaction(a_actor, g_pregnant, pregnant);

        // Pregnant non-Maids and futa/male actors have a production reserve
        // even before they become permanent Milk Maids; create their state so
        // the lazy cell tick can fill it. Idle non-Maid states from previous
        // cells are pruned on cell changes, so this stays bounded.
        if (pregnant || futaActor || maleActor) {
            (void)OME::State::GetOrCreate(a_actor->GetFormID());
        }

        SyncReadiness(a_actor);
        SyncCut(a_actor);
    }

    void SyncReadiness(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return;
        }
        SyncReadiness(a_actor, IsPregnantNow(a_actor), IsMale(a_actor),
            IsFuta(a_actor));
    }

    void SyncReadiness(RE::Actor* a_actor, bool a_isPregnant,
        bool a_isMale, bool a_isFuta)
    {
        if (!a_actor || !Resolve() || !ResolveReadiness()) {
            return;
        }

        const auto state = OME::State::InspectReadiness(a_actor->GetFormID());
        bool       milkReady = false;
        bool       semenReady = false;
        if (state.exists) {
            const auto& production = OME::Config::Get().production;
            if (state.isMilkMaid || a_isPregnant) {
                const auto capacity = OME::Engine::CapacityUnits(
                    state.totalProducedUnits);
                const auto threshold =
                    capacity * static_cast<double>(production.readyMilkPercent) / 100.0;
                milkReady = capacity > 0.0 &&
                            state.fullnessUnits + 1e-6 >= threshold;
            }
            if (a_isFuta || a_isMale) {
                const auto capacity =
                    OME::Engine::SemenCapacityUnits(state.totalSemenProducedUnits);
                const auto threshold =
                    capacity * static_cast<double>(production.readySemenPercent) / 100.0;
                semenReady = capacity > 0.0 &&
                             state.semenUnits + 1e-6 >= threshold;
            }
        }

        SetFaction(a_actor, g_milkReady, milkReady);
        SetFaction(a_actor, g_semenReady, semenReady);

        // The dialogue conditions run on the player; only the player inventory
        // needs the jar mirrors. NPCs never carry them, so do not spend two
        // faction lookups on every production tick; SyncActor clears stale
        // entries once on activation.
        if (a_actor == RE::PlayerCharacter::GetSingleton()) {
            SetFaction(a_actor, g_hasJar, OME::Items::HasJar(a_actor));
            SetFaction(a_actor, g_hasDenseJar, OME::Items::HasDenseJar(a_actor));
        }
    }

    RE::Actor* LastActivatedActor()
    {
        auto* form = RE::TESForm::LookupByID(g_lastActivated);
        return form ? form->As<RE::Actor>() : nullptr;
    }

    bool AddMilkMaidRule(RE::FormID a_formID)
    {
        auto* form = RE::TESForm::LookupByID(a_formID);
        if (!form || (!form->As<RE::Actor>() && !form->As<RE::TESNPC>())) {
            return false;
        }
        OME::State::AddMilkMaidRule(a_formID);
        if (auto* lists = RE::ProcessLists::GetSingleton()) {
            lists->ForAllActors([](RE::Actor* a_actor) {
                if (a_actor) {
                    SyncActor(a_actor);
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }
        return true;
    }

    bool RemoveMilkMaidRule(RE::FormID a_formID)
    {
        auto* form = RE::TESForm::LookupByID(a_formID);
        if (!form || (!form->As<RE::Actor>() && !form->As<RE::TESNPC>())) {
            return false;
        }
        OME::State::RemoveMilkMaidRule(a_formID);
        if (auto* lists = RE::ProcessLists::GetSingleton()) {
            lists->ForAllActors([](RE::Actor* a_actor) {
                if (a_actor) {
                    SyncActor(a_actor);
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }
        return true;
    }

    int RollInitialMilkMaids()
    {
        // Start the global roll; it is processed in small game-thread chunks
        // so a large load order does not cause a frame spike. The final
        // scanned/selected totals are logged when the queue drains.
        StartGlobalInitialRoll();
        return 0;
    }

    int RerollInitialMilkMaids()
    {
        for (const auto actorID : OME::State::ActorIDs()) {
            if (const auto state = OME::State::Find(actorID);
                state && state->milkMaidSource == 1) {
                OME::State::Mutate(actorID, [](OME::State::ActorState& a_state) {
                    ClearAutoMaidState(a_state);
                });
            }
        }
        OME::State::ClearMilkMaidRolls();

        // Re-roll the current cell immediately so the starting-cell guarantee
        // still applies, then fill the rest of the world in chunks.
        g_startingCellEnsured.store(false, std::memory_order_release);
        OnCellLoaded();
        SKSE::log::info("OME: initial Milk Maid reroll queued");
        StartGlobalInitialRoll();
        return 0;
    }

    void MarkDeceived(RE::Actor* a_actor)
    {
        if (!a_actor || !Resolve()) {
            return;
        }
        SetFaction(a_actor, g_deceived, true);
        if (auto* face = a_actor->GetFaceGenAnimationData()) {
            // 4 = Dialogue Surprise. The NPC also has a dedicated one-shot
            // post-conversion INFO that clears this marker when selected.
            face->SetExpressionOverride(4, 1.0f);
        }
    }

    void ClearDeceived(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return;
        }
        if (Resolve()) {
            SetFaction(a_actor, g_deceived, false);
        }
        a_actor->ClearExpressionOverride();
    }

    bool IsDeceived(RE::Actor* a_actor)
    {
        if (!a_actor || !Resolve()) {
            return false;
        }
        return a_actor->GetFactionRank(g_deceived, false) >= 0;
    }

    void SetPaymentRefused(RE::Actor* a_actor, bool a_present)
    {
        if (!a_actor || !Resolve() || !g_paymentRefused) {
            return;
        }
        SetFaction(a_actor, g_paymentRefused, a_present);
    }

    void SetManaged(RE::Actor* a_actor, bool a_managed)
    {
        if (!a_actor || !Resolve() || !g_managed) {
            return;
        }
        SetFaction(a_actor, g_managed, a_managed);
    }

    bool IsPaymentRefused(RE::Actor* a_actor)
    {
        if (!a_actor || !Resolve() || !g_paymentRefused) {
            return false;
        }
        return a_actor->GetFactionRank(g_paymentRefused, false) >= 0;
    }

    void SyncCut(RE::Actor* a_actor)
    {
        if (!a_actor || !Resolve()) {
            return;
        }
        bool hasCut = false;
        bool workReady = false;
        if (const auto state = OME::State::Find(a_actor->GetFormID()); state) {
            const bool pending = state->managedByPlayer &&
                                 state->managedPendingGold > 0.01;
            const auto now = OME::State::CurrentGameTime();
            hasCut = pending && now >= state->managedCutTalkUntil;
            workReady = pending && now >= state->managedWorkTalkUntil;
        }
        SetFaction(a_actor, g_hasCut, hasCut);
        SetFaction(a_actor, g_workReady, workReady);
    }

    void SetCollectPaid(RE::Actor* a_actor, bool a_present)
    {
        if (!a_actor || !Resolve() || !g_collectPaid) {
            return;
        }
        SetFaction(a_actor, g_collectPaid, a_present);
    }

    bool HasMilkMaidFaction(RE::Actor* a_actor)
    {
        if (!a_actor || !Resolve()) {
            return false;
        }
        return a_actor->GetFactionRank(g_base, false) >= 0;
    }

    bool HasPregnancyFaction(RE::Actor* a_actor)
    {
        if (!a_actor || !Resolve()) {
            return false;
        }
        return a_actor->GetFactionRank(g_pregnant, false) >= 0;
    }

    bool IsFemale(RE::Actor* a_actor)
    {
        auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
        return base && base->GetSex() == RE::SEX::kFemale;
    }

    bool IsMale(RE::Actor* a_actor)
    {
        auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
        return base && base->GetSex() == RE::SEX::kMale;
    }

    bool IsFuta(RE::Actor* a_actor)
    {
        if (!a_actor || !Resolve() || !IsFemale(a_actor)) {
            return false;
        }

        // Production, readiness and sales query this several times per frame.
        // Cache the full result briefly; equip changes land within 250 ms.
        const auto actorID = a_actor->GetFormID();
        const auto now = std::chrono::steady_clock::now();
        auto& entry = g_futaCache[actorID % kFutaCacheSize];
        if (entry.id == actorID && now < entry.until) {
            if (entry.value) {
                return true;
            }
            // The TNG callback can land between two cache fills; do not let
            // the short false cache hide the addon until the next expiry.
            return a_actor == RE::PlayerCharacter::GetSingleton() &&
                   g_tngPlayerAddon.load(std::memory_order_acquire);
        }

        auto* pelvis = a_actor->GetWornArmor(
            RE::BGSBipedObjectForm::BipedObjectSlot::kModPelvisSecondary, false);
        auto* body = a_actor->GetWornArmor(
            RE::BGSBipedObjectForm::BipedObjectSlot::kBody, false);

        const auto hasAnatomy = [](RE::TESObjectARMO* a_armor) {
            if (!a_armor) {
                return false;
            }
            return (g_tngPenisKeyword && a_armor->HasKeyword(g_tngPenisKeyword)) ||
                   (g_tngFemaleAddonKeyword &&
                       a_armor->HasKeyword(g_tngFemaleAddonKeyword)) ||
                   (g_trxFutaArmor &&
                       a_armor->GetFormID() == g_trxFutaArmor->GetFormID());
        };

        bool value = hasAnatomy(pelvis) || hasAnatomy(body);

        // TNG can equip the addon on a different biped slot depending on the
        // cover/revealing state. Scan the player's worn slots as a final
        // automatic fallback; NPCs keep the cheap pelvis/body checks.
        if (!value && a_actor == RE::PlayerCharacter::GetSingleton()) {
            for (int bit = 0; bit < 32 && !value; ++bit) {
                auto* worn = a_actor->GetWornArmor(
                    static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(
                        1u << bit), false);
                value = hasAnatomy(worn);
            }
        }

        const auto lowerText = [&pelvis]() {
            std::string text = pelvis && pelvis->GetName() ? pelvis->GetName() : "";
            if (pelvis) {
                if (const char* editorID = pelvis->GetFormEditorID(); editorID) {
                    text += ' ';
                    text += editorID;
                }
            }
            std::ranges::transform(text, text.begin(),
                [](unsigned char a_char) {
                    return static_cast<char>(std::tolower(a_char));
                });
            return text;
        };

        if (!value && g_sosSchlongifiedFaction &&
            a_actor->GetFactionRank(g_sosSchlongifiedFaction, false) >= 0) {
            // SOS full tracks schlongified actors through a faction instead of
            // a worn addon. Exclude the "No Futanari" and pubic-hair variants.
            const auto text = lowerText();
            const auto has = [&text](std::string_view a_needle) {
                return text.find(a_needle) != std::string::npos;
            };
            const bool excluded = has("pubic") || has("pubhair") ||
                                  has("no_futa") || has("no futanari") ||
                                  has("nofuta");
            value = !excluded;
        }

        if (!value && pelvis) {
            // Name/editorID fallback for older addons without TNG keywords.
            const auto text = lowerText();
            const auto has = [&text](std::string_view a_needle) {
                return text.find(a_needle) != std::string::npos;
            };
            const bool excluded = has("pubic") || has("pubhair") || has("cover") ||
                                  has("underwear") || has("no_futa") ||
                                  has("no futanari") || has("nofuta");
            const bool marker = has("trx") || has("tng") || has("schlong") ||
                                has("genital") || has("penis") || has("futa") ||
                                has("sos_addon") || has("sos addon");
            value = !excluded && marker;
        }

        // Futa Bloom is the conversion trait: a female with it counts as
        // futa even before (or without) a visible anatomy addon. This is
        // what lets the trait drive semen production, the futa faction,
        // futa animations and the futa morphs by itself.
        if (!value) {
            const auto traitInfo = OME::State::InspectTraits(actorID);
            value = traitInfo.exists &&
                    (traitInfo.traits & OME::Traits::kFutaBloom) != 0;
        }

        // TNG keeps the selected addon in its own state while the visible
        // slot-52 cover is equipped. Ask TNG's Papyrus API once the worn-armor
        // scan fails; the answer is cached and the HUD is refreshed when it
        // changes. No TNG install is required for this path.
        if (!value && a_actor == RE::PlayerCharacter::GetSingleton()) {
            if (g_tngPlayerAddon.load(std::memory_order_acquire)) {
                value = true;
            } else {
                QueryTngPlayerAddon(a_actor);
            }
        }

        entry.id = actorID;
        entry.until = now + std::chrono::milliseconds(250);
        entry.value = value;
        return value;
    }
}


