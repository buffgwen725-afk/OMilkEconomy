// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace OME
{
    // Stable numeric contract from bitácora 8.116/P333. Kept in its own header
    // so the pure engine and the RE-aware event/boundary layers share one type
    // without dragging CommonLibSSE types into the formulas.
    enum class Fluid : std::uint8_t
    {
        Milk = 0,
        Lactacid = 1,
        FutanariMilk = 2,
        FutanariSemen = 3,
        Semen = 4
    };
}
