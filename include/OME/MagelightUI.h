// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string_view>

namespace OME::MagelightUI
{
    // Registers the OMilkEconomy page on Magelight (optional dependency).
    // Call from SKSE kDataLoaded. Returns false when Magelight is absent, too
    // old, or the local HTML page is missing.
    [[nodiscard]] bool Register();

    // Pushes the current player, bloodline, market and maid/trait state to the
    // page.
    void Refresh();

    // HUD widget view (Magelight Layer::HUD, click-through). It is created at
    // kDataLoaded when the hud page exists and the HUD widgets setting is on.
    [[nodiscard]] bool IsHudAvailable() noexcept;
    void RefreshHud();
    void SetHudVisible(bool a_visible);

    // Opens the registered page in Magelight's UI mode. Used by the Tween
    // Menu/TABHOLD quick entry; no-op when Magelight is absent.
    void Open();

    // Rebinds the panel hotkey from general.magelightHotkey (0 = disabled).
    void RebindHotkey();

    // Debug/test: evaluates JavaScript in the page and logs the result. Only
    // available while the page is registered.
    void EvalDebug(std::string_view a_script);
}
