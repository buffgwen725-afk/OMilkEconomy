// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace OME::Features
{
    // Reads the FOMOD-installed marker
    // Data/SKSE/Plugins/OMilkEconomy/features/secondary.enabled.
    // Core-only installs do not ship it, so the bloodline tree, traits and
    // management stay disabled while production/economy/dialogue keep working.
    void Initialize();

    [[nodiscard]] bool SecondaryEnabled();
}
