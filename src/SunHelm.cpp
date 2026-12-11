// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/SunHelm.h"

#include "OME/Integrations.h"

#include <RE/A/Actor.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESGlobal.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <cstring>

namespace
{
    struct NeedsGlobals
    {
        RE::TESGlobal* thirst{ nullptr };
        RE::TESGlobal* hunger{ nullptr };
        RE::TESGlobal* fatigue{ nullptr };
        bool           tried{ false };
    };

    NeedsGlobals& Globals()
    {
        static NeedsGlobals globals;
        if (globals.tried) {
            return globals;
        }
        globals.tried = true;

        auto* handler = RE::TESDataHandler::GetSingleton();
        if (!handler) {
            return globals;
        }
        for (auto* global : handler->GetFormArray<RE::TESGlobal>()) {
            if (!global) {
                continue;
            }
            const char* edid = global->GetFormEditorID();
            if (!edid) {
                continue;
            }
            if (std::strcmp(edid, "_SHCurrentThirstLevel") == 0) {
                globals.thirst = global;
            } else if (std::strcmp(edid, "_SHCurrentHungerLevel") == 0) {
                globals.hunger = global;
            } else if (std::strcmp(edid, "_SHCurrentFatigueLevel") == 0) {
                globals.fatigue = global;
            }
        }
        return globals;
    }

    void Lower(RE::TESGlobal* a_global, float a_amount)
    {
        if (!a_global) {
            return;
        }
        // SunHelm stores the current need level (0 = fully rested/hydrated,
        // 100 = critical). Keep the value in range.
        a_global->value = (std::max)(0.0f, a_global->value - a_amount);
    }
}

namespace OME::SunHelm
{
    bool Available() noexcept
    {
        if (!OME::Integrations::IsActive(OME::Integrations::ID::SunHelm)) {
            return false;
        }
        const auto& globals = Globals();
        return globals.thirst != nullptr && globals.hunger != nullptr;
    }

    void ApplyJarNeeds(RE::Actor* a_actor, int a_itemIndex, int a_count) noexcept
    {
        if (!a_actor || a_count <= 0) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || a_actor != player) {
            return;  // SunHelm tracks the player's needs, not NPC buyers.
        }
        if (!Available()) {
            return;
        }

        // Milk restores more; Dense restores the most; semen restores little.
        float thirst = 0.0f;
        float hunger = 0.0f;
        if (a_itemIndex >= 0 && a_itemIndex <= 10) {  // milk / race milks
            thirst = 20.0f;
            hunger = 10.0f;
        } else if (a_itemIndex >= 14 && a_itemIndex <= 24) {  // Dense milk / races
            thirst = 40.0f;
            hunger = 20.0f;
        } else if (a_itemIndex == 26) {  // Dense futanari milk
            thirst = 40.0f;
            hunger = 20.0f;
        } else if (a_itemIndex == 12) {  // futanari milk
            thirst = 15.0f;
            hunger = 8.0f;
        } else if (a_itemIndex == 11 || a_itemIndex == 13) {  // semen / futanari semen
            thirst = 5.0f;
            hunger = 2.0f;
        } else {  // Dense semen / heavy futanari semen
            thirst = 10.0f;
            hunger = 4.0f;
        }

        const auto count = static_cast<float>(a_count);
        auto& globals = Globals();
        Lower(globals.thirst, thirst * count);
        Lower(globals.hunger, hunger * count);
        SKSE::log::info(
            "OME: SunHelm needs applied (-{:.0f} thirst, -{:.0f} hunger each; now {:.1f}/{:.1f})",
            thirst, hunger, globals.thirst->value, globals.hunger->value);
    }

    std::array<float, 4> ReadNeeds() noexcept
    {
        std::array<float, 4> out{ 0.0f, 0.0f, 0.0f, 0.0f };
        if (!Available()) {
            return out;
        }
        auto& globals = Globals();
        out[0] = globals.thirst->value;
        out[1] = globals.hunger->value;
        out[2] = globals.fatigue ? globals.fatigue->value : 0.0f;
        out[3] = 1.0f;
        return out;
    }
}
