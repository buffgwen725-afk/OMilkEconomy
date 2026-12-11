// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Fluid.h"

namespace RE
{
    class Actor;
}

namespace OME::FluidForActor
{
    // Jar item indices from Items.h: 0 generic milk, 1..10 race milks, 11
    // semen, 12 futanari milk, 13 futanari semen. Futa actors use the
    // futanari variants; male actors use the normal semen jar.
    [[nodiscard]] int MilkJarIndex(RE::Actor* a_actor);
    [[nodiscard]] int SemenJarIndex(RE::Actor* a_actor);

    // Dose fluid that matches the actor: Milk/FutanariMilk and
    // Semen/FutanariSemen.
    [[nodiscard]] Fluid MilkFluid(RE::Actor* a_actor);
    [[nodiscard]] Fluid SemenFluid(RE::Actor* a_actor);
}
