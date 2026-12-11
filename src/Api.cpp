// SPDX-License-Identifier: GPL-3.0-or-later
// OMilkEconomy addon API — stable C exports for other SKSE plugins.
//
// Addons (armor/machine milk extraction, MME-like, or any other producer)
// resolve these with GetModuleHandleA("OMilkEconomy.dll") + GetProcAddress,
// exactly like SKSE Menu Framework's own header pattern. There is no link-time
// dependency and no header to vendor: keep this comment block as the contract.
//
//   unsigned int OME_GetApiVersion()      -> 1 (bump on breaking changes)
//   double       OME_ExtractMilk(RE::Actor* source, double units, const char* cause)
//                                          -> units actually extracted (0 = none)
//   bool         OME_IsMilkMaid(RE::Actor* actor)
//   double       OME_GetFullnessUnits(RE::Actor* actor)
//
// Papyrus addons use OMilkEconomyNative.ExtractMilk / IsMilkMaid /
// GetFullnessUnits instead (same contract, script side).
//
// Extraction contract: the ADDON owns the item, pacing and visuals.
// OMilkEconomy drains at most the source's current fullness, credits the
// extracted amount to total production (capacity growth) and publishes the
// OME_MilkExtracted event exactly once per call with the addon's cause
// string. Extraction never feeds the source: no consumption window, no
// addiction, no conversion.
//
// Thread contract: call from the main thread only (the boundary captures
// game time for the event). SKSEPlugin_Load-time calls are NOT supported.

#include "OME/Driver.h"
#include "OME/State.h"

#include <RE/A/Actor.h>

#include <format>
#include <string>

namespace
{
    [[nodiscard]] std::string actorKey(RE::Actor* a_actor)
    {
        return std::format("0x{:08X}", a_actor->GetFormID());
    }
}

extern "C"
{
    __declspec(dllexport) unsigned int OME_GetApiVersion()
    {
        return 1;
    }

    __declspec(dllexport) double OME_ExtractMilk(
        RE::Actor* a_source, double a_units, const char* a_cause)
    {
        const auto cause = a_cause ? std::string(a_cause) : std::string{};
        return OME::Driver::ExtractMilk(a_source, a_units, cause, 0);
    }

    __declspec(dllexport) bool OME_IsMilkMaid(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        const auto state = OME::State::Find(actorKey(a_actor));
        return state && state->isMilkMaid;
    }

    __declspec(dllexport) double OME_GetFullnessUnits(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return 0.0;
        }
        const auto state = OME::State::Find(actorKey(a_actor));
        return state ? state->fullnessUnits : 0.0;
    }
}
