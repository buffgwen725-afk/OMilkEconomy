#pragma once

// Minimal settings surface used by the ported Live Portraits outfit capture.
// The original Settings.h also carries menu/lighting/pose state; static OME
// portraits only need the render-capture switches, so the rest is trimmed.

#include <cstdint>
#include <string>
#include <vector>

namespace OME
{
    struct CaptureSettings
    {
        // Leave out gear worn as armour (quivers, bags, sheaths, shields).
        bool hideGear{ true };
        // Read Fitting Room / runtime dye materials from the live biped.
        bool fittingRoomDyes{ true };
        // Read RaceMenu / NiOverride makeup and tattoo overlays.
        bool raceMenuOverlays{ true };
        // NPCs: use the pre-built FaceGen head the game draws.
        bool useFaceGenHeads{ true };
        bool verboseLog{ false };
        // 0 = file-path textures only (no GPU readback). Live texture
        // readback needs the render-thread hook and is not used for static
        // portraits.
        int liveTextureCapture{ 0 };
        std::uint32_t liveTextureMaxSize{ 1024 };
        // Physics collision proxies that are never drawn in game.
        std::vector<std::string> hiddenShapeKeywords{ "virtual" };
        std::vector<std::string> gearKeywords{
            "quiver", "backpack", "satchel", "pouch", "sheath",
            "scabbard", "weapon", "sword", "dagger", "shield", "lantern",
            "torch", "staff", "_bag", "bag_"
        };

        static const CaptureSettings& Get();
    };
}
