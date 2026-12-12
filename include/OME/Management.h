// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace RE
{
    class Actor;
}

namespace OME::State
{
    struct ActorState;
}

namespace OME::Management
{
    enum class Role : std::uint8_t
    {
        None = 0,
        Dairy = 1,
        Quality = 2,
        Market = 3
    };

    // Complex contract objective, layered on top of the role. Units are
    // litres for Supply, high-tier sales for Quality and gold for Market.
    enum class ContractKind : std::uint8_t
    {
        None = 0,
        Supply = 1,
        Quality = 2,
        Market = 3
    };

    enum class TreeBranch : std::uint8_t
    {
        Root = 0,
        Negotiation = 1,
        Logistics = 2,
        Reputation = 3,
        Welfare = 4,
        Patronage = 5
    };

    enum class TreeEffect : std::uint8_t
    {
        RefusalReduction,
        ShareBonus,
        QuotaBonus,
        PurchaseChance
    };

    struct TreeSkillInfo
    {
        std::uint32_t bit{ 0 };
        std::uint32_t prerequisite{ 0 };
        const char*   name{ nullptr };
        const char*   description{ nullptr };
        int           cost{ 1 };
        int           maxRank{ 3 };
        TreeEffect    effect{ TreeEffect::RefusalReduction };
        float         perRank{ 0.0f };
        std::uint8_t  slot{ 0 };
        std::uint8_t  branch{ 0 };
        // Visual row and fork lane: row 1 root, 2 shared, 3 forks, 4 capstone;
        // fork -1 = left path, +1 = right path, 0 = spine/capstone.
        std::uint8_t  row{ 1 };
        std::int8_t   fork{ 0 };
    };

    // Slots 0-19 use the 3-bit rank pack (60 bits); slots 20+ are optional
    // single-rank leaves whose rank is derived from the node mask.
    inline constexpr int kRankedTreeSlots = 20;

    [[nodiscard]] std::span<const TreeSkillInfo> TreeSkills();
    [[nodiscard]] int  ManagementPoints();
    [[nodiscard]] int  ManagementEarned();
    [[nodiscard]] int  TreeRank(std::uint32_t a_slot);
    [[nodiscard]] int  TreeRankOf(const TreeSkillInfo& a_skill,
        std::uint32_t a_nodes, std::uint64_t a_ranks);
    [[nodiscard]] std::uint32_t TreeNodes();
    [[nodiscard]] std::uint64_t TreeRanks();
    [[nodiscard]] bool UnlockTreeSkill(std::uint32_t a_id);
    [[nodiscard]] double TreeRefusalReduction();
    [[nodiscard]] double TreeShareBonus();
    [[nodiscard]] double TreeQuotaMultiplier();
    [[nodiscard]] double TreePurchaseChanceBonus();

    // Contract effects. They only apply to managed NPCs (managedByPlayer and
    // managedRole set); the player and independent maids get neutral values.
    [[nodiscard]] double RoleProductionMultiplier(
        const State::ActorState& a_state);
    [[nodiscard]] double RoleQualityMultiplier(
        const State::ActorState& a_state);
    [[nodiscard]] double RoleShareBonus(
        const State::ActorState& a_state);
    [[nodiscard]] double RoleQuotaMultiplier(
        const State::ActorState& a_state);
    [[nodiscard]] Role RoleOf(const State::ActorState& a_state);
    [[nodiscard]] std::string RoleLabel(Role a_role);
    [[nodiscard]] std::string ContractKindLabel(ContractKind a_kind);

    struct Info
    {
        bool         managed{ false };
        bool         follower{ false };
        std::string  location;
        double       pendingGold{ 0.0 };
        double       since{ 0.0 };
        double       lastCollected{ 0.0 };
        std::uint64_t traits{ 0 };
        int          quotaLiters{ 0 };
        double       quotaSold{ 0.0 };
        std::uint8_t role{ 0 };
        std::uint8_t contractType{ 0 };
        std::uint8_t contractKind{ 0 };
        double       contractTarget{ 0.0 };
        double       contractProgress{ 0.0 };
        double       contractDeadline{ 0.0 };
        int          contractReward{ 0 };
        int          contractRenewals{ 0 };
        double       refusalChance{ 0.0 };
        int          vendorSkill{ 50 };
        double       morale{ 50.0 };
    };

    struct Entry
    {
        std::uint32_t formID{ 0 };
        bool          follower{ false };
        std::string   location;
        double        pendingGold{ 0.0 };
        std::uint64_t traits{ 0 };
        int           quotaLiters{ 0 };
        double        quotaSold{ 0.0 };
        bool          managed{ true };
        std::uint8_t  role{ 0 };
        std::uint8_t  contractType{ 0 };
        std::uint8_t  contractKind{ 0 };
        double        contractTarget{ 0.0 };
        double        contractProgress{ 0.0 };
        double        contractDeadline{ 0.0 };
        int           contractReward{ 0 };
        int           contractRenewals{ 0 };
        double        refusalChance{ 0.0 };
        int           vendorSkill{ 50 };
        double        morale{ 50.0 };
    };

    enum class CollectResult : std::uint8_t
    {
        Nothing,
        Paid,
        Refused
    };

    struct CollectOutcome
    {
        CollectResult result{ CollectResult::Nothing };
        int           gold{ 0 };
    };

    // Clears pending assignment-menu state on load/new game/main menu.
    void Reset();

    [[nodiscard]] Info GetInfo(RE::Actor* a_actor);
    [[nodiscard]] std::vector<Entry> ListManaged();
    // Every known milk maid, managed or independent. Used by the Magelight
    // roster to show the player's maids and the competition's progress.
    [[nodiscard]] std::vector<Entry> ListAllMaids();

    [[nodiscard]] bool Recruit(RE::Actor* a_actor);
    // Removes Milk Maid status, maid factions and any management contract.
    // Lifetime totals, traits, bloodline/NPC trees and permanent morphs remain.
    // Returns true when the actor was a Milk Maid.
    [[nodiscard]] bool CureMilkMaid(RE::Actor* a_actor);
    // Assigns the maid to a_location. Non-followers are forced to their own
    // current location unless a_allowRelocation is set (the Magelight/MCM
    // "Post here" action uses the player's current location as the contract
    // venue; the NPC's AI route is not moved).
    [[nodiscard]] bool Assign(RE::Actor* a_actor, std::string_view a_location,
        bool a_allowRelocation = false);
    [[nodiscard]] bool AssignHere(std::uint32_t a_formID);
    [[nodiscard]] bool AssignHere(RE::Actor* a_actor);
    [[nodiscard]] int  Collect(RE::Actor* a_actor);
    // Rolls the contract's refusal chance before collecting. On refusal it
    // adds OME_PaymentRefused; the refusal dialogue resolves it with
    // OK / insist / threat / skill options.
    [[nodiscard]] CollectOutcome TryCollect(RE::Actor* a_actor);

    enum class CollectDialogueResult : std::uint8_t
    {
        Nothing = 0,
        Paid,
        Refused
    };
    // Entry point for the "About my cut..." INFO. Rolls the refusal chance,
    // pays the pending cut when she accepts, and sets the paid/refused
    // factions that drive the next dialogue step.
    [[nodiscard]] CollectDialogueResult TryCollectDialogue(RE::Actor* a_actor);
    // Starts the collection-talk cooldown. New sales clear it so the option
    // returns when new money is earned.
    void SetCutTalkCooldown(RE::Actor* a_actor, double a_now);
    bool ClearCollectPaid(RE::Actor* a_actor);
    // Scold / reward the maid at collection. Both set the work-talk cooldown.
    [[nodiscard]] bool ScoldMaid(RE::Actor* a_actor);
    [[nodiscard]] bool RewardMaid(RE::Actor* a_actor);
    // Dialogue market check: reveals the city price/demand and the NPC's
    // fluid preference on a successful Persuasion/Insight check.
    [[nodiscard]] bool AskMarketInfo(RE::Actor* a_actor);
    // Contract refusal dialogue options. Check returns true when the maid
    // hands over the money; 0 Persuasion, 1 Intimidation, 2 Deception, 3 Insight.
    [[nodiscard]] bool RefusePaymentOK(RE::Actor* a_actor);
    [[nodiscard]] bool RefusePaymentCheck(RE::Actor* a_actor, int a_skill);
    void Release(std::uint32_t a_formID);
    void Release(RE::Actor* a_actor);

    // Daily milk-sale quota. 0 = off; the UI cycles Off/5/10/20 L. The quota
    // bonus is paid into managedPendingGold when the day rolls over.
    void TickQuota(std::uint32_t a_actorID, double a_now);
    [[nodiscard]] int CycleQuota(RE::Actor* a_actor);
    // Cycles the contract type: 0 standard, 1 slavery. Slavery raises the
    // player's share but also the chance she refuses to hand over the money.
    [[nodiscard]] std::uint8_t CycleContract(std::uint32_t a_formID);
    [[nodiscard]] std::uint8_t CycleContract(RE::Actor* a_actor);
    // Cycles None -> Supply -> Quality -> Market -> None and configures a new
    // daily objective. Contract progress is fed by NPC sales.
    [[nodiscard]] ContractKind CycleContractKind(RE::Actor* a_actor);
    // Called after a successful NPC sale to advance the active contract.
    void OnSale(std::uint32_t a_actorID, double a_liters, int a_gold,
        std::uint32_t a_qualityTier);
    [[nodiscard]] double ContractShareBonus(
        const State::ActorState& a_state);
    // Cycles None -> Dairy -> Quality -> Market -> None for a managed maid.
    [[nodiscard]] Role CycleRole(RE::Actor* a_actor);

    // The NPC's own location, used to avoid changing fixed AI routes.
    [[nodiscard]] std::string LocationName(RE::Actor* a_actor);
    [[nodiscard]] bool        IsFollower(RE::Actor* a_actor);

    // Highest effective vanilla social skill (Speech/Sneak/Illusion/
    // One-Handed), or -1 when the cache is not ready.
    [[nodiscard]] int BestManagementSkill();
    // Player's cut of an NPC sale, from quality tier (0-4) and the effective
    // management skill. This is the share of the generated sale value.
    [[nodiscard]] double PlayerShareFraction(std::uint32_t a_qualityTier,
        std::uint64_t a_traits = 0, double a_treeShare = 0.0);

    // Dialogue entry point: staged recruit -> assign -> collect. Assignment
    // opens a stat-gated approach menu; every approach assigns the maid to
    // her current location (followers may use the player's location).
    void Interact(RE::Actor* a_actor);
}
