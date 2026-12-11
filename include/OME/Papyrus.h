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
    // Minimal Papyrus bridge for the OME natives.
    [[nodiscard]] bool Register(RE::BSScript::IVirtualMachine* a_vm);

    // Clears OStim dose dedup/cooldown cache (load/new game boundary).
    void ResetOStimDoseState();
}
