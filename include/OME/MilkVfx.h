// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::MilkVfx
{
    // Triggers breast VFX on the milk source. Milk FX (DLL-only) is preferred
    // when loaded; Oninus Lactis NG is the fallback. The VFX is breast-only and
    // gated by the Milk Maid base faction OR the temporary Pregnant faction.
    // Male actors are skipped.
    void Trigger(RE::Actor* a_source);
    void Trigger(RE::Actor* a_source, float a_duration);
}
