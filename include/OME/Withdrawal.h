// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::Withdrawal
{
    // Light milk withdrawal. Severity 0-100; 0 when disabled, addiction is
    // zero/below the configured threshold, the actor never drank milk, or the
    // last milk-type dose is newer than withdrawalAfterHours. Drinking milk
    // clears it immediately; reaching 0 addiction also removes the penalties.
    [[nodiscard]] double Percent(RE::Actor* a_actor);
    [[nodiscard]] bool   IsActive(RE::Actor* a_actor);

    // Scaled penalties at the current severity.
    [[nodiscard]] double SpeechPenalty(RE::Actor* a_actor);
    [[nodiscard]] double PenaltyPercent(RE::Actor* a_actor);

    // Main thread: queues the localized craving notice when active and due.
    void Tick(RE::Actor* a_actor, double a_now);
}
