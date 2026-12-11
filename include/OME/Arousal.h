// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::Arousal
{
    // Runtime-optional OSL Aroused integration. Modifies the consumer's
    // arousal through OSLArousedNative.ModifyArousal; inert without the mod.
    // Main thread only (consumption/sale boundaries).
    void Apply(RE::Actor* a_actor, int a_itemIndex, int a_count) noexcept;

    [[nodiscard]] bool Available() noexcept;
}
