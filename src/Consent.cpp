// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Consent.h"

#include "OME/Arousal.h"
#include "OME/Config.h"
#include "OME/State.h"
#include "OME/Traits.h"

#include <RE/A/Actor.h>
#include <RE/B/BGSRelationship.h>
#include <RE/P/PlayerCharacter.h>

#include <algorithm>

namespace
{
    [[nodiscard]] double relationshipBonus(RE::Actor* a_player, RE::Actor* a_target)
    {
        if (!a_player || !a_target) {
            return 0.0;
        }
        auto* playerBase = a_player->GetActorBase();
        auto* targetBase = a_target->GetActorBase();
        if (!playerBase || !targetBase) {
            return 0.0;
        }
        auto* relationship = RE::BGSRelationship::GetRelationship(
            playerBase, targetBase);
        if (!relationship) {
            return 0.0;
        }

        using Level = RE::BGSRelationship::RELATIONSHIP_LEVEL;
        switch (relationship->level.get()) {
        case Level::kLover:
            return 15.0;
        case Level::kAlly:
            return 12.0;
        case Level::kConfidant:
            return 8.0;
        case Level::kFriend:
            return 5.0;
        case Level::kAcquaintance:
            return 0.0;
        case Level::kRival:
            return -10.0;
        case Level::kFoe:
            return -15.0;
        case Level::kEnemy:
            return -20.0;
        case Level::kArchnemesis:
            return -25.0;
        default:
            return 0.0;
        }
    }
}

namespace OME::Consent
{
    bool CanMilk(RE::Actor* a_target)
    {
        const auto& cfg = OME::Config::Get().dialogue;
        if (!cfg.consentEnabled || !a_target) {
            return true;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || a_target == player) {
            return true;
        }
        if (cfg.consentCombatBlock &&
            (player->IsInCombat() || a_target->IsInCombat())) {
            return false;
        }
        return true;
    }

    double ChanceModifier(RE::Actor* a_target)
    {
        const auto& cfg = OME::Config::Get().dialogue;
        if (!cfg.consentEnabled || !a_target) {
            return 0.0;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || a_target == player) {
            return 0.0;
        }

        double modifier = 0.0;
        if (cfg.consentRelationshipEnabled) {
            modifier += relationshipBonus(player, a_target);
        }

        const auto now = OME::State::CurrentGameTime();
        if (const auto state = OME::State::Find(a_target->GetFormID()); state) {
            if (state->lastMilkedAt > 0.0 && now >= state->lastMilkedAt &&
                now - state->lastMilkedAt < cfg.consentRecentMilkingHours) {
                modifier -= cfg.consentRecentMilkingPenaltyPercent;
            }
            modifier += OME::Traits::ConsentBonus(state->traits);
        }

        const float arousal = OME::Arousal::CachedArousal(a_target);
        if (arousal >= static_cast<float>(cfg.consentArousalThresholdPercent)) {
            modifier += cfg.consentArousalBonusPercent;
        }

        return (std::clamp)(modifier, -50.0, 50.0);
    }

    void OnMilkingStarted(RE::Actor* a_target)
    {
        if (!a_target) {
            return;
        }
        const auto now = OME::State::CurrentGameTime();
        OME::State::Mutate(a_target->GetFormID(),
            [now](OME::State::ActorState& a_state) {
                a_state.lastMilkedAt = now;
            });
    }
}
