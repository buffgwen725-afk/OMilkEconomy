// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <RE/B/BSFixedString.h>

namespace RE
{
    class Actor;
    namespace BSScript
    {
        class IVirtualMachine;
    }
}

namespace OME::Papyrus
{
    // Minimal Papyrus bridge. OMania has no C++ exports, so Papyrus is the
    // natural read boundary for its script natives. This bridge is optional and
    // only active when OMania is the selected pregnancy source. It does not run
    // polling loops in C++; Papyrus pushes state through natives.
    [[nodiscard]] bool Register(RE::BSScript::IVirtualMachine* a_vm);

    [[nodiscard]] bool IsOManiaBridgeNeeded() noexcept;

    // Clears OStim dose dedup/cooldown cache (load/new game boundary).
    void ResetOStimDoseState();
}