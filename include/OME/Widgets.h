// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace OME::Widgets
{
    // Registers the HUD renderer front-end. The actual view is created by
    // MagelightUI::Register() at kDataLoaded.
    bool Register();

    // True when the Magelight HUD view is available.
    [[nodiscard]] bool IsAvailable() noexcept;

    // Settings-menu control: hides/shows the HUD view.
    void SetEnabled(bool a_enabled);

    // Pushes the current player state to the HUD (milk, semen, conversion and
    // the optional number over each icon).
    void UpdatePlayerStats();

    // Queues UpdatePlayerStats on the next SKSE task.
    void Refresh();

    // Re-applies the current state after a load.
    void Recreate();

    // Re-applies position/scale/state (settings menu sliders).
    void ApplyPlacement();
    void ApplyScale();

    // No-op: the Magelight view owns its own frame loop.
    void TickMenu();

    // True when UIHOLD is detected (The Hold look).
    [[nodiscard]] bool UsesHoldStyle() noexcept;
}
