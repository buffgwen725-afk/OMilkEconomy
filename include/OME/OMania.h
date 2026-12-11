// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string_view>

namespace RE
{
    class Actor;
}

namespace OME::OMania
{
    // Read-only OMania bridge. OMania.dll has no C++ API; Papyrus is its natural
    // boundary. C++ dispatches OME_OManiaPush.Push (fire-and-forget, no main-thread
    // wait). Papyrus reads OMania natives and pushes plain state back through
    // OMilkEconomyNative.PushOManiaState. C++ only consumes cached plain data.
    void Detect();                                // arm GetVersion probe (async)
    void Poll(RE::Actor* a_actor, double a_now);  // throttled fire-and-forget dispatch
    void ResetCache();                            // on new game / load

    // Called from OMilkEconomyNative.PushOManiaState (Papyrus native).
    void AcceptPush(RE::Actor* a_actor, bool a_pregnant, bool a_carrier,
        bool a_gestationForm, bool a_gestatingBaby, float a_progress,
        bool a_lactating, bool a_milkForm, double a_now);

    [[nodiscard]] bool         IsAvailable() noexcept;  // has seen a version or push
    [[nodiscard]] std::string_view Version();
    [[nodiscard]] bool         HasFreshState(RE::Actor* a_actor, double a_now);
    [[nodiscard]] bool         IsPregnant(RE::Actor* a_actor);
    [[nodiscard]] bool         IsGestatingBaby(RE::Actor* a_actor);
    [[nodiscard]] float        GetProgress(RE::Actor* a_actor);  // -1.0 when unknown
    [[nodiscard]] bool         IsLactating(RE::Actor* a_actor);
}
