// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Controller.h"

#include "OME/AnimationPlayback.h"
#include "OME/Config.h"
#include "OME/Economy.h"
#include "OME/Extraction.h"
#include "OME/Factions.h"
#include "OME/Management.h"
#include "OME/Notifications.h"

#include <RE/A/Actor.h>
#include <RE/C/CrosshairPickData.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/U/UI.h>

#include <XInput.h>
#include <SKSEMenuFramework.h>
#include <SKSE/Logger.h>

#pragma comment(lib, "xinput.lib")

namespace
{
    WORD g_previousButtons{ 0 };
    ULONGLONG g_lastPollMs{ 0 };
    constexpr ULONGLONG kPollIntervalMs = 16;

    [[nodiscard]] RE::Actor* crosshairActor()
    {
        auto* pick = RE::CrosshairPickData::GetSingleton();
        if (!pick) {
            return nullptr;
        }
        const auto ref = pick->GetActiveTarget().get();
        return ref ? ref->As<RE::Actor>() : nullptr;
    }

    [[nodiscard]] bool gameplayInputAllowed()
    {
        auto* ui = RE::UI::GetSingleton();
        if (!ui || ui->GameIsPaused()) {
            return false;
        }
        return !ui->IsMenuOpen("Dialogue Menu") &&
               !ui->IsMenuOpen("BarterMenu") &&
               !ui->IsMenuOpen("ContainerMenu") &&
               !ui->IsMenuOpen("Loading Menu") &&
               !ui->IsMenuOpen("Main Menu");
    }

    [[nodiscard]] bool mcmOpen()
    {
        auto* window = SKSEMenuFramework::GetMainWindow();
        return window && window->IsOpen.load(std::memory_order_acquire);
    }

    // Feed the pad into ImGui's gamepad navigation when SMF's window is open.
    // If SMF already enabled NavEnableGamepad, leave its own input path alone.
    void feedMcmGamepad(const XINPUT_GAMEPAD& a_pad, WORD a_pressed,
        WORD a_released)
    {
        auto* io = ImGuiMCP::GetIO();
        if (!io) {
            return;
        }
        static bool g_ownsNavFlag = false;
        if ((io->ConfigFlags & ImGuiMCP::ImGuiConfigFlags_NavEnableGamepad) == 0) {
            io->ConfigFlags |= ImGuiMCP::ImGuiConfigFlags_NavEnableGamepad;
            g_ownsNavFlag = true;
        } else if (!g_ownsNavFlag) {
            // The framework already owns the gamepad mapping; avoid double
            // events from two input paths.
            return;
        }

        struct Mapping
        {
            WORD               mask;
            ImGuiMCP::ImGuiKey key;
        };
        constexpr Mapping kMappings[]{
            { 0x1000, ImGuiMCP::ImGuiKey_GamepadFaceDown },
            { 0x2000, ImGuiMCP::ImGuiKey_GamepadFaceRight },
            { 0x4000, ImGuiMCP::ImGuiKey_GamepadFaceLeft },
            { 0x8000, ImGuiMCP::ImGuiKey_GamepadFaceUp },
            { 0x0001, ImGuiMCP::ImGuiKey_GamepadDpadUp },
            { 0x0002, ImGuiMCP::ImGuiKey_GamepadDpadDown },
            { 0x0004, ImGuiMCP::ImGuiKey_GamepadDpadLeft },
            { 0x0008, ImGuiMCP::ImGuiKey_GamepadDpadRight },
            { 0x0100, ImGuiMCP::ImGuiKey_GamepadL1 },
            { 0x0200, ImGuiMCP::ImGuiKey_GamepadR1 },
            { 0x0010, ImGuiMCP::ImGuiKey_GamepadStart },
            { 0x0020, ImGuiMCP::ImGuiKey_GamepadBack }
        };
        for (const auto& mapping : kMappings) {
            if ((a_pressed & mapping.mask) != 0) {
                ImGuiMCP::ImGuiIOManager::AddKeyEvent(io, mapping.key, true);
            }
            if ((a_released & mapping.mask) != 0) {
                ImGuiMCP::ImGuiIOManager::AddKeyEvent(io, mapping.key, false);
            }
        }
    }

    void trigger(RE::PlayerCharacter* a_player,
        const OME::Settings::Controller& a_cfg, WORD a_pressed)
    {
        if (!a_player) {
            return;
        }
        if ((a_pressed & a_cfg.milkSelfButton) != 0) {
            if (OME::AnimationPlayback::StartMilkSelf()) {
                SKSE::log::info("OME controller: Milk Self");
            }
        }
        if ((a_pressed & a_cfg.extractButton) != 0 &&
            a_cfg.extractUnits > 0.0) {
            const double milk = OME::Extraction::ExtractFromArmor(
                a_player, a_cfg.extractUnits, false, "controller");
            double semen = 0.0;
            if (a_cfg.extractSemen && OME::Factions::IsFuta(a_player)) {
                semen = OME::Extraction::ExtractFromArmor(
                    a_player, a_cfg.extractUnits, true, "controller");
            }
            if (milk > 0.0 || semen > 0.0) {
                SKSE::log::info(
                    "OME controller: extracted {:.1f} milk / {:.1f} semen",
                    milk, semen);
            } else {
                OME::Notifications::QueueLocalized(
                    OME::Notifications::Level::Info,
                    "production.extract_empty", {}, false);
            }
        }
        if ((a_pressed & a_cfg.sellButton) != 0) {
            if (auto* actor = crosshairActor();
                actor && OME::Economy::SellBestJarToNPC(actor)) {
                SKSE::log::info("OME controller: sale to {:08X}",
                    actor->GetFormID());
            }
        }
        if ((a_pressed & a_cfg.manageButton) != 0) {
            if (auto* actor = crosshairActor()) {
                OME::Management::Interact(actor);
                SKSE::log::info("OME controller: management menu for {:08X}",
                    actor->GetFormID());
            }
        }
    }
}

namespace OME::Controller
{
    void Reset()
    {
        g_previousButtons = 0;
        g_lastPollMs = 0;
    }

    void Poll()
    {
        const auto& cfg = OME::Config::Get().controller;
        if (!cfg.enabled) {
            g_previousButtons = 0;
            return;
        }

        // Input events can arrive at mouse-move rate. XInput reads are cheap,
        // but 60 Hz is enough for edge-triggered gamepad actions and keeps the
        // sink from doing redundant work.
        const auto nowMs = GetTickCount64();
        if (g_lastPollMs != 0 && nowMs >= g_lastPollMs &&
            nowMs - g_lastPollMs < kPollIntervalMs) {
            return;
        }
        g_lastPollMs = nowMs;

        XINPUT_STATE state{};
        if (XInputGetState(0, &state) != ERROR_SUCCESS) {
            g_previousButtons = 0;
            return;
        }
        const WORD now = state.Gamepad.wButtons;
        const WORD pressed = static_cast<WORD>(now & ~g_previousButtons);
        const WORD released = static_cast<WORD>(g_previousButtons & ~now);
        g_previousButtons = now;

        if (mcmOpen()) {
            feedMcmGamepad(state.Gamepad, pressed, released);
            return;
        }
        if (pressed == 0 || !gameplayInputAllowed()) {
            return;
        }
        if (cfg.modifierButton != 0 &&
            (now & static_cast<WORD>(cfg.modifierButton)) == 0) {
            return;
        }
        trigger(RE::PlayerCharacter::GetSingleton(), cfg, pressed);
    }
}
