// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace OME::Widgets
{
    // Registers the iWantWidgetsReset mod-event sink and logs availability.
    // Call once at kDataLoaded. Runtime-optional: without iWant Widgets.esl
    // this stays inert and the mod works normally.
    bool Register();

    // True when iWant Widgets.esl is loaded.
    [[nodiscard]] bool IsAvailable() noexcept;

    // Settings-menu control. Enabling creates the widgets when the iWant
    // handle is known (after the first iWantWidgetsReset of the session);
    // disabling destroys them immediately. Fire-and-forget VM dispatches,
    // main thread only, never the SKSE task queue.
    void SetEnabled(bool a_enabled);

    // Push the player's accumulated liters, fullness and addiction to the
    // widgets. Skips silently when unavailable/disabled/without handles.
    // Also owns relevance: with widgetsOnlyWhenMaid the widgets stay hidden
    // until the player is a Milk Maid.
    void UpdatePlayerStats();

    // Re-positions the existing widgets (settings-menu sliders). Cheap
    // setPos dispatches; scale changes need a recreate instead.
    void ApplyPlacement();

    // Live zoom for the meter/icon widgets while the scale slider is being
    // dragged (cheap setZoom dispatches). Text size is baked at creation, so
    // the menu recreates on release with SetEnabled(false/true).
    void ApplyScale();

    // Called from the settings-menu render once per frame while it is open:
    // re-applies visibility once asynchronously-created widget ids land.
    void TickMenu();

    // True when the Nordic UI style patch (style-nordic.txt, installed by the
    // FOMOD option) is active. Informational, for the settings menu.
    [[nodiscard]] bool IsNordicStyleActive() noexcept;
}
