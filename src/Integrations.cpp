// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Integrations.h"

#include "OME/Config.h"
#include "OME/Locale.h"
#include "OME/Notifications.h"

#include <RE/T/TESDataHandler.h>
#include <SKSE/API.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <format>
#include <string>
#include <string_view>
#include <windows.h>

namespace
{
    [[nodiscard]] constexpr std::size_t indexOf(OME::Integrations::ID a_id) noexcept
    {
        return static_cast<std::size_t>(a_id);
    }

    [[nodiscard]] std::string localized(std::string_view a_key, std::string_view a_argument = {})
    {
        const auto text = OME::Locale::Get(a_key);
        try {
            return a_argument.empty() ? text :
                                        std::vformat(text, std::make_format_args(a_argument));
        } catch (const std::format_error&) {
            return text;
        }
    }
}

namespace OME::Integrations
{
    namespace
    {
        std::array<bool, Count> detected_{};
        std::array<bool, Count> active_{};
        bool                    degraded_{ false };
    }

    void Detect()
    {
        detected_.fill(false);

        auto* handler = RE::TESDataHandler::GetSingleton();
        for (const auto& definition : Definitions) {
            const auto i = indexOf(definition.id);
            bool        found = false;

            if (!definition.dll.empty()) {
                if (definition.id == ID::UIHOLD) {
                    // UIHOLD is optional UI, not a gameplay plugin. Avoid the
                    // SKSE "failed to get plugin info" error on every install
                    // that does not use it.
                    found = GetModuleHandleW(L"UIHOLD.dll") != nullptr;
                } else {
                    found = SKSE::GetPluginInfo(definition.dll) != nullptr;
                }
            }
            if (!found && !definition.esp.empty() && handler) {
                // ESL-flagged/light plugins live in a separate list:
                // LookupLoadedModByName misses them (observed live with
                // OninusLactis.esp, flags 0x200), so probe both.
                found = handler->LookupLoadedModByName(definition.esp) != nullptr ||
                        handler->LookupLoadedLightModByName(definition.esp) != nullptr;
            }
            if (!found && definition.id == ID::UIHOLD && handler) {
                // UIHOLD ships its main plugin plus optional HUD/settings
                // light plugins; any of them is enough to theme the panel.
                for (const auto* name : { "UIHOLD - HUD settings.esp",
                         "UIHOLD.esp" }) {
                    if (handler->LookupLoadedModByName(name) ||
                        handler->LookupLoadedLightModByName(name)) {
                        found = true;
                        break;
                    }
                }
            }

            detected_[i] = found;
        }
    }

    void Reconcile()
    {
        active_.fill(false);
        degraded_ = false;

        const auto& declared = Config::Get().integrations.optionalPlugins;
        // Optional-detection notices are debug-log + settings-menu territory
        // only (Integrations page shows the live state): never HUD spam.
        const bool debugLogs = Config::Get().general.debugEnabled;
        for (const auto& definition : Definitions) {
            const auto isDeclared = std::ranges::any_of(declared, [&](const std::string& a_name) {
                return a_name == definition.name;
            });
            if (!isDeclared) {
                continue;
            }

            const auto i = indexOf(definition.id);
            if (!detected_[i]) {
                degraded_ = true;
                if (debugLogs) {
                    SKSE::log::warn("OME: {}", localized("integration.optional.missing", definition.name));
                }
                continue;
            }

            active_[i] = true;
        }


        SKSE::log::info("OME: integrations detected={} active={}",
            std::ranges::count(detected_, true),
            ActiveCount());
    }

    bool IsDetected(ID a_id) noexcept
    {
        const auto i = indexOf(a_id);
        return i < Count && detected_[i];
    }

    bool IsActive(ID a_id) noexcept
    {
        const auto i = indexOf(a_id);
        return i < Count && active_[i];
    }

    bool HasDegradation() noexcept
    {
        return degraded_;
    }

    std::size_t ActiveCount() noexcept
    {
        return static_cast<std::size_t>(std::ranges::count(active_, true));
    }
}

