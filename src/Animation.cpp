// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Animation.h"

#include "OME/Integrations.h"
#include "OME/Items.h"

#include <RE/A/Actor.h>
#include <RE/A/AlchemyItem.h>
#include <RE/B/BSFixedString.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/S/ScriptEventSourceHolder.h>
#include <RE/T/TESEquipEvent.h>
#include <RE/T/TESForm.h>
#include <SKSE/Logger.h>

#include <chrono>

namespace
{
    std::chrono::steady_clock::time_point g_lastPlay{};
    RE::FormID                            g_lastActor{ 0 };

    void Play(RE::Actor* a_actor)
    {
        if (!a_actor || !OME::Integrations::IsActive(OME::Integrations::ID::SunHelm)) {
            return;
        }

        const auto now = std::chrono::steady_clock::now();
        if (g_lastActor == a_actor->GetFormID() &&
            now - g_lastPlay < std::chrono::milliseconds(1500)) {
            return;
        }
        g_lastActor = a_actor->GetFormID();
        g_lastPlay = now;

        std::int32_t firstPerson = 0;
        std::int32_t sitState = 0;
        a_actor->GetGraphVariableInt(RE::BSFixedString("i1stPerson"), firstPerson);
        a_actor->GetGraphVariableInt(RE::BSFixedString("iSitState"), sitState);

        // Match SunHelm/Water-Borne: no standing drink animation in first
        // person. Sitting uses the chair event instead.
        if (firstPerson != 0 && sitState == 0) {
            SKSE::log::debug("OME: drink animation skipped in first person");
            return;
        }

        const char* event = sitState != 0 ? "ChairDrinkingStart" : "idleDrinkingStandingStart";
        if (!a_actor->NotifyAnimationGraph(RE::BSFixedString(event))) {
            SKSE::log::debug("OME: drink animation '{}' dispatch failed", event);
            return;
        }
        SKSE::log::info("OME: drink animation '{}' (sit={}, firstPerson={})",
            event, sitState, firstPerson);
    }

    class EquipSink final : public RE::BSTEventSink<RE::TESEquipEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const RE::TESEquipEvent* a_event,
            RE::BSTEventSource<RE::TESEquipEvent>*) override
        {
            if (!a_event || !a_event->equipped) {
                return RE::BSEventNotifyControl::kContinue;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* ref = a_event->actor.get();
            auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
            if (!player || actor != player) {
                return RE::BSEventNotifyControl::kContinue;
            }
            auto* form = RE::TESForm::LookupByID(a_event->baseObject);
            auto* alch = form ? form->As<RE::AlchemyItem>() : nullptr;
            if (!alch || !OME::Items::IndexOf(alch)) {
                return RE::BSEventNotifyControl::kContinue;
            }
            Play(player);
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    EquipSink g_sink;
}

namespace OME::Animation
{
    bool Register()
    {
        if (!OME::Integrations::IsActive(OME::Integrations::ID::SunHelm)) {
            SKSE::log::info("OME: drink animation disabled (SunHelm not active)");
            return false;
        }
        auto* holder = RE::ScriptEventSourceHolder::GetSingleton();
        if (!holder) {
            SKSE::log::warn("OME: ScriptEventSourceHolder unavailable; drink animation disabled");
            return false;
        }
        holder->AddEventSink<RE::TESEquipEvent>(&g_sink);
        SKSE::log::info("OME: drink animation enabled (SunHelm detected)");
        return true;
    }

    void PlayDrink(RE::Actor* a_actor)
    {
        Play(a_actor);
    }
}
