// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace RE
{
    class Actor;
}

namespace OME::VanillaSkills
{
    // The 18 vanilla skill ActorValues. The order matches the Skyrim skill
    // list; every perk overhaul keeps these ActorValues, so reading them is
    // the compatibility-safe path.
    enum class Skill : std::uint8_t
    {
        OneHanded = 0,
        TwoHanded,
        Archery,
        Block,
        Smithing,
        HeavyArmor,
        LightArmor,
        Pickpocket,
        Lockpicking,
        Sneak,
        Alchemy,
        Speech,
        Alteration,
        Conjuration,
        Destruction,
        Illusion,
        Restoration,
        Enchanting
    };

    [[nodiscard]] const char* Name(Skill a_skill);
    [[nodiscard]] int         ActorValue(Skill a_skill);
    [[nodiscard]] Skill       FromActorValue(int a_actorValue);

    // Clears the cached values and the tracked temporary buffs. Call on
    // new game/load; temporary ActorValue modifiers are not persisted.
    void Reset();

    // Opens a short read barrier for new game/load. The engine rebuilds the
    // player's ActorValueOwner after kPostLoadGame and can leave its vtable
    // null for a few frames; no ActorValue read may run inside that window.
    void BeginLoadWindow();

    // GAME THREAD ONLY. Reads the player's 18 base skill values. Returns false
    // when the player is still loading (no value was read; retry later).
    bool Refresh();

    // Cached 0-100 base skill value, or -1 when not refreshed.
    [[nodiscard]] int PlayerSkill(Skill a_skill);
    // Cached effective skill value used by requirements.
    [[nodiscard]] int EffectiveSkill(Skill a_skill);

    // Skill level satisfies the row requirement.
    [[nodiscard]] bool MeetsRequirement(Skill a_skill, int a_level);

    // Applies the permanent vanilla-skill bonuses earned from the player's
    // female and male bloodline ranks. Safe to call repeatedly; only deltas
    // are applied.
    void SyncPlayerBuffs(std::uint8_t a_path, std::uint64_t a_femaleRanks,
        std::uint64_t a_maleRanks);

    // Loading path: the permanent modifiers for this path/ranks are already
    // part of the saved actor values, so seed the applied map without adding
    // a second stack.
    void AdoptSavedBuffs(std::uint8_t a_path, std::uint64_t a_femaleRanks,
        std::uint64_t a_maleRanks);

    // True when the last applied buff set already matches path+both ranks.
    [[nodiscard]] bool BuffsCurrent(std::uint8_t a_path,
        std::uint64_t a_femaleRanks, std::uint64_t a_maleRanks);
}
