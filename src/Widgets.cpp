// SPDX-License-Identifier: GPL-3.0-or-later
//
// HUD front-end. The widget set is rendered by Magelight's click-through HUD
// view (or by the Prisma HUD view when UIHOLD is configured for Prisma).
// iWant Widgets is no longer used.

#include "OME/Widgets.h"

#include "OME/Integrations.h"
#include "OME/MagelightUI.h"

#include <SKSE/Logger.h>

namespace OME::Widgets
{
    bool Register()
    {
        const bool magelight = OME::MagelightUI::IsHudAvailable();
        SKSE::log::info(
            "OME: HUD renderer {} (Magelight HUD view)",
            magelight ? "ready" : "unavailable");
        return true;
    }

    bool IsAvailable() noexcept
    {
        return OME::MagelightUI::IsHudAvailable();
    }

    void SetEnabled(bool a_enabled)
    {
        OME::MagelightUI::SetHudVisible(a_enabled);
    }

    void UpdatePlayerStats()
    {
        OME::MagelightUI::RefreshHud();
    }

    void Refresh()
    {
        OME::MagelightUI::RefreshHud();
    }

    void Recreate()
    {
        OME::MagelightUI::RefreshHud();
    }

    void ApplyPlacement()
    {
        OME::MagelightUI::RefreshHud();
    }

    void ApplyScale()
    {
        OME::MagelightUI::RefreshHud();
    }

    void TickMenu() {}

    bool UsesHoldStyle() noexcept
    {
        return OME::Integrations::IsDetected(OME::Integrations::ID::UIHOLD);
    }
}
