// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::Animation
{
    // Optional drinking animation for OMilkEconomy jars. SunHelm (and its
    // Water-Borne detection patch) only animates items in its own drink lists;
    // this sink plays the same idle for our food jars before consumption.
    // Registered only when SunHelm is detected; inert otherwise.
    bool Register();

    // Fallback entry point from the consumption hook (deduplicated against
    // the equip event while the item is being consumed).
    void PlayDrink(RE::Actor* a_actor);
}
