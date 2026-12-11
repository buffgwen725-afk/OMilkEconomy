// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Lifecycle.h"

#include <cstdint>

namespace OME::Guards
{
    enum class Status : std::uint8_t
    {
        Pending = 0,
        Ready,
        Degraded,
        Blocked
    };

    // Called from SKSEPlugin_Load after Config and Locale are loaded. Checks
    // SKSE, OStim >= 7.2 and settings readability (P276). Does not touch game
    // state.
    void RunAtLoad();

    // Dispatched by the single plugin-wide SKSE listener in Lifecycle.cpp.
    void OnMessage(SKSE::MessagingInterface::Message* a_message);

    // Kept for API compatibility; registration is centralized in Lifecycle.cpp.
    bool Register();

    // Called on SKSE kDataLoaded. Checks OMilkEconomy.esp and reconciles the
    // optional integrations. Main thread only.
    void RunAtDataLoaded();

    [[nodiscard]] Status GetStatus() noexcept;

    // Ready and Degraded are operational; Blocked keeps the core inactive.
    [[nodiscard]] bool IsOperational() noexcept;

    [[nodiscard]] std::uint32_t SKSEVersion() noexcept;
    [[nodiscard]] std::uint32_t OStimVersion() noexcept;
}
