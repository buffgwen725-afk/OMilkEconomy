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
        // Triple-potency Dense variant. It never converts on its own; the
        // normal consumption window still decides conversion.
        Dense = 1,
        Lactacid = Dense,  // legacy alias kept for existing addon callers
        FutanariMilk = 2,
        FutanariSemen = 3,
        Semen = 4
    };
}
