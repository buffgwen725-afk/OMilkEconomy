// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::MilkSelf
{
    // 0 = no whole litre available, 1 = milk bottle next, 2 = semen bottle next.
    [[nodiscard]] int NextBottle(RE::Actor* a_actor);

    // Extracts one animation pass worth of whole bottles from the next
    // available reserve. The number of bottles scales with capacity (1 + one
    // per 5 L, capped at 10) and each grants a jar. Returns 1/2 like
    // NextBottle, or 0 when nothing was extracted.
    [[nodiscard]] int ExtractBottle(RE::Actor* a_actor);
}
