// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Fluid.h"
#include "OME/Lifecycle.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include <RE/T/TESForm.h>

#include <nlohmann/json_fwd.hpp>

namespace OME::Events
{
    inline constexpr std::string_view MilkDoseEvent = "OME_MilkDose";
    inline constexpr std::string_view MilkSoldEvent = "OME_MilkSold";
    inline constexpr std::string_view MilkExtractedEvent = "OME_MilkExtracted";
    inline constexpr std::string_view ConvertedEvent = "OME_Converted";
    inline constexpr std::string_view AddictionChangedEvent = "OME_AddictionChanged";

    inline constexpr std::array<std::string_view, 5> Registry{
        MilkDoseEvent,
        MilkSoldEvent,
        MilkExtractedEvent,
        ConvertedEvent,
        AddictionChangedEvent
    };

    using Fluid = OME::Fluid;  // shared numeric contract; see include/OME/Fluid.h

    struct Envelope
    {
        RE::TESForm* actor{ nullptr };
        std::string  reason;
        std::uint32_t threadId{ 0 };
        double       gameTimestamp{ 0.0 };
    };

    struct MilkDose : Envelope
    {
        Fluid  fluid{ Fluid::Milk };
        double potency{ 1.0 };
        double units{ 0.0 };
        double addictionLevel{ 0.0 };
        double fullness{ 0.0 };
        bool   isMilkMaid{ false };
    };

    struct MilkSold : Envelope
    {
        RE::TESForm* seller{ nullptr };
        RE::TESForm* buyer{ nullptr };
        double       liters{ 0.0 };
        int          gold{ 0 };
        Fluid        fluid{ Fluid::Milk };
    };

    // Addon-facing extraction result (armor/machine style, MME-like). The
    // ADDON owns the item, pacing and visuals; OMilkEconomy owns the state:
    // fullness is drained (capped), the extracted amount is credited to total
    // production, and this event is published exactly once per call.
    struct MilkExtracted : Envelope
    {
        std::string cause;  // addon-chosen, e.g. "armor" or "machine"
        double      unitsRequested{ 0.0 };
        double      unitsExtracted{ 0.0 };
    };

    struct Converted : Envelope
    {
        std::string cause;  // "lactacid" or "consumo"
        bool        wombTattooApplied{ false };
        double      moment{ 0.0 };
    };

    struct AddictionChanged : Envelope
    {
        double      previousLevel{ 0.0 };
        double      newLevel{ 0.0 };
        double      delta{ 0.0 };
        std::string cause;  // "dosis", "consumo" or "lactacid"
        Fluid       fluid{ Fluid::Milk };
    };

    // Dispatched by the single plugin-wide SKSE listener in Lifecycle.cpp.
    void OnMessage(SKSE::MessagingInterface::Message* a_message);

    // Kept for API compatibility; registration is centralized in Lifecycle.cpp.
    bool Register();

    [[nodiscard]] bool IsRegistered(std::string_view a_eventName) noexcept;

    [[nodiscard]] nlohmann::json ToJson(const MilkDose& a_event);
    [[nodiscard]] nlohmann::json ToJson(const MilkSold& a_event);
    [[nodiscard]] nlohmann::json ToJson(const MilkExtracted& a_event);
    [[nodiscard]] nlohmann::json ToJson(const Converted& a_event);
    [[nodiscard]] nlohmann::json ToJson(const AddictionChanged& a_event);

    bool Send(const MilkDose& a_event);
    bool Send(const MilkSold& a_event);
    bool Send(const MilkExtracted& a_event);
    bool Send(const Converted& a_event);
    bool Send(const AddictionChanged& a_event);
}
