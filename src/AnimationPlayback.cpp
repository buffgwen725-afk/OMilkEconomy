// SPDX-License-Identifier: GPL-3.0-or-later
//
// Optional outside-OStim animation playback.
//
// The HKX clips + Pandora graph are registered as animation events. The ESP
// carries fourteen tiny lesser powers that map 1:1 to those events; this unit
// grants them to the player and, on cast, forwards the matching event. Paired
// clips position the target actor at the distance the clips were authored for
// (behind / in front) and play both roles in the same frame.
//
// No Papyrus is involved, so this also works before the CK is ever opened.

#include "OME/AnimationPlayback.h"

#include "OME/AnimationBus.h"
#include "OME/Config.h"
#include "OME/Driver.h"
#include "OME/Factions.h"
#include "OME/Items.h"
#include "OME/MilkVfx.h"
#include "OME/Notifications.h"
#include "OME/State.h"

#include <RE/A/Actor.h>
#include <RE/B/BSFixedString.h>
#include <RE/B/BSTEvent.h>
#include <RE/B/BSTSmartPointer.h>
#include <RE/C/CrosshairPickData.h>
#include <RE/D/DialogueMenu.h>
#include <RE/F/FunctionArguments.h>
#include <RE/F/FormTypes.h>
#include <RE/I/IStackCallbackFunctor.h>
#include <RE/M/MenuTopicManager.h>
#include <RE/N/NiPoint3.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/S/ScriptEventSourceHolder.h>
#include <RE/S/SpellItem.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESObjectREFR.h>
#include <RE/T/TESQuest.h>
#include <RE/T/TESSpellCastEvent.h>
#include <RE/T/TESTopicInfo.h>
#include <RE/T/TESTopicInfoEvent.h>
#include <RE/U/UIMessage.h>
#include <RE/U/UIMessageQueue.h>
#include <RE/V/VirtualMachine.h>
#include <REL/Module.h>
#include <SKSE/Logger.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <string_view>

namespace
{
    constexpr std::string_view kPluginName{ "OMilkEconomy.esp" };

    // The female/male loop clips are OAR replacements for the ZaZ events.
    // They start in the extraction pose, so the per-bottle loop never replays
    // a get-into-position or squat transition. Futa keeps the fused FA clip.
    const char* MilkSelfEvent(bool a_male)
    {
        return a_male ? "ZaZAPCHorMA1" : "ZaZAPCHorFA";
    }
    constexpr float            kPi{ 3.14159265358979323846f };

    enum class Placement : std::uint8_t
    {
        kNone = 0,
        kBehind,      // target behind player, same facing
        kFront,       // target in front, facing the player
        kFrontSame,   // target in front, same facing (MilkOther: player gives)
        kFellatio     // target in front, facing the player
    };

    struct PowerDef
    {
        std::uint32_t localFormID;
        const char*   playerEvent;
        const char*   targetEvent;  // null for self
        Placement     placement;
        bool          breastVfx{ false };
        bool          vfxOnTarget{ false };  // false = player, true = target/giver
        bool          timed{ false };        // ZaZ event held for MME's 5 s
        bool          randomMilk{ false };   // MME randomizes ZaZAPCHorFA/B/C
    };

    struct TopicDef
    {
        std::uint32_t infoLocalFormID;
        const char*   playerEvent;
        const char*   targetEvent;
        Placement     placement;
        bool          breastVfx{ false };
        bool          vfxOnTarget{ false };
        bool          timed{ false };
        bool          randomMilk{ false };
    };

    constexpr std::array<PowerDef, 1> kPowers{
        PowerDef{ 0x3550, "ZaZAPCHorFA", nullptr, Placement::kNone, true, false, true, true },
    };
    // Authored actor separation in animation units. Must match
    // tools/animations/ome_anim_lib.py.
    constexpr float kBehindDistance{ 16.0f };
    constexpr float kFrontDistance{ 32.0f };
    constexpr float kFellatioDistance{ 35.0f };

    RE::SpellItem* LookupSpell(std::uint32_t a_localID)
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        return data ? data->LookupForm<RE::SpellItem>(a_localID, kPluginName) : nullptr;
    }

    RE::Actor* CrosshairActor()
    {
        auto* pick = RE::CrosshairPickData::GetSingleton();
        if (!pick) {
            return nullptr;
        }
        auto ref = pick->GetActiveTarget().get();
        return ref ? ref->As<RE::Actor>() : nullptr;
    }

    // MME uses Debug.SendAnimationEvent; it routes to the player's third-person
    // graph and the FNIS behavior references. Actor::NotifyAnimationGraph can
    // accept the event yet leave the graph in the bind pose.
    void ForceThirdPerson()
    {
        auto* machine = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!machine) {
            return;
        }
        auto* args = RE::MakeFunctionArguments();
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        (void)machine->DispatchStaticCall(RE::BSFixedString("Game"),
            RE::BSFixedString("ForceThirdPerson"), args, cb);
    }

    bool PlayEvent(RE::Actor* a_actor, const char* a_event)
    {
        if (!a_actor || !a_event) {
            return false;
        }
        auto* machine = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!machine) {
            SKSE::log::warn("OME animation: VM unavailable for '{}'", a_event);
            return false;
        }
        RE::TESObjectREFR* ref = a_actor;
        auto eventName = RE::BSFixedString(a_event);
        auto* args = RE::MakeFunctionArguments<RE::TESObjectREFR*, RE::BSFixedString>(
            std::move(ref), std::move(eventName));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        const bool ok = machine->DispatchStaticCall(RE::BSFixedString("Debug"),
            RE::BSFixedString("SendAnimationEvent"), args, cb);
        if (!ok) {
            SKSE::log::warn("OME animation: SendAnimationEvent '{}' failed for {:08X}", a_event, a_actor->GetFormID());
        }
        return ok;
    }

    struct SavedTarget
    {
        RE::FormID formID{ 0 };
        RE::NiPoint3 position{};
        RE::NiPoint3 angle{};
        bool       valid{ false };
    };

    SavedTarget g_savedTarget;

    void RestoreTarget()
    {
        if (!g_savedTarget.valid) {
            return;
        }
        auto* form = RE::TESForm::LookupByID(g_savedTarget.formID);
        auto* ref = form ? form->As<RE::TESObjectREFR>() : nullptr;
        if (ref) {
            ref->SetPosition(g_savedTarget.position);
            ref->SetAngle(g_savedTarget.angle);
            SKSE::log::info("OME animation: restored target {:08X}", g_savedTarget.formID);
        }
        g_savedTarget = {};
    }

    float DistanceFor(Placement a_placement)
    {
        switch (a_placement) {
        case Placement::kBehind:
            return kBehindDistance;
        case Placement::kFront:
            return kFrontDistance;
        case Placement::kFrontSame:
            return kBehindDistance;  // player giver stands 16 units behind receiver
        case Placement::kFellatio:
            return kFellatioDistance;
        default:
            return 0.0f;
        }
    }

    void PlaceTarget(RE::PlayerCharacter* a_player, RE::Actor* a_target, Placement a_placement)
    {
        RestoreTarget();
        if (!a_player || !a_target || a_placement == Placement::kNone) {
            return;
        }

        const auto  p = a_player->GetPosition();
        const float z = a_player->GetAngleZ();
        const float d = DistanceFor(a_placement);
        const bool  inFront = a_placement != Placement::kBehind;
        const bool  facePlayer = a_placement == Placement::kFront || a_placement == Placement::kFellatio;
        const float sign = inFront ? 1.0f : -1.0f;
        const float dx = std::sin(z) * sign;
        const float dy = std::cos(z) * sign;

        g_savedTarget.formID = a_target->GetFormID();
        g_savedTarget.position = a_target->GetPosition();
        g_savedTarget.angle = a_target->GetAngle();
        g_savedTarget.valid = true;

        a_target->SetPosition(RE::NiPoint3{ p.x + dx * d, p.y + dy * d, p.z }, true);
        const float targetZ = facePlayer ? z + kPi : z;
        a_target->SetAngle(RE::NiPoint3{ 0.0f, 0.0f, targetZ });

        SKSE::log::info("OME animation: placed target {:08X} at {:.1f} ({:.1f},{:.1f}) angle {:.2f}",
            a_target->GetFormID(), d, p.x + dx * d, p.y + dy * d, targetZ);
    }

    void GrantPowers(RE::PlayerCharacter* a_player)
    {
        if (!a_player) {
            return;
        }
        std::size_t granted = 0;
        for (const auto& def : kPowers) {
            auto* spell = LookupSpell(def.localFormID);
            if (!spell) {
                SKSE::log::warn("OME animation: power {:04X} not found in {}", def.localFormID, kPluginName);
                continue;
            }
            if (!a_player->HasSpell(spell)) {
                if (a_player->AddSpell(spell)) {
                    ++granted;
                }
            }
        }
        if (granted > 0) {
            SKSE::log::info("OME animation: granted {} animation power(s)", granted);
        }
    }

    void HandleSpellCast(const RE::TESSpellCastEvent* a_event)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!a_event || !player) {
            return;
        }
        auto* casterRef = a_event->object.get();
        auto* caster = casterRef ? casterRef->As<RE::Actor>() : nullptr;
        SKSE::log::info("OME animation: spell event {:08X} caster {:08X}",
            a_event->spell, caster ? caster->GetFormID() : 0);
        if (caster != player) {
            return;
        }
        auto* spellForm = RE::TESForm::LookupByID(a_event->spell);
        auto* spell = spellForm ? spellForm->As<RE::SpellItem>() : nullptr;
        if (!spell) {
            return;
        }

        for (const auto& def : kPowers) {
            auto* expected = LookupSpell(def.localFormID);
            if (expected != spell) {
                continue;
            }

            OME::Factions::SyncActor(player);
            const bool male = OME::Factions::IsMale(player);
            const bool female = OME::Factions::IsFemale(player);
            const bool futa = OME::Factions::IsFuta(player);
            SKSE::log::info("OME animation: matched power {:04X} female={} male={} futa={}",
                def.localFormID, female, male, futa);
            if (!def.targetEvent) {
                // Universal Milk Self. Female uses the breast/vagina variants;
                // male and futa use ZaZ's male/penis variants. The futa
                // function (milk + semen jars) is unchanged.
                if (!female && !male) {
                    SKSE::log::info("OME animation: Milk Self ignored for unsupported sex {:08X}",
                        player->GetFormID());
                    return;
                }
                // Futa uses ZaZAPCHorFA; OAR replaces it with the fused
                // female-milk + male-masturbation clip for the futa faction.
                // Male uses Zaz's male/penis set; female uses the female set.
                const char* event = MilkSelfEvent(male);
                const bool  vr = REL::Module::IsVR();
                bool        played = false;
                if (def.localFormID == 0x3550) {
                    // The quest script loops one extraction animation per whole
                    // bottle and calls ExtractMilkSelfBottle after each one. The
                    // player can hold/press the configured cancel key to stop
                    // between bottles. VR keeps the loop but skips the player
                    // animation and the forced third-person camera.
                    const auto cancelKey =
                        OME::Config::Get().production.milkSelfCancelKey;
                    played = OME::AnimationBus::PlayMilkSelfSequence(
                        event, male || futa, male, cancelKey, vr);
                } else if (def.timed) {
                    played = OME::AnimationBus::PlaySelfTimed(
                        event, 5.0f, male || futa, male);
                } else {
                    played = OME::AnimationBus::PlaySelf(event);
                }
                if (!played) {
                    if (vr) {
                        SKSE::log::warn(
                            "OME animation: VR Milk Self sequence unavailable");
                    } else {
                        ForceThirdPerson();
                        PlayEvent(player, event);
                    }
                }
                if (def.breastVfx) {
                    OME::MilkVfx::Trigger(player);
                }
                return;
            }
        }
    }

    class SpellCastSink final : public RE::BSTEventSink<RE::TESSpellCastEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const RE::TESSpellCastEvent* a_event,
            RE::BSTEventSource<RE::TESSpellCastEvent>*) override
        {
            HandleSpellCast(a_event);
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    SpellCastSink g_spellSink;
    bool          g_registered{ false };
}

namespace OME::AnimationPlayback
{
    bool Register()
    {
        if (g_registered) {
            return true;
        }
        auto* holder = RE::ScriptEventSourceHolder::GetSingleton();
        if (!holder) {
            SKSE::log::warn("OME animation: ScriptEventSourceHolder unavailable");
            return false;
        }
        holder->AddEventSink<RE::TESSpellCastEvent>(&g_spellSink);
        g_registered = true;
        SKSE::log::info("OME animation: spell-cast sink ready");
        return true;
    }

    void OnGameLoaded()
    {
        GrantPowers(RE::PlayerCharacter::GetSingleton());

        // The dialogue topics live in a start-game-enabled quest. Starting it
        // explicitly is harmless when already running and covers saves where
        // the quest had not been started yet.
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* quest = data ? data->LookupForm<RE::TESQuest>(0x3560, kPluginName) : nullptr;
        if (quest && !quest->IsRunning()) {
            if (quest->Start()) {
                SKSE::log::info("OME animation: dialogue quest started");
            } else {
                SKSE::log::warn("OME animation: dialogue quest failed to start");
            }
        }
    }

    void RestorePreviousTarget()
    {
        RestoreTarget();
    }

    bool StartMilkSelf()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return false;
        }
        OME::Factions::SyncActor(player);
        const bool male = OME::Factions::IsMale(player);
        const bool female = OME::Factions::IsFemale(player);
        const bool futa = OME::Factions::IsFuta(player);
        if (!female && !male) {
            return false;
        }
        const char* event = MilkSelfEvent(male);
        const bool  vr = REL::Module::IsVR();
        const auto  cancelKey =
            OME::Config::Get().production.milkSelfCancelKey;
        bool played = OME::AnimationBus::PlayMilkSelfSequence(
            event, male || futa, male, cancelKey, vr);
        if (!played) {
            if (vr) {
                SKSE::log::warn("OME animation: VR Milk Self sequence unavailable");
            } else {
                ForceThirdPerson();
                PlayEvent(player, event);
            }
        } else if (vr) {
            SKSE::log::info("OME animation: VR Milk Self (no player animation)");
        }
        OME::MilkVfx::Trigger(player);
        return vr ? played : true;
    }
}

