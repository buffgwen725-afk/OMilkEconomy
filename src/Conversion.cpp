// SPDX-License-Identifier: GPL-3.0-or-later
//
// Conversion presentation: 15 s collapse animation, milk VFX, full control
// lock and the +50% arousal spike. The control lock is enforced by a frame
// task for the whole clip duration, so an early IdleForceDefaultState from
// the idle manager cannot hand control back in the middle of the animation.

#include "OME/Conversion.h"

#include "OME/AnimationBus.h"
#include "OME/Arousal.h"
#include "OME/Config.h"
#include "OME/Factions.h"
#include "OME/MilkVfx.h"

#include <RE/A/Actor.h>
#include <RE/B/BSAnimationGraphEvent.h>
#include <RE/B/BSAnimationGraphManager.h>
#include <RE/B/BSFixedString.h>
#include <RE/B/BShkbAnimationGraph.h>
#include <RE/B/BSTEvent.h>
#include <RE/B/BSTSmartPointer.h>
#include <RE/F/FunctionArguments.h>
#include <RE/F/FormTypes.h>
#include <RE/I/IStackCallbackFunctor.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/P/PlayerControls.h>
#include <RE/T/TESForm.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/Interfaces.h>
#include <SKSE/Logger.h>

#include <chrono>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
    constexpr std::string_view kEvent{ "ZaZAPCHorFd" };
    constexpr std::string_view kDoneEvent{ "OME_ConversionDone" };
    constexpr double           kSettleSeconds{ 1.0 };   // controls off -> event
    constexpr double           kClipSeconds{ 10.0 };    // MME lactacid hold
    constexpr double           kRestoreGrace{ 0.5 };    // let the graph settle
    constexpr double           kQueueDelay{ 0.25 };     // Papyrus update delay
    constexpr double           kClipDelay{ 0.35 };      // fallback event delay
    constexpr double           kEventGrace{ 0.75 };     // ignore early idle resets

    struct Pending
    {
        bool   playerControls{ false };
        bool   playerInputBlocked{ false };
        bool   unconscious{ false };
        bool   paralysisFallback{ false };
        bool   earlyEventLogged{ false };
        bool   clipSent{ false };
        double clipAt{ 0.0 };
        double endAt{ 0.0 };
    };

    std::unordered_map<RE::FormID, Pending>     g_pending;
    std::unordered_set<RE::BShkbAnimationGraph*> g_hookedGraphs;
    bool                                         g_pollScheduled{ false };

    [[nodiscard]] double nowSeconds()
    {
        using clock = std::chrono::steady_clock;
        return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
    }

    RE::BSScript::Internal::VirtualMachine* vm()
    {
        return RE::BSScript::Internal::VirtualMachine::GetSingleton();
    }

    bool dispatchBoolMethod(RE::Actor* a_actor, const char* a_function, bool a_value)
    {
        auto* machine = vm();
        if (!machine || !a_actor) {
            return false;
        }
        auto* policy = machine->GetObjectHandlePolicy();
        if (!policy) {
            return false;
        }
        const auto handle = policy->GetHandleForObject(RE::FormType::ActorCharacter, a_actor);
        if (handle == policy->EmptyHandle()) {
            return false;
        }
        auto value = a_value;
        auto* args = RE::MakeFunctionArguments<bool>(std::move(value));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        return machine->DispatchMethodCall2(handle, RE::BSFixedString("Actor"),
            RE::BSFixedString(a_function), args, cb);
    }

    bool dispatchPlayerControls(bool a_enable)
    {
        auto* machine = vm();
        if (!machine) {
            return false;
        }
        // MME uses DisablePlayerControls(1,1,0,0,1,1,0): block movement,
        // fighting, sneaking, menu and journal; keep camera/looking and
        // activation. EnablePlayerControls restores all nine.
        const bool enabling = a_enable;
        auto movement = true;
        auto fighting = true;
        auto camSwitch = enabling;
        auto looking = enabling;
        auto sneaking = true;
        auto menu = enabling;
        auto activate = enabling;
        auto journal = enabling;
        auto pov = 0;
        auto* args = RE::MakeFunctionArguments<bool, bool, bool, bool, bool, bool, bool, bool, int>(
            std::move(movement), std::move(fighting), std::move(camSwitch),
            std::move(looking), std::move(sneaking), std::move(menu),
            std::move(activate), std::move(journal), std::move(pov));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        return machine->DispatchStaticCall(RE::BSFixedString("Game"),
            RE::BSFixedString(a_enable ? "EnablePlayerControls" : "DisablePlayerControls"),
            args, cb);
    }

    bool dispatchForceThirdPerson()
    {
        auto* machine = vm();
        if (!machine) {
            return false;
        }
        auto* args = RE::MakeFunctionArguments();
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        return machine->DispatchStaticCall(RE::BSFixedString("Game"),
            RE::BSFixedString("ForceThirdPerson"), args, cb);
    }

    // Same native MME calls: Debug.SendAnimationEvent(actor, event). It handles
    // the player's third-person graph and the FNIS behavior references.
    bool dispatchSendAnimationEvent(RE::Actor* a_actor, const char* a_event)
    {
        auto* machine = vm();
        if (!machine || !a_actor || !a_event) {
            return false;
        }
        RE::TESObjectREFR* actorArg = a_actor;
        auto eventArg = RE::BSFixedString(a_event);
        auto* args = RE::MakeFunctionArguments<RE::TESObjectREFR*, RE::BSFixedString>(
            std::move(actorArg), std::move(eventArg));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        return machine->DispatchStaticCall(RE::BSFixedString("Debug"),
            RE::BSFixedString("SendAnimationEvent"), args, cb);
    }

    void setPlayerInputBlocked(bool a_blocked)
    {
        if (auto* controls = RE::PlayerControls::GetSingleton()) {
            controls->GetRuntimeData().blockPlayerInput = a_blocked;
        }
    }

    void restore(RE::FormID a_formID)
    {
        const auto it = g_pending.find(a_formID);
        if (it == g_pending.end()) {
            return;
        }
        const auto pending = it->second;
        auto* form = RE::TESForm::LookupByID(a_formID);
        auto* actor = form ? form->As<RE::Actor>() : nullptr;
        if (actor) {
            // The Papyrus reset is asynchronous and its stack can be killed
            // by a save/load. Always follow it with the native recovery so a
            // half-finished collapse cannot leave the actor stuck.
            const bool scriptReset = OME::AnimationBus::ResetPresentation(actor);
            if (!scriptReset) {
                SKSE::log::warn("OME conversion: ResetPresentation unavailable for {:08X}", a_formID);
            }
            dispatchSendAnimationEvent(actor, "IdleForceDefaultState");
            dispatchBoolMethod(actor, "SetUnconscious", false);
            if (pending.playerControls) {
                const bool enabled = dispatchPlayerControls(true);
                if (!enabled) {
                    SKSE::log::warn("OME conversion: EnablePlayerControls failed for {:08X}", a_formID);
                }
            }
            if (pending.paralysisFallback) {
                actor->SetActorValue(RE::ActorValue::kParalysis, 0.0f);
            }
        }
        g_pending.erase(it);
        SKSE::log::info("OME conversion: restored presentation for {:08X}", a_formID);
    }

    void schedulePoll();

    void poll()
    {
        g_pollScheduled = false;
        const double now = nowSeconds();
        std::vector<RE::FormID> due;
        due.reserve(g_pending.size());
        for (const auto& [formID, pending] : g_pending) {
            if (now >= pending.endAt) {
                due.push_back(formID);
            }
        }
        for (const auto formID : due) {
            restore(formID);
        }
        if (!g_pending.empty()) {
            schedulePoll();
        }
    }

    void schedulePoll()
    {
        if (g_pollScheduled || g_pending.empty()) {
            return;
        }
        if (const auto* tasks = SKSE::GetTaskInterface(); tasks) {
            g_pollScheduled = true;
            tasks->AddTask([]() { poll(); });
        }
    }

    class GraphSink final : public RE::BSTEventSink<RE::BSAnimationGraphEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const RE::BSAnimationGraphEvent* a_event,
            RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override
        {
            if (!a_event || !a_event->holder) {
                return RE::BSEventNotifyControl::kContinue;
            }
            const auto id = a_event->holder->GetFormID();
            const auto it = g_pending.find(id);
            if (it == g_pending.end()) {
                return RE::BSEventNotifyControl::kContinue;
            }
            const char* tag = a_event->tag.c_str();
            if (!tag) {
                return RE::BSEventNotifyControl::kContinue;
            }
            const std::string_view event{ tag };
            const bool graphDone = event == kDoneEvent;
            const bool idleReset = event == "IdleForceDefaultState";
            if (!graphDone && !idleReset) {
                return RE::BSEventNotifyControl::kContinue;
            }

            // The idle manager emits IdleForceDefaultState while the actor is
            // standing. It must not cut the collapse short: only honor it once
            // the clip is actually over. The ActiveMagicEffect sends the
            // cleanup event at the end of the hold.
            if (nowSeconds() + kEventGrace < it->second.endAt) {
                if (!it->second.earlyEventLogged) {
                    it->second.earlyEventLogged = true;
                    SKSE::log::info("OME conversion: ignored early '{}' for {:08X} (locked {:.1f}s more)",
                        event, id, it->second.endAt - nowSeconds());
                }
                return RE::BSEventNotifyControl::kContinue;
            }

            restore(id);
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    GraphSink g_sink;

    bool hookGraph(RE::Actor* a_actor)
    {
        RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
        if (!a_actor || !a_actor->GetAnimationGraphManager(manager) || !manager) {
            return false;
        }
        bool hooked = false;
        for (auto& graph : manager->graphs) {
            if (!graph) {
                continue;
            }
            auto* raw = graph.get();
            if (raw && g_hookedGraphs.insert(raw).second) {
                graph->AddEventSink<RE::BSAnimationGraphEvent>(&g_sink);
            }
            hooked = true;
        }
        return hooked;
    }
}

namespace OME::Conversion
{
    void OnConverted(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return;
        }

        // State is already flipped by Engine::Convert at this point. Sync the
        // permanent state/factions/traits even for off-screen actors; the VFX
        // and animation below still need a loaded 3D actor.
        OME::Factions::SyncActor(a_actor);
        if (a_actor->IsDead() || !a_actor->Is3DLoaded()) {
            return;
        }
        if (OME::Config::Get().production.milkVfxEnabled) {
            OME::MilkVfx::Trigger(a_actor, static_cast<float>(kClipSeconds));
        }
        OME::Arousal::BoostPercent(a_actor, 0.5f);

        const bool isPlayer = a_actor == RE::PlayerCharacter::GetSingleton();

        const double now = nowSeconds();
        Pending pending{};
        bool scriptPlayed = false;
        if (isPlayer) {
            // Queue the ActiveMagicEffect for the next Papyrus update. Calling
            // Spell.Cast directly from the container-change event re-enters the
            // VM mid-event and stalls the game on the first conversion.
            scriptPlayed = OME::AnimationBus::QueueConversion();
            if (scriptPlayed) {
                pending.playerControls = true;
                pending.endAt = now + kQueueDelay + kSettleSeconds + kClipSeconds + kRestoreGrace;
            } else {
                (void)dispatchForceThirdPerson();
                pending.playerControls = dispatchPlayerControls(false);
                pending.endAt = now + kClipDelay + kClipSeconds + kRestoreGrace;
            }
        } else {
            pending.unconscious = dispatchBoolMethod(a_actor, "SetUnconscious", true);
            if (!pending.unconscious) {
                a_actor->SetActorValue(RE::ActorValue::kParalysis, 1.0f);
                pending.paralysisFallback = true;
            }
            pending.endAt = now + kClipSeconds + kRestoreGrace;
        }

        const auto id = a_actor->GetFormID();
        g_pending[id] = pending;
        if (isPlayer && scriptPlayed) {
            // The ActiveMagicEffect sends IdleForceDefaultState when it ends;
            // hook the graph and let GraphSink restore. Do not start the
            // self-rescheduling task chain from inside the inventory event.
            if (!hookGraph(a_actor)) {
                SKSE::log::warn("OME conversion: graph hook failed for {:08X}; effect will clean up", id);
            }
        } else {
            schedulePoll();
        }

        if (isPlayer && scriptPlayed) {
            // Event is delivered by OME_ConversionEffect.
        } else {
            bool played = false;
            if (!isPlayer) {
                played = OME::AnimationBus::PlayAction(a_actor, kEvent.data());
            }
            if (!played) {
                played = dispatchSendAnimationEvent(a_actor, kEvent.data());
            }
            if (!played) {
                SKSE::log::warn("OME conversion: animation event failed for {:08X}", id);
                restore(id);
                return;
            }
            if (isPlayer) {
                // Script path is unavailable: hold the clip the same way the
                // Papyrus side does. ResetPresentation clears it at the end.
                g_pending[id].unconscious = dispatchBoolMethod(a_actor, "SetUnconscious", true);
            }
            // The Papyrus conversion path plays its own moans; this covers
            // NPC conversion and the script-failure fallback.
            (void)OME::AnimationBus::PlayMoan(a_actor, false);
        }

        SKSE::log::info(
            "OME conversion: collapse for {:08X} (player={}, script={}, controls={}, clip={:.1f}s)",
            id, isPlayer, scriptPlayed, pending.playerControls, kClipSeconds);
    }

    void OnGameLoaded()
    {
        // The engine resets controls on load. Release any stale lock before
        // dropping the bookkeeping so a mid-animation save cannot leave the
        // player without input.
        for (const auto& [formID, pending] : g_pending) {
            auto* form = RE::TESForm::LookupByID(formID);
            auto* actor = form ? form->As<RE::Actor>() : nullptr;
            if (actor) {
                // A save taken mid-collapse must not restore the actor still
                // unconscious or locked in the last pose.
                (void)OME::AnimationBus::ResetPresentation(actor);
                dispatchSendAnimationEvent(actor, "IdleForceDefaultState");
                dispatchBoolMethod(actor, "SetUnconscious", false);
                if (pending.paralysisFallback) {
                    actor->SetActorValue(RE::ActorValue::kParalysis, 0.0f);
                }
            }
            if (pending.playerControls) {
                dispatchPlayerControls(true);
            }
            if (pending.playerInputBlocked) {
                setPlayerInputBlocked(false);
            }
        }
        g_pending.clear();
        g_hookedGraphs.clear();
    }
}
