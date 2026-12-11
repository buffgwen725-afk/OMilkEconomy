// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Bloodline.h"
#include "OME/State.h"

#include <cstdint>

namespace RE
{
    class Actor;
}

namespace OME::NpcTree
{
    struct TreeInfo
    {
        bool          active{ false };
        std::uint32_t nodes{ 0 };
        std::uint64_t ranks{ 0 };
        int           points{ 0 };
        double        progress{ 0.0 };
        double        progressMax{ 5.0 };
        int           earned{ 0 };
    };

    struct Info
    {
        bool      exists{ false };
        std::uint8_t path{ 0 };
        bool      managed{ false };
        bool      milkMaid{ false };
        TreeInfo  female;
        TreeInfo  male;
    };

    // Read-only projection for the Magelight roster and detail panel.
    [[nodiscard]] Info Inspect(std::uint32_t a_actorID);
    [[nodiscard]] Info Inspect(RE::Actor* a_actor);

    // GAME THREAD ONLY. Initializes/repairs the NPC tree and handles a
    // bloodline path change by refunding the old tree.
    void Sync(RE::Actor* a_actor);

    // NPC progression: milk/seed production in litres, and sale gold. Both are
    // mixed into the same pool. Independent NPCs auto-spend points; managed
    // NPCs keep them for the player to allocate in the tree detail panel.
    void OnProduction(RE::Actor* a_actor, double a_milkLiters,
        double a_semenLiters);
    void OnSale(RE::Actor* a_actor, bool a_milk, double a_liters, int a_gold);

    // Managed allocation. a_id is the global index in Bloodline::Nodes().
    [[nodiscard]] bool Allocate(RE::Actor* a_actor,
        Bloodline::NodeSex a_sex, std::uint32_t a_id);
    // Spends every available point using a skill-weighted random branch choice.
    void AutoAllocate(RE::Actor* a_actor);

    // Tree effects for NPC production/quality/commerce. They return neutral
    // values when the NPC has no tree ranks or the feature set is disabled.
    // MilkProductionEffects computes production and Overflow in one pass.
    struct ProductionEffects
    {
        double production{ 1.0 };
        double slowdown{ 0.0 };
    };
    [[nodiscard]] ProductionEffects MilkProductionEffects(
        const State::ActorState& a_state);
    [[nodiscard]] double MilkProductionMultiplier(
        const State::ActorState& a_state);
    [[nodiscard]] double SemenProductionMultiplier(
        const State::ActorState& a_state);
    [[nodiscard]] double MilkQualityMultiplier(
        const State::ActorState& a_state);
    [[nodiscard]] double SemenQualityMultiplier(
        const State::ActorState& a_state);
    [[nodiscard]] double ShareBonus(const State::ActorState& a_state);

    [[nodiscard]] double MilkSlowdownReduction(
        const State::ActorState& a_state);
    [[nodiscard]] double SemenSlowdownReduction(
        const State::ActorState& a_state);
    [[nodiscard]] double MilkDenseChance(
        const State::ActorState& a_state);
    [[nodiscard]] double SemenDenseChance(
        const State::ActorState& a_state);
    [[nodiscard]] double MilkMerchantFavor(
        const State::ActorState& a_state);
    [[nodiscard]] double SemenMerchantFavor(
        const State::ActorState& a_state);

    [[nodiscard]] double NextMilkCost(const State::ActorState& a_state);
    [[nodiscard]] double NextSemenCost(const State::ActorState& a_state);
}
