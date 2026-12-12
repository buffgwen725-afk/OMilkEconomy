// SPDX-License-Identifier: GPL-3.0-or-later
// Vanilla-skill compatibility layer.
//
// Skill values live on the same 18 ActorValues in vanilla and every major
// perk overhaul. The row gates only need the effective skill level, so this
// layer does not walk perk trees on the hot path. Speech requirements use the
// cached vanilla skill value.

#include "OME/VanillaSkills.h"

#include "OME/Bloodline.h"

#include <RE/A/Actor.h>
#include <RE/L/LoadingMenu.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/U/UI.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace
{
    constexpr std::size_t kSkillCount = 18;

    constexpr std::array<RE::ActorValue, kSkillCount> kActorValues{ {
        RE::ActorValue::kOneHanded,
        RE::ActorValue::kTwoHanded,
        RE::ActorValue::kArchery,
        RE::ActorValue::kBlock,
        RE::ActorValue::kSmithing,
        RE::ActorValue::kHeavyArmor,
        RE::ActorValue::kLightArmor,
        RE::ActorValue::kPickpocket,
        RE::ActorValue::kLockpicking,
        RE::ActorValue::kSneak,
        RE::ActorValue::kAlchemy,
        RE::ActorValue::kSpeech,
        RE::ActorValue::kAlteration,
        RE::ActorValue::kConjuration,
        RE::ActorValue::kDestruction,
        RE::ActorValue::kIllusion,
        RE::ActorValue::kRestoration,
        RE::ActorValue::kEnchanting,
    } };

    constexpr std::array<const char*, kSkillCount> kNames{ {
        "One-Handed", "Two-Handed", "Archery", "Block", "Smithing",
        "Heavy Armor", "Light Armor", "Pickpocket", "Lockpicking", "Sneak",
        "Alchemy", "Speech", "Alteration", "Conjuration", "Destruction",
        "Illusion", "Restoration", "Enchanting"
    } };

    std::array<std::atomic<int>, kSkillCount> g_values;
    std::array<int, kSkillCount>              g_appliedBuffs{};
    std::chrono::steady_clock::time_point     g_lastRefresh{};
    std::atomic<std::int64_t>                 g_readBlockedUntilMs{ 0 };
    std::uint8_t  g_lastBuffPath{ 0xFF };
    std::uint64_t g_lastFemaleRanks{ ~0ull };
    std::uint64_t g_lastMaleRanks{ ~0ull };
    bool          g_buffsCurrent{ false };

    std::int64_t NowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    [[nodiscard]] std::size_t Index(OME::VanillaSkills::Skill a_skill)
    {
        return static_cast<std::size_t>(a_skill);
    }

    // During kPostLoadGame the player ref can already report a parent cell and
    // a loaded 3D while its ActorValueOwner vtable is still null; the first
    // GetBaseActorValue then jumps through [rax+0x18] with rax == 0. Reading
    // the owner's vtable pointer is layout-safe and catches that window.
    bool ValuesReady(RE::Actor* a_actor)
    {
        auto* owner = a_actor ? a_actor->AsActorValueOwner() : nullptr;
        return owner &&
               *reinterpret_cast<void* const*>(owner) != nullptr;
    }

    // The vtable can look valid and still be replaced a few instructions
    // later while the engine is restoring the player. isLoading/currentProcess
    // only settle once the load has placed the actor for real.
    bool PlayerValuesReady(RE::PlayerCharacter* a_player)
    {
        if (!a_player) {
            return false;
        }
        // During the load the singleton can point at a half-constructed
        // object whose primary vtable is still null while field reads (parent
        // cell, 3D) already look valid. Any virtual call - including a write -
        // would jump through that null vtable.
        if (*reinterpret_cast<void* const*>(a_player) == nullptr) {
            return false;
        }
        if (!a_player->GetParentCell() || !a_player->Is3DLoaded()) {
            return false;
        }
        // kPostLoadGame is sent while the load screen is still up and the
        // engine is rebuilding the player; its AV owner can be torn down
        // between our readiness check and the read.
        if (auto* ui = RE::UI::GetSingleton();
            ui && ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
            return false;
        }
        if (!REL::Module::IsVR() &&
            a_player->GetPlayerRuntimeData().playerFlags.isLoading) {
            return false;
        }
        if (!a_player->GetActorRuntimeData().currentProcess) {
            return false;
        }
        return ValuesReady(a_player);
    }

    void RefreshSkill(RE::Actor* a_actor, OME::VanillaSkills::Skill a_skill)
    {
        const auto index = Index(a_skill);
        const auto value = kActorValues[index];

        auto* owner = a_actor->AsActorValueOwner();
        if (!owner) {
            return;
        }
        auto baseValue = owner->GetBaseActorValue(value);
        if (baseValue <= 0.0f) {
            baseValue = owner->GetActorValue(value);
        }
        g_values[index].store(
            (std::clamp)(static_cast<int>(std::lround(baseValue)), 0, 100),
            std::memory_order_release);
    }
}

namespace OME::VanillaSkills
{
    const char* Name(Skill a_skill)
    {
        const auto index = Index(a_skill);
        return index < kNames.size() ? kNames[index] : "Unknown";
    }

    int ActorValue(Skill a_skill)
    {
        const auto index = Index(a_skill);
        return index < kActorValues.size() ?
                   static_cast<int>(kActorValues[index]) :
                   -1;
    }

    Skill FromActorValue(int a_actorValue)
    {
        for (std::size_t i = 0; i < kActorValues.size(); ++i) {
            if (static_cast<int>(kActorValues[i]) == a_actorValue) {
                return static_cast<Skill>(i);
            }
        }
        return Skill::OneHanded;
    }

    void Reset()
    {
        for (auto& value : g_values) {
            value.store(-1, std::memory_order_release);
        }
        g_appliedBuffs.fill(0);
        g_lastRefresh = {};
        g_lastBuffPath = 0xFF;
        g_lastFemaleRanks = ~0ull;
        g_lastMaleRanks = ~0ull;
        g_buffsCurrent = false;
    }

    void BeginLoadWindow()
    {
        // Short barrier for the engine's player rebuild; the ActorValueOwner
        // pointer check below is the real guard.
        g_readBlockedUntilMs.store(NowMs() + 500, std::memory_order_release);
        Reset();
    }

    bool Refresh()
    {
        if (NowMs() < g_readBlockedUntilMs.load(std::memory_order_acquire)) {
            return false;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        // The Magelight page can fire DOM-ready while a save is still loading.
        // At that point PlayerCharacter exists but its cell/actor-value owner
        // is not safe to query yet.
        if (!PlayerValuesReady(player)) {
            Reset();
            return false;
        }

        // MCM/Magelight can call this every frame. Reading 18 ActorValues is
        // cheaper than walking perk trees, but still throttle the rebuild.
        const auto now = std::chrono::steady_clock::now();
        if (g_lastRefresh.time_since_epoch().count() != 0 &&
            now - g_lastRefresh < std::chrono::seconds(1)) {
            return true;
        }
        g_lastRefresh = now;

        for (int i = 0; i < static_cast<int>(kSkillCount); ++i) {
            RefreshSkill(player, static_cast<Skill>(i));
        }
        return true;
    }

    int PlayerSkill(Skill a_skill)
    {
        const auto index = Index(a_skill);
        return index < kSkillCount ?
                   g_values[index].load(std::memory_order_acquire) :
                   -1;
    }

    int EffectiveSkill(Skill a_skill)
    {
        return PlayerSkill(a_skill);
    }

    bool MeetsRequirement(Skill a_skill, int a_level)
    {
        if (a_level <= 0) {
            return true;
        }
        const int skill = EffectiveSkill(a_skill);
        return skill >= 0 && skill >= a_level;
    }

    std::array<int, kSkillCount> DesiredBuffs(std::uint8_t a_path,
        std::uint64_t a_femaleRanks, std::uint64_t a_maleRanks)
    {
        std::array<int, kSkillCount> desired{};
        const auto add = [&desired](Skill a_skill, int a_amount) {
            desired[Index(a_skill)] += a_amount;
        };

        for (const auto& node : Bloodline::Nodes()) {
            if (static_cast<std::uint8_t>(node.kind) != a_path ||
                node.skillActorValue < 0) {
                continue;
            }
            const auto ranks = node.sex == Bloodline::NodeSex::Male ?
                                   a_maleRanks :
                                   a_femaleRanks;
            const int rank = Bloodline::RankOfNode(node, 0, ranks);
            if (rank > 0) {
                add(FromActorValue(node.skillActorValue),
                    5 + (std::min)(rank, 5) - 1);
            }
        }
        return desired;
    }

    void AdoptSavedBuffs(std::uint8_t a_path, std::uint64_t a_femaleRanks,
        std::uint64_t a_maleRanks)
    {
        g_appliedBuffs = DesiredBuffs(a_path, a_femaleRanks, a_maleRanks);
        g_lastBuffPath = a_path;
        g_lastFemaleRanks = a_femaleRanks;
        g_lastMaleRanks = a_maleRanks;
        g_buffsCurrent = true;
    }

    void SyncPlayerBuffs(std::uint8_t a_path, std::uint64_t a_femaleRanks,
        std::uint64_t a_maleRanks)
    {
        if (NowMs() < g_readBlockedUntilMs.load(std::memory_order_acquire)) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!PlayerValuesReady(player)) {
            return;
        }
        if (g_buffsCurrent && a_path == g_lastBuffPath &&
            a_femaleRanks == g_lastFemaleRanks &&
            a_maleRanks == g_lastMaleRanks) {
            return;
        }

        auto* owner = player->AsActorValueOwner();
        if (!owner) {
            return;
        }
        const auto desired = DesiredBuffs(a_path, a_femaleRanks, a_maleRanks);
        for (std::size_t i = 0; i < kSkillCount; ++i) {
            const int delta = desired[i] - g_appliedBuffs[i];
            if (delta == 0) {
                continue;
            }
            owner->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kPermanent,
                kActorValues[i], static_cast<float>(delta));
            g_appliedBuffs[i] = desired[i];
        }
        g_lastBuffPath = a_path;
        g_lastFemaleRanks = a_femaleRanks;
        g_lastMaleRanks = a_maleRanks;
        g_buffsCurrent = true;
    }

    bool BuffsCurrent(std::uint8_t a_path, std::uint64_t a_femaleRanks,
        std::uint64_t a_maleRanks)
    {
        return g_buffsCurrent && a_path == g_lastBuffPath &&
               a_femaleRanks == g_lastFemaleRanks &&
               a_maleRanks == g_lastMaleRanks;
    }
}



