// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Fluid.h"

#include <cstdint>
#include <optional>

namespace RE
{
    class AlchemyItem;
    class TESObjectREFR;
}

namespace OME::Items
{
    // Resolves OMilkEconomy.esp's 28 ALCH jar items (base + Dense per product,
    // generated from Hearthfire's BYOHFoodMilk) and registers the container
    // hook that publishes OME_MilkSold when the player sells jars to a vanilla
    // merchant. Call once at kDataLoaded after the data handler exists.
    bool Register();

    // True when the jar forms resolved (our ESP loaded).
    [[nodiscard]] bool IsAvailable() noexcept;

    // Local form IDs are fixed by tools/generate_items.ps1: 0x3534..0x354F.
    // Exposed for diagnostics/menu.
    [[nodiscard]] std::uint32_t FirstLocalFormID() noexcept;
    [[nodiscard]] std::uint32_t ItemCount() noexcept;

    // Jar lookup for the economy/dialogue layer. Index 0 is generic milk,
    // 1..10 race milks, 11 semen, 12/13 futanari, 14 Dense milk, 15..24 Dense
    // races, 25..27 Dense semen/futanari (the same order as the generator).
    [[nodiscard]] std::optional<int> IndexOf(const RE::AlchemyItem* a_item);
    [[nodiscard]] RE::AlchemyItem*   FormAt(int a_index);
    [[nodiscard]] Fluid              FluidAt(int a_index);
    [[nodiscard]] bool               IsExoticAt(int a_index);

    // Inventory mirrors used by the dialogue readiness factions. HasJar covers
    // all 28 OME jars; HasDenseJar covers the Dense family (indices 14..27).
    [[nodiscard]] bool HasJar(RE::Actor* a_actor);
    [[nodiscard]] bool HasDenseJar(RE::Actor* a_actor);

    // The container sink normally treats "player lost a jar to a container" as
    // a merchant sale. The dialogue/private-sale path transfers the jar itself
    // and publishes its own OME_MilkSold, so it suppresses the sink while the
    // inventory transfer happens (main thread only).
    void SuppressSaleEvents(bool a_suppress) noexcept;
}
