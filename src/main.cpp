// SPDX-License-Identifier: GPL-3.0-or-later
// OMilkEconomy - F8 guards, integrations, alerts, persistence, engine and tick driver.
// Copyright (C) 2026 OMilkEconomy contributors
//
// This program is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 3 of the License, or (at your option) any later
// version. See LICENSE for the full text.
//
// F8: loads settings.json and locale.ini, runs the P276 startup guards, detects
// optional integrations read-only, queues HUD notifications / message boxes,
// persists per-save state.json with a dirty flag, exposes the native
// production/economy engine, drives it from an event-based heartbeat (input
// and menu events, no task chain) and emits OME_Converted. No REL hooks,
// thread pool or assets.
// C++ is the performance layer; Papyrus is only an event boundary for consumers.

#include "OME/Config.h"
#include "OME/Driver.h"
#include "OME/Engine.h"
#include "OME/Events.h"
#include "OME/Guards.h"
#include "OME/Lifecycle.h"
#include "OME/Locale.h"
#include "OME/Notifications.h"
#include "OME/OStim.h"
#include "OME/Papyrus.h"
#include "OME/State.h"

#include <REL/Module.h>
#include <SKSE/SKSE.h>

namespace
{
    void logRuntime()
    {
        switch (REL::Module::GetRuntime()) {
        case REL::Module::Runtime::AE:
            SKSE::log::info("OMilkEconomy: detected Skyrim AE 1.6.x");
            break;
        case REL::Module::Runtime::VR:
            SKSE::log::info("OMilkEconomy: detected Skyrim VR");
            break;
        case REL::Module::Runtime::SE:
            SKSE::log::info("OMilkEconomy: detected legacy Skyrim SE");
            break;
        default:
            SKSE::log::warn("OMilkEconomy: unknown Skyrim runtime");
            break;
        }
    }
}

SKSE_PLUGIN_LOAD(const SKSE::LoadInterface* a_skse)
{
    SKSE::Init(a_skse);

    logRuntime();

    OME::Config::Load();

    const auto& settings = OME::Config::Get();
    if (const auto data = OME::Config::DataDirectory(); data && std::filesystem::exists(*data / "locale.ini")) {
        OME::Locale::Load(*data / "locale.ini", settings.general.language);
    } else if (const auto directory = OME::Config::Directory(); directory) {
        OME::Locale::Load(*directory / "locale.ini", settings.general.language);
    } else {
        OME::Locale::Load("locale.ini", settings.general.language);
    }

    SKSE::log::info("OME: {}", OME::Locale::Get("config.loaded"));
    SKSE::log::info("OME: language={} fluids={} pages={}",
        settings.general.language,
        settings.economy.fluids.size(),
        settings.general.pageOrder.size());

    OME::Guards::RunAtLoad();
    OME::State::Register();
    // One SKSE listener dispatches to Guards, Notifications, Events, State and
    // Driver. SKSE silently ignores a second RegisterListener("SKSE", ...) from
    // the same plugin, so per-module registration lost every listener but the
    // first.
    OME::Lifecycle::Register();

    SKSE::log::info("OME: engine ready (base capacity {:.0f} u, +{:.0f} u per L produced)",
        OME::Engine::CapacityUnits(0.0),
        OME::Engine::CapacityUnits(static_cast<double>(settings.production.unitsPerLiter)) -
            OME::Engine::CapacityUnits(0.0));

    if (const auto* papyrus = SKSE::GetPapyrusInterface(); papyrus) {
        papyrus->Register(OME::Papyrus::Register);
    } else {
        SKSE::log::warn("OME: Papyrus interface unavailable; native bridge not registered");
    }

    OME::OStim::Register();

    return true;
}
