// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <filesystem>
#include <optional>

namespace OME::DebugReport
{
    // Writes a JSON snapshot (runtime, storage, integrations, player state,
    // managed maids, market and tick profiling) under
    // Documents\...\SKSE\Plugins\OMilkEconomy\debug.
    // Returns the written path, or an empty optional on failure.
    // Main thread only (reads live actor state and game time).
    [[nodiscard]] std::optional<std::filesystem::path> WriteSnapshot();
}
