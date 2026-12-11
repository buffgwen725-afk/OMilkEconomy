// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace OME::Magelight
{
    // Magelight.dll is present. This is the hard requirement for the
    // bloodline tree UI: without Magelight there is no tree page.
    [[nodiscard]] bool IsAvailable();

    // The OMilkEconomy Magelight page was created successfully. Unlock calls
    // are refused unless this is true, so a missing/broken page cannot be
    // bypassed through another UI.
    [[nodiscard]] bool IsRegistered();
}
