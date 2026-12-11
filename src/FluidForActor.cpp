// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/FluidForActor.h"

#include "OME/Factions.h"

#include <RE/A/Actor.h>
#include <RE/T/TESRace.h>

#include <string_view>

namespace
{
    [[nodiscard]] int raceMilkJarIndex(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0;
        }
        auto* race = a_actor->GetRace();
        if (!race) {
            return 0;
        }
        const char* id = race->GetFormEditorID();
        if (!id) {
            return 0;
        }
        const std::string_view raceID(id);
        if (raceID == "NordRace") return 1;
        if (raceID == "ImperialRace") return 2;
        if (raceID == "BretonRace") return 3;
        if (raceID == "RedguardRace") return 4;
        if (raceID == "AltmerRace") return 5;
        if (raceID == "BosmerRace") return 6;
        if (raceID == "DunmerRace") return 7;
        if (raceID == "OrsimerRace") return 8;
        if (raceID == "ArgonianRace") return 9;
        if (raceID == "KhajiitRace") return 10;
        return 0;
    }
}

namespace OME::FluidForActor
{
    int MilkJarIndex(RE::Actor* a_actor)
    {
        if (a_actor && Factions::IsFuta(a_actor)) {
            return 12;  // OME_JarFutanariMilk
        }
        return raceMilkJarIndex(a_actor);
    }

    int SemenJarIndex(RE::Actor* a_actor)
    {
        if (a_actor && Factions::IsFuta(a_actor)) {
            return 13;  // OME_JarFutanariSemen
        }
        return 11;  // OME_JarSemen
    }

    Fluid MilkFluid(RE::Actor* a_actor)
    {
        if (a_actor && Factions::IsFuta(a_actor)) {
            return Fluid::FutanariMilk;
        }
        return Fluid::Milk;
    }

    Fluid SemenFluid(RE::Actor* a_actor)
    {
        if (a_actor && Factions::IsFuta(a_actor)) {
            return Fluid::FutanariSemen;
        }
        return Fluid::Semen;
    }
}
