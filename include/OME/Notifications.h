// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Lifecycle.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace OME::Notifications
{
    enum class Level : std::uint8_t
    {
        Info = 0,
        Warning,
        Error
    };

    // Kept for API compatibility; registration is centralized in Lifecycle.cpp.
    // Notifications are drained by the tick driver retry in Driver::tick.
    bool Register();

    // Safe from any thread: text is copied under a lock. Startup warnings use
    // the default process-wide deduplication; per-actor gameplay notices pass
    // a_deduplicate=false so every per-actor gameplay notice is shown once.
    void Queue(Level a_level, std::string a_text, bool a_deduplicate = true);
    void QueueLocalized(Level a_level, std::string_view a_key,
        std::string_view a_argument = {}, bool a_deduplicate = true);

    // Main thread only, from the Lifecycle MenuOpenCloseEvent sink. Mirrors the
    // HUD menu state so Flush() never reads RE::UI from a task drain.
    void SetHudVisible(bool a_visible);

    // Main thread only. HUD notifications for Info/Warning, message box for Error.
    // Deferred without side effects while the HUD is not up (menus); the tick
    // driver retries once gameplay starts.
    void Flush();

    [[nodiscard]] std::size_t PendingCount();
}
