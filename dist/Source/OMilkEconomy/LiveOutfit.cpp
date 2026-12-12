// Ported from Live Portraits 1.3.7 by TundraVII (GPL-3.0). The scene-graph
// capture is unchanged; only the settings surface and logging were adapted to
// OME's static portrait worker.

#include "OME/LiveOutfit.h"

#include "OME/PortraitSettings.h"

#include <RE/B/BSLightingShaderMaterialFacegen.h>
#include <RE/R/Renderer.h>
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

using Settings = OME::CaptureSettings;
using namespace std::literals;
namespace logger = SKSE::log;

namespace {
    // Biped objects 0..31 are the armour slots; 32+ are weapons, quivers etc.
    constexpr std::size_t ArmourSlotCount = 32;

    std::string Lower(std::string_view text) {
        std::string out(text);
        std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    // Global fallback: head parts by editor ID. Head parts always keep their
    // EDIDs. When two plugins define the same EDID the later one wins, matching
    // what the game would pick for an override.
    RE::BGSHeadPart* GlobalHeadPartByName(const std::string& lowerName) {
        static std::unordered_map<std::string, RE::BGSHeadPart*> byName = [] {
            std::unordered_map<std::string, RE::BGSHeadPart*> map;
            if (auto* data = RE::TESDataHandler::GetSingleton()) {
                for (RE::BGSHeadPart* part : data->GetFormArray<RE::BGSHeadPart>()) {
                    if (part && !part->formEditorID.empty()) {
                        map[Lower(part->formEditorID.c_str())] = part;
                    }
                }
            }
            return map;
        }();
        const auto found = byName.find(lowerName);
        return found != byName.end() ? found->second : nullptr;
    }

    void CollectHeadParts(RE::BGSHeadPart* part, std::unordered_map<std::string, RE::BGSHeadPart*>& out, int depth = 0) {
        if (!part || depth > 4) {
            return;
        }
        if (!part->formEditorID.empty()) {
            out.try_emplace(Lower(part->formEditorID.c_str()), part);
        }
        for (RE::BGSHeadPart* extra : part->extraParts) {
            CollectHeadParts(extra, out, depth + 1);
        }
    }

    // The actor's own head parts (NPC record, its face template, race
    // defaults), so a name shared by several plugins resolves to the one this
    // character actually uses.
    std::unordered_map<std::string, RE::BGSHeadPart*> ActorHeadParts(RE::Actor* actor) {
        std::unordered_map<std::string, RE::BGSHeadPart*> parts;
        RE::TESNPC* npc = actor ? actor->GetActorBase() : nullptr;
        for (RE::TESNPC* source : {npc, npc ? npc->GetRootFaceNPC() : nullptr}) {
            if (!source || !source->headParts) {
                continue;
            }
            for (std::int8_t index = 0; index < source->numHeadParts; ++index) {
                CollectHeadParts(source->headParts[index], parts);
            }
        }
        RE::TESRace* race = actor ? actor->GetRace() : nullptr;
        if (race && npc) {
            const auto sex = static_cast<std::size_t>(npc->GetSex());
            RE::TESRace::FaceRelatedData* face = sex < 2 ? race->faceRelatedData[sex] : nullptr;
            if (face && face->headParts) {
                for (RE::BGSHeadPart* part : *face->headParts) {
                    CollectHeadParts(part, parts);
                }
            }
        }
        return parts;
    }

    // Does the texture path resolve to a real file (loose or archived)?
    // Runtime-generated textures (e.g. dye swaps) don't, and must not replace
    // the NIF's own texture or the shape would render untextured.
    bool TextureExists(const std::string& raw) {
        static std::unordered_map<std::string, bool> cache;
        std::string path = Lower(raw);
        std::ranges::replace(path, '/', '\\');
        if (path.starts_with("data\\")) {
            path.erase(0, 5);
        }
        if (!path.starts_with("textures\\")) {
            path.insert(0, "textures\\");
        }
        const auto cached = cache.find(path);
        if (cached != cache.end()) {
            return cached->second;
        }
        RE::BSResourceNiBinaryStream stream(path);
        const bool exists = stream.good();
        cache.emplace(path, exists);
        return exists;
    }

    bool MeshExists(const std::string& relative) {
        static std::unordered_map<std::string, bool> cache;
        const std::string path = "meshes\\" + Lower(relative);
        const auto cached = cache.find(path);
        if (cached != cache.end()) {
            return cached->second;
        }
        RE::BSResourceNiBinaryStream stream(path);
        const bool exists = stream.good();
        cache.emplace(path, exists);
        return exists;
    }

    // The NPC's pre-built FaceGen head (what the game draws for NPCs: their
    // sculpted face and the hair, brows and eyes their mod chose), relative to
    // meshes\. Empty for the player (generated at runtime) or if there's none.
    std::string FaceGenHeadPath(RE::Actor* actor) {
        if (!actor || actor->IsPlayerRef()) {
            return {};
        }
        RE::TESNPC* npc = actor->GetActorBase();
        RE::TESNPC* face = npc ? npc->GetRootFaceNPC() : nullptr;
        if (!face) {
            face = npc;
        }
        if (!face || (face->GetFormID() >> 24) == 0xFF) {
            return {};
        }
        const RE::TESFile* file = face->GetFile(0);
        if (!file) {
            return {};
        }
        const std::uint32_t local = face->GetFormID() & (file->IsLight() ? 0xFFFu : 0xFFFFFFu);
        std::string path = std::format("Actors\\Character\\FaceGenData\\FaceGeom\\{}\\{:08X}.nif", file->GetFilename(), local);
        return MeshExists(path) ? path : std::string();
    }

    // The start of a NIF (its header holds every shape name), lower-cased.
    const std::string& NifHeaderText(const std::string& relative) {
        static std::unordered_map<std::string, std::string> cache;
        const std::string path = "meshes\\" + Lower(relative);
        const auto cached = cache.find(path);
        if (cached != cache.end()) {
            return cached->second;
        }
        std::string text;
        RE::BSResourceNiBinaryStream stream(path);
        if (stream.good()) {
            text.resize(256 * 1024);
            // A short file reads partly; tell() says how far it got.
            stream.read(text.data(), static_cast<std::uint32_t>(text.size()));
            text.resize(std::min<std::size_t>(stream.tell(), text.size()));
        }
        return cache.emplace(path, Lower(text)).first->second;
    }

    RE::BSShaderMaterial* RawMaterialOf(RE::BSGeometry* geometry) {
        RE::BSLightingShaderProperty* property = geometry ? geometry->lightingShaderProp_cast() : nullptr;
        return property ? property->GetBaseMaterial() : nullptr;
    }

    RE::BSLightingShaderMaterialBase* MaterialOf(RE::BSGeometry* geometry) {
        RE::BSShaderMaterial* material = RawMaterialOf(geometry);
        return material ? static_cast<RE::BSLightingShaderMaterialBase*>(material) : nullptr;
    }

    bool BlockCompressed(REX::W32::DXGI_FORMAT format) {
        using Format = REX::W32::DXGI_FORMAT;
        switch (format) {
        case Format::DXGI_FORMAT_BC1_TYPELESS:
        case Format::DXGI_FORMAT_BC1_UNORM:
        case Format::DXGI_FORMAT_BC1_UNORM_SRGB:
        case Format::DXGI_FORMAT_BC2_TYPELESS:
        case Format::DXGI_FORMAT_BC2_UNORM:
        case Format::DXGI_FORMAT_BC2_UNORM_SRGB:
        case Format::DXGI_FORMAT_BC3_TYPELESS:
        case Format::DXGI_FORMAT_BC3_UNORM:
        case Format::DXGI_FORMAT_BC3_UNORM_SRGB:
        case Format::DXGI_FORMAT_BC4_TYPELESS:
        case Format::DXGI_FORMAT_BC4_UNORM:
        case Format::DXGI_FORMAT_BC4_SNORM:
        case Format::DXGI_FORMAT_BC5_TYPELESS:
        case Format::DXGI_FORMAT_BC5_UNORM:
        case Format::DXGI_FORMAT_BC5_SNORM:
        case Format::DXGI_FORMAT_BC6H_TYPELESS:
        case Format::DXGI_FORMAT_BC6H_UF16:
        case Format::DXGI_FORMAT_BC6H_SF16:
        case Format::DXGI_FORMAT_BC7_TYPELESS:
        case Format::DXGI_FORMAT_BC7_UNORM:
        case Format::DXGI_FORMAT_BC7_UNORM_SRGB:
            return true;
        default:
            return false;
        }
    }

    // Mip 0 of a live texture, copied to a staging texture and mapped. The
    // portrait renderer uses its own D3D device, so game textures can only
    // reach it as pixels. Called on the game thread, once per portrait build.
    bool ReadTexturePixels(RE::NiSourceTexture* texture, LiveOutfit::FaceTintPixels& out) {
        RE::BSGraphics::Texture* rendererTexture = texture ? texture->rendererTexture : nullptr;
        if (!rendererTexture || !rendererTexture->texture) {
            return false;
        }
        REX::W32::ID3D11Texture2D* source = nullptr;
        if (FAILED(rendererTexture->texture->QueryInterface(
                REX::W32::IID_ID3D11Texture2D,
                reinterpret_cast<void**>(&source))) ||
            !source) {
            return false;
        }
        auto* device = RE::BSGraphics::Renderer::GetDevice();
        auto* rendererData = RE::BSGraphics::Renderer::GetRendererDataSingleton();
        auto* context = rendererData ? rendererData->context : nullptr;
        if (!device || !context) {
            source->Release();
            return false;
        }
        REX::W32::D3D11_TEXTURE2D_DESC description{};
        source->GetDesc(&description);
        if (!description.width || !description.height ||
            description.arraySize != 1 || description.sampleDesc.count != 1) {
            source->Release();
            return false;
        }
        REX::W32::D3D11_TEXTURE2D_DESC stagingDescription = description;
        stagingDescription.mipLevels = 1;
        stagingDescription.arraySize = 1;
        stagingDescription.usage = REX::W32::D3D11_USAGE_STAGING;
        stagingDescription.bindFlags = 0;
        stagingDescription.cpuAccessFlags = REX::W32::D3D11_CPU_ACCESS_READ;
        stagingDescription.miscFlags = 0;
        stagingDescription.sampleDesc.count = 1;
        stagingDescription.sampleDesc.quality = 0;
        REX::W32::ID3D11Texture2D* staging = nullptr;
        HRESULT result = device->CreateTexture2D(
            &stagingDescription, nullptr, &staging);
        if (SUCCEEDED(result) && staging) {
            context->CopySubresourceRegion(staging, 0, 0, 0, 0, source, 0,
                nullptr);
            REX::W32::D3D11_MAPPED_SUBRESOURCE mapped{};
            result = context->Map(staging, 0, REX::W32::D3D11_MAP_READ, 0,
                &mapped);
            if (SUCCEEDED(result)) {
                const std::uint32_t rows =
                    BlockCompressed(description.format)
                        ? (description.height + 3) / 4
                        : description.height;
                const std::size_t bytes =
                    static_cast<std::size_t>(mapped.rowPitch) * rows;
                out.format = static_cast<std::uint32_t>(description.format);
                out.width = description.width;
                out.height = description.height;
                out.rowPitch = mapped.rowPitch;
                out.rowCount = rows;
                const auto* sourceBytes =
                    static_cast<const std::uint8_t*>(mapped.data);
                out.pixels.assign(sourceBytes, sourceBytes + bytes);
                context->Unmap(staging, 0);
            }
            staging->Release();
        }
        source->Release();
        return !out.pixels.empty();
    }

    // Does the FaceGen head have a baked FaceTint DDS next to it? MRF loads
    // that itself; the runtime texture is only needed when there is none.
    bool HasFaceTintFile(const std::string& faceGenHead) {
        if (faceGenHead.empty()) {
            return false;
        }
        std::string lower = Lower(faceGenHead);
        std::ranges::replace(lower, '/', '\\');
        constexpr std::string_view marker = "facegendata\\facegeom\\";
        const std::size_t position = lower.find(marker);
        if (position == std::string::npos) {
            return false;
        }
        std::string suffix = lower.substr(position + marker.size());
        if (suffix.ends_with(".nif")) {
            suffix.resize(suffix.size() - 4);
        }
        return TextureExists(
            "actors\\character\\FaceGenData\\FaceTint\\" + suffix + ".dds");
    }

    // Would the game draw this shape? Culled shapes, shapes with no shader
    // (collision data) and fully transparent materials are not drawn.
    bool DrawnLive(RE::BSGeometry* geometry) {
        if (!geometry || geometry->GetAppCulled()) {
            return false;
        }
        const auto& runtime = geometry->GetGeometryRuntimeData();
        if (!runtime.shaderProperty) {
            return false;
        }
        if (RE::BSLightingShaderMaterialBase* material = MaterialOf(geometry)) {
            if (material->materialAlpha <= 0.01f) {
                return false;
            }
        }
        return !LiveOutfit::IsCollisionProxy(geometry->name.c_str());
    }

    const char* SourceName(const RE::NiPointer<RE::NiSourceTexture>& texture) {
        return texture && texture->name.c_str() && texture->name.c_str()[0] ? texture->name.c_str() : nullptr;
    }

    // The textures the game actually loaded for this material, in Bethesda
    // texture-set order. Head-part texture sets, skin swaps and other runtime
    // replacements swap these NiSourceTextures without touching the material's
    // textureSet strings, so these names are what's really on screen.
    std::array<std::string, 8> LoadedTextureNames(RE::BSGeometry* geometry) {
        std::array<std::string, 8> names{};
        RE::BSShaderMaterial* raw = RawMaterialOf(geometry);
        RE::BSLightingShaderMaterialBase* material = MaterialOf(geometry);
        if (!material) {
            return names;
        }
        auto set = [&](std::size_t slot, const char* name) {
            if (name) {
                names[slot] = name;
            }
        };
        set(0, SourceName(material->diffuseTexture));
        set(1, SourceName(material->normalTexture));
        set(2, SourceName(material->rimSoftLightingTexture));
        set(7, SourceName(material->specularBackLightingTexture));
        const RE::BSShaderMaterial::Feature feature = raw->GetFeature();
        if (feature == RE::BSShaderMaterial::Feature::kEnvironmentMap) {
            auto* envmap = static_cast<RE::BSLightingShaderMaterialEnvmap*>(raw);
            set(4, SourceName(envmap->envTexture));
            set(5, SourceName(envmap->envMaskTexture));
        } else if (feature == RE::BSShaderMaterial::Feature::kEye) {
            auto* eye = static_cast<RE::BSLightingShaderMaterialEye*>(raw);
            set(4, SourceName(eye->envTexture));
            set(5, SourceName(eye->envMaskTexture));
        }
        return names;
    }

    // Loaded texture names where they resolve to files, falling back to the
    // material's texture-set strings for slots without a usable loaded name.
    std::array<std::string, 8> LiveTexturePaths(RE::BSGeometry* geometry) {
        std::array<std::string, 8> paths{};
        const std::array<std::string, 8> loaded = LoadedTextureNames(geometry);
        RE::BSLightingShaderMaterialBase* material = MaterialOf(geometry);
        RE::BSTextureSet* textureSet = material ? material->textureSet.get() : nullptr;
        for (std::size_t slot = 0; slot < paths.size(); ++slot) {
            if (!loaded[slot].empty() && TextureExists(loaded[slot])) {
                paths[slot] = loaded[slot];
                continue;
            }
            const char* path = textureSet ? textureSet->GetTexturePath(static_cast<RE::BSTextureSet::Texture>(slot)) : nullptr;
            if (path && path[0] && TextureExists(path)) {
                paths[slot] = path;
            }
        }
        return paths;
    }

    // Visit every geometry under `object`, including culled ones; `visible`
    // tells the visitor whether any ancestor (or the shape itself) is culled.
    template <class Visitor>
    void ForEachGeometry(RE::NiAVObject* object, Visitor&& visit, bool ancestorCulled = false) {
        if (!object) {
            return;
        }
        const bool culled = ancestorCulled || object->GetAppCulled();
        if (RE::BSGeometry* geometry = object->AsGeometry()) {
            visit(geometry, !culled);
            return;
        }
        if (RE::NiNode* node = object->AsNode()) {
            for (RE::NiPointer<RE::NiAVObject>& child : node->GetChildren()) {
                ForEachGeometry(child.get(), visit, culled);
            }
        }
    }

    // The face material's runtime tint mask: skin tone, lip colour, makeup,
    // warpaint. RaceMenu composes it from the selected tint masks, so it is
    // what the game actually draws.
    void ReadFaceTint(RE::Actor* actor, LiveOutfit::Capture& out) {
        if (!actor) {
            return;
        }
        RE::NiSourceTexture* tint = nullptr;
        ForEachGeometry(actor->GetFaceNodeSkinned(),
            [&](RE::BSGeometry* geometry, bool /*visible*/) {
                if (tint) {
                    return;
                }
                RE::BSShaderMaterial* material = RawMaterialOf(geometry);
                if (!material || material->GetFeature() !=
                                     RE::BSShaderMaterial::Feature::kFaceGen) {
                    return;
                }
                auto* faceGen =
                    static_cast<RE::BSLightingShaderMaterialFacegen*>(material);
                tint = faceGen->tintTexture.get();
            });
        if (!tint) {
            logger::debug(
                "OME: live face tint {:08X}: no FaceGen tint texture",
                actor->GetFormID());
            return;
        }
        LiveOutfit::FaceTintPixels pixels;
        if (ReadTexturePixels(tint, pixels)) {
            logger::debug(
                "OME: live face tint {:08X}: {}x{} format {}, {} bytes",
                actor->GetFormID(), pixels.width, pixels.height,
                pixels.format, pixels.pixels.size());
            out.faceTint = std::move(pixels);
        } else {
            logger::debug(
                "OME: live face tint {:08X}: readback failed",
                actor->GetFormID());
        }
    }

    RE::BipedAnim* ThirdPersonBiped(RE::Actor* actor) {
        return actor ? actor->GetBiped1(false).get() : nullptr;
    }

    void Mix(std::uint64_t& hash, std::uint64_t value) {
        hash ^= value + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2);
    }

    void MixText(std::uint64_t& hash, const char* text) {
        Mix(hash, std::hash<std::string_view>{}(text ? std::string_view(text) : std::string_view()));
    }

    std::optional<RE::NiColor> MaterialTint(RE::BSGeometry* geometry, RE::BSShaderMaterial::Feature feature) {
        RE::BSShaderMaterial* material = RawMaterialOf(geometry);
        if (!material || material->GetFeature() != feature) {
            return std::nullopt;
        }
        if (feature == RE::BSShaderMaterial::Feature::kFaceGenRGBTint) {
            return static_cast<RE::BSLightingShaderMaterialFacegenTint*>(material)->tintColor;
        }
        if (feature == RE::BSShaderMaterial::Feature::kHairTint) {
            return static_cast<RE::BSLightingShaderMaterialHairTint*>(material)->tintColor;
        }
        return std::nullopt;
    }

    // NiOverride overlay shapes: "[Ovl0]", "[SOvl3]", "[Hand Ovl1]",
    // "[Feet SOvl0]", "[Face Ovl2]" ...
    bool IsOverlayName(const char* name) {
        if (!name || name[0] != '[') {
            return false;
        }
        const std::string_view text(name);
        return text.back() == ']' && text.find("Ovl") != std::string_view::npos;
    }

    // Skinned shapes keep their vertices in the skin partition, and report 0
    // on the shape itself.
    std::uint32_t VertexCountOf(RE::BSGeometry* geometry) {
        std::uint32_t vertexCount = 0;
        if (RE::NiSkinInstance* skin = geometry->GetGeometryRuntimeData().skinInstance.get(); skin && skin->skinPartition) {
            vertexCount = skin->skinPartition->vertexCount;
        }
        if (vertexCount == 0) {
            if (RE::BSTriShape* tri = geometry->AsTriShape()) {
                vertexCount = tri->GetTrishapeRuntimeData().vertexCount;
            }
        }
        return vertexCount;
    }
}

bool LiveOutfit::IsCollisionProxy(std::string_view name) {
    const std::string lower = Lower(name);
    for (const std::string& keyword : Settings::Get().hiddenShapeKeywords) {
        if (!keyword.empty() && lower.find(keyword) != std::string::npos) {
            return true;
        }
    }
    return false;
}

namespace {
    // Heads only: does this worn piece sit on the head? Judged by the bones
    // its meshes move with (helmets, hair, ears and circlets follow the head,
    // neck and hair bones), so mods that put a jacket in a face slot still
    // count as body. Unskinned pieces: unknown (nullopt).
    std::optional<bool> OnHeadOnly(RE::NiAVObject* piece) {
        bool skinned = false;
        bool body = false;
        ForEachGeometry(piece, [&](RE::BSGeometry* geometry, bool) {
            RE::NiSkinInstance* skin = geometry->GetGeometryRuntimeData().skinInstance.get();
            if (!skin || !skin->bones) {
                return;
            }
            for (std::uint32_t index = 0; index < skin->numMatrices && index < 512; ++index) {
                RE::NiAVObject* bone = skin->bones[index];
                if (!bone) {
                    continue;
                }
                skinned = true;
                const std::string name = Lower(bone->name.c_str());
                const bool headBone = name.find("head") != std::string::npos || name.find("hair") != std::string::npos ||
                                      name.find("neck") != std::string::npos ||
                                      (name.find("ear") != std::string::npos && name.find("forearm") == std::string::npos) ||
                                      name.find("eye") != std::string::npos || name.find("brow") != std::string::npos ||
                                      name.find("jaw") != std::string::npos || name.find("tongue") != std::string::npos ||
                                      name.find("face") != std::string::npos || name.find("helm") != std::string::npos ||
                                      name.find("hat") != std::string::npos || name.find("horn") != std::string::npos;
                body = body || !headBone;
            }
        });
        if (skinned) {
            return !body;
        }
        // Unskinned: the game hangs it on a bone; under the head means it's headwear.
        int depth = 0;
        for (RE::NiAVObject* node = piece ? piece->parent : nullptr; node && depth < 16; node = node->parent, ++depth) {
            const std::string name = Lower(node->name.c_str());
            if (name.find("head") != std::string::npos || name.find("neck") != std::string::npos) {
                return true;
            }
            if (name.find("spine") != std::string::npos || name.find("pelvis") != std::string::npos ||
                name.find("clavicle") != std::string::npos || name.find("root") != std::string::npos) {
                return false;
            }
        }
        return std::nullopt;
    }

    // A wig: a hair-slot piece that draws hair (the hair-tint shader). Some
    // wig mods (KS Hairdos SMP) tag wigs ArmorHelmet; real helmets and hoods
    // in the hair slot (the Hide helmet) don't use the hair shader.
    bool IsWig(const RE::BIPOBJECT& object) {
        using Slot = RE::BGSBipedObjectForm::BipedObjectSlot;
        if (!object.addon || !object.partClone || !object.addon->GetSlotMask().any(Slot::kHair) ||
            object.addon->GetSlotMask().any(Slot::kHead)) {
            return false;
        }
        bool hair = false;
        ForEachGeometry(object.partClone.get(), [&](RE::BSGeometry* geometry, bool visible) {
            if (hair || !visible || !DrawnLive(geometry)) {
                return;
            }
            RE::BSShaderMaterial* material = RawMaterialOf(geometry);
            hair = material && material->GetFeature() == RE::BSShaderMaterial::Feature::kHairTint;
        });
        return hair;
    }

    // Why a worn piece is left out of the portrait; nullptr = it's shown.
    // Read and Signature share this, so a change to a left-out piece (a new
    // weapon, a quiver, a hidden slot) never rebuilds the portrait.
    const char* LeftOutReason(const RE::BIPOBJECT& object, std::size_t index, const char* model, const LiveOutfit::Filter& filter) {
        using Slot = RE::BGSBipedObjectForm::BipedObjectSlot;
        // Judge the whole item, not just this mesh: many helmets put their
        // mesh in the hair slot only, and some outfits also use a face slot.
        const auto addonSlots = object.addon->GetSlotMask();
        RE::TESObjectARMO* armor = object.item ? object.item->As<RE::TESObjectARMO>() : nullptr;
        const auto itemSlots = armor ? armor->GetSlotMask() : addonSlots;
        auto anySlot = [&](auto... wanted) { return addonSlots.any(wanted...) || itemSlots.any(wanted...); };
        auto keyword = [&](std::string_view name) { return armor && armor->HasKeywordString(name); };
        const bool bodyPiece = itemSlots.any(Slot::kBody, Slot::kHands, Slot::kForearms, Slot::kFeet, Slot::kCalves);
        // A piece is known by its first slot (the lowest it fills).
        const std::uint32_t mask = static_cast<std::uint32_t>(itemSlots.underlying()) |
                                   static_cast<std::uint32_t>(addonSlots.underlying());
        int firstSlot = mask ? std::countr_zero(mask) : static_cast<int>(index);
        // The race's default skin armour claims slot 30 as well as body/hands/feet; it must not
        // vanish when "30 Head" is hidden, so a body piece is known by its lowest non-head slot.
        if (bodyPiece && firstSlot == 0 && (mask & ~1u)) {
            firstSlot = std::countr_zero(mask & ~1u);
        }
        if (filter.hiddenSlots & (1u << firstSlot)) {
            return "slot hidden";
        }
        if (filter.headsOnly) {
            // Kept only if it moves with the head (by its bones), or, for an
            // unskinned piece, if it's in a head slot.
            // Head, hair, long hair, circlet, ears, face/mouth, face jewellery.
            constexpr int HeadSlots[] = {0, 1, 11, 12, 13, 14, 25};
            // (The fallback uses this mesh's own slots: one armour item can carry
            // both a body and ears, like a follower's whole outfit.)
            const std::optional<bool> onHead = OnHeadOnly(object.partClone.get());
            const std::uint32_t addonMask = static_cast<std::uint32_t>(addonSlots.underlying());
            const int addonFirst = addonMask ? std::countr_zero(addonMask) : static_cast<int>(index);
            const bool addonBody = addonSlots.any(Slot::kBody, Slot::kHands, Slot::kForearms, Slot::kFeet, Slot::kCalves);
            const bool headPiece = onHead ? *onHead
                                          : !addonBody && std::ranges::find(HeadSlots, addonFirst) != std::end(HeadSlots);
            if (!headPiece) {
                return "heads only";
            }
        }
        const bool helmet = !bodyPiece && (anySlot(Slot::kHead, Slot::kModMouth, Slot::kModFaceJewelry) ||
                                           keyword("ArmorHelmet") || keyword("ClothingHead")) &&
                            !(itemSlots.none(Slot::kHead) && IsWig(object));
        const bool circlet = !helmet && !bodyPiece && (anySlot(Slot::kCirclet) || keyword("ClothingCirclet"));
        if (filter.hideHeadgear && helmet) {
            return "headgear";
        }
        if (filter.hideCirclets && circlet) {
            return "circlet";
        }
        if (const Settings& settings = Settings::Get(); settings.hideGear || filter.noGear) {
            const std::string lowerModel = Lower(model);
            // A shield by what it is, not where it sits: drawn and put away,
            // the same shield fills different biped objects, so judging by
            // the index alone left it in half the time and rebuilt on every swap.
            const bool shield = index == static_cast<std::size_t>(RE::BIPED_OBJECT::kShield) || anySlot(Slot::kShield) ||
                                (armor && armor->IsShield()) || keyword("ArmorShield");
            const bool gear = shield ||
                              std::ranges::any_of(settings.gearKeywords, [&](const std::string& word) {
                                  return lowerModel.find(word) != std::string::npos;
                              });
            if (gear) {
                return "gear";
            }
        }
        return nullptr;
    }
}

namespace {
    bool IsBlack(const RE::NiColor& color) {
        return color.red + color.green + color.blue < 0.003f;
    }

    // Record a hair shape's live colour, and keep the first one that isn't
    // black as the portrait-wide fallback.
    void NoteHairTint(LiveOutfit::Capture& out, RE::BSGeometry* geometry, const std::string& nifPath, const std::string& shapeName) {
        const std::optional<RE::NiColor> tint = MaterialTint(geometry, RE::BSShaderMaterial::Feature::kHairTint);
        if (!tint) {
            return;
        }
        out.hairTints.push_back({nifPath, shapeName, *tint});
        if (!out.hairTint || (IsBlack(*out.hairTint) && !IsBlack(*tint))) {
            out.hairTint = tint;
        }
    }
}

namespace {
    // Every RaceMenu overlay on the actor's third-person 3D (NiOverride
    // attaches them next to the skin they copy, wherever that is). Capture
    // them even when the live body is culled (first-person view): the portrait
    // still needs the makeup and tattoos.
    void ReadOverlays(RE::Actor* actor, LiveOutfit::Capture& out) {
        RE::NiAVObject* root = actor ? actor->Get3D(false) : nullptr;
        ForEachGeometry(root, [&](RE::BSGeometry* geometry, bool /*visible*/) {
            const char* name = geometry->name.c_str();
            if (!IsOverlayName(name)) {
                return;
            }
            const std::string diffuse = LiveTexturePaths(geometry)[0];
            std::string lowerDiffuse = Lower(diffuse);
            std::replace(lowerDiffuse.begin(), lowerDiffuse.end(), '/', '\\');
            if (diffuse.empty() || lowerDiffuse == "default.dds" || lowerDiffuse.ends_with("\\default.dds")) {
                return;  // an unused overlay slot
            }
            LiveOutfit::ShapeOverlay overlay;
            overlay.name = name;
            overlay.vertexCount = VertexCountOf(geometry);
            if (overlay.vertexCount == 0) {
                return;
            }
            const std::string lowerName = Lower(name);
            overlay.face = lowerName.find("face") != std::string::npos;
            // Layer: the number in the name; spell overlays above the others.
            std::uint32_t number = 0;
            for (char c : lowerName) {
                if (c >= '0' && c <= '9') {
                    number = number * 10 + static_cast<std::uint32_t>(c - '0');
                }
            }
            overlay.layer = number + (lowerName.find("sovl") != std::string::npos ? 1000u : 0u);
            overlay.diffuse = diffuse;
            if (const auto tint = MaterialTint(geometry, RE::BSShaderMaterial::Feature::kFaceGenRGBTint)) {
                overlay.tintMode = 2;
                overlay.tint = *tint;
            } else if (const auto hair = MaterialTint(geometry, RE::BSShaderMaterial::Feature::kHairTint)) {
                overlay.tintMode = 4;
                overlay.tint = *hair;
            }
            if (RE::BSLightingShaderMaterialBase* material = MaterialOf(geometry)) {
                overlay.alpha = std::clamp(material->materialAlpha, 0.0f, 1.0f);
            }
            out.overlays.push_back(std::move(overlay));
        });
    }
}

bool LiveOutfit::Read(RE::Actor* actor, bool withTextures, Capture& out, const Filter& filter) {
    const bool hideHeadgear = filter.hideHeadgear;
    const bool hideCirclets = filter.hideCirclets;
    RE::BipedAnim* biped = ThirdPersonBiped(actor);
    if (!biped) {
        return false;
    }

    auto addPath = [&](const std::string& path) {
        if (std::ranges::find(out.nifPaths, path) != out.nifPaths.end()) {
            return false;  // multi-slot pieces appear once per slot
        }
        out.nifPaths.push_back(path);
        return true;
    };
    auto hasAnyPath = [](const ShapeTextures& entry) {
        return std::ranges::any_of(entry.paths, [](const std::string& p) { return !p.empty(); });
    };

    // The actor's skin (naked body, hands, feet): its RGB tint is the skin
    // tone. Other pieces with that material are dyed (Fitting Room swaps the
    // material of a dyed piece for a tinted one).
    const bool dyes = Settings::Get().fittingRoomDyes;
    RE::TESNPC* npc = actor->GetActorBase();
    RE::TESRace* race = actor->GetRace();
    const RE::TESObjectARMO* skinArmor = npc && npc->skin ? npc->skin : (race ? race->skin : nullptr);
    std::optional<RE::NiColor> pieceSkinTint;  // fallback: an RGB tint from a non-skin piece
    struct TintedShape {
        std::string model;
        std::string shape;
        std::size_t note;
        RE::NiColor color;
    };
    std::vector<TintedShape> tintedShapes;  // RGB-tinted shapes on worn pieces: skin or dye

    // Displayed armour, clothing, skin and transmog pieces.
    for (std::size_t index = 0; index < ArmourSlotCount; ++index) {
        RE::BIPOBJECT& object = biped->objects[index];
        if (!object.addon || !object.part || !object.partClone || object.partClone->GetAppCulled()) {
            continue;
        }
        const char* model = object.part->GetModel();
        if (!model || !model[0]) {
            continue;
        }
        if (const char* reason = LeftOutReason(object, index, model, filter)) {
            out.armourNotes.push_back(std::format("slot {}: {} (left out: {})", index + 30, model, reason));
            continue;
        }
        if (!addPath(model)) {
            continue;
        }
        out.armourNotes.push_back(std::format("slot {}: {}", index + 30, model));
        ++out.armourPieces;
        const bool skinPiece = skinArmor && object.item == skinArmor;
        ForEachGeometry(object.partClone.get(), [&](RE::BSGeometry* geometry, bool visible) {
            const char* shape = geometry->name.c_str();
            if (IsOverlayName(shape)) {
                return;  // RaceMenu overlays: collected below
            }
            if (!visible || !DrawnLive(geometry)) {
                out.hidden.push_back({model, shape ? shape : ""});
                return;
            }
            if (shape && std::string_view(shape).find("%]") != std::string_view::npos) {
                out.aliases.push_back({model, shape, VertexCountOf(geometry)});
            }
            const std::optional<RE::NiColor> skin = MaterialTint(geometry, RE::BSShaderMaterial::Feature::kFaceGenRGBTint);
            if (skin && (skinPiece || !dyes)) {
                if (!out.skinTint) {
                    out.skinTint = skin;
                }
            } else if (skin) {
                // Decided after every piece is read: the skin tone (skin that
                // outfits carry themselves) is skin, any other colour is a dye.
                tintedShapes.push_back({model, shape ? shape : "", out.armourNotes.size() - 1, *skin});
                if (!pieceSkinTint || Lower(model).find("actors\\character\\") != std::string::npos) {
                    pieceSkinTint = skin;
                }
            }
            if (Settings::Get().verboseLog) {
                // What the game draws this shape with, to diagnose dyes and recolours.
                RE::BSShaderMaterial* raw = RawMaterialOf(geometry);
                const std::string diffuse = LoadedTextureNames(geometry)[0];
                std::string note = std::format(" [{}: material {}, diffuse '{}'{}", shape ? shape : "?",
                                               raw ? static_cast<int>(raw->GetFeature()) : -1, diffuse,
                                               diffuse.empty() ? " (unnamed)" : (TextureExists(diffuse) ? "" : " (not a file)"));
                if (skin) {
                    note += std::format(", rgb tint {:.2f} {:.2f} {:.2f}", skin->red, skin->green, skin->blue);
                }
                if (const auto hair = MaterialTint(geometry, RE::BSShaderMaterial::Feature::kHairTint)) {
                    note += std::format(", hair tint {:.2f} {:.2f} {:.2f}", hair->red, hair->green, hair->blue);
                }
                out.armourNotes.back() += note + "]";
            }
            if (dyes && !skinPiece) {
                if (auto hairDye = MaterialTint(geometry, RE::BSShaderMaterial::Feature::kHairTint)) {
                    // Fitting Room's dressed pieces ("(id)[1]/ (id) [85%]") carry their colour in the
                    // recoloured texture; multiplying it by the character's dark hair tint blacked it out.
                    if (shape && std::string_view(shape).find("%]") != std::string_view::npos) {
                        hairDye = RE::NiColor{1.0f, 1.0f, 1.0f};
                    }
                    out.dyes.push_back({model, shape ? shape : "", 2, *hairDye});
                    out.armourNotes.back() += std::format(" (dyed {:.2f}, {:.2f}, {:.2f})", hairDye->red, hairDye->green, hairDye->blue);
                }
            }
            const int capture = Settings::Get().liveTextureCapture;
            RE::BSLightingShaderMaterialBase* material = MaterialOf(geometry);
            // Also copy any diffuse the game shows that isn't a file on disk
            // (runtime dyes, renamed or texture-set swaps): without it the
            // piece would fall back to the mesh's own path, which may not exist.
            const std::string liveDiffuse = LoadedTextureNames(geometry)[0];
            // Dyes that paint a new texture (Fitting Room "keep shine") have no file name.
            const bool notOnDisk = (!liveDiffuse.empty() && !TextureExists(liveDiffuse)) ||
                                   (dyes && liveDiffuse.empty() && material && material->diffuseTexture) ||
                                   // Fitting Room's dressed pieces ("(id)[1]/ (id) [85%]") carry their dye
                                   // in a recoloured texture under the original name.
                                   (dyes && shape && std::string_view(shape).find("%]") != std::string_view::npos);
            if (capture == 2 || (capture == 1 && (skin || notOnDisk))) {
                if (material && material->diffuseTexture) {
                    out.liveTextures.push_back({model, shape ? shape : "", 0, material->diffuseTexture, liveDiffuse});
                }
            }
            // A runtime recolour (Fitting Room's metal / shine options) also
            // changes the material: copy its shine, and its reflection mask
            // when that is a runtime texture too.
            if (notOnDisk && !skin && material) {
                RE::BSShaderMaterial* raw = RawMaterialOf(geometry);
                auto* property = geometry->lightingShaderProp_cast();
                LiveOutfit::ShapeMaterial shine{model, shape ? shape : ""};
                shine.specularColor = material->specularColor;
                shine.specularStrength = material->specularColorScale;
                shine.glossiness = material->specularPower;
                if (property && property->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kSpecular)) {
                    shine.flags |= 1u;
                }
                if (raw && raw->GetFeature() == RE::BSShaderMaterial::Feature::kEnvironmentMap) {
                    auto* envmap = static_cast<RE::BSLightingShaderMaterialEnvmap*>(raw);
                    shine.environmentScale = envmap->envMapScale;
                    if (envmap->envTexture) {
                        shine.flags |= 2u;
                    }
                    const char* maskName = SourceName(envmap->envMaskTexture);
                    if (envmap->envMaskTexture && (!maskName || !TextureExists(maskName))) {
                        out.liveTextures.push_back({model, shape ? shape : "", 5, envmap->envMaskTexture, maskName ? maskName : ""});
                    }
                }
                out.materials.push_back(std::move(shine));
            }
            if (withTextures) {
                ShapeTextures entry{model, shape ? shape : "", LiveTexturePaths(geometry)};
                if (hasAnyPath(entry)) {
                    out.textures.push_back(std::move(entry));
                }
            }
        });
    }

    // Fully clothed with dyes on: no skin piece showed, so the skin tone is
    // what the body meshes outfits carry are tinted with (or the character's
    // record).
    if (!out.skinTint && dyes) {
        if (pieceSkinTint) {
            out.skinTint = pieceSkinTint;
        } else if (npc && (npc->bodyTintColor.red || npc->bodyTintColor.green || npc->bodyTintColor.blue)) {
            out.skinTint = RE::NiColor{npc->bodyTintColor.red / 255.0f, npc->bodyTintColor.green / 255.0f, npc->bodyTintColor.blue / 255.0f};
        }
    }
    // Tinted shapes whose colour isn't the skin tone are dyed.
    for (const TintedShape& tinted : tintedShapes) {
        const bool skinTone = out.skinTint && std::abs(tinted.color.red - out.skinTint->red) < 0.03f &&
                              std::abs(tinted.color.green - out.skinTint->green) < 0.03f &&
                              std::abs(tinted.color.blue - out.skinTint->blue) < 0.03f;
        if (skinTone) {
            continue;
        }
        out.dyes.push_back({tinted.model, tinted.shape, 1, tinted.color});
        if (tinted.note < out.armourNotes.size()) {
            out.armourNotes[tinted.note] += std::format(" (dyed {:.2f}, {:.2f}, {:.2f})", tinted.color.red, tinted.color.green, tinted.color.blue);
        }
    }

    // Displayed head parts (face, eyes, brows, hair, beard, scars, extras).
    // NPCs: their FaceGen head holds every head part as the game draws it;
    // only parts swapped in at runtime (transmog "FR|...") load separately.
    std::string faceGen = Settings::Get().useFaceGenHeads ? FaceGenHeadPath(actor) : std::string();
    if (!faceGen.empty()) {
        // Leveled and templated NPCs can have a FaceGen file that isn't the head
        // the game built for them (another template's face and hair). Use it
        // only if it holds every head part the game shows.
        const std::string& header = NifHeaderText(faceGen);
        std::string missing;
        ForEachGeometry(actor->GetFaceNodeSkinned(), [&](RE::BSGeometry* geometry, bool visible) {
            const char* name = geometry->name.c_str();
            if (header.empty() || !missing.empty() || !visible || !name || !name[0] || IsOverlayName(name) || !DrawnLive(geometry)) {
                return;
            }
            const std::string lowerName = Lower(name);
            if (lowerName.find('|') == std::string::npos && header.find(lowerName) == std::string::npos) {
                missing = name;
            }
        });
        if (!missing.empty()) {
            out.headPartNotes.push_back(std::format("FaceGen head {} left out: it has no '{}' (the game built this head itself)", faceGen, missing));
            faceGen.clear();
        }
    }
    if (!faceGen.empty() && addPath(faceGen)) {
        out.faceGenHead = faceGen;
    }
    if (RE::BSFaceGenNiNode* faceNode = actor->GetFaceNodeSkinned()) {
        const auto ownParts = ActorHeadParts(actor);
        // With headgear left out, hair the helmet hid is shown again, unless
        // other hair is already showing (e.g. transmog hair replacing it).
        auto isHair = [&](const std::string& lowerName) {
            std::string key = lowerName;
            if (const std::size_t bar = key.rfind('|'); bar != std::string::npos) {
                key = key.substr(bar + 1);
            }
            const auto own = ownParts.find(key);
            const RE::BGSHeadPart* part = own != ownParts.end() ? own->second : GlobalHeadPartByName(key);
            if (part && part->type.get() == RE::BGSHeadPart::HeadPartType::kHair) {
                return true;
            }
            return key.find("hair") != std::string::npos;
        };
        // A shown wig (hair slot only) replaces the hair, as in game: her own
        // hair and its extra parts are left out. The game doesn't always cull
        // them, so their flags can't tell.
        bool hairSlotWorn = false;
        for (std::size_t index = 0; index < ArmourSlotCount && !hairSlotWorn; ++index) {
            const RE::BIPOBJECT& object = biped->objects[index];
            if (!object.addon || !object.part || !object.partClone || object.partClone->GetAppCulled()) {
                continue;
            }
            const char* model = object.part->GetModel();
            if (!model || !model[0] || LeftOutReason(object, index, model, filter)) {
                continue;
            }
            // A wig takes the hair slot alone. Helmets and hoods also take the
            // head slot; under them the game hides the hair but keeps vanilla
            // hairlines (Helm Hair swaps to a vanilla hair for that), so what
            // the game draws is right as it is.
            const auto slots = object.addon->GetSlotMask();
            if (!slots.any(RE::BGSBipedObjectForm::BipedObjectSlot::kHair) ||
                slots.any(RE::BGSBipedObjectForm::BipedObjectSlot::kHead)) {
                continue;
            }
            // Helmets and hoods in the hair slot alone (e.g. the Hide helmet)
            // are no wig either: hair the game (or Dynamic Helmet Hair) shows
            // under them stays, as for any other helmet.
            // Wigs tagged ArmorHelmet (KS Hairdos SMP) draw hair: still a wig.
            if (RE::TESObjectARMO* armor = object.item ? object.item->As<RE::TESObjectARMO>() : nullptr) {
                if (armor->GetSlotMask().any(RE::BGSBipedObjectForm::BipedObjectSlot::kHead) ||
                    ((armor->HasKeywordString("ArmorHelmet") || armor->HasKeywordString("ClothingHead")) && !IsWig(object))) {
                    continue;
                }
            }
            // Helmet toggles (Helmet Toggle 2 / Dynamic Armor Variants) keep
            // the helmet equipped but draw nothing: that's no wig.
            bool drawsSomething = false;
            ForEachGeometry(object.partClone.get(), [&](RE::BSGeometry* geometry, bool visible) {
                drawsSomething = drawsSomething || (visible && DrawnLive(geometry));
            });
            hairSlotWorn = drawsSomething;
        }
        // The character's own hair (and its extra parts): what a wig replaces.
        // Hair that helmet-hair mods show under headgear (a hairline, a short
        // helmet variant) isn't hers, and the game draws it, so it stays.
        std::set<std::string> hairExtras;
        if (hairSlotWorn) {
            for (const auto& [name, part] : ownParts) {
                if (part && part->type.get() == RE::BGSHeadPart::HeadPartType::kHair) {
                    hairExtras.insert(name);
                    for (RE::BGSHeadPart* extra : part->extraParts) {
                        if (extra && extra->formEditorID.c_str()) {
                            hairExtras.insert(Lower(extra->formEditorID.c_str()));
                        }
                    }
                }
            }
        }
        auto replacedByWig = [&](const std::string& lowerName, RE::BSGeometry* geometry, bool visible) {
            if (!hairSlotWorn) {
                return false;
            }
            std::string key = lowerName;
            if (const std::size_t bar = key.rfind('|'); bar != std::string::npos) {
                key = key.substr(bar + 1);
            }
            if (hairExtras.contains(key)) {
                return true;
            }
            if (visible && DrawnLive(geometry)) {
                if (isHair(lowerName)) {
                    out.headPartNotes.push_back(std::format("{}: kept under headgear (drawn in game, not their own hair)", geometry->name.c_str()));
                }
                return false;
            }
            return isHair(lowerName);
        };
        bool visibleHair = false;
        bool headgearLeftOut = false;  // a worn helmet we leave out: what it hid comes back
        if (hideHeadgear) {
            ForEachGeometry(faceNode, [&](RE::BSGeometry* geometry, bool visible) {
                if (visible && DrawnLive(geometry) && isHair(Lower(geometry->name.c_str()))) {
                    visibleHair = true;
                }
            });
            for (std::size_t index = 0; index < ArmourSlotCount && !headgearLeftOut; ++index) {
                const RE::BIPOBJECT& object = biped->objects[index];
                if (!object.addon || !object.part) {
                    continue;
                }
                const char* model = object.part->GetModel();
                const char* reason = model && model[0] ? LeftOutReason(object, index, model, filter) : nullptr;
                headgearLeftOut = reason && std::string_view(reason) == "headgear";
            }
        }
        // Head parts the left-out helmet hid: hair (unless other hair already
        // shows) and, with a helmet worn, the rest too (e.g. elven ears).
        auto shownWithoutHelmet = [&](const std::string& lowerName) {
            if (!hideHeadgear) {
                return false;
            }
            return isHair(lowerName) ? !visibleHair : headgearLeftOut;
        };
        ForEachGeometry(faceNode, [&](RE::BSGeometry* geometry, bool visible) {
            const char* name = geometry->name.c_str();
            if (IsOverlayName(name)) {
                return;  // RaceMenu overlays: collected below
            }
            const std::string lowerName = Lower(name ? name : "");
            const bool inFaceGen = !out.faceGenHead.empty() && lowerName.find('|') == std::string::npos;
            const bool restore = shownWithoutHelmet(lowerName);
            if (restore && !visible) {
                visible = true;  // hidden by the helmet we're leaving out
            }
            if (replacedByWig(lowerName, geometry, visible)) {
                visible = false;  // under the wig or hood shown in the hair slot
            }
            if (!visible || (!DrawnLive(geometry) && !restore)) {
                ++out.skippedHeadParts;
                if (inFaceGen) {
                    out.hidden.push_back({out.faceGenHead, name ? name : ""});  // e.g. hair under a helmet
                }
                return;
            }
            if (inFaceGen) {
                ++out.headParts;
                out.headPartNotes.push_back(std::format("{} -> FaceGen head {}", name ? name : "?", out.faceGenHead));
                NoteHairTint(out, geometry, out.faceGenHead, name ? name : "");
                if (!out.skinTint) {
                    out.skinTint = MaterialTint(geometry, RE::BSShaderMaterial::Feature::kFaceGenRGBTint);
                }
                if (Settings::Get().liveTextureCapture > 0) {
                    if (RE::BSLightingShaderMaterialBase* material = MaterialOf(geometry); material && material->diffuseTexture) {
                        out.liveTextures.push_back({out.faceGenHead, name ? name : "", 0, material->diffuseTexture});
                    }
                }
                if (withTextures) {
                    ShapeTextures entry{out.faceGenHead, name ? name : "", LiveTexturePaths(geometry)};
                    if (hasAnyPath(entry)) {
                        out.textures.push_back(std::move(entry));
                    }
                }
                return;
            }
            const auto own = ownParts.find(lowerName);
            RE::BGSHeadPart* headPart = own != ownParts.end() ? own->second : GlobalHeadPartByName(lowerName);
            if (!headPart) {
                // Transmog mods (Fitting Room: "FR|HairName") prefix the shape
                // name; the part after the last '|' is the head part's editor ID.
                if (const std::size_t bar = lowerName.rfind('|'); bar != std::string::npos && bar + 1 < lowerName.size()) {
                    const std::string stripped = lowerName.substr(bar + 1);
                    const auto ownStripped = ownParts.find(stripped);
                    headPart = ownStripped != ownParts.end() ? ownStripped->second : GlobalHeadPartByName(stripped);
                }
            }
            const char* model = headPart ? headPart->GetModel() : nullptr;
            if (!model || !model[0]) {
                out.unresolvedHeadParts.emplace_back(name ? name : "?");
                return;
            }
            if (IsCollisionProxy(model)) {
                ++out.skippedHeadParts;
                return;
            }
            if (!addPath(model)) {
                return;
            }
            ++out.headParts;
            out.headPartShapes.emplace_back(model, name ? name : "");
            {
                const std::array<std::string, 8> loaded = LoadedTextureNames(geometry);
                RE::BSShaderMaterial* raw = RawMaterialOf(geometry);
                const std::string& diffuse = loaded[0];
                out.headPartNotes.push_back(std::format(
                    "{} -> {} | feature {} | loaded diffuse '{}' {}", name ? name : "?", model,
                    raw ? static_cast<int>(raw->GetFeature()) : -1, diffuse,
                    diffuse.empty() ? "(none)" : (TextureExists(diffuse) ? "(used)" : "(not a file: runtime texture, NIF default used)")));
            }
            NoteHairTint(out, geometry, model, std::string());
            if (const auto tint = MaterialTint(geometry, RE::BSShaderMaterial::Feature::kHairTint)) {
                out.headPartNotes.back() += std::format(" | hair colour {:.2f}, {:.2f}, {:.2f}", tint->red, tint->green, tint->blue);
            }
            if (Settings::Get().liveTextureCapture > 0) {
                if (RE::BSLightingShaderMaterialBase* material = MaterialOf(geometry); material && material->diffuseTexture) {
                    out.liveTextures.push_back({model, std::string(), 0, material->diffuseTexture});
                }
            }
            if (!out.skinTint) {
                out.skinTint = MaterialTint(geometry, RE::BSShaderMaterial::Feature::kFaceGenRGBTint);
            }
            if (withTextures) {
                ShapeTextures entry{model, std::string(), LiveTexturePaths(geometry)};
                if (hasAnyPath(entry)) {
                    out.textures.push_back(std::move(entry));
                }
            }
        });
    }
    if (Settings::Get().raceMenuOverlays) {
        ReadOverlays(actor, out);
    }
    // The player's head (and NPCs with no FaceGen NIF) is built at runtime:
    // its makeup, lipstick and warpaint live only in the live FaceGen tint
    // texture. NPCs with a FaceGen NIF keep the baked FaceTint DDS instead.
    if (!HasFaceTintFile(out.faceGenHead)) {
        ReadFaceTint(actor, out);
    }
    return !out.nifPaths.empty();
}

std::uint64_t LiveOutfit::Signature(RE::Actor* actor, const Filter& filter, std::vector<std::uint64_t>* parts) {
    RE::BipedAnim* biped = ThirdPersonBiped(actor);
    if (parts) {
        parts->clear();
    }
    if (!biped) {
        return 0;
    }
    std::uint64_t total = 0;
    std::uint64_t hash = 0;  // the current part's own hash
    auto endPart = [&]() {
        if (parts) {
            parts->push_back(hash);
        }
        Mix(total, hash);
        hash = 0;
    };
    auto mixGeometry = [&](RE::BSGeometry* geometry, bool visible) {
        MixText(hash, geometry->name.c_str());
        Mix(hash, visible && DrawnLive(geometry) ? 1 : 0);
        RE::BSLightingShaderMaterialBase* material = MaterialOf(geometry);
        MixText(hash, material ? SourceName(material->diffuseTexture) : nullptr);
        if (Settings::Get().fittingRoomDyes && material) {
            Mix(hash, reinterpret_cast<std::uintptr_t>(material->diffuseTexture.get()));
        }
        // Face paint (RaceMenu warpaint, BG3 makeup, ...) lives in the face's
        // tint texture, which RaceMenu rebuilds after a save loads.
        if (material && material->GetFeature() == RE::BSShaderMaterial::Feature::kFaceGen) {
            const auto* faceGen = static_cast<RE::BSLightingShaderMaterialFacegen*>(material);
            RE::NiSourceTexture* tintTexture = faceGen->tintTexture.get();
            Mix(hash, reinterpret_cast<std::uintptr_t>(tintTexture));
            Mix(hash, reinterpret_cast<std::uintptr_t>(tintTexture ? tintTexture->rendererTexture : nullptr));
        }
        // Hair colour: RaceMenu sets it a moment after a save loads, so a
        // portrait built first would keep the default (often black) colour.
        if (const auto tint = MaterialTint(geometry, RE::BSShaderMaterial::Feature::kHairTint)) {
            for (float channel : {tint->red, tint->green, tint->blue}) {
                Mix(hash, std::isfinite(channel) ? static_cast<std::uint64_t>(std::clamp(channel, 0.0f, 4.0f) * 255.0f) : 0);
            }
        }
    };
    for (std::size_t index = 0; index < ArmourSlotCount; ++index) {
        const RE::BIPOBJECT& object = biped->objects[index];
        // No armour addon: a left-hand weapon or staff sits in the shield slot
        // this way. The portrait never draws it, so it hashes as empty too.
        const bool noAddon = !object.addon;
        if (noAddon || object.part) {
            const char* model = object.part ? object.part->GetModel() : nullptr;
            if (noAddon || (model && model[0] && LeftOutReason(object, index, model, filter))) {
                // Not in the portrait: hash it exactly like an empty slot, so
                // equipping or removing it (a shield, a weapon) changes nothing.
                Mix(hash, 0);
                MixText(hash, nullptr);
                Mix(hash, 0);
                endPart();
                continue;
            }
        }
        Mix(hash, object.addon ? object.addon->GetFormID() : 0);
        MixText(hash, object.part ? object.part->GetModel() : nullptr);
        const bool shown = object.partClone && !object.partClone->GetAppCulled();
        Mix(hash, shown ? 1 : 0);
        if (shown) {
            ForEachGeometry(object.partClone.get(), mixGeometry);
        }
        endPart();
    }
    if (RE::BSFaceGenNiNode* faceNode = actor->GetFaceNodeSkinned()) {
        ForEachGeometry(faceNode, mixGeometry);
    }
    // RaceMenu overlays: their texture, colour and strength.
    if (Settings::Get().raceMenuOverlays) {
        Capture overlays;
        ReadOverlays(actor, overlays);
        for (const ShapeOverlay& overlay : overlays.overlays) {
            MixText(hash, overlay.name.c_str());
            MixText(hash, overlay.diffuse.c_str());
            for (float channel : {overlay.tint.red, overlay.tint.green, overlay.tint.blue, overlay.alpha}) {
                Mix(hash, std::isfinite(channel) ? static_cast<std::uint64_t>(std::clamp(channel, 0.0f, 4.0f) * 255.0f) : 0);
            }
        }
    }
    endPart();
    return total;
}
