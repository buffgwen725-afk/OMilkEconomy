// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace OME::Descriptions
{
    // Optional Description Framework sync. English uses the detailed static
    // OMilkEconomy_DESC.ini (ResetDescription clears any scripted override);
    // the other languages set translated group descriptions from locale.ini.
    // Safe to call on every load and after a language change.
    void Sync();
}
