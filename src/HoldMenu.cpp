// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/HoldMenu.h"

#include "OME/MagelightUI.h"

#include <RE/B/BSTEvent.h>
#include <SKSE/API.h>
#include <SKSE/Logger.h>

#include <string_view>

namespace
{
    class ModCallbackSink final : public RE::BSTEventSink<SKSE::ModCallbackEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const SKSE::ModCallbackEvent* a_event,
            RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
        {
            if (!a_event || !a_event->eventName.c_str()) {
                return RE::BSEventNotifyControl::kContinue;
            }
            const std::string_view name = a_event->eventName.c_str();
            if (name == "OMilkEconomy_OpenUI") {
                SKSE::log::info(
                    "OME: Tween Menu/TABHOLD entry activated");
                OME::MagelightUI::Open();
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    ModCallbackSink g_sink;
    bool            g_registered{ false };
}

namespace OME::HoldMenu
{
    void Register()
    {
        if (g_registered) {
            return;
        }
        auto* source = SKSE::GetModCallbackEventSource();
        if (!source) {
            SKSE::log::warn(
                "OME: Tween Menu/TABHOLD event source unavailable");
            return;
        }
        source->AddEventSink(&g_sink);
        g_registered = true;
        SKSE::log::info(
            "OME: Tween Menu/TABHOLD open event registered");
    }
}
