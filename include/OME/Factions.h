// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::Factions
{
    // Factions created by OMilkEconomy.esp:
    //   0x356F OME_MilkMaid (base)
    //   0x3570 OME_MilkMaidFemale
    //   0x3572 OME_MilkMaidFuta
    //   0x3577 OME_MilkMaidMale
    //   0x3573 OME_Pregnant
    //   0x3598 OME_Deceived (one-shot post-trick dialogue marker)
    //   0x35A0 OME_PaymentRefused (contract refusal dialogue marker)
    //
    // Pregnancy is represented as a temporary milk-like state: the actor gets
    // the base/variant Milk Maid tags for dialogue/VFX, but the engine keeps
    // isMilkMaid=false so capacity does not grow permanently.
    bool Register();
    void OnGameLoaded();
    // Cell-entry sync: applies rules/factions and the initial roll only to the
    // player's current cell. Off-screen NPCs sync when their cell loads.
    void OnCellLoaded();

    void SyncActor(RE::Actor* a_actor);

    // Lightweight dialogue-readiness mirror: OME_MilkReady, OME_SemenReady,
    // OME_HasJar and OME_HasDenseJar. Safe to call after a tick, extraction,
    // dose or inventory change; it does not re-run pregnancy detection or the
    // random Milk Maid roll.
    void SyncReadiness(RE::Actor* a_actor);
    // Variant for the production tick, which already resolved these flags.
    // Avoids a second FMR and worn-armor query per actor per tick.
    void SyncReadiness(RE::Actor* a_actor, bool a_isPregnant,
        bool a_isMale, bool a_isFuta);

    // Last actor activated by the player (for MCM rules).
    [[nodiscard]] RE::Actor* LastActivatedActor();

    // Player rules that force specific NPC references or bases to be Milk
    // Maids. The ids are per-save (State) and override the random roll and the
    // protected-NPC skip.
    bool AddMilkMaidRule(RE::FormID a_formID);
    bool RemoveMilkMaidRule(RE::FormID a_formID);

    // Clears random initial rolls (source 1), preserves manual maids and rules,
    // then re-rolls currently loaded actors. Returns the number of random maids
    // selected in the new pass.
    int RerollInitialMilkMaids();

    // Starts the global initial Milk Maid roll over every placed actor
    // reference, processed in small game-thread chunks so a large load order
    // does not stall. Idempotent: actors with a stored roll are skipped. The
    // final scanned/selected totals are logged when the queue drains.
    int RollInitialMilkMaids();

    // Post-conversion shock marker: adds OME_Deceived and a surprised face.
    // ClearDeceived removes both when the shocked dialogue is consumed.
    void MarkDeceived(RE::Actor* a_actor);
    void ClearDeceived(RE::Actor* a_actor);
    [[nodiscard]] bool IsDeceived(RE::Actor* a_actor);

    // Contract refusal marker: added when a managed maid refuses to hand over
    // the player's cut; the refusal dialogue topics require it.
    void SetPaymentRefused(RE::Actor* a_actor, bool a_present);
    // Mirrors the state managedByPlayer flag into OME_Managed for dialogue
    // conditions (recruit vs. manage).
    void SetManaged(RE::Actor* a_actor, bool a_managed);
    [[nodiscard]] bool IsPaymentRefused(RE::Actor* a_actor);
    // "About my cut..." availability: managed, pending gold > 0 and the
    // collection-talk cooldown expired. New sales clear the cooldown.
    void SyncCut(RE::Actor* a_actor);
    void SetCollectPaid(RE::Actor* a_actor, bool a_present);

    [[nodiscard]] bool HasMilkMaidFaction(RE::Actor* a_actor);
    [[nodiscard]] bool HasPregnancyFaction(RE::Actor* a_actor);
    [[nodiscard]] bool IsFemale(RE::Actor* a_actor);
    [[nodiscard]] bool IsMale(RE::Actor* a_actor);
    [[nodiscard]] bool IsFuta(RE::Actor* a_actor);
}
