// SPDX-License-Identifier: GPL-3.0-or-later
//
// Milk VFX bridge with a preferred backend:
//   1. Milk FX (DLL-only; akActor.SendModEvent("MilkFX_Spray"/"MilkFX_Spurt"))
//   2. Oninus Lactis NG fallback (PlayNippleSquirt on its quest script)
//
// When both are installed, Milk FX is used for OME-triggered VFX and Oninus is
// not called. Oninus's own OStim/SexLab listeners are outside OME's control.
// Dispatch is fire-and-forget through the Papyrus VM; no polling.

#include "OME/MilkVfx.h"

#include "OME/Factions.h"

#include <RE/A/Actor.h>
#include <RE/B/BSFixedString.h>
#include <RE/I/IStackCallbackFunctor.h>
#include <RE/B/BSTSmartPointer.h>
#include <RE/F/FunctionArguments.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESQuest.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/Logger.h>

#include <string_view>
#include <utility>
#include <windows.h>

namespace
{
    constexpr std::string_view kOninusPlugin{ "OninusLactis.esp" };
    constexpr std::uint32_t    kOninusQuest{ 0x000D61 };
    constexpr float            kDefaultDuration{ 4.0f };
    constexpr std::int32_t     kLevel{ 1 };  // Oninus levels 0..2

    RE::TESQuest* g_quest{ nullptr };
    bool          g_resolved{ false };
    bool          g_warned{ false };

    bool g_milkFxChecked{ false };
    bool g_milkFxLoaded{ false };
    bool g_milkFxLogged{ false };
    bool g_milkFxWarned{ false };

    [[nodiscard]] bool IsMilkFxLoaded()
    {
        if (!g_milkFxChecked) {
            g_milkFxChecked = true;
            // Milk FX ships as a DLL-only SKSE plugin (no ESP).
            g_milkFxLoaded = ::GetModuleHandleW(L"MilkFX.dll") != nullptr;
        }
        return g_milkFxLoaded;
    }

    bool dispatchMilkFx(RE::Actor* a_actor, const char* a_event, float a_seconds)
    {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !a_actor) {
            return false;
        }
        auto* policy = vm->GetObjectHandlePolicy();
        if (!policy) {
            return false;
        }
        const auto handle = policy->GetHandleForObject(
            a_actor->GetFormType(), a_actor);
        if (handle == policy->EmptyHandle()) {
            return false;
        }

        auto eventName = RE::BSFixedString(a_event);
        auto strArg = RE::BSFixedString("");
        auto numArg = a_seconds;
        auto* args = RE::MakeFunctionArguments<RE::BSFixedString,
            RE::BSFixedString, float>(std::move(eventName), std::move(strArg),
            std::move(numArg));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
        return vm->DispatchMethodCall2(handle, RE::BSFixedString("Actor"),
            RE::BSFixedString("SendModEvent"), args, callback);
    }

    bool Resolve()
    {
        if (g_resolved) {
            return g_quest != nullptr;
        }
        g_resolved = true;
        if (auto* data = RE::TESDataHandler::GetSingleton()) {
            g_quest = data->LookupForm<RE::TESQuest>(kOninusQuest, kOninusPlugin);
        }
        if (!g_quest) {
            g_quest = RE::TESForm::LookupByEditorID<RE::TESQuest>("OninusLactis");
        }
        if (g_quest) {
            SKSE::log::info("OME VFX: Oninus Lactis quest resolved ({:08X})", g_quest->GetFormID());
        } else {
            SKSE::log::info("OME VFX: Oninus Lactis not installed; milk jets disabled");
        }
        return g_quest != nullptr;
    }

    bool dispatchSquirt(RE::Actor* a_actor, float a_duration, std::int32_t a_level)
    {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return false;
        }
        auto* policy = vm->GetObjectHandlePolicy();
        if (!policy) {
            return false;
        }
        const auto handle = policy->GetHandleForObject(RE::FormType::Quest, g_quest);
        if (handle == policy->EmptyHandle()) {
            if (!g_warned) {
                g_warned = true;
                SKSE::log::warn("OME VFX: no VM handle for Oninus quest");
            }
            return false;
        }

        auto  actor = a_actor;
        auto  duration = a_duration;
        auto  level = a_level;
        auto* args = RE::MakeFunctionArguments<RE::Actor*, float, std::int32_t>(
            std::move(actor), std::move(duration), std::move(level));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
        return vm->DispatchMethodCall2(handle,
            RE::BSFixedString("OninusLactis"), RE::BSFixedString("PlayNippleSquirt"),
            args, callback);
    }
}

namespace OME::MilkVfx
{
    void Trigger(RE::Actor* a_source)
    {
        Trigger(a_source, kDefaultDuration);
    }

    void Trigger(RE::Actor* a_source, float a_duration)
    {
        if (!a_source || a_duration <= 0.0f ||
            !OME::Factions::IsFemale(a_source)) {
            return;  // breast VFX only for female/futa actors
        }

        OME::Factions::SyncActor(a_source);
        if (!OME::Factions::HasMilkMaidFaction(a_source) &&
            !OME::Factions::HasPregnancyFaction(a_source)) {
            return;  // breast VFX only for Milk Maid or temporary pregnant state
        }

        // Milk FX is preferred when both VFX mods are installed.
        if (IsMilkFxLoaded()) {
            const char* event =
                a_duration >= 5.0f ? "MilkFX_Spray" : "MilkFX_Spurt";
            if (dispatchMilkFx(a_source, event, 0.0f)) {
                if (!g_milkFxLogged) {
                    g_milkFxLogged = true;
                    SKSE::log::info(
                        "OME VFX: Milk FX loaded; using it instead of Oninus");
                }
                SKSE::log::info(
                    "OME VFX: Milk FX {} on {:08X} ({:.1f}s)",
                    event, a_source->GetFormID(), a_duration);
                return;
            }
            if (!g_milkFxWarned) {
                g_milkFxWarned = true;
                SKSE::log::warn(
                    "OME VFX: Milk FX dispatch failed; falling back to Oninus");
            }
        }

        if (!Resolve()) {
            return;
        }

        const bool ok = dispatchSquirt(a_source, a_duration, kLevel);
        if (ok) {
            SKSE::log::info("OME VFX: Oninus nipple squirt on {:08X} ({:.1f}s level {})",
                a_source->GetFormID(), a_duration, kLevel);
        } else if (!g_warned) {
            g_warned = true;
            SKSE::log::warn("OME VFX: OninusLactis.PlayNippleSquirt dispatch failed");
        }
    }
}

