// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <string>

namespace RE
{
    class Actor;
}

namespace OME::Portraits
{
    // Returns a data URI for the Magelight roster.
    //   1. A user-supplied image in the user SKSE\Plugins\OMilkEconomy\portraits
    //      folder, then the packaged Data\SKSE\Plugins\OMilkEconomy\portraits
    //      folder (<FormID>.png|jpg|jpeg|webp, portrait_<FormID>, lowercase).
    //   2. A previously generated image in the user
    //      SKSE\Plugins\OMilkEconomy\portraits\generated folder.
    //   3. Nothing yet; the actor is queued for a Mesh Rendering Framework
    //      render. The UI shows a neutral initial until the file is ready.
    // Returns an empty string when the actor is null or no portrait exists yet.
    [[nodiscard]] std::string DataUri(RE::Actor* a_actor);

    // Adopts/saves a finished background portrait. Call on the game thread
    // from the Magelight state task; returns true when a PNG was written.
    bool ProcessPending(std::size_t a_max = 1);

    // True when this actor is queued, rendering or waiting to be adopted.
    [[nodiscard]] bool IsPending(std::uint32_t a_formID);

    // True when at least one actor is waiting for a generated portrait.
    [[nodiscard]] bool HasPending();

    // Drops the queue without deleting generated files. Called when the page
    // closes so work never continues in the background.
    void CancelPending();

    // Drops cached file lookups and the queue (new game, load, appearance
    // refresh). Generated PNGs stay on disk.
    void Clear();
}
