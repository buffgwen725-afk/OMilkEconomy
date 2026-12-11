// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Lifecycle.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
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
        double milkAddiction{ 0.0 };
        bool   isMilkMaid{ false };

        // Consumption window: units consumed inside the current window and the
        // game-time hour when that window opened.
        double consumptionUnits{ 0.0 };
        double consumptionWindowStart{ 0.0 };

        // OME_Womb tattoo flag + the hour it was applied (72 h fade, P305).
        bool   wombTattoo{ false };
        double wombTattooAt{ 0.0 };
        int    tattooFlags{ 0 };

        // Lactacid x3 boost and vendor sale cooldown, as game-time expiries.
        double lactacidBoostUntil{ 0.0 };
        double vendorCooldownUntil{ 0.0 };
    };

    enum class WriteMode : std::uint8_t
    {
        Dirty = 0,     // default: mark dirty, write on save/exit (P286)
        Immediate      // write on every mutation (optional mode, P282)
    };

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

    // Thread-safe: applies a change under the lock, creates the entry if needed
    // and marks the store dirty atomically. This is the F7+ worker entry point.
    void Mutate(const std::string& a_actorKey, std::function<void(ActorState&)> a_fn);

    // Thread-safe: read-only lookup.
    [[nodiscard]] std::optional<ActorState> Find(const std::string& a_actorKey);

    // Thread-safe. Marks the store dirty; in Immediate mode schedules a write
    // through SKSE::TaskInterface so it still happens on the main thread.
    void MarkDirty();

    // Active save folder ("current" until the first real save).
    void                 SetSaveName(std::string a_name);
    [[nodiscard]] std::string SaveName();

    [[nodiscard]] bool   IsDirty();
    [[nodiscard]] bool   HasState(const std::string& a_actorKey);
    [[nodiscard]] std::size_t ActorCount();

    // Snapshot of tracked actor keys, for the main-thread tick driver.
    [[nodiscard]] std::vector<std::string> Keys();

    // Clears all actor state (used for kNewGame and P284 defaults).
    void Clear();

    [[nodiscard]] WriteMode GetWriteMode() noexcept;

    // Game-time hours; main thread only. Useful for the future production
    // logic when it fills the timestamp fields above.
    [[nodiscard]] double CurrentGameTime();
}
