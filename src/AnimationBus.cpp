// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/AnimationBus.h"

#include <RE/A/Actor.h>
#include <RE/B/BSFixedString.h>
#include <RE/B/BSTSmartPointer.h>
#include <RE/F/FunctionArguments.h>
#include <RE/F/FormTypes.h>
#include <RE/I/IStackCallbackFunctor.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESQuest.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/Logger.h>

#include <cstdint>
#include <string_view>
#include <utility>

namespace
{
    constexpr std::uint32_t    kQuestLocalID{ 0x3560 };
    constexpr std::string_view kPluginName{ "OMilkEconomy.esp" };
    constexpr std::string_view kScriptName{ "OME_AnimationControl" };

    RE::TESQuest* quest()
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* q = data ? data->LookupForm<RE::TESQuest>(kQuestLocalID, kPluginName) : nullptr;
        if (q && !q->IsRunning()) {
            q->Start();
        }
        return q;
    }

    template <class... Args>
    bool call(const char* a_function, Args&&... a_args)
    {
        auto* machine = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        auto* q = quest();
        if (!machine || !q) {
            return false;
        }
        auto* policy = machine->GetObjectHandlePolicy();
        if (!policy) {
            return false;
        }
        const auto handle = policy->GetHandleForObject(RE::FormType::Quest, q);
        if (handle == policy->EmptyHandle()) {
            return false;
        }
        auto* args = RE::MakeFunctionArguments(std::forward<Args>(a_args)...);
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        const bool ok = machine->DispatchMethodCall2(handle,
            RE::BSFixedString(kScriptName.data()), RE::BSFixedString(a_function),
            args, cb);
        if (!ok) {
            SKSE::log::warn("OME animation bus: call {} failed", a_function);
        }
        return ok;
    }
}

namespace OME::AnimationBus
{
    bool PlayConversion()
    {
        return call("PlayConversion");
    }

    bool PlayConversionEffect()
    {
        return call("PlayConversionEffect");
    }

    bool QueueConversion()
    {
        return call("QueueConversion");
    }

    bool PreloadConversion()
    {
        return call("PreloadConversion");
    }

    bool PlayConversionNow()
    {
        return call("PlayConversionNow");
    }

    bool InitializeQuest()
    {
        return call("InitializeQuest");
    }

    bool StartMilkingScene(RE::Actor* a_target, bool a_playerIsSource)
    {
        if (!a_target) {
            return false;
        }
        auto* target = a_target;
        auto playerIsSource = a_playerIsSource;
        return call("StartMilkingScene", std::move(target), std::move(playerIsSource));
    }

    bool PlayMilkSelfSequence(const char* a_event, bool a_semenVfx, bool a_male,
        int a_cancelKey, bool a_skipAnimation)
    {
        if (!a_event) {
            return false;
        }
        RE::BSFixedString event(a_event);
        auto semenVfx = a_semenVfx;
        auto male = a_male;
        auto cancelKey = a_cancelKey;
        auto skipAnimation = a_skipAnimation;
        return call("MilkSelfSequence", std::move(event), std::move(semenVfx),
            std::move(male), std::move(cancelKey), std::move(skipAnimation));
    }

    bool PlayAction(RE::Actor* a_actor, const char* a_event)
    {
        if (!a_actor || !a_event) {
            return false;
        }
        RE::Actor* actorArg = a_actor;
        auto eventArg = RE::BSFixedString(a_event);
        return call("PlayAction", std::move(actorArg), std::move(eventArg));
    }

    bool PlaySelf(const char* a_event)
    {
        if (!a_event) {
            return false;
        }
        auto eventArg = RE::BSFixedString(a_event);
        return call("PlaySelf", std::move(eventArg));
    }

    bool PlayPair(RE::Actor* a_target, const char* a_playerEvent, const char* a_targetEvent)
    {
        if (!a_target || !a_playerEvent || !a_targetEvent) {
            return false;
        }
        RE::Actor* targetArg = a_target;
        auto playerArg = RE::BSFixedString(a_playerEvent);
        auto targetEventArg = RE::BSFixedString(a_targetEvent);
        return call("PlayPair", std::move(targetArg), std::move(playerArg), std::move(targetEventArg));
    }

    bool PlaySelfTimed(const char* a_event, float a_seconds, bool a_semenVfx,
        bool a_male)
    {
        if (!a_event) {
            return false;
        }
        auto eventArg = RE::BSFixedString(a_event);
        auto seconds = a_seconds;
        auto semenVfx = a_semenVfx;
        auto male = a_male;
        return call("PlaySelfTimed", std::move(eventArg), std::move(seconds),
            std::move(semenVfx), std::move(male));
    }

    bool PlayMoan(RE::Actor* a_actor, bool a_climax)
    {
        if (!a_actor) {
            return false;
        }
        RE::Actor* actorArg = a_actor;
        auto climax = a_climax;
        return call("PlayMoan", std::move(actorArg), std::move(climax));
    }

    bool ApplyMorphs(RE::Actor* a_actor, float a_breast, float a_glutes,
        float a_thighs, float a_hips, float a_waist, float a_belly,
        float a_arms, float a_penis, float a_testicles, bool a_futa,
        float a_chest, float a_back, float a_traps)
    {
        if (!a_actor) {
            return false;
        }
        RE::Actor* actorArg = a_actor;
        auto breast = a_breast;
        auto glutes = a_glutes;
        auto thighs = a_thighs;
        auto hips = a_hips;
        auto waist = a_waist;
        auto belly = a_belly;
        auto arms = a_arms;
        auto penis = a_penis;
        auto testicles = a_testicles;
        auto futa = a_futa;
        auto chest = a_chest;
        auto back = a_back;
        auto traps = a_traps;
        return call("ApplyMorphs", std::move(actorArg), std::move(breast),
            std::move(glutes), std::move(thighs), std::move(hips),
            std::move(waist), std::move(belly), std::move(arms),
            std::move(penis), std::move(testicles), std::move(futa),
            std::move(chest), std::move(back), std::move(traps));
    }

    bool ResetPresentation(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        RE::Actor* actorArg = a_actor;
        return call("ResetPresentation", std::move(actorArg));
    }
}
