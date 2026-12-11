// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Lifecycle.h"

#include "OME/Driver.h"
#include "OME/Events.h"
#include "OME/Guards.h"
#include "OME/Items.h"
#include "OME/Notifications.h"
#include "OME/Animation.h"
#include "OME/Descriptions.h"
#include "OME/SettingsMenu.h"
#include "OME/State.h"
#include "OME/Widgets.h"

#include <RE/B/BSTEvent.h>
#include <RE/H/HUDMenu.h>
#include <RE/M/MenuModeChangeEvent.h>
#include <RE/M/MenuOpenCloseEvent.h>
#include <RE/U/UI.h>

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

    // Main thread, event context. Flush() itself defers when the HUD is not
    // up, so this is safe to call opportunistically.
    void flushNotificationsIfInGameplay()
    {
        if (g_sessionActive && !g_atMainMenu && !g_faderOpen) {
            OME::Notifications::Flush();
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
                    OME::Widgets::UpdatePlayerStats();
                    OME::Widgets::ApplyScale();
                }
            } else if (a_event->menuName == "Main Menu") {
                g_atMainMenu = a_event->opening;
                if (a_event->opening) {
                    // Back at the main menu: the session ends and the OStim
                    // dose caches reset for the next one.
                    g_sessionActive = false;
                    g_newGamePending = false;
                    OME::Driver::Reset();
                }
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
        case SKSE::MessagingInterface::kPostLoadGame:
            // A save finished loading; the fade-in is still ahead. The
            // fader-close event flushes notifications in gameplay.
            g_sessionActive = true;
            g_newGamePending = false;
            OME::Descriptions::Sync();
            break;
        case SKSE::MessagingInterface::kNewGame:
            // Character creation is still menus: arm the pending flag and let
            // the first fader close (fade into gameplay) activate the session.
            g_newGamePending = true;
            OME::Descriptions::Sync();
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
            // Settings menu (P140/P290): registered only when SKSE Menu
            // Framework is actually loaded; render callbacks run on SMF's
            // own path, never on the SKSE task queue.
            OME::SettingsMenu::Register();
            // Optional HUD widgets on iWant Widgets (mod-event sink; inert
            // without iWant Widgets.esl).
            OME::Widgets::Register();
            // Jar items + vanilla merchant sale hook (TESContainerChangedEvent).
            OME::Items::Register();
            // Optional Description Framework cards (English static INI, other
            // languages from locale.ini; safe no-op without the framework).
            OME::Descriptions::Sync();
        }

        Guards::OnMessage(a_message);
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
