// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace OME::Mcm
{
    // Starts the optional SkyUI/MCM Helper settings quest when MCM Helper or
    // UIHOLD - Mod settings is loaded. The quest's OME_MCM script extends
    // MCM_ConfigBase, so it is only started when a compatible parent script is
    // guaranteed to exist. Without either framework the SMF menu remains the
    // only settings UI.
    void StartIfAvailable();
}
