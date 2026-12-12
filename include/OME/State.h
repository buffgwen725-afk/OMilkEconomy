// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Lifecycle.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace OME::State
{
    // Persisted per actor (P281 + P305). All *_at / *_until fields are Skyrim
    // game-time hours (RE::Calendar::GetHoursPassed) so windows can be resumed
    // after a load (P285). Transient fields (preferredFluid, threadId,
    // lastTickGameTime, isPregnant) are deliberately absent.
    struct ActorState
    {
        double fullnessUnits{ 0.0 };
        double totalProducedUnits{ 0.0 };
        // Futa/male semen reserve. It fills with time and is drained by the
        // self-milk action; totalSemenProducedUnits grows only on extraction
        // and drives permanent capacity/morph growth.
        double semenUnits{ 0.0 };
        double totalSemenProducedUnits{ 0.0 };
        double milkAddiction{ 0.0 };
        // Game-time hour of the last addiction update. Used to decay the
        // addiction lazily even for actors that were not ticked for a while.
        double lastAddictionAt{ 0.0 };
        // Game-time hour of the last milk-type dose (milk, Dense, futa milk).
        // Withdrawal starts above the configured addiction threshold when this
        // is older than the configured hours; drinking resets it immediately.
        // withdrawalNoticeAt throttles the craving notification.
        double lastMilkDoseAt{ 0.0 };
        double withdrawalNoticeAt{ 0.0 };
        // Game-time hour when a milking scene with this NPC last started.
        // Used by the light consent check (recent milking penalty).
        double lastMilkedAt{ 0.0 };
        bool   isMilkMaid{ false };
        // One-shot roll for the initial random NPC Milk Maid assignment. Kept
        // for old saves; new rolls live in the per-save MilkMaidRolls list so
        // unselected NPCs do not need a full actor state entry.
        bool   initialMilkMaidRolled{ false };
        // How isMilkMaid was set: 0 none, 1 initial random roll, 2 manual
        // conversion/debug, 3 player rule. A reroll only clears source 1.
        std::uint8_t milkMaidSource{ 0 };
        // Innate Milk Maid traits rolled on conversion (OME::Traits bits).
        // 64-bit since the addiction/body/pregnancy/social expansion.
        std::uint64_t traits{ 0 };
        // Futa Bloom applies a TNG default addon (or the resolved TRX addon)
        // once; kept in the save so a reload does not repeat the conversion.
        bool futaBloomApplied{ false };
        // Player bloodline tree. Path: 0 mortal, 1 vampire, 2 werewolf.
        // Nodes is the OME::Bloodline bitmask (16 local slots); points/progress
        // are earned from the player's extracted milk. NPCs leave these at
        // zero and use the npcMilk*/npcSemen* fields below.
        std::uint8_t  bloodlinePath{ 0 };
        // 2 = one-root/three-branch 16-slot tree. 0 = legacy six-row save.
        std::uint8_t  bloodlineVersion{ 0 };
        // Female/milk tree. Bit 0-15 = slot; 3 bits per slot = 48-bit ranks.
        std::uint32_t bloodlineNodes{ 0 };
        std::uint64_t bloodlineRanks{ 0 };
        int           bloodlinePoints{ 0 };
        double        bloodlineProgress{ 0.0 };
        int           bloodlineEarned{ 0 };
        // Male/semen tree, with its own points and progressive cost.
        std::uint32_t bloodlineMaleNodes{ 0 };
        std::uint64_t bloodlineMaleRanks{ 0 };
        int           bloodlineSemenPoints{ 0 };
        double        bloodlineSemenProgress{ 0.0 };
        int           bloodlineSemenEarned{ 0 };

        // NPC milk/seed trees (milk maids and managed producers). NPCs allocate
        // automatically when independent; managed maids wait for the player.
        std::uint8_t  npcTreePath{ 0 };
        std::uint8_t  npcTreeVersion{ 0 };
        std::uint32_t npcMilkNodes{ 0 };
        std::uint64_t npcMilkRanks{ 0 };
        int           npcMilkPoints{ 0 };
        double        npcMilkProgress{ 0.0 };
        int           npcMilkEarned{ 0 };
        std::uint32_t npcSemenNodes{ 0 };
        std::uint64_t npcSemenRanks{ 0 };
        int           npcSemenPoints{ 0 };
        double        npcSemenProgress{ 0.0 };
        int           npcSemenEarned{ 0 };
        // 1 = the permanent +5 skill modifiers for this path/nodes were
        // applied and are part of the saved actor values. Loading adopts them
        // instead of adding a second stack.
        std::uint8_t  bloodlineBuffVersion{ 0 };
        // Conversion origin from the dialogue flow. Deceived conversions make
        // recruitment easier; forced/honest ones do not.
        bool deceivedConversion{ false };
        bool forcedConversion{ false };
        bool honestConversion{ false };

        // Management (#7). Managed actors are never pruned. The location is
        // the NPC's own location (never a teleport target); followers may be
        // given a different target because their AI is not tied to one spot.
        bool         managedByPlayer{ false };
        // Management contract role: 0 none, 1 dairy, 2 quality, 3 market.
        // Only managed NPCs use it; the player leaves this at zero.
        std::uint8_t managedRole{ 0 };
        std::string  managedLocation;
        // Player's cut of the maid's NPC sales, accrued until collected.
        double       managedPendingGold{ 0.0 };
        double       managedSince{ 0.0 };
        double       managedLastCollected{ 0.0 };
        // Game-time hour until which the actor refuses another recruit roll.
        double       managedRefusedUntil{ 0.0 };

        // Optional daily milk-sale quota (liters). The bonus is paid into
        // managedPendingGold at the next day rollover when the quota is met.
        int          managedQuotaLiters{ 0 };
        double       managedQuotaSold{ 0.0 };
        int          managedQuotaDay{ 0 };

        // Contract terms: 0 standard, 1 slavery. Slavery raises the player's
        // cut but also the chance the maid refuses to hand over the money.
        std::uint8_t managedContractType{ 0 };
        // Complex contract layer: 0 none, 1 supply, 2 quality, 3 market.
        // Target/progress units depend on the kind (litres, high-tier sales,
        // or gold). The contract auto-renews at midnight and pays or penalizes
        // on completion/failure.
        std::uint8_t managedContractKind{ 0 };
        double       managedContractTarget{ 0.0 };
        double       managedContractProgress{ 0.0 };
        double       managedContractDeadline{ 0.0 };
        int          managedContractReward{ 0 };
        int          managedContractRenewals{ 0 };
        // Player-wide management skill tree. Points come from completed NPC
        // contracts; nodes/ranks are a local 32-bit mask plus 3 bits per slot.
        int          managementPoints{ 0 };
        int          managementEarned{ 0 };
        std::uint32_t managementNodes{ 0 };
        std::uint64_t managementRanks{ 0 };
        double       managedRefusalChance{ 0.0 };
        // Collection dialogue cooldown: "About my cut..." only appears while
        // there is pending gold and this game-time hour has passed. A new sale
        // clears it so the option returns when new money is earned.
        double       managedCutTalkUntil{ 0.0 };
        // Salesmanship 0-100 (grows with successful NPC sales) and morale
        // 0-100 (scold/reward). Both feed the local purchase chance.
        int          vendorSkill{ 50 };
        double       managedMorale{ 50.0 };
        // Cooldown for the scold/reward "About your work..." options.
        double       managedWorkTalkUntil{ 0.0 };

        // Consumption window: units consumed inside the current window and the
        // game-time hour when that window opened.
        double consumptionUnits{ 0.0 };
        double consumptionWindowStart{ 0.0 };

        // Vendor sale cooldowns, as game-time expiries. Milk and semen are
        // independent so a futa/male seller can trade both reserves.
        double vendorCooldownUntil{ 0.0 };
        double vendorSemenCooldownUntil{ 0.0 };

        // Last game-time hour this actor's production was advanced. Actors
        // outside the player's cell are not ticked; when they are loaded again
        // the elapsed hours are applied in one predicted catch-up step.
        double lastProductionAt{ 0.0 };
    };

    enum class WriteMode : std::uint8_t
    {
        Dirty = 0,     // default: mark dirty, write on save/exit (P286)
        Immediate      // write on every mutation (optional mode, P282)
    };

    // One entry per rolled NPC reference. The list is serialized once per save
    // and mirrored in an unordered_map cache, so the random roll does not need
    // an ActorState for NPCs that were not selected.
    struct MilkMaidRoll
    {
        std::uint32_t formID{ 0 };
        bool          selected{ false };
    };

    // Thread-safe per-save roll/rule storage.
    [[nodiscard]] bool HasMilkMaidRoll(std::uint32_t a_formID);
    [[nodiscard]] bool GetMilkMaidRoll(std::uint32_t a_formID, bool& a_selected);
    void SetMilkMaidRoll(std::uint32_t a_formID, bool a_selected);
    void ClearMilkMaidRolls();
    [[nodiscard]] std::vector<MilkMaidRoll> MilkMaidRolls();

    // Snapshot of actor keys with persisted state (management roster, debug).
    [[nodiscard]] std::vector<std::uint32_t> Actors();

    [[nodiscard]] bool IsMilkMaidRule(std::uint32_t a_formID);
    void AddMilkMaidRule(std::uint32_t a_formID);
    void RemoveMilkMaidRule(std::uint32_t a_formID);
    [[nodiscard]] std::vector<std::uint32_t> MilkMaidRules();

    // Dispatched by the single plugin-wide SKSE listener in Lifecycle.cpp:
    //   kNewGame      -> empty state under "current"
    //   kPreLoadGame  -> flush pending dirty state before switching saves
    //   kPostLoadGame -> load state for the active save
    //   kSaveGame     -> write the snapshot to <SaveName>/state.json
    //   kDeleteGame   -> log only; files are never deleted automatically
    void OnMessage(SKSE::MessagingInterface::Message* a_message);

    // Kept for API compatibility; registration is centralized in Lifecycle.cpp.
    bool Register();

    // Main thread. Loads state for the active save name. A missing or invalid
    // file leaves the compiled defaults (P284) and logs a localized warning.
    void Load();

    // Main thread. Writes state.json only when dirty (or when a_force is true).
    // Returns false when there was nothing to write or the write failed.
    bool Save(bool a_force = false);

    // Thread-safe: returns the state for a key ("0xRRBBBBBB"), creating it with
    // defaults on first access. Prefer Mutate() when a worker may touch it; a
    // reference obtained here must not outlive a Clear()/Load() on the main
    // thread.
    ActorState& GetOrCreate(const std::string& a_actorKey);
    ActorState& GetOrCreate(std::uint32_t a_actorID);

    // Thread-safe: applies a change under the lock, creates the entry if needed
    // and marks the store dirty atomically. This is the F7+ worker entry point.
    // The template avoids std::function allocation/type erasure on hot paths.
    namespace Detail
    {
        using Mutator = void (*)(ActorState&, void*);
        void MutateImpl(std::uint32_t a_actorID, Mutator a_fn, void* a_context);
    }
    [[nodiscard]] std::uint32_t ParseKey(std::string_view a_actorKey);

    template <typename Fn>
    void Mutate(std::uint32_t a_actorID, Fn&& a_fn)
    {
        using FnType = std::remove_reference_t<Fn>;
        Detail::MutateImpl(
            a_actorID,
            [](ActorState& a_state, void* a_context) {
                (*static_cast<FnType*>(a_context))(a_state);
            },
            static_cast<void*>(std::addressof(a_fn)));
    }

    template <typename Fn>
    void Mutate(const std::string& a_actorKey, Fn&& a_fn)
    {
        Mutate(ParseKey(a_actorKey), std::forward<Fn>(a_fn));
    }

    // Thread-safe: read-only lookup.
    [[nodiscard]] std::optional<ActorState> Find(const std::string& a_actorKey);
    [[nodiscard]] std::optional<ActorState> Find(std::uint32_t a_actorID);

    // Small read-only projection for the production driver, so the hot path
    // does not copy the whole ActorState just to read two fields.
    struct ProductionInfo
    {
        bool   exists{ false };
        bool   isMilkMaid{ false };
        double lastProductionAt{ 0.0 };
    };
    [[nodiscard]] ProductionInfo InspectProduction(std::uint32_t a_actorID);

    // Lightweight read-only projections for hot paths. They copy only the
    // requested fields instead of a whole ActorState (which contains strings).
    struct BloodlineInfo
    {
        bool          exists{ false };
        std::uint8_t  path{ 0 };
        std::uint32_t nodes{ 0 };
        int           points{ 0 };
        double        progress{ 0.0 };
        std::uint8_t  buffVersion{ 0 };
        std::uint32_t maleNodes{ 0 };
        std::uint64_t ranks{ 0 };
        std::uint64_t maleRanks{ 0 };
        int           semenPoints{ 0 };
        double        semenProgress{ 0.0 };
        int           earned{ 0 };
        int           semenEarned{ 0 };
    };
    [[nodiscard]] BloodlineInfo InspectBloodline(std::uint32_t a_actorID);

    // Lightweight projection for the per-NPC tree hot path and Management.
    struct NpcTreeInfo
    {
        bool          exists{ false };
        std::uint8_t  path{ 0 };
        std::uint8_t  version{ 0 };
        bool          managed{ false };
        bool          milkMaid{ false };
        std::uint32_t milkNodes{ 0 };
        std::uint64_t milkRanks{ 0 };
        int           milkPoints{ 0 };
        double        milkProgress{ 0.0 };
        int           milkEarned{ 0 };
        std::uint32_t semenNodes{ 0 };
        std::uint64_t semenRanks{ 0 };
        int           semenPoints{ 0 };
        double        semenProgress{ 0.0 };
        int           semenEarned{ 0 };
    };
    [[nodiscard]] NpcTreeInfo InspectNpcTree(std::uint32_t a_actorID);

    // Lightweight projection for the Management roster (avoids copying the
    // full ActorState, including unrelated strings/reserves).
    struct ManagementInfo
    {
        bool          exists{ false };
        bool          isMilkMaid{ false };
        bool          managed{ false };
        std::uint8_t  role{ 0 };
        std::string   managedLocation;
        std::uint64_t traits{ 0 };
        double        pendingGold{ 0.0 };
        int           quotaLiters{ 0 };
        double        quotaSold{ 0.0 };
        std::uint8_t  npcTreeVersion{ 0 };
        std::uint32_t npcMilkNodes{ 0 };
        std::uint32_t npcSemenNodes{ 0 };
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
    [[nodiscard]] ManagementInfo InspectManagement(std::uint32_t a_actorID);

    struct TraitInfo
    {
        bool          exists{ false };
        std::uint64_t traits{ 0 };
    };
    [[nodiscard]] TraitInfo InspectTraits(std::uint32_t a_actorID);

    struct ReadinessInfo
    {
        bool   exists{ false };
        bool   isMilkMaid{ false };
        double totalProducedUnits{ 0.0 };
        double fullnessUnits{ 0.0 };
        double semenUnits{ 0.0 };
        double totalSemenProducedUnits{ 0.0 };
    };
    [[nodiscard]] ReadinessInfo InspectReadiness(std::uint32_t a_actorID);

    // HUD projection: excludes strings, quotas, vendor cooldowns and the rest
    // of ActorState. Used by the iWant widget refresh path.
    struct HudInfo
    {
        bool   exists{ false };
        bool   isMilkMaid{ false };
        double totalProducedUnits{ 0.0 };
        double fullnessUnits{ 0.0 };
        double semenUnits{ 0.0 };
        double totalSemenProducedUnits{ 0.0 };
        double milkAddiction{ 0.0 };
        double consumptionUnits{ 0.0 };
        double consumptionWindowStart{ 0.0 };
    };
    [[nodiscard]] HudInfo InspectHud(std::uint32_t a_actorID);

    // Thread-safe. Marks the store dirty; in Immediate mode schedules a write
    // through SKSE::TaskInterface so it still happens on the main thread.
    void MarkDirty();

    // Active save folder ("current" until the first real save).
    void                 SetSaveName(std::string a_name);
    [[nodiscard]] std::string SaveName();

    // Per-city market saturation. Index is the OME::Market::City enum value
    // (0 = Unknown, 1..9 = holds). soldUnits is the recent sold volume in
    // litres; updatedAt is the game-time hour of the last update. The market
    // module applies the configured decay and price penalty.
    struct MarketState
    {
        double soldUnits{ 0.0 };
        double updatedAt{ 0.0 };
    };
    [[nodiscard]] MarketState InspectMarket(int a_city);
    void AddMarketSale(int a_city, double a_units, double a_now);
    void ResetMarket();

    // Absolute path of the active save's state.json (diagnostics). Empty when
    // the user directory is unavailable.
    [[nodiscard]] std::optional<std::filesystem::path> FilePath();

    // Current state schema version (persistence/migration).
    [[nodiscard]] int SchemaVersion() noexcept;

    [[nodiscard]] bool   IsDirty();
    [[nodiscard]] bool   HasState(const std::string& a_actorKey);
    [[nodiscard]] bool   HasState(std::uint32_t a_actorID);
    [[nodiscard]] std::size_t ActorCount();

    // Snapshot of tracked actor IDs, for the main-thread tick driver.
    [[nodiscard]] std::vector<std::uint32_t> ActorIDs();

    // Removes idle non-Maid states (regenerable NPC semen reserves) that are
    // not in a_keep. Called on cell load with the actors of the new cell, so
    // states from previously visited cells do not accumulate during a session.
    std::size_t PruneIdleExcept(const std::vector<std::uint32_t>& a_keep);

    // Parses a legacy "0xRRBBBBBB" key into a FormID (0 on failure).
    [[nodiscard]] std::uint32_t ParseKey(std::string_view a_actorKey);

    // Clears all actor state (used for kNewGame and P284 defaults).
    void Clear();

    [[nodiscard]] WriteMode GetWriteMode() noexcept;

    // Game-time hours; main thread only. Useful for the future production
    // logic when it fills the timestamp fields above.
    [[nodiscard]] double CurrentGameTime();
}
