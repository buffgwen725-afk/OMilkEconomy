#pragma once

#include <SKSE/Events.h>
#include <RE/B/BSTEvent.h>

namespace OME::OStim
{
    class ModCallbackSink final : public RE::BSTEventSink<SKSE::ModCallbackEvent>
    {
    public:
        static ModCallbackSink* GetSingleton();
        RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* a_event,
            RE::BSTEventSource<SKSE::ModCallbackEvent>* a_source) override;
    };

    bool Register();
}
