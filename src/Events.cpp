// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Events.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>

namespace
{
    std::string formIdString(RE::TESForm* a_form)
    {
        return std::format("0x{:08X}", a_form ? a_form->GetFormID() : 0);
    }

    nlohmann::json envelopeJson(const OME::Events::Envelope& a_event)
    {
        return {
            { "actor", formIdString(a_event.actor) },
            { "motivo", a_event.reason },
            { "threadId", a_event.threadId },
            { "gameTimestamp", a_event.gameTimestamp }
        };
    }

    nlohmann::json makePayload(const OME::Events::Envelope& a_event, nlohmann::json a_fields)
    {
        auto payload = envelopeJson(a_event);
        payload.update(std::move(a_fields));
        return payload;
    }

    bool sendEvent(std::string_view a_eventName, const OME::Events::Envelope& a_event, const nlohmann::json& a_payload)
    {
        auto* source = SKSE::GetModCallbackEventSource();
        if (!source) {
            SKSE::log::warn("OME: mod callback event source unavailable; {} not sent", a_eventName);
            return false;
        }

        const auto payload = a_payload.dump();
        const std::string name(a_eventName);

        SKSE::ModCallbackEvent callback{
            RE::BSFixedString(name.c_str()),
            RE::BSFixedString(payload.c_str()),
            static_cast<float>(a_event.threadId),
            a_event.actor
        };

        source->SendEvent(&callback);
        return true;
    }

    void messageHandler(SKSE::MessagingInterface::Message* a_message)
    {
        if (!a_message || a_message->type != SKSE::MessagingInterface::kDataLoaded) {
            return;
        }

        SKSE::log::info("OME: event registry ready ({} entries)", OME::Events::Registry.size());
        for (const auto name : OME::Events::Registry) {
            SKSE::log::info("  {}", std::string(name));
        }
    }
}

namespace OME::Events
{
    void OnMessage(SKSE::MessagingInterface::Message* a_message)
    {
        messageHandler(a_message);
    }

    bool Register()
    {
        // Registration is centralized in Lifecycle.cpp.
        return true;
    }

    bool IsRegistered(std::string_view a_eventName) noexcept
    {
        return std::ranges::find(Registry, a_eventName) != Registry.end();
    }

    nlohmann::json ToJson(const MilkDose& a_event)
    {
        return makePayload(a_event, {
            { "fluid", static_cast<int>(a_event.fluid) },
            { "potency", a_event.potency },
            { "units", a_event.units },
            { "addictionLevel", a_event.addictionLevel },
            { "fullness", a_event.fullness },
            { "isMilkMaid", a_event.isMilkMaid }
        });
    }

    nlohmann::json ToJson(const MilkSold& a_event)
    {
        return makePayload(a_event, {
            { "seller", formIdString(a_event.seller) },
            { "buyer", formIdString(a_event.buyer) },
            { "liters", a_event.liters },
            { "gold", a_event.gold },
            { "fluid", static_cast<int>(a_event.fluid) }
        });
    }

    nlohmann::json ToJson(const MilkExtracted& a_event)
    {
        return makePayload(a_event, {
            { "cause", a_event.cause },
            { "unitsRequested", a_event.unitsRequested },
            { "unitsExtracted", a_event.unitsExtracted }
        });
    }

    nlohmann::json ToJson(const SemenExtracted& a_event)
    {
        return makePayload(a_event, {
            { "cause", a_event.cause },
            { "unitsRequested", a_event.unitsRequested },
            { "unitsExtracted", a_event.unitsExtracted }
        });
    }

    nlohmann::json ToJson(const Converted& a_event)
    {
        return makePayload(a_event, {
            { "cause", a_event.cause },
            { "moment", a_event.moment }
        });
    }

    nlohmann::json ToJson(const AddictionChanged& a_event)
    {
        return makePayload(a_event, {
            { "previousLevel", a_event.previousLevel },
            { "newLevel", a_event.newLevel },
            { "delta", a_event.delta },
            { "cause", a_event.cause },
            { "fluid", static_cast<int>(a_event.fluid) }
        });
    }

    nlohmann::json ToJson(const MilkOffer& a_event)
    {
        return makePayload(a_event, {
            { "units", a_event.units },
            { "fluid", static_cast<int>(a_event.fluid) },
            { "compelled", a_event.compelled },
            { "autoAccepted", a_event.autoAccepted }
        });
    }

    nlohmann::json ToJson(const MilkRefused& a_event)
    {
        return makePayload(a_event, {
            { "units", a_event.units },
            { "fluid", static_cast<int>(a_event.fluid) },
            { "cause", a_event.cause }
        });
    }

    nlohmann::json ToJson(const MilkMaidAssigned& a_event)
    {
        return makePayload(a_event, {
            { "cause", a_event.cause },
            { "source", a_event.source }
        });
    }

    bool Send(const MilkDose& a_event)
    {
        return sendEvent(MilkDoseEvent, a_event, ToJson(a_event));
    }

    bool Send(const MilkSold& a_event)
    {
        return sendEvent(MilkSoldEvent, a_event, ToJson(a_event));
    }

    bool Send(const MilkExtracted& a_event)
    {
        return sendEvent(MilkExtractedEvent, a_event, ToJson(a_event));
    }

    bool Send(const SemenExtracted& a_event)
    {
        return sendEvent(SemenExtractedEvent, a_event, ToJson(a_event));
    }

    bool Send(const Converted& a_event)
    {
        return sendEvent(ConvertedEvent, a_event, ToJson(a_event));
    }

    bool Send(const AddictionChanged& a_event)
    {
        return sendEvent(AddictionChangedEvent, a_event, ToJson(a_event));
    }

    bool Send(const MilkOffer& a_event)
    {
        return sendEvent(MilkOfferEvent, a_event, ToJson(a_event));
    }

    bool Send(const MilkRefused& a_event)
    {
        return sendEvent(MilkRefusedEvent, a_event, ToJson(a_event));
    }

    bool Send(const MilkMaidAssigned& a_event)
    {
        return sendEvent(MilkMaidAssignedEvent, a_event, ToJson(a_event));
    }
}
