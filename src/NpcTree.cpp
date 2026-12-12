// SPDX-License-Identifier: GPL-3.0-or-later
// Per-NPC bloodline trees. Independent maids spend points automatically using
// a role-weighted random choice; managed maids keep their points so the player
// can allocate them from the Management detail panel.

#include "OME/NpcTree.h"

#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Features.h"
#include "OME/Management.h"
#include "OME/State.h"
#include "OME/Traits.h"

#include <RE/A/Actor.h>
#include <RE/P/PlayerCharacter.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <random>

namespace
{
    constexpr std::array<int, 28> kSlotCost{ {
        1, 1, 2, 2, 2, 3, 1, 2, 2, 2, 3, 1, 2, 2, 2, 3,
        1, 2, 2, 2, 3, 2, 2, 3, 3, 3, 3, 3
    } };

    struct TreeRefs
    {
        std::uint32_t* nodes;
        std::uint64_t* ranks;
        int*           points;
        double*        progress;
        int*           earned;
    };

    [[nodiscard]] TreeRefs refs(OME::State::ActorState& a_state,
        OME::Bloodline::NodeSex a_sex)
    {
        if (a_sex == OME::Bloodline::NodeSex::Male) {
            return { &a_state.npcSemenNodes, &a_state.npcSemenRanks,
                &a_state.npcSemenPoints, &a_state.npcSemenProgress,
                &a_state.npcSemenEarned };
        }
        return { &a_state.npcMilkNodes, &a_state.npcMilkRanks,
            &a_state.npcMilkPoints, &a_state.npcMilkProgress,
            &a_state.npcMilkEarned };
    }

    [[nodiscard]] double nextCost(double a_base, int a_earned)
    {
        const auto& cfg = OME::Config::Get().bloodline;
        const double growth = 1.0 + cfg.growthPercent / 100.0;
        const double cost = a_base * std::pow(growth,
            static_cast<double>((std::max)(0, a_earned)));
        return (std::clamp)(cost, 0.1, 1000000.0);
    }

    [[nodiscard]] double baseCost(bool a_milk)
    {
        const auto& cfg = OME::Config::Get().bloodline;
        return (a_milk ? cfg.milkBaseLiters : cfg.semenBaseLiters) *
               (std::max)(0.1, cfg.npcCostMultiplier);
    }

    [[nodiscard]] double nextCostFor(const OME::State::ActorState& a_state,
        OME::Bloodline::NodeSex a_sex, bool a_useEarned)
    {
        const bool milk = a_sex == OME::Bloodline::NodeSex::Female;
        const auto& cfg = OME::Config::Get().bloodline;
        const int earned = a_useEarned ?
                               (milk ? a_state.npcMilkEarned :
                                       a_state.npcSemenEarned) :
                               0;
        return nextCost(baseCost(milk), earned);
    }

    void refundTree(OME::State::ActorState& a_state,
        OME::Bloodline::NodeSex a_sex)
    {
        auto tree = refs(a_state, a_sex);
        if (*tree.ranks == 0 && *tree.nodes != 0) {
            *tree.ranks = OME::Bloodline::EffectiveRanks(*tree.nodes,
                *tree.ranks, a_sex);
        }
        int refund = 0;
        for (int slot = 0; slot < OME::Bloodline::kSlotsPerTree; ++slot) {
            if ((*tree.nodes & (1u << slot)) == 0) {
                continue;
            }
            const int rank = OME::Bloodline::RankOf(*tree.ranks, slot);
            refund += kSlotCost[slot] + (std::max)(0, rank - 1);
        }
        *tree.nodes = 0;
        *tree.ranks = 0;
        *tree.points = (std::min)(9999, *tree.points + refund);
    }

    void ensurePath(OME::State::ActorState& a_state, std::uint8_t a_path)
    {
        if (a_state.npcTreeVersion == 0) {
            a_state.npcTreeVersion = 1;
            a_state.npcTreePath = a_path;
            return;
        }
        if (a_state.npcTreePath == a_path) {
            return;
        }
        refundTree(a_state, OME::Bloodline::NodeSex::Female);
        refundTree(a_state, OME::Bloodline::NodeSex::Male);
        a_state.npcTreePath = a_path;
    }

    [[nodiscard]] int nodeRank(const OME::Bloodline::NodeInfo& a_node,
        std::uint32_t a_mask, std::uint64_t a_ranks)
    {
        return OME::Bloodline::RankOfNode(a_node, a_mask, a_ranks);
    }

    [[nodiscard]] bool canTake(const OME::Bloodline::NodeInfo& a_node,
        std::uint8_t a_path, OME::Bloodline::NodeSex a_sex,
        std::uint32_t a_mask, std::uint64_t a_ranks, int a_points)
    {
        if (static_cast<std::uint8_t>(a_node.kind) != a_path ||
            a_node.sex != a_sex) {
            return false;
        }
        const int rank = nodeRank(a_node, a_mask, a_ranks);
        if (rank > 0) {
            return rank < a_node.maxRank && a_points >= 1;
        }
        if (a_node.prerequisite != OME::Bloodline::kNone &&
            (a_mask & a_node.prerequisite) != a_node.prerequisite) {
            return false;
        }
        return a_points >= a_node.cost;
    }

    // Independent NPCs used to weight candidate nodes by their vanilla skill
    // values. The level-based tree has no vanilla skill gates, so use the
    // management role instead: Dairy favors Yield, Quality favors Quality and
    // Market favors Commerce. Unassigned maids grow evenly.
    [[nodiscard]] double roleWeight(RE::Actor* a_actor,
        const OME::State::ActorState& a_state,
        const OME::Bloodline::NodeInfo& a_node)
    {
        const auto branch = static_cast<OME::Bloodline::Branch>(a_node.branch);
        const auto role = static_cast<OME::Management::Role>(
            a_state.managedRole);
        OME::Bloodline::Branch preferred = OME::Bloodline::Branch::Yield;
        if (role == OME::Management::Role::Dairy) {
            preferred = OME::Bloodline::Branch::Yield;
        } else if (role == OME::Management::Role::Quality) {
            preferred = OME::Bloodline::Branch::Quality;
        } else if (role == OME::Management::Role::Market) {
            preferred = OME::Bloodline::Branch::Commerce;
        } else {
            // Independent maids have no contract role. Give each a stable
            // branch affinity from its FormID so the roster does not converge
            // on the same build without reading vanilla skills.
            const auto id = a_actor ? a_actor->GetFormID() : 0u;
            preferred = static_cast<OME::Bloodline::Branch>(
                1 + (id % 3));
        }
        return branch == preferred ? 1.6 : 1.0;
    }

    // Returns true when the node was unlocked/upgraded.
    [[nodiscard]] bool takeNode(RE::Actor* a_actor,
        OME::State::ActorState& a_state, OME::Bloodline::NodeSex a_sex,
        std::uint32_t a_id)
    {
        if (a_id >= OME::Bloodline::Nodes().size()) {
            return false;
        }
        const auto& node = OME::Bloodline::Nodes()[a_id];
        auto tree = refs(a_state, a_sex);
        if (!canTake(node, a_state.npcTreePath, a_sex, *tree.nodes,
                *tree.ranks, *tree.points)) {
            return false;
        }
        const int rank = nodeRank(node, *tree.nodes, *tree.ranks);
        if (rank == 0) {
            *tree.points -= node.cost;
            *tree.nodes |= node.bit;
            if (const auto trait = OME::Bloodline::TraitForNode(node)) {
                a_state.traits |= trait;
            }
        } else {
            *tree.points -= 1;
        }
        const int nextRank = rank + 1;
        if (node.slot < OME::Bloodline::kRankedSlots) {
            const int bitShift = node.slot * 3;
            *tree.ranks = (*tree.ranks &
                              ~(std::uint64_t{ 7 } << bitShift)) |
                          (static_cast<std::uint64_t>(nextRank) << bitShift);
        }
        if (nextRank >= node.maxRank) {
            a_state.traits |= OME::Traits::PassiveTraitBit(node.passive);
        }
        if (a_actor) {
            SKSE::log::debug(
                "OME npc tree: {:08X} {} node {} rank {} ({} points left)",
                a_actor->GetFormID(),
                a_sex == OME::Bloodline::NodeSex::Female ? "milk" : "seed",
                a_id, nextRank, *tree.points);
        }
        return true;
    }

    void awardProgress(OME::State::ActorState& a_state,
        OME::Bloodline::NodeSex a_sex, double a_progress)
    {
        if (a_progress <= 0.0) {
            return;
        }
        auto tree = refs(a_state, a_sex);
        const bool milk = a_sex == OME::Bloodline::NodeSex::Female;
        const auto& cfg = OME::Config::Get().bloodline;
        const double base = baseCost(milk);
        *tree.progress += a_progress;
        for (int guard = 0; guard < 1000; ++guard) {
            const double cost = nextCost(base, *tree.earned);
            if (*tree.progress < cost) {
                break;
            }
            *tree.progress -= cost;
            *tree.points = (std::min)(9999, *tree.points + 1);
            *tree.earned = (std::min)(9999, *tree.earned + 1);
        }
    }

    // Spends every point of one tree inside the caller's State::Mutate. This
    // avoids a lock/copy per point; candidates and weights are stack buffers.
    void autoAllocateLocked(RE::Actor* a_actor,
        OME::State::ActorState& a_state, OME::Bloodline::NodeSex a_sex)
    {
        constexpr std::size_t kNodeCount = 126;
        std::array<std::uint32_t, kNodeCount> candidates{};
        std::array<double, kNodeCount>       weights{};
        static thread_local std::mt19937 rng{ std::random_device{}() };

        for (int guard = 0; guard < 1000; ++guard) {
            auto tree = refs(a_state, a_sex);
            if (*tree.points <= 0) {
                break;
            }
            std::size_t count = 0;
            const auto& nodes = OME::Bloodline::Nodes();
            const auto  available = (std::min)(nodes.size(), kNodeCount);
            for (std::size_t i = 0; i < available; ++i) {
                const auto& node = nodes[i];
                if (!canTake(node, a_state.npcTreePath, a_sex,
                        *tree.nodes, *tree.ranks, *tree.points)) {
                    continue;
                }
                candidates[count] = static_cast<std::uint32_t>(i);
                weights[count] = roleWeight(a_actor, a_state, node);
                ++count;
            }
            if (count == 0) {
                break;
            }
            std::discrete_distribution<std::size_t> dist(weights.begin(),
                weights.begin() + static_cast<std::ptrdiff_t>(count));
            const auto pick = candidates[dist(rng)];
            if (!takeNode(a_actor, a_state, a_sex, pick)) {
                break;
            }
        }
    }

    [[nodiscard]] bool allowedSex(RE::Actor* a_actor,
        OME::Bloodline::NodeSex a_sex)
    {
        if (!a_actor) {
            return false;
        }
        const auto playerSex = OME::Bloodline::DetectSex(a_actor);
        const bool male = playerSex == OME::Bloodline::PlayerSex::Male;
        const bool futa = playerSex == OME::Bloodline::PlayerSex::Futa;
        if (a_sex == OME::Bloodline::NodeSex::Male) {
            return male || futa;
        }
        return !male || futa;
    }

    struct TreeEffects
    {
        double production{ 1.0 };
        double quality{ 1.0 };
        double share{ 0.0 };
        double slowdown{ 0.0 };
        double dense{ 0.0 };
        double favor{ 0.0 };
    };

    struct EffectsCacheEntry
    {
        std::uint8_t  path{ 0 };
        std::uint8_t  sex{ 0 };
        std::uint32_t nodes{ 0 };
        std::uint64_t ranks{ 0 };
        TreeEffects   effects;
        bool          valid{ false };
    };

    // Direct-mapped per-thread cache: an NPC's tree changes only when a point
    // is spent, so production, quality and commerce queries reuse one pass
    // over the 126 nodes instead of scanning them independently.
    [[nodiscard]] TreeEffects effectsFor(
        const OME::State::ActorState& a_state,
        OME::Bloodline::NodeSex a_sex)
    {
        static const TreeEffects kNeutral{};
        const auto& nodes = a_sex == OME::Bloodline::NodeSex::Male ?
                                a_state.npcSemenNodes :
                                a_state.npcMilkNodes;
        const auto& ranks = a_sex == OME::Bloodline::NodeSex::Male ?
                                a_state.npcSemenRanks :
                                a_state.npcMilkRanks;
        if (nodes == 0 && ranks == 0) {
            return kNeutral;
        }

        constexpr std::size_t kCacheSize = 64;
        static thread_local std::array<EffectsCacheEntry, kCacheSize> cache;
        const auto hash = (static_cast<std::uint64_t>(nodes) *
                               0x9E3779B97F4A7C15ull) ^
                          (ranks * 0xBF58476D1CE4E5B9ull) ^
                          (static_cast<std::uint64_t>(a_state.npcTreePath) *
                              0x94D049BB133111EBull) ^
                          (static_cast<std::uint64_t>(a_sex) *
                              0x85EBCA77C2B2AE63ull);
        auto& entry = cache[hash % kCacheSize];
        if (entry.valid && entry.path == a_state.npcTreePath &&
            entry.sex == static_cast<std::uint8_t>(a_sex) &&
            entry.nodes == nodes && entry.ranks == ranks) {
            return entry.effects;
        }

        TreeEffects effects;
        for (const auto& node : OME::Bloodline::Nodes()) {
            if (static_cast<std::uint8_t>(node.kind) !=
                    a_state.npcTreePath ||
                node.sex != a_sex) {
                continue;
            }
            const int rank = nodeRank(node, nodes, ranks);
            if (rank <= 0) {
                continue;
            }
            effects.production += node.productionPerRank * rank;
            effects.quality += node.qualityPerRank * rank;
            effects.share += node.sharePerRank * rank;
            switch (node.passive) {
            case OME::Bloodline::Passive::Overflow:
                effects.slowdown += node.passivePerRank * rank;
                break;
            case OME::Bloodline::Passive::DenseChance:
                effects.dense += node.passivePerRank * rank;
                break;
            case OME::Bloodline::Passive::MerchantFavor:
                effects.favor += node.passivePerRank * rank;
                break;
            default:
                break;
            }
        }
        effects.production = (std::clamp)(effects.production, 0.5, 2.0);
        effects.quality = (std::clamp)(effects.quality, 0.5, 2.0);
        effects.share = (std::clamp)(effects.share, 0.0, 0.5);
        effects.slowdown = (std::clamp)(effects.slowdown, 0.0, 1.0);
        effects.dense = (std::clamp)(effects.dense, 0.0, 100.0);
        effects.favor = (std::clamp)(effects.favor, 0.0, 100.0);

        entry.path = a_state.npcTreePath;
        entry.sex = static_cast<std::uint8_t>(a_sex);
        entry.nodes = nodes;
        entry.ranks = ranks;
        entry.effects = effects;
        entry.valid = true;
        return entry.effects;
    }
}

namespace OME::NpcTree
{
    Info Inspect(std::uint32_t a_actorID)
    {
        Info info;
        const auto state = State::InspectNpcTree(a_actorID);
        if (!state.exists) {
            return info;
        }
        info.exists = true;
        info.path = state.path;
        info.managed = state.managed;
        info.milkMaid = state.milkMaid;
        const auto fill = [&state](TreeInfo& a_tree,
                                   Bloodline::NodeSex a_sex) {
            const bool milk = a_sex == Bloodline::NodeSex::Female;
            a_tree.nodes = milk ? state.milkNodes : state.semenNodes;
            a_tree.ranks = milk ? state.milkRanks : state.semenRanks;
            a_tree.points = milk ? state.milkPoints : state.semenPoints;
            a_tree.progress = milk ? state.milkProgress : state.semenProgress;
            a_tree.earned = milk ? state.milkEarned : state.semenEarned;
            a_tree.progressMax = nextCost(baseCost(milk), a_tree.earned);
            a_tree.active = a_tree.nodes != 0 || a_tree.points != 0 ||
                            a_tree.progress > 0.0 || a_tree.earned != 0;
        };
        fill(info.female, Bloodline::NodeSex::Female);
        fill(info.male, Bloodline::NodeSex::Male);
        return info;
    }

    Info Inspect(RE::Actor* a_actor)
    {
        return a_actor ? Inspect(a_actor->GetFormID()) : Info{};
    }

    void Sync(RE::Actor* a_actor)
    {
        if (!Features::SecondaryEnabled() || !a_actor ||
            a_actor == RE::PlayerCharacter::GetSingleton()) {
            return;
        }
        const auto path = static_cast<std::uint8_t>(
            Bloodline::DetectKind(a_actor));
        const auto current = State::InspectNpcTree(a_actor->GetFormID());
        if (current.exists && current.version != 0 &&
            current.path == path) {
            return;
        }
        State::Mutate(a_actor->GetFormID(),
            [path](State::ActorState& a_state) {
                ensurePath(a_state, path);
            });
    }

    void OnProduction(RE::Actor* a_actor, double a_milkLiters,
        double a_semenLiters)
    {
        if (!Features::SecondaryEnabled() || !a_actor ||
            a_actor == RE::PlayerCharacter::GetSingleton() ||
            (a_milkLiters <= 0.0 && a_semenLiters <= 0.0)) {
            return;
        }
        Sync(a_actor);
        const auto current = State::InspectNpcTree(a_actor->GetFormID());
        if (!current.exists) {
            return;
        }
        const auto path = current.path;
        const auto& cfg = Config::Get().bloodline;
        const bool futa = Bloodline::DetectSex(a_actor) == Bloodline::PlayerSex::Futa;
        const auto xpMultiplier = futa ? Bloodline::FutaExperienceMultiplier() : 1.0;
        const bool milkAllowed = a_milkLiters > 0.0 &&
                                 allowedSex(a_actor,
                                     Bloodline::NodeSex::Female);
        const bool semenAllowed = a_semenLiters > 0.0 &&
                                  allowedSex(a_actor,
                                      Bloodline::NodeSex::Male);
        State::Mutate(a_actor->GetFormID(),
            [&](State::ActorState& a_state) {
                if (!a_state.isMilkMaid && !a_state.managedByPlayer) {
                    return;
                }
                ensurePath(a_state, path);
                if (milkAllowed) {
                    awardProgress(a_state, Bloodline::NodeSex::Female,
                        a_milkLiters * xpMultiplier *
                            cfg.npcProductionProgressPerLiter);
                }
                if (semenAllowed) {
                    awardProgress(a_state, Bloodline::NodeSex::Male,
                        a_semenLiters * xpMultiplier *
                            cfg.npcProductionProgressPerLiter);
                }
            });
        const auto state = State::InspectNpcTree(a_actor->GetFormID());
        if (state.exists && !state.managed &&
            (state.milkPoints > 0 || state.semenPoints > 0)) {
            AutoAllocate(a_actor);
        }
    }

    void OnSale(RE::Actor* a_actor, bool a_milk, double a_liters, int a_gold)
    {
        if (!Features::SecondaryEnabled() || !a_actor ||
            a_actor == RE::PlayerCharacter::GetSingleton()) {
            return;
        }
        Sync(a_actor);
        const auto current = State::InspectNpcTree(a_actor->GetFormID());
        if (!current.exists) {
            return;
        }
        const auto path = current.path;
        const auto sex = a_milk ? Bloodline::NodeSex::Female :
                                  Bloodline::NodeSex::Male;
        const auto& cfg = Config::Get().bloodline;
        if (!allowedSex(a_actor, sex)) {
            return;
        }
        const auto xpMultiplier =
            Bloodline::DetectSex(a_actor) == Bloodline::PlayerSex::Futa ?
                Bloodline::FutaExperienceMultiplier() :
                1.0;
        State::Mutate(a_actor->GetFormID(),
            [&](State::ActorState& a_state) {
                if (!a_state.isMilkMaid && !a_state.managedByPlayer) {
                    return;
                }
                ensurePath(a_state, path);
                awardProgress(a_state, sex,
                    (std::max)(0.0, a_liters) * xpMultiplier *
                            cfg.npcSaleProgressPerLiter +
                        static_cast<double>((std::max)(0, a_gold)) *
                            cfg.npcSaleProgressPerGold);
            });
        const auto state = State::InspectNpcTree(a_actor->GetFormID());
        if (state.exists && !state.managed &&
            (state.milkPoints > 0 || state.semenPoints > 0)) {
            AutoAllocate(a_actor);
        }
    }

    bool Allocate(RE::Actor* a_actor, Bloodline::NodeSex a_sex,
        std::uint32_t a_id)
    {
        if (!Features::SecondaryEnabled() || !a_actor ||
            a_actor == RE::PlayerCharacter::GetSingleton()) {
            return false;
        }
        Sync(a_actor);
        bool changed = false;
        State::Mutate(a_actor->GetFormID(),
            [&](State::ActorState& a_state) {
                if (!a_state.managedByPlayer ||
                    !allowedSex(a_actor, a_sex)) {
                    return;
                }
                changed = takeNode(a_actor, a_state, a_sex, a_id);
            });
        return changed;
    }

    void AutoAllocate(RE::Actor* a_actor)
    {
        if (!Features::SecondaryEnabled() || !a_actor ||
            a_actor == RE::PlayerCharacter::GetSingleton()) {
            return;
        }
        Sync(a_actor);
        const auto info = State::InspectNpcTree(a_actor->GetFormID());
        if (!info.exists || info.managed ||
            (info.milkPoints <= 0 && info.semenPoints <= 0)) {
            return;
        }
        const bool milkAllowed = info.milkPoints > 0 &&
                                 allowedSex(a_actor,
                                     Bloodline::NodeSex::Female);
        const bool semenAllowed = info.semenPoints > 0 &&
                                  allowedSex(a_actor,
                                      Bloodline::NodeSex::Male);
        if (!milkAllowed && !semenAllowed) {
            return;
        }
        State::Mutate(a_actor->GetFormID(),
            [&](State::ActorState& a_state) {
                if (a_state.managedByPlayer) {
                    return;
                }
                if (milkAllowed) {
                    autoAllocateLocked(a_actor, a_state,
                        Bloodline::NodeSex::Female);
                }
                if (semenAllowed) {
                    autoAllocateLocked(a_actor, a_state,
                        Bloodline::NodeSex::Male);
                }
            });
    }

    ProductionEffects MilkProductionEffects(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return {};
        }
        const auto& effects = effectsFor(a_state, Bloodline::NodeSex::Female);
        return { effects.production, effects.slowdown };
    }


    double MilkProductionMultiplier(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 1.0;
        }
        return effectsFor(a_state, Bloodline::NodeSex::Female).production;
    }

    double SemenProductionMultiplier(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 1.0;
        }
        return effectsFor(a_state, Bloodline::NodeSex::Male).production;
    }

    double MilkQualityMultiplier(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 1.0;
        }
        return effectsFor(a_state, Bloodline::NodeSex::Female).quality;
    }

    double SemenQualityMultiplier(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 1.0;
        }
        return effectsFor(a_state, Bloodline::NodeSex::Male).quality;
    }

    double ShareBonus(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return (std::clamp)(
            effectsFor(a_state, Bloodline::NodeSex::Female).share +
                effectsFor(a_state, Bloodline::NodeSex::Male).share,
            0.0, 0.5);
    }

    double MilkSlowdownReduction(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return effectsFor(a_state, Bloodline::NodeSex::Female).slowdown;
    }

    double SemenSlowdownReduction(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return effectsFor(a_state, Bloodline::NodeSex::Male).slowdown;
    }

    double MilkDenseChance(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return effectsFor(a_state, Bloodline::NodeSex::Female).dense;
    }

    double SemenDenseChance(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return effectsFor(a_state, Bloodline::NodeSex::Male).dense;
    }

    double MilkMerchantFavor(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return effectsFor(a_state, Bloodline::NodeSex::Female).favor;
    }

    double SemenMerchantFavor(const State::ActorState& a_state)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return effectsFor(a_state, Bloodline::NodeSex::Male).favor;
    }

    double NextMilkCost(const State::ActorState& a_state)
    {
        return nextCostFor(a_state, Bloodline::NodeSex::Female, true);
    }

    double NextSemenCost(const State::ActorState& a_state)
    {
        return nextCostFor(a_state, Bloodline::NodeSex::Male, true);
    }
}

