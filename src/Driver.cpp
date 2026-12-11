// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Driver.h"

#include "OME/Engine.h"
#include "OME/Events.h"
#include "OME/Integrations.h"
#include "OME/Locale.h"
#include "OME/Notifications.h"
#include "OME/NpcSales.h"
#include "OME/OMania.h"
#include "OME/Papyrus.h"
#include "OME/Pregnancy.h"
#include "OME/State.h"
#include "OME/Widgets.h"

#include <RE/A/Actor.h>
#include <RE/C/Calendar.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESForm.h>
#include <SKSE/Interfaces.h>
#include <SKSE/Logger.h>

#include <atomic>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <string_view>

namespace
{
    // Internal throttle: 0.05 game-hours = 3 in-game minutes. Derived from
    // game time, not wall time, so paused menus do not advance production.
    constexpr double kTickGameHours = 0.05;

    void tick(std::uint64_t a_generation);

    std::atomic<bool>          running_{ false };
    std::atomic<bool>          chainScheduled_{ false };
    std::atomic<std::uint64_t> generation_{ 0 };
    std::atomic<std::uint64_t> tickCount_{ 0 };
    std::optional<double>      lastGameTime_;

    void scheduleNext(std::uint64_t a_generation)
    {
        // SKSE double-buffers its task queue, so this normally runs on the next
        // drain. The guard also prevents a same-frame implementation from
        // turning into unbounded recursion.
        if (chainScheduled_.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        if (const auto* tasks = SKSE::GetTaskInterface(); tasks) {
            tasks->AddTask([a_generation]() {
                chainScheduled_.store(false, std::memory_order_release);
                tick(a_generation);
            });
        } else {
            chainScheduled_.store(false, std::memory_order_release);
            SKSE::log::warn("OME: task interface unavailable; tick driver stopped");
            running_.store(false, std::memory_order_release);
        }
    }

    [[nodiscard]] RE::Actor* actorFromKey(const std::string& a_key)
    {
        try {
            const auto formID = static_cast<RE::FormID>(std::stoul(a_key, nullptr, 16));
            auto* form = RE::TESForm::LookupByID(formID);
            return form ? form->As<RE::Actor>() : nullptr;
        } catch (const std::exception&) {
            return nullptr;
        }
    }

    [[nodiscard]] bool isPlayer(const RE::Actor* a_actor) noexcept
    {
        return a_actor && a_actor == RE::PlayerCharacter::GetSingleton();
    }

    // Single place that fills the plain integration/pregnancy flags so the tick
    // and the dosing boundary cannot drift apart. FMR is read from its faction
    // rank. OMania uses a Papyrus push bridge (fire-and-forget dispatch; no C++
    // main-thread wait). P257 still disables both on conflict unless configured.
    void fillContextFlags(OME::Engine::Context& a_context, RE::Actor* a_actor)
    {
        const bool hasPregnancyMod = OME::Integrations::IsActive(OME::Integrations::ID::FMR) ||
                                     OME::Integrations::IsActive(OME::Integrations::ID::OMania);
        const bool pregnancyConflict = OME::Integrations::HasPregnancyConflict();

        a_context.hasPregnancyMod = hasPregnancyMod;
        a_context.pregnancyConflict = pregnancyConflict;
        a_context.isPregnant = false;

        if (!hasPregnancyMod || pregnancyConflict || !a_actor) {
            return;
        }

        if (OME::Integrations::IsActive(OME::Integrations::ID::FMR)) {
            a_context.isPregnant = OME::Pregnancy::IsPregnant(a_actor);
        } else if (OME::Integrations::IsActive(OME::Integrations::ID::OMania)) {
            OME::OMania::Poll(a_actor, a_context.gameTime);
            a_context.isPregnant = OME::OMania::IsPregnant(a_actor);
        }
    }

    void emitConverted(const std::string& a_key, double a_now,
        std::string_view a_cause, RE::Actor* a_actor)
    {
        OME::Events::Converted event;
        event.actor = a_actor ? a_actor : actorFromKey(a_key);
        event.reason = a_cause == "lactacid" ?
                           OME::Locale::Get("reason.conversion") :
                           OME::Locale::Get("reason.threshold");
        event.threadId = 0;
        event.gameTimestamp = a_now;
        event.cause = std::string(a_cause);
        event.wombTattooApplied = false;  // OME_Womb is still a future hook (P305)
        event.moment = a_now;
        OME::Events::Send(event);
    }

    void pollOMania(const std::string& a_key, RE::Actor* a_actor, double a_now)
    {
        if (!OME::Integrations::IsActive(OME::Integrations::ID::OMania) ||
            OME::Integrations::HasPregnancyConflict()) {
            return;
        }
        auto* actor = a_actor ? a_actor : actorFromKey(a_key);
        if (actor) {
            OME::OMania::Poll(actor, a_now);
        }
    }

    void advance(double a_deltaHours, double a_now)
    {
        // Always keep PlayerRef fresh for OMania push bridge, even before tracked.
        if (auto* player = RE::PlayerCharacter::GetSingleton(); player) {
            OME::OMania::Poll(player, a_now);
        }

        for (const auto& key : OME::State::Keys()) {
            auto* actor = actorFromKey(key);
            pollOMania(key, actor, a_now);

            OME::Engine::Context context;
            context.gameTime = a_now;
            context.deltaHours = a_deltaHours;

            // Pregnancy is per actor; fillContextFlags picks FMR or OMania on the
            // main thread only when that source is active and P257 did not disable it.
            fillContextFlags(context, actor);

            OME::Engine::ApplyAdvance(key, context);

            const auto state = OME::State::Find(key);
            if (state && OME::Engine::ShouldConvert(*state, context, a_now) &&
                OME::Engine::Convert(key, a_now)) {
                emitConverted(key, a_now, "consumo", actor);
                OME::Notifications::QueueLocalized(
                    OME::Notifications::Level::Info,
                    "production.converted", {}, false);
            }
        }
    }

    void startChain()
    {
        // SUSPENDED. A self-rescheduling task chain wedged four different
        // transition drains in this UI-modded setup (2026-11-30 17:34/17:41/
        // 18:12/18:21, stuck Fader Menu + frozen main loop each time): the
        // queue is drained inside menu/fade transitions, and AddTask from
        // within such a drain never completes. No re-arm, no chain, until a
        // safe main-thread heartbeat exists (F7 driver decision). Doses,
        // persistence and notification flushes all run from event contexts
        // and do not need ticks.
        static std::atomic<bool> warned{ false };
        if (!warned.exchange(true)) {
            SKSE::log::warn(
                "OME: tick driver suspended in this build (task chains wedge menu/fade transitions); production timing arrives with the F7 driver");
        }
        running_.store(false, std::memory_order_release);
    }

    void tick(std::uint64_t a_generation)
    {
        if (!running_.load(std::memory_order_acquire) ||
            a_generation != generation_.load(std::memory_order_acquire)) {
            return;
        }

        const auto* calendar = RE::Calendar::GetSingleton();
        if (calendar) {
            const auto now = static_cast<double>(calendar->GetHoursPassed());
            if (!lastGameTime_ || now < *lastGameTime_) {
                lastGameTime_ = now;  // after a load or a time reset
            }

            const auto delta = now - *lastGameTime_;
            if (delta >= kTickGameHours) {
                lastGameTime_ = now;
                tickCount_.fetch_add(1, std::memory_order_relaxed);
                advance(delta, now);
            }
        }

        // Drain deferred notifications once the HUD menu exists. Flush() is a
        // no-op (cheap re-queue) while the HUD is not open, e.g. at the main
        // menu, and ShowHUDMessage must never be called from there.
        if (OME::Notifications::PendingCount() > 0) {
            OME::Notifications::Flush();
        }

        scheduleNext(a_generation);
    }

    void messageHandler(SKSE::MessagingInterface::Message* a_message)
    {
        if (!a_message) {
            return;
        }

        switch (a_message->type) {
        case SKSE::MessagingInterface::kDataLoaded:
            // The tick chain is suspended (see startChain): the task queue is
            // drained inside menu/fade transitions and any live OME task there
            // wedged the game four times. No task is ever queued at menus.
            SKSE::log::info(
                "OME: tick driver suspended (production timing arrives with the F7 driver)");
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            // Keep the chain alive; only drop the game-time baseline so the
            // incoming save does not produce a huge delta.
            lastGameTime_.reset();
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
        case SKSE::MessagingInterface::kNewGame:
            // New session: clear the game-time baseline and the OMania/OStim
            // dose caches. No task is queued here (see kDataLoaded).
            OME::Driver::Reset();
            break;
        default:
            break;
        }
    }
}

namespace OME::Driver
{
    void OnMessage(SKSE::MessagingInterface::Message* a_message)
    {
        messageHandler(a_message);
    }

    void Start()
    {
        // Kept for API symmetry: the tick chain is suspended (see startChain).
        startChain();
    }

    bool Register()
    {
        // Registration is centralized in Lifecycle.cpp.
        return true;
    }

    void Reset()
    {
        running_.store(false, std::memory_order_release);
        generation_.fetch_add(1, std::memory_order_acq_rel);
        chainScheduled_.store(false, std::memory_order_release);
        lastGameTime_.reset();
        OME::OMania::ResetCache();
        OME::Papyrus::ResetOStimDoseState();
    }

    bool IsRunning() noexcept
    {
        return running_.load(std::memory_order_acquire);
    }

    void AdvanceProduction()
    {
        // Gameplay-only: the player must exist and be placed in a cell (main
        // menu and load screens have none). The delta is GAME time, so pauses
        // and menus are self-correcting.
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->GetParentCell()) {
            return;
        }
        const auto* calendar = RE::Calendar::GetSingleton();
        if (!calendar) {
            return;
        }

        const auto now = static_cast<double>(calendar->GetHoursPassed());
        if (!lastGameTime_ || now < *lastGameTime_) {
            lastGameTime_ = now;  // after a load or a time reset
            return;
        }
        const auto delta = now - *lastGameTime_;
        if (delta >= kTickGameHours) {
            lastGameTime_ = now;
            advance(delta, now);
            OME::NpcSales::Process();
        }
    }

    bool ApplyDose(const std::string& a_actorKey, double a_units,
        Fluid a_fluid, std::uint32_t a_threadId)
    {
        if (a_units <= 0.0) {
            return false;
        }

        // Catch production up with elapsed game time before the new dose.
        AdvanceProduction();

        const auto now = State::CurrentGameTime();
        auto* actor = actorFromKey(a_actorKey);

        Engine::Context context;
        context.gameTime = now;
        // The dose boundary needs the same per-actor pregnancy flag as the tick,
        // otherwise a pregnant actor would never get the 45% threshold (P160).
        fillContextFlags(context, actor);

        const auto result = Engine::ApplyDose(a_actorKey, a_units, a_fluid, now, context);
        const auto state = State::Find(a_actorKey);

        // P270: publish only for the player or a Milk Maid (including the actor
        // this dose just converted). Normal NPCs stay silent.
        if (actor && state && (isPlayer(actor) || state->isMilkMaid)) {
            Events::MilkDose dose;
            dose.actor = actor;
            dose.reason = Locale::Get("reason.dose");
            dose.threadId = a_threadId;
            dose.gameTimestamp = now;
            dose.fluid = a_fluid;
            dose.potency = result.potency;
            dose.units = a_units;
            dose.addictionLevel = result.newAddiction;
            dose.fullness = result.newFullness;
            dose.isMilkMaid = result.isMilkMaid;
            Events::Send(dose);

            if (result.addictionDelta > 0.0) {
                Events::AddictionChanged changed;
                changed.actor = actor;
                changed.reason = Locale::Get("reason.addiction");
                changed.threadId = a_threadId;
                changed.gameTimestamp = now;
                changed.previousLevel = result.previousAddiction;
                changed.newLevel = result.newAddiction;
                changed.delta = result.addictionDelta;
                changed.cause = a_fluid == Fluid::Lactacid ? "lactacid" : "dosis";
                changed.fluid = a_fluid;
                Events::Send(changed);
            }
        }

        if (result.milestone) {
            Notifications::QueueLocalized(
                Notifications::Level::Info,
                "production.milestone",
                std::to_string(*result.milestone),
                false);
        }

        if (result.converted) {
            emitConverted(a_actorKey, now, result.cause, actor);
            Notifications::QueueLocalized(
                Notifications::Level::Info,
                "production.converted", {}, false);
        }

        // Optional HUD widgets: fire-and-forget stat refresh (player).
        Widgets::UpdatePlayerStats();

        return result.converted;
    }

    bool ApplyDose(RE::Actor* a_actor, double a_units, Fluid a_fluid, std::uint32_t a_threadId)
    {
        if (!a_actor || a_units <= 0.0) {
            return false;
        }
        return ApplyDose(std::format("0x{:08X}", a_actor->GetFormID()), a_units, a_fluid, a_threadId);
    }

    double ExtractMilk(RE::Actor* a_source, double a_units,
        std::string_view a_cause, std::uint32_t a_threadId)
    {
        if (!a_source || a_units <= 0.0) {
            return 0.0;
        }

        // Catch production up with elapsed game time before draining: the
        // extraction must operate on the live fullness, not a stale value.
        AdvanceProduction();

        // Drain at most the current fullness; the extracted amount is real
        // output, so it is credited to total production (capacity growth).
        // Extraction never feeds the source: no consumption window, no
        // addiction, no conversion. The ADDON owns items, pacing and visuals.
        const auto key = std::format("0x{:08X}", a_source->GetFormID());
        double extracted = 0.0;
        State::Mutate(key, [&](State::ActorState& a_state) {
            // Parenthesized std::min: some include path defines the min macro.
            extracted = (std::min)(a_units, a_state.fullnessUnits);
            if (extracted > 0.0) {
                a_state.fullnessUnits -= extracted;
                a_state.totalProducedUnits += extracted;
            }
        });

        if (extracted > 0.0) {
            Events::MilkExtracted event;
            event.actor = a_source;
            event.reason = std::string_view(a_cause).empty() ?
                               Locale::Get("reason.extraction") :
                               std::string(a_cause);
            event.threadId = a_threadId;
            event.gameTimestamp = State::CurrentGameTime();
            event.cause = std::string(a_cause);
            event.unitsRequested = a_units;
            event.unitsExtracted = extracted;
            Events::Send(event);

            // Optional HUD widgets: fire-and-forget stat refresh (player).
            Widgets::UpdatePlayerStats();
        }

        return extracted;
    }
}
