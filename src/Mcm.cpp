// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Mcm.h"

#include <RE/T/TESDataHandler.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESQuest.h>
#include <SKSE/Logger.h>

#include <string_view>

namespace
{
    [[nodiscard]] bool hasLoadedMod(std::string_view a_name)
    {
        auto* handler = RE::TESDataHandler::GetSingleton();
        if (!handler) {
            return false;
        }
        return handler->LookupLoadedModByName(a_name) != nullptr ||
               handler->LookupLoadedLightModByName(a_name) != nullptr;
    }

    [[nodiscard]] bool hasSettingsFramework()
    {
        // MCM Helper provides the MCM_ConfigBase script; UIHOLD - Mod
        // settings ships the same public scripts in place of SkyUI/MCM Helper.
        return hasLoadedMod("MCMHelper.esp") ||
               hasLoadedMod("UIHOLD - Mod settings.esp");
    }
}

namespace OME::Mcm
{
    void StartIfAvailable()
    {
        if (!hasSettingsFramework()) {
            SKSE::log::info(
                "OME: MCM Helper/UIHOLD Mod settings not installed; "
                "SMF menu only");
            return;
        }

        auto* quest = RE::TESForm::LookupByEditorID<RE::TESQuest>(
            "OME_MCMQuest");
        if (!quest) {
            SKSE::log::warn("OME: MCM settings quest OME_MCMQuest not found");
            return;
        }
        if (quest->IsRunning()) {
            return;
        }
        if (!quest->Start()) {
            SKSE::log::warn("OME: could not start MCM settings quest");
            return;
        }
        SKSE::log::info(
            "OME: started MCM Helper/UIHOLD settings quest (OME_MCMQuest)");
    }
}
