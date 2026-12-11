// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::Discomfort
{
    // 0..100 severity derived from the highest milk/semen fullness ratio over
    // the configured slowdown start percent. Only the player is evaluated.
    // The ability itself is added/removed by the OME_AnimationControl Papyrus
    // tick so no Actor::AddSpell/ModActorValue call happens on a VM/job thread.
    [[nodiscard]] double Percent(RE::Actor* a_actor);
}
