// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/OStim.h"

#include "OME/Fhu.h"

#include <RE/A/Actor.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/B/BSFixedString.h>
#include <RE/B/BSTSmartPointer.h>
#include <RE/F/FunctionArguments.h>
#include <RE/I/IStackCallbackFunctor.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/API.h>
#include <SKSE/Logger.h>

#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace
{
    struct ThreadState
    {
        std::string                        lastScene;
        bool                               sceneDosed{ false };
        std::unordered_set<RE::FormID>     orgasmActors;
    };

    std::mutex g_mutex;
    std::unordered_map<int, ThreadState> g_threads;

    void dispatchToPapyrus(const char* a_fn, int a_threadID, const char* a_sceneID)
    {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return;
        }
        auto tid = static_cast<std::int32_t>(a_threadID);
        RE::BSFixedString scene(a_sceneID ? a_sceneID : "");
        auto* args = RE::MakeFunctionArguments<std::int32_t, RE::BSFixedString>(std::move(tid), std::move(scene));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        vm->DispatchStaticCall(RE::BSFixedString("OME_OStimBridge"), RE::BSFixedString(a_fn), args, cb);
    }

    void dispatchActorEvent(const char* a_fn, int a_threadID, const char* a_sceneID, RE::Actor* a_actor)
    {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return;
        }
        auto tid = static_cast<std::int32_t>(a_threadID);
        RE::BSFixedString scene(a_sceneID ? a_sceneID : "");
        auto* actor = a_actor;
        auto* args = RE::MakeFunctionArguments<std::int32_t, RE::BSFixedString, RE::Actor*>(
            std::move(tid), std::move(scene), std::move(actor));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        vm->DispatchStaticCall(RE::BSFixedString("OME_OStimBridge"), RE::BSFixedString(a_fn), args, cb);
    }
}

namespace OME::OStim
{
    ModCallbackSink* ModCallbackSink::GetSingleton()
    {
        static ModCallbackSink singleton;
        return &singleton;
    }

    RE::BSEventNotifyControl ModCallbackSink::ProcessEvent(
        const SKSE::ModCallbackEvent* a_event,
        RE::BSTEventSource<SKSE::ModCallbackEvent>*)
    {
        if (!a_event) {
            return RE::BSEventNotifyControl::kContinue;
        }

        const std::string name = a_event->eventName.c_str() ? a_event->eventName.c_str() : "";
        const int tid = static_cast<int>(a_event->numArg);
        const char* scene = a_event->strArg.c_str() ? a_event->strArg.c_str() : "";

        if (name == "ostim_thread_scenechanged" || name == "ostim_thread_start" ||
            name == "ostim_scenechanged" || name == "ostim_start") {
            bool shouldDispatch = false;
            {
                std::lock_guard lock(g_mutex);
                auto& st = g_threads[tid];
                if (st.lastScene != scene) {
                    st.lastScene = scene;
                    st.sceneDosed = false;
                    st.orgasmActors.clear();
                }
                if (!st.sceneDosed) {
                    st.sceneDosed = true;
                    shouldDispatch = true;
                }
            }
            if (shouldDispatch) {
                dispatchToPapyrus("OnSceneChanged", tid, scene);
            }
        } else if (name == "ostim_thread_end" || name == "ostim_end") {
            {
                std::lock_guard lock(g_mutex);
                g_threads.erase(tid);
            }
            dispatchToPapyrus("OnThreadEnd", tid, scene);
        } else if (name == "ostim_actor_orgasm" || name == "ostim_orgasm") {
            auto* actor = a_event->sender ? a_event->sender->As<RE::Actor>() : nullptr;
            const auto actorId = actor ? actor->GetFormID() : 0;
            bool shouldDispatch = false;
            {
                std::lock_guard lock(g_mutex);
                auto& st = g_threads[tid];
                if (st.lastScene != scene && scene && *scene) {
                    st.lastScene = scene;
                    st.sceneDosed = false;
                    st.orgasmActors.clear();
                }
                // Dispatch once per actor in the scene. Extraction needs the
                // penis owner's orgasm even when the partner climaxed first;
                // the C++ dose cooldown still limits repeated doses.
                if (st.orgasmActors.insert(actorId).second) {
                    shouldDispatch = true;
                }
            }
            if (shouldDispatch) {
                // Retention after an orgasm is the value that matters most;
                // refresh it now instead of waiting for the regular cadence.
                // Also refresh the player: in a scene the receiving partner's
                // retained total can change even when the event sender is the
                // other actor.
                if (actor) {
                    OME::Fhu::Refresh(actor);
                }
                if (auto* player = RE::PlayerCharacter::GetSingleton();
                    player && player != actor) {
                    OME::Fhu::Refresh(player);
                }
                dispatchActorEvent("OnOrgasm", tid, scene, actor);
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    bool Register()
    {
        auto* source = SKSE::GetModCallbackEventSource();
        if (!source) {
            SKSE::log::warn("OME: ModCallbackEvent source unavailable; OStim producer not registered");
            return false;
        }
        source->AddEventSink(ModCallbackSink::GetSingleton());
        SKSE::log::info("OME: OStim ModCallbackEvent sink registered");
        return true;
    }
}
