// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Features.h"

#include <SKSE/Logger.h>

#include <atomic>
#include <filesystem>
#include <windows.h>

namespace
{
    std::atomic<bool> g_secondary{ false };

    std::filesystem::path MarkerPath()
    {
        wchar_t buffer[32768]{};
        const auto length = GetModuleFileNameW(nullptr, buffer,
            static_cast<DWORD>(std::size(buffer)));
        if (length == 0 || length >= std::size(buffer)) {
            return {};
        }
        return std::filesystem::path(buffer).parent_path() / "Data" / "SKSE" /
               "Plugins" / "OMilkEconomy" / "features" /
               "secondary.enabled";
    }
}

namespace OME::Features
{
    void Initialize()
    {
        const auto marker = MarkerPath();
        const bool enabled = !marker.empty() &&
                             std::filesystem::exists(marker);
        g_secondary.store(enabled, std::memory_order_release);
        if (enabled) {
            SKSE::log::info(
                "OME: secondary features enabled (bloodline, traits, management)");
        } else {
            SKSE::log::info(
                "OME: core-only install; secondary features disabled (no {})",
                marker.string());
        }
    }

    bool SecondaryEnabled()
    {
        return g_secondary.load(std::memory_order_acquire);
    }
}
