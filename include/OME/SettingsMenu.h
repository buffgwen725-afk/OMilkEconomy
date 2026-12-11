// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace OME::SettingsMenu
{
    // Registers the OMilkEconomy section and its ten pages (General,
    // Production, Economy, Market, Management, Bloodline, Traits, Integrations,
    // Language, Debug) in SKSE Menu Framework at kDataLoaded. Runtime-optional
    // per P140/P290: when the framework is not loaded this is a log-only no-op
    // and settings.json remains the only configuration source. Never a FOMOD
    // choice, never MCM.
    void Register();
}
