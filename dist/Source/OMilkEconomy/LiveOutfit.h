#pragma once

// Ported from Live Portraits 1.3.7 by TundraVII (GPL-3.0). It reads what the
// actor is actually showing in game so OME's static portraits use the same
// displayed outfit, head parts and live material tweaks.
//
// What an actor is actually *showing*, read from their live third-person 3D,
// rather than what is equipped. Transmog mods such as Fitting Room inject their
// pieces into the biped's worn pass, so the biped objects carry the transmog
// models, hidden slots are culled, and swapped hair/eyes appear as the face
// node's head-part children.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <RE/Skyrim.h>

namespace LiveOutfit {
    // Texture paths read from a live shape's material, in Bethesda texture-set
    // order. Empty entries (or paths that don't resolve to a file, e.g.
    // runtime-generated textures) keep the NIF's own texture.
    struct ShapeTextures {
        std::string nifPath;
        std::string shapeName;  // empty = every shape loaded from nifPath
        std::array<std::string, 8> paths;
    };

    // A shape that exists in a NIF but isn't drawn live (culled, invisible
    // material, or a physics collision proxy).
    struct HiddenShape {
        std::string nifPath;
        std::string shapeName;  // empty = every shape loaded from nifPath
    };

    // A loaded texture to read back from the GPU (runtime-baked looks).
    struct LiveTexture {
        std::string nifPath;
        std::string shapeName;  // empty = every shape loaded from nifPath
        std::uint32_t slot = 0; // texture-set slot (0 = diffuse)
        RE::NiPointer<RE::NiSourceTexture> texture;
        std::string texturePath;  // the texture the shape loads, to find it if the shape was renamed
    };

    // The actor's live FaceGen tint texture (skin tone, lip colour, makeup,
    // warpaint), read back from the face material. The player's tint texture
    // is composed at runtime by RaceMenu from the selected tint masks, so it
    // has no FaceTint DDS on disk and must come from the GPU.
    struct FaceTintPixels {
        std::uint32_t format = 0;    // DXGI_FORMAT
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t rowPitch = 0;
        std::uint32_t rowCount = 0;  // block rows for compressed formats
        std::vector<std::uint8_t> pixels;
    };

    // One hair shape's live colour (each hair layer carries its own).
    struct ShapeTint {
        std::string nifPath;
        std::string shapeName;  // empty = every shape loaded from nifPath
        RE::NiColor color;
    };

    // A dyed worn piece (Fitting Room): 1 = soft-light overlay (RGB-tint
    // material), 2 = multiply (hair-tint material).
    struct ShapeDye {
        std::string nifPath;
        std::string shapeName;
        int mode = 0;
        RE::NiColor color;
    };

    // A worn piece's live shine, where a runtime recolour (Fitting Room) changed
    // it from the NIF's.
    struct ShapeMaterial {
        std::string nifPath;
        std::string shapeName;
        RE::NiColor specularColor{1.0f, 1.0f, 1.0f};
        float specularStrength = 1.0f;
        float glossiness = 16.0f;
        float environmentScale = 0.0f;
        std::uint32_t flags = 0;  // 1 specular, 2 environment map
    };

    // A RaceMenu / NiOverride overlay ("[Ovl0]", "[Face SOvl2]", ...): a copy
    // of a skin shape carrying a makeup or tattoo texture. Drawn on the
    // portrait's shape with the same vertex count.
    struct ShapeOverlay {
        std::string name;
        std::uint32_t vertexCount = 0;
        bool face = false;
        std::uint32_t layer = 0;
        std::string diffuse;
        int tintMode = 0;  // 0 none, 2 RGB-tint material, 4 hair-tint (multiply)
        RE::NiColor tint{1.0f, 1.0f, 1.0f};
        float alpha = 1.0f;
    };

    struct Capture {
        std::vector<std::string> nifPaths;  // body/armour pieces first, then head parts
        std::vector<ShapeTextures> textures;
        std::vector<HiddenShape> hidden;
        std::vector<LiveTexture> liveTextures;
        // Live FaceGen tint mask (makeup, lipstick, warpaint) for heads the
        // game builds at runtime (the player, NPCs with no FaceGen NIF).
        std::optional<FaceTintPixels> faceTint;
        std::optional<RE::NiColor> skinTint;  // live FaceGen-RGB-tint material colour (body skin)
        std::optional<RE::NiColor> hairTint;  // live hair-tint material colour (a representative one)
        std::vector<ShapeTint> hairTints;     // every drawn hair shape's own live colour
        std::vector<ShapeDye> dyes;           // dyed worn pieces (when FittingRoomDyes is on)
        std::vector<ShapeOverlay> overlays;   // RaceMenu overlays (when Overlays is on)
        std::vector<ShapeMaterial> materials; // live shine of runtime-recoloured pieces
        // Shapes renamed at runtime (Fitting Room: "(id)[1]/ (id) [85%]"):
        // (NIF, live name, vertex count), to find them in the NIF.
        struct ShapeAlias {
            std::string nifPath;
            std::string liveName;
            std::uint32_t vertexCount = 0;
        };
        std::vector<ShapeAlias> aliases;
        std::size_t armourPieces = 0;
        std::size_t headParts = 0;
        std::size_t skippedHeadParts = 0;     // invisible or collision proxies
        std::vector<std::string> unresolvedHeadParts;
        // (model path, live shape name) for each drawn head part: live head
        // shapes are named after the head part, not the NIF's shape.
        std::vector<std::pair<std::string, std::string>> headPartShapes;
        // One line per drawn head part: name, model and live diffuse texture
        // (and whether that texture was usable), for diagnosing colour issues.
        std::vector<std::string> armourNotes;   // per worn piece (detailed logging)
        std::string faceGenHead;  // NPC FaceGen head used for the head parts, if any
    std::vector<std::string> headPartNotes;
    };

    // Main thread. False if the actor has no third-person biped to read.
    // What to leave out of the portrait.
    struct Filter {
        bool hideHeadgear = false;     // helmets, hoods and masks (their hidden hair is shown)
        bool hideCirclets = false;
        std::uint32_t hiddenSlots = 0;  // by a piece's first slot: bit n = slot 30 + n
        bool headsOnly = false;        // only headwear and hair pieces, no body or outfit
        bool noGear = false;           // shields and gear left out whatever HideGear says (screen saver)
    };
    bool Read(RE::Actor* actor, bool withTextures, Capture& out, const Filter& filter = {});

    // Main thread. Fingerprint of the displayed outfit built from stable
    // identities (forms, model paths, shape names, texture paths, culling), not
    // addresses, so physics and node re-attachment don't change it.
    // `parts`, when given, receives one hash per armour slot (index 0 = slot
    // 30) plus a last one for the head parts, to log what changed.
    std::uint64_t Signature(RE::Actor* actor, const Filter& filter = {}, std::vector<std::uint64_t>* parts = nullptr);

    // True for names of physics collision proxies that are never drawn in game
    // (SMP/FSMP "Virtual*" shapes), per the [Outfit] HiddenShapeKeywords list.
    bool IsCollisionProxy(std::string_view name);
}
