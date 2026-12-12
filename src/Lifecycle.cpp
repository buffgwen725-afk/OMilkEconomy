// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Lifecycle.h"

#include "OME/Bloodline.h"
#include "OME/Arousal.h"
#include "OME/Config.h"
#include "OME/Driver.h"
#include "OME/Events.h"
#include "OME/Extraction.h"
#include "OME/Features.h"
#include "OME/Controller.h"
#include "OME/Guards.h"
#include "OME/Items.h"
#include "OME/Management.h"
#include "OME/MagelightUI.h"
#include "OME/HoldMenu.h"
#include "OME/Mcm.h"
#include "OME/Notifications.h"
#include "OME/Animation.h"
#include "OME/AnimationBus.h"
#include "OME/AnimationPlayback.h"
#include "OME/Conversion.h"
#include "OME/Factions.h"
#include "OME/Fhu.h"
#include "OME/Morphs.h"
#include "OME/Descriptions.h"
#include "OME/Dialogue.h"
#include "OME/SettingsMenu.h"
#include "OME/State.h"
#include "OME/VanillaSkills.h"
#include "OME/Widgets.h"

#include <RE/B/BSTEvent.h>
#include <RE/H/HUDMenu.h>
#include <RE/M/MenuModeChangeEvent.h>
#include <RE/M/MenuOpenCloseEvent.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/S/ScriptEventSourceHolder.h>
#include <RE/T/TESCellFullyLoadedEvent.h>
#include <RE/T/TESObjectCELL.h>
#include <RE/U/UI.h>
#include <SKSE/API.h>

#include <atomic>
#include <chrono>

namespace
{
    // Session/menu state, mirrored from UI events on the main thread.
    //
    // Empirical rule (2026-11-30 17:34 / 17:41 / 18:12 / 18:21): the SKSE
    // task queue is drained inside menu/fade transitions, and any OME task
    // alive at that moment wedges the transition (stuck Fader Menu, frozen
    // main loop). OMilkEconomy therefore uses NO task queue at all: the
    // notification flush runs directly from menu event handlers, which is
    // the same context the engine itself uses for UI work, and only once a
    // session is in progress (character created / save loaded), away from
    // the main menu and with the fade finished.
    bool g_sessionActive = false;   // a save is loaded (kPostLoadGame seen)
    bool g_newGamePending = false;  // kNewGame seen, waiting for the fade-in
    bool g_atMainMenu = false;      // Main Menu currently open
    bool g_faderOpen = false;       // a fade is in progress
    bool g_animationRegistered = false;  // optional SunHelm drink animation
    bool g_conversionPreloaded = false;  // ZaZAPCHorFd HKX warmed this process

    // The first ZaZAPCHorFd play costs several seconds while the engine loads
    // the clip. Play it once while the load fade is still up, then immediately
    // return to idle, so the conversion itself starts without that hitch.
    void preloadConversionAnimation()
    {
        if (g_conversionPreloaded) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->Is3DLoaded()) {
            SKSE::log::info("OME: conversion preload deferred (player 3D not loaded)");
            return;
        }
        const bool dispatched = OME::AnimationBus::PreloadConversion();
        if (dispatched) {
            g_conversionPreloaded = true;
        }
        SKSE::log::info("OME: conversion animation preload dispatched (ok={})", dispatched);
    }

    // The cell is fully loaded before the loading screen closes. Preloading
    // here keeps the ZaZ HKX cost inside the loading screen instead of the
    // first in-game conversion.
    class CellLoadSink final : public RE::BSTEventSink<RE::TESCellFullyLoadedEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const RE::TESCellFullyLoadedEvent* a_event,
            RE::BSTEventSource<RE::TESCellFullyLoadedEvent>*) override
        {
            if (!a_event || !a_event->cell) {
                return RE::BSEventNotifyControl::kContinue;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || player->GetParentCell() != a_event->cell) {
                return RE::BSEventNotifyControl::kContinue;
            }
            auto* ui = RE::UI::GetSingleton();
            const bool loadingMenu = ui && ui->IsMenuOpen("Loading Menu");
            SKSE::log::info(
                "OME: player cell fully loaded {:08X} (3D={}, loadingMenu={})",
                a_event->cell->GetFormID(), player->Is3DLoaded(), loadingMenu);
            OME::Factions::OnCellLoaded();
            OME::Driver::CatchUpCellActors();
            // Prune per-actor caches that no longer have an OME state.
            const auto actorIDs = OME::State::ActorIDs();
            OME::Fhu::Prune(actorIDs);
            OME::Morphs::Prune(actorIDs);
            OME::Dialogue::PruneExpiredCooldowns(OME::State::CurrentGameTime());
            preloadConversionAnimation();
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    CellLoadSink g_cellLoadSink;
    bool         g_cellLoadSinkRegistered = false;

    // Main thread, event context. Flush() itself defers when the HUD is not
    // up, so this is safe to call opportunistically.
    void flushNotificationsIfInGameplay()
    {
        if (g_sessionActive && !g_atMainMenu && !g_faderOpen) {
            OME::Notifications::Flush();
        }
    }

    std::atomic<std::uint32_t> g_loadGeneration{ 0 };

    // The Fader closes while the engine is still rebuilding the player's AV
    // owner; reading skills there faults. Wait past the read barrier, then
    // apply the saved bloodline buffs and let Magelight repaint. A task
    // scheduled before a new load aborts instead of touching the new session.
    void runGameplayRefresh(std::chrono::steady_clock::time_point a_next,
        int a_retriesLeft, std::uint32_t a_generation)
    {
        if (a_generation != g_loadGeneration.load(std::memory_order_acquire)) {
            return;
        }
        if (std::chrono::steady_clock::now() < a_next) {
            if (const auto* tasks = SKSE::GetTaskInterface(); tasks) {
                tasks->AddTask([a_next, a_retriesLeft, a_generation]() {
                    runGameplayRefresh(a_next, a_retriesLeft, a_generation);
                });
            }
            return;
        }
        if (OME::VanillaSkills::Refresh()) {
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                OME::Bloodline::SyncPlayer(player);
            }
            OME::MagelightUI::Refresh();
            return;
        }
        if (a_retriesLeft <= 0) {
            SKSE::log::warn("OME: gameplay skill refresh gave up (AV owner not ready)");
            return;
        }
        runGameplayRefresh(std::chrono::steady_clock::now() + std::chrono::seconds(1),
            a_retriesLeft - 1, a_generation);
    }

    void scheduleGameplayRefresh()
    {
        const auto generation = g_loadGeneration.load(std::memory_order_acquire);
        const auto first = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        if (const auto* tasks = SKSE::GetTaskInterface(); tasks) {
            tasks->AddTask([first, generation]() {
                runGameplayRefresh(first, 10, generation);
            });
        } else {
            runGameplayRefresh(first, 10, generation);
        }
    }

    // Wait/sleep advances game time in one jump while the HUD is not being
    // pushed. Run the production catch-up first, then force a widget refresh
    // on the next main-thread task so the HUD reflects the new reserves.
    void refreshHudAfterWait()
    {
        const auto generation = g_loadGeneration.load(std::memory_order_acquire);
        const auto refresh = [generation]() {
            if (generation != g_loadGeneration.load(std::memory_order_acquire)) {
                return;
            }
            OME::Driver::AdvanceProduction();
            OME::Widgets::Refresh();
            SKSE::log::debug("OME: HUD refreshed after wait/sleep");
        };
        if (const auto* tasks = SKSE::GetTaskInterface(); tasks) {
            tasks->AddTask(refresh);
        } else {
            refresh();
        }
    }

    class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const RE::MenuOpenCloseEvent* a_event,
            RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
        {
            if (!a_event) {
                return RE::BSEventNotifyControl::kContinue;
            }

            if (a_event->menuName == RE::HUDMenu::MENU_NAME) {
                // Mirrored for Notifications::Flush; never read RE::UI from a
                // task drain (no OME task exists at all).
                OME::Notifications::SetHudVisible(a_event->opening);
                if (a_event->opening) {
                    flushNotificationsIfInGameplay();
                }
            } else if (a_event->menuName == "Fader Menu") {
                g_faderOpen = a_event->opening;
                if (!a_event->opening) {
                    const bool newGame = g_newGamePending;
                    if (g_newGamePending) {
                        // Fade into gameplay after character creation.
                        g_newGamePending = false;
                        g_sessionActive = true;
                    }
                    flushNotificationsIfInGameplay();
                    // Session in gameplay: catch production up with the save's
                    // stored timestamps, sync the HUD widgets and apply the
                    // saved scale (creation dispatches run before the async
                    // ids exist, so their setZoom was lost).
                    OME::Driver::AdvanceProduction();
                    // A new game/load can invalidate iWant's old widget ids
                    // without sending iWantWidgetsReset; recreate them here so
                    // the HUD is present for the current character.
                    OME::Widgets::Recreate();
                    OME::Widgets::UpdatePlayerStats();
                    OME::Widgets::ApplyScale();
                    // kNewGame fires before character creation finishes; grant
                    // powers and mirror Milk Maid/Pregnant factions once
                    // gameplay is actually visible.
                    OME::Factions::OnGameLoaded();
                    if (newGame) {
                        // The initial chance should not depend on which cell
                        // the character creation/start mod leaves us in.
                        OME::Factions::RollInitialMilkMaids();
                    }
                    OME::Morphs::Reset();
                    if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                        if (const auto state = OME::State::Find(player->GetFormID()); state) {
                            OME::Morphs::QueueApply(player, *state,
                                OME::Factions::IsFuta(player));
                        }
                    }
                    OME::Conversion::OnGameLoaded();
                    OME::AnimationPlayback::OnGameLoaded();
                    OME::Fhu::OnGameLoaded();
                    preloadConversionAnimation();
                    // Skill reads and the Magelight state push happen once the
                    // player's AV owner is stable, a few frames after the fade.
                    scheduleGameplayRefresh();
                }
            } else if (a_event->menuName == "Dialogue Menu") {
                if (a_event->opening) {
                    OME::VanillaSkills::Refresh();
                    // Cache OSL arousal for the speaker so the consent check
                    // can read it synchronously when the topic runs.
                    if (auto* actor = OME::Factions::LastActivatedActor()) {
                        OME::Arousal::RefreshArousal(actor);
                    }
                }
            } else if (a_event->menuName == "Loading Menu") {
                // Last safe moment before the fade-in: the cell and player 3D
                // are ready, and the screen is still covered by the load.
                if (!a_event->opening) {
                    preloadConversionAnimation();
                }
            } else if (a_event->menuName == "Main Menu") {
                g_atMainMenu = a_event->opening;
                if (a_event->opening) {
                    // Back at the main menu: the session ends and the OStim
                    // dose caches reset for the next one.
                    g_sessionActive = false;
                    g_newGamePending = false;
                    g_conversionPreloaded = false;
                    OME::VanillaSkills::Reset();
                    OME::Management::Reset();
                    OME::Extraction::Reset();
                    OME::Controller::Reset();
                    OME::Driver::Reset();
                }
            }

            // Generic SunHelm-style HUD gating. MenuOpenCloseEvent is emitted
            // even for menus that do not pause the game, unlike menu-mode-only
            // logic. No menu mod is required for this path.
            if (a_event->menuName != RE::HUDMenu::MENU_NAME) {
                if (a_event->opening) {
                    OME::Widgets::SetEnabled(false);
                } else if (!OME::Driver::IsBlockingMenuOpen(
                               a_event->menuName.c_str())) {
                    OME::Widgets::SetEnabled(
                        OME::Config::Get().hud.iWantWidgets);
                }
            }

            // A closed menu is a safe gameplay boundary. Heartbeat() itself
            // rejects fader/loading/main-menu/paused states, so this is a
            // no-op while another menu is still open.
            if (!a_event->opening && !g_atMainMenu) {
                OME::Driver::Heartbeat();
            }

            // Wait/sleep jumps game time without a production tick. Force a
            // catch-up + widget push on the next task so the lazy HUD does not
            // keep showing pre-wait values.
            if (!a_event->opening &&
                a_event->menuName == "Sleep/Wait Menu") {
                refreshHudAfterWait();
            }

            return RE::BSEventNotifyControl::kContinue;
        }
    };

    class MenuModeSink final : public RE::BSTEventSink<RE::MenuModeChangeEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const RE::MenuModeChangeEvent* a_event,
            RE::BSTEventSource<RE::MenuModeChangeEvent>*) override
        {
            if (!a_event) {
                return RE::BSEventNotifyControl::kContinue;
            }

            if (a_event->mode == RE::MenuModeChangeEvent::Mode::kHidden) {
                // Leaving menu mode (unpause): a good moment for pending
                // notifications if a session is running.
                flushNotificationsIfInGameplay();
            }
            // The HUD hide/show is handled by the generic MenuOpenCloseEvent
            // path below, which also covers menus that do not pause the game.

            return RE::BSEventNotifyControl::kContinue;
        }
    };

    MenuSink     g_menuSink;
    MenuModeSink g_menuModeSink;
    bool         g_sinksInstalled = false;
}

namespace OME::Lifecycle
{
    void OnMessage(SKSE::MessagingInterface::Message* a_message)
    {
        if (!a_message) {
            return;
        }

        switch (a_message->type) {
        case SKSE::MessagingInterface::kPostLoad:
            // FOMOD feature set: core-only installs have no secondary marker.
            OME::Features::Initialize();
            // All SKSE plugins are loaded now; register the remaining UI
            // bridges before they broadcast at kPostPostLoad.
            (void)OME::MagelightUI::Register();
            OME::HoldMenu::Register();
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            // Arm the ActorValue read barrier before the engine starts
            // rebuilding the player from the save.
            g_loadGeneration.fetch_add(1, std::memory_order_acq_rel);
            OME::VanillaSkills::BeginLoadWindow();
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
            // A save finished loading; the fade-in is still ahead. The
            // fader-close event flushes notifications in gameplay.
            g_loadGeneration.fetch_add(1, std::memory_order_acq_rel);
            g_sessionActive = true;
            g_newGamePending = false;
            OME::VanillaSkills::BeginLoadWindow();
            OME::Management::Reset();
            OME::Extraction::Reset();
            OME::Controller::Reset();
            OME::Descriptions::Sync();
            OME::Factions::OnGameLoaded();
                    OME::Morphs::Reset();
            OME::Conversion::OnGameLoaded();
            OME::AnimationPlayback::OnGameLoaded();
            OME::Fhu::OnGameLoaded();
            OME::AnimationBus::InitializeQuest();
            preloadConversionAnimation();
            break;
        case SKSE::MessagingInterface::kNewGame:
            // Character creation is still menus: arm the pending flag and let
            // the first fader close (fade into gameplay) activate the session.
            g_loadGeneration.fetch_add(1, std::memory_order_acq_rel);
            g_newGamePending = true;
            OME::VanillaSkills::BeginLoadWindow();
            OME::Management::Reset();
            OME::Extraction::Reset();
            OME::Controller::Reset();
            OME::Descriptions::Sync();
            OME::Factions::OnGameLoaded();
                    OME::Morphs::Reset();
            OME::Conversion::OnGameLoaded();
            OME::AnimationPlayback::OnGameLoaded();
            break;
        default:
            break;
        }

        if (a_message->type == SKSE::MessagingInterface::kDataLoaded && !g_sinksInstalled) {
            if (auto* ui = RE::UI::GetSingleton(); ui) {
                ui->AddEventSink<RE::MenuOpenCloseEvent>(&g_menuSink);
                ui->AddEventSink<RE::MenuModeChangeEvent>(&g_menuModeSink);
                g_sinksInstalled = true;
            } else {
                SKSE::log::warn("OME: UI unavailable at kDataLoaded; menu sinks not installed");
            }
            if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton(); holder) {
                holder->AddEventSink<RE::TESCellFullyLoadedEvent>(&g_cellLoadSink);
                g_cellLoadSinkRegistered = true;
            } else {
                SKSE::log::warn("OME: cell-load sink unavailable; conversion preload may be late");
            }
            // Settings menu (P140/P290): registered only when SKSE Menu
            // Framework is actually loaded; render callbacks run on SMF's
            // own path, never on the SKSE task queue.
            OME::SettingsMenu::Register();
            // Optional HUD widgets on iWant Widgets (mod-event sink; inert
            // without iWant Widgets.esl).
            OME::Widgets::Register();
            // Jar items + vanilla merchant sale hook (TESContainerChangedEvent).
            OME::Items::Register();
            // Optional animation powers (spell-cast/dialogue sinks; no Papyrus).
            OME::AnimationPlayback::Register();
            OME::Factions::Register();
            // Optional Description Framework cards (English static INI, other
            // languages from locale.ini; safe no-op without the framework).
            OME::Descriptions::Sync();
        }

        Guards::OnMessage(a_message);
        if (a_message->type == SKSE::MessagingInterface::kDataLoaded) {
            OME::Mcm::StartIfAvailable();
        }
        // Integrations are detected/reconciled inside Guards at kDataLoaded;
        // register the optional SunHelm drink animation only after that.
        if (a_message->type == SKSE::MessagingInterface::kDataLoaded && !g_animationRegistered) {
            g_animationRegistered = true;
            OME::Animation::Register();
        }
        Events::OnMessage(a_message);
        State::OnMessage(a_message);
        Driver::OnMessage(a_message);
    }

    bool Register()
    {
        const auto* messaging = SKSE::GetMessagingInterface();
        if (!messaging || !messaging->RegisterListener("SKSE", OnMessage)) {
            SKSE::log::error("OME: central SKSE lifecycle listener not registered");
            return false;
        }

        SKSE::log::info("OME: central SKSE lifecycle listener registered");
        return true;
    }
}


