// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace OME::Controller
{
    // Polls XInput and triggers the configured game actions. Called from the
    // input-event sink on the main thread; safe when no pad is connected.
    void Poll();

    // Clears the previous-button edge state on load/new game.
    void Reset();
}
