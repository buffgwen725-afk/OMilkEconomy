// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace RE
{
    class Actor;
}

namespace OME::State
{
    struct ActorState;
}

namespace OME::Bloodline
{
    enum class Kind : std::uint8_t
    {
        Mortal = 0,
        Vampire = 1,
        Werewolf = 2
    };

    enum class Race : std::uint8_t
    {
        None = 0,
        Nord,
        Imperial,
        Breton,
        Redguard,
        Altmer,
        Bosmer,
        Dunmer,
        Orsimer,
        Khajiit,
        Argonian
    };

    enum class NodeSex : std::uint8_t
    {
        Female = 0,
        Male = 1
    };

    // The player sees the female (milk) tree, the male (semen) tree, or both
    // when the character is a futa. This is independent of the bloodline path.
    enum class PlayerSex : std::uint8_t
    {
        Female = 0,
        Male = 1,
        Futa = 2
    };

    // Branch index used by the UI layout. The tree is one root plus four
    // branches of five slots: two shared rows, a two-way fork and a capstone
    // that requires both fork paths.
    enum class Branch : std::uint8_t
    {
        Root = 0,
        Yield = 1,
        Quality = 2,
        Commerce = 3,
        Extraction = 4,
        // Optional single-rank dead-end branch in the centre of the tree.
        Forbidden = 9
    };

    // Non-percentage capstone abilities. Each rank adds 20 percentage points
    // of its effect; rank 5 is the guaranteed/complete version.
    enum class Passive : std::uint8_t
    {
        None = 0,
        Overflow,
        DenseChance,
        MerchantFavor,
        Extraction
    };

    // Node bits are local to one path/sex tree: slot 0 is the root, slots 1-5
    // yield, 6-10 quality, 11-15 commerce, 16-20 extraction, 21-23 the optional
    // Forbidden dead-end branch. A mask therefore never mixes paths. Rank
    // storage is 3 bits per slot for slots 0-20 (63 bits); slots 21-23 are
    // single-rank and derive rank 1 from the node mask, so they need no rank
    // bits. This is how the tree grows without a second rank word.
    using Node = std::uint32_t;
    inline constexpr Node kNone = 0;
    inline constexpr int  kSlotsPerTree = 28;
    inline constexpr int  kRankedSlots = 21;
    inline constexpr int  kRankBits = 3;
    inline constexpr std::uint64_t kRankMask = (std::uint64_t{ 1 } << 63) - 1;

    struct NodeInfo
    {
        Node        bit;
        Kind        kind;
        const char* name;
        const char* description;
        int         cost;
        Node        prerequisite;
        // Optional vanilla skill requirement. The actor-value index matches
        // RE::ActorValue (e.g. 22 = Restoration, 16 = Alchemy, 17 = Speech).
        const char* skillName{ nullptr };
        int         skillActorValue{ -1 };
        // 1-based visual row. Row 1 is the root; rows 2-3 are the shared
        // branch nodes, row 4 is the two-way fork and row 5 is the capstone.
        // Gates use 20/40/60/60/100; requiredLevel 0 = ungated.
        int         row{ 1 };
        int         requiredLevel{ 0 };
        NodeSex     sex{ NodeSex::Female };
        // Rank 1 unlocks the node; extra ranks cost one point each. The skill
        // bonus is 5 + (rank - 1) and the effect scales linearly with rank.
        int         maxRank{ 5 };
        float       productionPerRank{ 0.0f };
        float       qualityPerRank{ 0.0f };
        float       sharePerRank{ 0.0f };
        // Layout and passive data.
        std::uint8_t slot{ 0 };
        std::uint8_t branch{ 0 };  // OME::Bloodline::Branch
        Passive      passive{ Passive::None };
        float        passivePerRank{ 0.0f };
    };

    [[nodiscard]] std::span<const NodeInfo> Nodes();

    // Some tree skills also grant an innate trait when first unlocked. Returns
    // OME::Traits::kNone for nodes without a trait reward.
    [[nodiscard]] std::uint64_t TraitForNode(const NodeInfo& a_node);

    // Actor detection. Vampire uses the vanilla Vampire keyword and vampire
    // race variants; werewolf uses the beast race, the Werewolf faction and the
    // PlayerIsWerewolf global. Cached forms are resolved through TESForm.
    [[nodiscard]] bool IsVampire(RE::Actor* a_actor);
    [[nodiscard]] bool IsWerewolf(RE::Actor* a_actor);
    [[nodiscard]] Kind DetectKind(RE::Actor* a_actor);
    [[nodiscard]] Race DetectRace(RE::Actor* a_actor);
    [[nodiscard]] PlayerSex DetectSex(RE::Actor* a_actor);

    [[nodiscard]] const char* KindName(Kind a_kind);
    [[nodiscard]] const char* RaceName(Race a_race);
    [[nodiscard]] const char* SexName(PlayerSex a_sex);

    // Localized UI text. Missing locale keys fall back to the English data
    // names/descriptions, then to the key itself.
    [[nodiscard]] std::string NodeName(const NodeInfo& a_node);
    [[nodiscard]] std::string NodeEffectText(const NodeInfo& a_node, int a_rank);
    [[nodiscard]] std::string NodeDescription(const NodeInfo& a_node);
    [[nodiscard]] std::string KindLabel(Kind a_kind);
    [[nodiscard]] std::string SexLabel(PlayerSex a_sex);
    [[nodiscard]] std::string SkillLabel(std::string_view a_skillName);
    [[nodiscard]] std::string BranchLabel(Branch a_branch);
    [[nodiscard]] std::string PassiveLabel(Passive a_passive);

    // Updates the player's stored path after a vampire/werewolf change. Cheap
    // no-op when the path is unchanged.
    void SyncPlayer(RE::Actor* a_actor);

    // Milk feeds the female tree; semen feeds the male tree. Progress is
    // weighted by quality and by the Perfect ("dense") tier.
    void OnPlayerMilkExtracted(double a_liters);
    void OnPlayerSemenExtracted(double a_units);

    // Futas split their output between both trees. This inverse multiplier
    // keeps each tree's XP per day equal to a single-fluid producer when the
    // futa production multiplier is below 1 (0.5 production -> 2x XP).
    [[nodiscard]] double FutaExperienceMultiplier();

    [[nodiscard]] std::uint32_t PlayerNodes();
    [[nodiscard]] std::uint32_t PlayerMaleNodes();
    [[nodiscard]] int           PlayerPoints();
    [[nodiscard]] int           PlayerSemenPoints();
    [[nodiscard]] double        PlayerProgress();
    [[nodiscard]] double        PlayerSemenProgress();

    // Progressive point cost. earned is the lifetime count for that pool.
    [[nodiscard]] double NextMilkPointCost(int a_earned);
    [[nodiscard]] double NextSemenPointCost(int a_earned);
    // Derives the lifetime count for old saves that predate the counter.
    [[nodiscard]] int EffectiveEarned(std::uint32_t a_nodes, int a_points,
        int a_earned, NodeSex a_sex);
    // Rank stored at slot 0-15 (0 = locked). Three bits per slot.
    [[nodiscard]] int RankOf(std::uint64_t a_ranks, int a_slot);
    [[nodiscard]] int RankOfNode(const NodeInfo& a_node, Node a_mask,
        std::uint64_t a_ranks);
    // Old saves have the node mask but no rank pack; derive rank 1 per node.
    [[nodiscard]] std::uint64_t EffectiveRanks(std::uint32_t a_nodes,
        std::uint64_t a_ranks, NodeSex a_sex);

    // Legacy (six-row) saves. Old nodes/ranks are mapped to the closest node
    // in the new 16-slot tree so a dev save keeps its progress.
    struct MigratedRanks
    {
        std::uint32_t nodes{ 0 };
        std::uint64_t ranks{ 0 };
    };
    [[nodiscard]] MigratedRanks MigrateLegacy(std::uint32_t a_nodes,
        std::uint64_t a_ranks, NodeSex a_sex);

    // Unlocks a node by its index in Nodes(). The sex of the node selects the
    // point pool and the female/male mask.
    [[nodiscard]] bool UnlockById(std::uint32_t a_id);

    // Tree effects. Only nodes matching a_path are active. Female nodes use
    // bloodlineRanks; male nodes use bloodlineMaleRanks. NPC paths are 0.
    [[nodiscard]] double MilkProductionMultiplier(std::uint8_t a_path,
        std::uint64_t a_femaleRanks);
    [[nodiscard]] double SemenProductionMultiplier(std::uint8_t a_path,
        std::uint64_t a_maleRanks);
    // Internal Milk Maid / Seed level, derived from earned points and stored
    // per actor. No vanilla skills are involved.
    [[nodiscard]] int MaidLevel(const OME::State::ActorState& a_state,
        NodeSex a_sex);
    [[nodiscard]] double LevelProductionMultiplier(int a_level,
        bool a_semen = false);
    [[nodiscard]] double LevelQualityMultiplier(int a_level,
        bool a_semen = false);
    [[nodiscard]] double MilkQualityMultiplier(std::uint8_t a_path,
        std::uint64_t a_femaleRanks);
    [[nodiscard]] double SemenQualityMultiplier(std::uint8_t a_path,
        std::uint64_t a_maleRanks);
    // Added directly to the player's sale-share fraction (0.0-1.0).
    [[nodiscard]] double ShareBonus(std::uint8_t a_path,
        std::uint64_t a_femaleRanks, std::uint64_t a_maleRanks);

    // Extraction branch passive: multiplier applied to the player's drained
    // units (1.0 = no bonus).
    [[nodiscard]] double ExtractionMultiplier(std::uint8_t a_path,
        std::uint64_t a_ranks, NodeSex a_sex);

    // Capstone passives. The reduction is 0.0-1.0; dense/favor are percentage
    // points (0-100). At rank 5 they are complete: no slowdown, always dense,
    // guaranteed sale.
    [[nodiscard]] double MilkSlowdownReduction(std::uint8_t a_path,
        std::uint64_t a_femaleRanks);
    [[nodiscard]] double SemenSlowdownReduction(std::uint8_t a_path,
        std::uint64_t a_maleRanks);
    [[nodiscard]] double MilkDenseChance(std::uint8_t a_path,
        std::uint64_t a_femaleRanks);
    [[nodiscard]] double SemenDenseChance(std::uint8_t a_path,
        std::uint64_t a_maleRanks);
    [[nodiscard]] double MilkMerchantFavor(std::uint8_t a_path,
        std::uint64_t a_femaleRanks);
    [[nodiscard]] double SemenMerchantFavor(std::uint8_t a_path,
        std::uint64_t a_maleRanks);
}
