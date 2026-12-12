// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Driver.h"

#include "OME/AnimationBus.h"
#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Controller.h"
#include "OME/Conversion.h"
#include "OME/Dialogue.h"
#include "OME/Engine.h"
#include "OME/Events.h"
#include "OME/Extraction.h"
#include "OME/Factions.h"
#include "OME/Fhu.h"
#include "OME/Integrations.h"
#include "OME/Locale.h"
#include "OME/Morphs.h"
#include "OME/Notifications.h"
#include "OME/NpcSales.h"
#include "OME/NpcTree.h"
#include "OME/Papyrus.h"
#include "OME/Pregnancy.h"
#include "OME/State.h"
#include "OME/Traits.h"
#include "OME/Widgets.h"
#include "OME/Withdrawal.h"

#include <RE/A/Actor.h>
#include <RE/B/BSContainer.h>
#include <RE/B/BSInputDeviceManager.h>
#include <RE/C/Calendar.h>
#include <RE/F/FaderMenu.h>
#include <RE/I/InputEvent.h>
#include <RE/L/LoadingMenu.h>
#include <RE/M/MainMenu.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/P/ProcessLists.h>
#include <RE/T/TESForm.h>
#include <RE/U/UI.h>
#include <SKSE/Interfaces.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <exception>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace
{
    // Internal throttle: 0.05 game-hours = 3 in-game minutes. Derived from
    // game time, not wall time, so paused menus do not advance production.
    constexpr double kTickGameHours = 0.05;
    // Large catch-ups are spread over multiple ticks so entering a crowded
    // cell does not run dozens of full production steps in one frame.
    constexpr double kLargeCatchupHours = 6.0;

    std::deque<RE::FormID>         g_catchupQueue;
    std::unordered_set<RE::FormID> g_catchupSet;
    OME::Driver::TickStats     g_tickStats;

    std::atomic<bool> g_heartbeatRegistered{ false };

    // Engine menu names that suppress the HUD and the production heartbeat.
    // These are plain RE::UI string checks: no menu mod is required, detected
    // or referenced at runtime. The HUD itself hides on every menu-open event;
    // this list only decides when it is safe to restore the HUD and run
    // production again. Some menu mods leave GameIsPaused() false while a menu
    // is open, so production must not run inside these menus; the menu-close
    // handler catches up with the accumulated game time instead.
    constexpr std::array kBlockingMenus{
        std::string_view{ "BarterMenu" },
        std::string_view{ "Book Menu" },
        std::string_view{ "Console" },
        std::string_view{ "ContainerMenu" },
        std::string_view{ "FavoritesMenu" },
        std::string_view{ "GiftMenu" },
        std::string_view{ "InventoryMenu" },
        std::string_view{ "Journal Menu" },
        std::string_view{ "LevelUpMenu" },
        std::string_view{ "Lockpicking Menu" },
        std::string_view{ "MagicMenu" },
        std::string_view{ "MapMenu" },
        std::string_view{ "MessageBoxMenu" },
        std::string_view{ "Mod Manager Menu" },
        std::string_view{ "Sleep/Wait Menu" },
        std::string_view{ "StatsMenu" },
        std::string_view{ "Training Menu" },
        std::string_view{ "Tutorial Menu" },
        std::string_view{ "TweenMenu" },
        std::string_view{ "RaceSex Menu" },
        std::string_view{ "Dialogue Menu" },
        std::string_view{ "Crafting Menu" },
        std::string_view{ "Smithing Menu" },
        std::string_view{ "Enchantment Menu" },
        std::string_view{ "Alchemy Menu" },
        std::string_view{ "Spellmaking Menu" },
        // Generic engine host used by custom-menu mods. It is not a check for
        // any particular mod; if no custom menu is open the string is inert.
        std::string_view{ "CustomMenu" },
    };

    [[nodiscard]] bool heartbeatSafe()
    {
        auto* ui = RE::UI::GetSingleton();
        if (!ui || ui->GameIsPaused()) {
            return false;
        }
        return !OME::Driver::IsBlockingMenuOpen();
    }

    // Event-driven heartbeat: no self-rescheduling task chain. Input and menu
    // events run on the main thread in gameplay; the game-time delta gate in
    // AdvanceProduction keeps this cheap even at input rate.
    class InputSink final : public RE::BSTEventSink<RE::InputEvent*>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            RE::InputEvent* const* a_event,
            RE::BSTEventSource<RE::InputEvent*>*) override
        {
            if (a_event && *a_event) {
                OME::Controller::Poll();
                OME::Driver::Heartbeat();
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    InputSink g_inputSink;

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
    // and the dosing boundary cannot drift apart. FMR is the only supported
    // pregnancy source.
    void fillContextFlags(OME::Engine::Context& a_context, RE::Actor* a_actor, bool a_isMale)
    {
        const bool hasPregnancyMod =
            OME::Integrations::IsActive(OME::Integrations::ID::FMR);

        a_context.hasPregnancyMod = hasPregnancyMod;
        a_context.isPregnant = false;
        a_context.isMale = a_isMale;
        a_context.isFuta = OME::Factions::IsFuta(a_actor);

        if (!hasPregnancyMod || !a_actor) {
            return;
        }

        a_context.isPregnant = OME::Pregnancy::IsPregnant(a_actor);
    }

    void emitMilkMaidAssigned(RE::Actor* a_actor, double a_now,
        std::string_view a_cause, std::uint8_t a_source)
    {
        if (!a_actor) {
            return;
        }
        OME::Events::MilkMaidAssigned event;
        event.actor = a_actor;
        event.reason = std::string(a_cause);
        event.threadId = 0;
        event.gameTimestamp = a_now;
        event.cause = std::string(a_cause);
        event.source = a_source;
        OME::Events::Send(event);
    }

    void emitConverted(RE::Actor* a_actor, double a_now, std::string_view a_cause)
    {
        OME::Events::Converted event;
        event.actor = a_actor;
        event.reason = OME::Locale::Get("reason.threshold");
        event.threadId = 0;
        event.gameTimestamp = a_now;
        event.cause = std::string(a_cause);
        event.moment = a_now;
        OME::Events::Send(event);
        emitMilkMaidAssigned(a_actor, a_now, "conversion", 2);
        auto* converted = event.actor ? event.actor->As<RE::Actor>() : nullptr;
        OME::Conversion::OnConverted(converted);
    }

    bool advanceActor(RE::Actor* a_actor, std::uint32_t a_actorID, double a_deltaHours,
        double a_now, bool a_force)
    {
        if (!a_actor) {
            return false;
        }

        const bool isPlayer = a_actor == RE::PlayerCharacter::GetSingleton();
        if (isPlayer) {
            OME::Bloodline::SyncPlayer(a_actor);
        }
        const auto productionInfo = OME::State::InspectProduction(a_actorID);
        // Non-player actors are only advanced if they already have state; the
        // cell sync/activation path creates those states.
        if (!isPlayer && !productionInfo.exists) {
            return false;
        }

        double delta = a_deltaHours;
        if (productionInfo.exists && productionInfo.lastProductionAt > 0.0) {
            delta = a_now - productionInfo.lastProductionAt;
        }
        if (delta < 0.0) {
            delta = 0.0;
        }
        // Predict long absences in one bulk step, capped at one week.
        delta = (std::min)(delta, 168.0);

        if (!isPlayer && !a_force) {
            const auto interval = OME::Config::Get().production.npcUpdateIntervalHours;
            if (interval > 0.0 && delta < interval) {
                return false;
            }
            if (delta > kLargeCatchupHours) {
                if (g_catchupSet.insert(a_actor->GetFormID()).second) {
                    g_catchupQueue.push_back(a_actor->GetFormID());
                }
                return false;
            }
        }

        OME::Engine::Context context;
        context.gameTime = a_now;
        context.deltaHours = delta;

        const bool isMale = OME::Factions::IsMale(a_actor);
        const bool isFuta = OME::Factions::IsFuta(a_actor);

        // Pregnancy is per actor; fillContextFlags reads FMR on the
        // main thread only when that source is active.
        fillContextFlags(context, a_actor, isMale);

        // FHU retention is per actor too: poll producers (Milk Maids, pregnant
        // actors and futa/male semen producers) and apply their own cached
        // retention bonus before advancing production.
        const bool fhuProducer = context.isPregnant ||
            productionInfo.isMilkMaid || isFuta || isMale;
        if (fhuProducer) {
            OME::Fhu::Poll(a_actor);
        }
        context.externalProductionBonus = OME::Fhu::BonusFor(a_actor);

        const bool wantsSemen = isFuta || isMale;
        const auto tick = OME::Engine::ApplyTick(a_actorID, context, a_now, wantsSemen);
        if (tick.converted) {
            emitConverted(a_actor, a_now, tick.cause);
            OME::Notifications::QueueLocalized(
                OME::Notifications::Level::Info,
                "production.converted", {}, false);
        }

        // Optional keyword-driven armor extraction. The actor is already
        // current from ApplyTick, so the inner extractor skips
        // AdvanceProduction to avoid re-entering the process-list loop.
        OME::Extraction::TickArmor(a_actor, a_now);

        // NPC milk/seed trees progress from production, not only from sales.
        // The player tree is fed by extracted litres in Bloodline.cpp.
        if (!isPlayer && productionInfo.isMilkMaid &&
            (tick.milk.producedUnits > 0.0 ||
                tick.semen.producedUnits > 0.0)) {
            const auto unitsPerLiter = static_cast<double>((std::max)(
                1, OME::Config::Get().production.unitsPerLiter));
            OME::NpcTree::OnProduction(a_actor,
                tick.milk.producedUnits / unitsPerLiter,
                tick.semen.producedUnits / unitsPerLiter);
        }

        // Off-screen catch-up: production was advanced in one bulk step.
        // Simulate the sales that would have happened during the absence so a
        // high-output maid does not come back with a permanently full reserve.
        if (!isPlayer && productionInfo.isMilkMaid &&
            delta >= kLargeCatchupHours) {
            OME::NpcSales::CatchUp(a_actor, delta);
        }

        // Keep the permanent/dynamic body morphs in sync even when the optional
        // HUD is disabled. ApplyTick already returned the compact values and
        // persisted lastProductionAt in the same critical section. NPC maids
        // and futa actors are included so genetic traits and lifetime growth
        // are visible on the actual NPC; other NPCs stay untouched.
        if (isPlayer || productionInfo.isMilkMaid || isFuta) {
            OME::Morphs::QueueApply(a_actor,
                OME::Morphs::Input{ tick.fullnessUnits, tick.totalProducedUnits,
                    tick.semenUnits, tick.totalSemenProducedUnits },
                isFuta);
        }
        OME::Factions::SyncReadiness(a_actor, context.isPregnant, isMale,
            isFuta);
        return true;
    }

    void advance(double a_deltaHours, double a_now)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }
        auto* cell = player->GetParentCell();
        if (!cell) {
            return;
        }

        // The player always runs on the normal tick.
        const auto tickStart = std::chrono::steady_clock::now();
        std::size_t advanced = 0;
        if (advanceActor(player, player->GetFormID(), a_deltaHours, a_now, true)) {
            ++advanced;
        }

        // NPCs are advanced only while they are in the player's current cell.
        // Off-screen actors keep lastProductionAt and catch up on entry.
        if (auto* lists = RE::ProcessLists::GetSingleton()) {
            lists->ForAllActors([&](RE::Actor* a_actor) {
                if (!a_actor || a_actor == player || a_actor->GetParentCell() != cell) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                if (advanceActor(a_actor, a_actor->GetFormID(), a_deltaHours, a_now, false)) {
                    ++advanced;
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }

        // Spread large catch-ups over several ticks (configurable, default 2).
        std::size_t processed = 0;
        const auto budget = static_cast<std::size_t>((std::max)(1,
            OME::Config::Get().production.npcCatchupMaxPerTick));
        while (processed < budget && !g_catchupQueue.empty()) {
            const auto id = g_catchupQueue.front();
            g_catchupQueue.pop_front();
            g_catchupSet.erase(id);

            auto* form = RE::TESForm::LookupByID(id);
            auto* actor = form ? form->As<RE::Actor>() : nullptr;
            if (!actor || actor->GetParentCell() != cell) {
                continue;
            }
            if (advanceActor(actor, id, 0.0, a_now, true)) {
                ++advanced;
            }
            ++processed;
        }

        const auto elapsedMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tickStart).count();
        g_tickStats.lastTickMs = elapsedMs;
        g_tickStats.lastAdvanced = advanced;
        g_tickStats.catchupQueued = g_catchupQueue.size();
        g_tickStats.lastGameTime = a_now;
        SKSE::log::debug(
            "OME: production tick {:.2f} ms ({} advanced, {} catch-up queued)",
            elapsedMs, advanced, g_catchupQueue.size());
    }

    void startChain()
    {
        // Event-driven heartbeat instead of the old self-rescheduling task
        // chain. Input events and menu-close callbacks run in normal main-thread
        // contexts, never inside a transition drain; heartbeatSafe() also
        // rejects loading/fader/main-menu/GameIsPaused states. AdvanceProduction
        // remains the only place that applies the elapsed GAME-time delta.
        running_.store(true, std::memory_order_release);
        if (g_heartbeatRegistered.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
            input->AddEventSink<RE::InputEvent*>(&g_inputSink);
            SKSE::log::info(
                "OME: event-driven production heartbeat active (input + menu events)");
        } else {
            SKSE::log::warn(
                "OME: input manager unavailable; production heartbeat waits for the next menu event");
        }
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
            // Register the event-driven heartbeat. No task queue is involved.
            OME::Driver::Start();
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            // Drop the game-time baseline so the incoming save does not produce
            // a huge delta; the input/menu heartbeat keeps running.
            lastGameTime_.reset();
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
        case SKSE::MessagingInterface::kNewGame:
            // New session: clear the game-time baseline and the
            // dose caches, then re-arm the event-driven heartbeat.
            OME::Driver::Reset();
            OME::Driver::Start();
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
        OME::Papyrus::ResetOStimDoseState();
    }

    bool IsRunning() noexcept
    {
        return running_.load(std::memory_order_acquire);
    }

    TickStats GetTickStats() noexcept
    {
        return g_tickStats;
    }

    bool IsBlockingMenuOpen(std::string_view a_ignore) noexcept
    {
        auto* ui = RE::UI::GetSingleton();
        if (!ui) {
            return false;
        }
        if (a_ignore != RE::LoadingMenu::MENU_NAME &&
            ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
            return true;
        }
        if (a_ignore != RE::FaderMenu::MENU_NAME &&
            ui->IsMenuOpen(RE::FaderMenu::MENU_NAME)) {
            return true;
        }
        if (a_ignore != RE::MainMenu::MENU_NAME &&
            ui->IsMenuOpen(RE::MainMenu::MENU_NAME)) {
            return true;
        }
        for (const auto name : kBlockingMenus) {
            if (name != a_ignore && ui->IsMenuOpen(name)) {
                return true;
            }
        }
        return false;
    }

    void Heartbeat()
    {
        if (!running_.load(std::memory_order_acquire) || !heartbeatSafe()) {
            return;
        }
        AdvanceProduction();
        if (OME::Notifications::PendingCount() > 0) {
            OME::Notifications::Flush();
        }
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
            // Polling runs at input rate now; only poll FHU when the game-time
            // production step actually runs.
            OME::Fhu::Poll(player);
            advance(delta, now);
            OME::Withdrawal::Tick(player, now);
            OME::NpcSales::Process();
            OME::Dialogue::TickMilkOffers();
        }
    }

    void CatchUpCellActors()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->GetParentCell()) {
            return;
        }
        const auto* calendar = RE::Calendar::GetSingleton();
        if (!calendar) {
            return;
        }
        const auto now = static_cast<double>(calendar->GetHoursPassed());
        lastGameTime_ = now;
        advance(0.0, now);
    }

    bool applyDoseImpl(RE::Actor* actor, std::uint32_t actorID, double a_units,
        Fluid a_fluid, std::uint32_t a_threadId, double a_qualityMultiplier)
    {
        if (a_units <= 0.0 || actorID == 0) {
            return false;
        }

        // Catch production up with elapsed game time before the new dose.
        AdvanceProduction();

        const auto now = State::CurrentGameTime();

        Engine::Context context;
        context.gameTime = now;
        // The dose boundary needs the same per-actor pregnancy flag as the tick,
        // otherwise a pregnant actor would never get the 45% threshold (P160).
        fillContextFlags(context, actor, Factions::IsMale(actor));

        const auto result = Engine::ApplyDose(
            actorID, a_units, a_fluid, now, context, a_qualityMultiplier);
        const auto state = State::Find(actorID);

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
                changed.cause = "dosis";
                changed.fluid = a_fluid;
                Events::Send(changed);
            }
        }

        if (result.converted) {
            emitConverted(actor, now, result.cause);
            Notifications::QueueLocalized(
                Notifications::Level::Info,
                "production.converted", {}, false);
        }

        // Optional HUD widgets: fire-and-forget stat refresh (player).
        Widgets::Refresh();
        Factions::SyncReadiness(actor);

        return result.converted;
    }

    bool ApplyDose(RE::Actor* a_actor, double a_units, Fluid a_fluid,
        std::uint32_t a_threadId, double a_qualityMultiplier)
    {
        if (!a_actor) {
            return false;
        }
        return applyDoseImpl(a_actor, a_actor->GetFormID(), a_units, a_fluid,
            a_threadId, a_qualityMultiplier);
    }

    bool ApplyDose(const std::string& a_actorKey, double a_units,
        Fluid a_fluid, std::uint32_t a_threadId, double a_qualityMultiplier)
    {
        return applyDoseImpl(actorFromKey(a_actorKey), State::ParseKey(a_actorKey),
            a_units, a_fluid, a_threadId, a_qualityMultiplier);
    }

    bool ForceMilkMaid(RE::Actor* a_actor, std::string_view a_cause)
    {
        if (!a_actor) {
            return false;
        }
        AdvanceProduction();
        const auto actorID = a_actor->GetFormID();
        const auto now = State::CurrentGameTime();
        if (!Engine::Convert(actorID, now)) {
            return false;
        }
        Factions::SyncActor(a_actor);
        if (const auto current = State::Find(actorID); current) {
            Morphs::QueueApply(a_actor, *current, Factions::IsFuta(a_actor));
        }
        emitMilkMaidAssigned(a_actor, now, "force", 2);
        Widgets::Refresh();
        SKSE::log::info("OME: forced Milk Maid conversion for {:08X} ({})",
            a_actor->GetFormID(), a_cause);
        return true;
    }

    double ExtractMilk(RE::Actor* a_source, double a_units,
        std::string_view a_cause, std::uint32_t a_threadId,
        bool a_advanceProduction)
    {
        if (!a_source || a_units <= 0.0) {
            return 0.0;
        }

        if (a_source == RE::PlayerCharacter::GetSingleton()) {
            Bloodline::SyncPlayer(a_source);
        }

        // Catch production up with elapsed game time before draining: the
        // extraction must operate on the live fullness, not a stale value.
        // Auto armor extraction already runs inside the production tick and
        // skips this to avoid re-entering the global advance.
        if (a_advanceProduction) {
            AdvanceProduction();
        }

        // Drain at most the current fullness. Permanent Milk Maids credit the
        // extracted amount to total production (capacity growth). A pregnant
        // non-Milk-Maid is a temporary reduced producer: she gives milk, but
        // that extraction must not create permanent capacity.
        Engine::Context context;
        context.gameTime = State::CurrentGameTime();
        fillContextFlags(context, a_source, Factions::IsMale(a_source));

        const auto actorID = a_source->GetFormID();
        const bool isPlayer = a_source == RE::PlayerCharacter::GetSingleton();
        double extracted = 0.0;
        State::Mutate(actorID, [&](State::ActorState& a_state) {
            // Parenthesized std::min: some include path defines the min macro.
            double adjusted =
                a_units * Traits::ExtractionMultiplier(a_state.traits);
            if (isPlayer) {
                adjusted *= Bloodline::ExtractionMultiplier(
                    a_state.bloodlinePath, a_state.bloodlineRanks,
                    Bloodline::NodeSex::Female);
            }
            extracted = (std::min)(adjusted, a_state.fullnessUnits);
            if (extracted > 0.0) {
                a_state.fullnessUnits -= extracted;
                if (a_state.isMilkMaid || !Engine::IsPregnancyActive(a_state, context)) {
                    a_state.totalProducedUnits += extracted;
                }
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

            // Player bloodline points come from extracted milk, not from
            // passive production. One point per 5 L (see Bloodline.cpp).
            if (a_source == RE::PlayerCharacter::GetSingleton()) {
                const auto unitsPerLiter = static_cast<double>((std::max)(
                    1, Config::Get().production.unitsPerLiter));
                Bloodline::OnPlayerMilkExtracted(extracted / unitsPerLiter);
            }

            // Optional HUD widgets: fire-and-forget stat refresh (player).
            Widgets::Refresh();
            if (const auto current = State::Find(actorID); current) {
                Morphs::QueueApply(a_source, *current, Factions::IsFuta(a_source));
            }
            Factions::SyncReadiness(a_source);
        }

        return extracted;
    }

    double ExtractSemen(RE::Actor* a_source, double a_units,
        std::string_view a_cause, std::uint32_t a_threadId,
        bool a_advanceProduction)
    {
        (void)a_threadId;
        if (!a_source || a_units <= 0.0) {
            return 0.0;
        }

        if (a_source == RE::PlayerCharacter::GetSingleton()) {
            Bloodline::SyncPlayer(a_source);
        }
        if (a_advanceProduction) {
            AdvanceProduction();
        }
        const auto actorID = a_source->GetFormID();
        double requested = a_units;
        const bool isPlayer = a_source == RE::PlayerCharacter::GetSingleton();
        if (const auto state = State::Find(actorID); state) {
            requested *= Traits::ExtractionMultiplier(state->traits);
            if (isPlayer) {
                requested *= Bloodline::ExtractionMultiplier(
                    state->bloodlinePath, state->bloodlineMaleRanks,
                    Bloodline::NodeSex::Male);
            }
        }
        const auto extracted = Engine::ExtractSemen(actorID, requested);
        if (extracted > 0.0) {
            Events::SemenExtracted event;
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
            SKSE::log::info("OME: extracted {:.1f} semen units from {:08X} ({})",
                extracted, a_source->GetFormID(), a_cause);
            if (a_source == RE::PlayerCharacter::GetSingleton()) {
                Bloodline::OnPlayerSemenExtracted(extracted);
            }
            Widgets::Refresh();
            if (const auto current = State::Find(actorID); current) {
                Morphs::QueueApply(a_source, *current, Factions::IsFuta(a_source));
            }
            Factions::SyncReadiness(a_source);
        }
        return extracted;
    }
}


