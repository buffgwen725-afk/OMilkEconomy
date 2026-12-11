// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace RE
{
    class Actor;
    class TESObjectREFR;
}

namespace OME::Extraction
{
    // Clears keyword lookups and the auto-extraction timers. Call on new game,
    // load and main menu; the cached TESForm pointers are not save-specific but
    // the timers are.
    void Reset();

    // True when the actor wears armor carrying a configured milk/semen
    // extraction keyword. Custom keywords are matched by EditorID from
    // extraction.milkKeywords / extraction.semenKeywords.
    [[nodiscard]] bool IsWearingExtractor(RE::Actor* a_actor, bool a_semen);

    // True when the reference itself (machine) or — for an actor — any worn
    // armor carries the keyword.
    [[nodiscard]] bool HasExtractionKeyword(
        RE::TESObjectREFR* a_ref, bool a_semen);

    // Explicit addon entry point. Does not require the keyword; use
    // ExtractFromArmor when the caller wants the keyword gate.
    [[nodiscard]] double Extract(RE::Actor* a_source, double a_units,
        bool a_semen, const char* a_cause);

    // Drains only when the actor is wearing the matching extraction armor.
    [[nodiscard]] double ExtractFromArmor(RE::Actor* a_source, double a_units,
        bool a_semen, const char* a_cause);

    // Called after the production tick for each actor. No-op unless
    // extraction.armorAutoEnabled is on. Rate-limited per actor in game hours.
    void TickArmor(RE::Actor* a_actor, double a_now);
}
