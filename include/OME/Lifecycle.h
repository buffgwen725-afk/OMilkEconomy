// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <SKSE/Interfaces.h>

namespace OME::Lifecycle
{
    // SKSE allows exactly one listener per plugin per sender. Every OME module
    // that needs lifecycle messages is dispatched from this single listener.
    bool Register();

    void OnMessage(SKSE::MessagingInterface::Message* a_message);
}
