// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Withdrawal.h"

#include "OME/Config.h"
#include "OME/Notifications.h"
#include "OME/State.h"
#include "OME/Traits.h"

#include <RE/A/Actor.h>
#include <RE/P/PlayerCharacter.h>

#include <algorithm>

namespace
{
    [[nodiscard]] double severityFromState(
        const OME::State::ActorState& a_state, double a_now)
    {
        const auto& cfg = OME::Config::Get().addiction;
        if (!cfg.withdrawalEnabled) {
            return 0.0;
        }
        if (cfg.withdrawalThresholdPercent <= 0) {
            return 0.0;
        }
        // A full decay to zero removes the withdrawal (and its penalties).
        if (a_state.milkAddiction <= 0.0001) {
            return 0.0;
        }
        const double addiction = a_state.milkAddiction * 100.0;
        if (addiction + 1e-6 <
            static_cast<double>(cfg.withdrawalThresholdPercent)) {
            return 0.0;
        }
        // Without a recorded dose there is no "time since last drink" to
        // measure; avoids penalizing externally seeded addiction.
        if (a_state.lastMilkDoseAt <= 0.0) {
            return 0.0;
        }
        if (a_now < a_state.lastMilkDoseAt) {
            return 0.0;  // game-time reset
        }
        if (a_now - a_state.lastMilkDoseAt < cfg.withdrawalAfterHours) {
            return 0.0;
        }

        const double span = (std::max)(1.0,
            100.0 - static_cast<double>(cfg.withdrawalThresholdPercent));
        const double ratio = (std::clamp)(
            (addiction - static_cast<double>(cfg.withdrawalThresholdPercent)) /
                span,
            0.0, 1.0);
        // Noticeable from the first withdrawal hour (20%) up to 100%.
        return (std::clamp)((20.0 + 80.0 * ratio) *
                                OME::Traits::WithdrawalSeverityMultiplier(
                                    a_state.traits),
            0.0, 100.0);
    }
}

namespace OME::Withdrawal
{
    double Percent(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0;
        }
        const auto now = OME::State::CurrentGameTime();
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (state) {
            return severityFromState(*state, now);
        }
        return 0.0;
    }

    bool IsActive(RE::Actor* a_actor)
    {
        return Percent(a_actor) > 0.0;
    }

    double SpeechPenalty(RE::Actor* a_actor)
    {
        return Percent(a_actor) / 100.0 *
               OME::Config::Get().addiction.withdrawalSpeechPenalty;
    }

    double PenaltyPercent(RE::Actor* a_actor)
    {
        return Percent(a_actor) / 100.0 *
               OME::Config::Get().addiction.withdrawalSalePenaltyPercent;
    }

    void Tick(RE::Actor* a_actor, double a_now)
    {
        if (!a_actor) {
            return;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state || severityFromState(*state, a_now) <= 0.0) {
            return;
        }
        const auto& cfg = OME::Config::Get().addiction;
        if (cfg.withdrawalNoticeHours <= 0.0) {
            return;
        }
        // Read first so a not-yet-due notice does not mark the state dirty on
        // every production tick.
        if (a_now + 1e-6 < state->withdrawalNoticeAt) {
            return;
        }

        bool due = false;
        OME::State::Mutate(a_actor->GetFormID(),
            [&](OME::State::ActorState& a_state) {
                if (severityFromState(a_state, a_now) <= 0.0) {
                    return;
                }
                a_state.withdrawalNoticeAt =
                    a_now + cfg.withdrawalNoticeHours;
                due = true;
            });
        if (due) {
            OME::Notifications::QueueLocalized(
                OME::Notifications::Level::Warning,
                "addiction.withdrawal", "", false);
        }
    }
}
