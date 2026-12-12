// SPDX-License-Identifier: GPL-3.0-or-later
// Optional Mesh Rendering Framework bridge. The NPC record is read on the game
// thread, then a low-priority worker builds and saves the portrait. With the
// patched MRF build (Live Portraits) the expensive build uses
// MRF_PrepareByNifPathSet and is adopted on the game thread; with the public
// 1.8 build the worker uses the base path set API and only briefly serialises
// with MRF's 10 ms render tick.
//
// Framing follows Live Portraits (TundraVII, GPL-3.0): camera at y=+320,
// subject at y=-500, 130-unit half-span; 16 units of head/shoulder height and
// a fallback focus 13 units below the top of the FaceGen mesh.

#include "OME/PortraitRender.h"

#include "OME/Config.h"
#include "OME/LiveOutfit.h"
#include "OME/PortraitSettings.h"
#include "OME/State.h"

#include <RE/A/Actor.h>
#include <RE/B/BGSColorForm.h>
#include <RE/B/BSFaceGenAnimationData.h>
#include <RE/B/BSFaceGenNiNode.h>
#include <RE/P/ProcessLists.h>
#include <RE/T/TESDataHandler.h>
#include <RE/B/BGSHeadPart.h>
#include <RE/B/BSResourceNiBinaryStream.h>
#include <RE/T/TESNPC.h>
#include <RE/T/TESRace.h>
#include <SKSE/Logger.h>

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <vector>

#include <NifFile.hpp>
#include <Shaders.hpp>

#include "MeshRenderingFrameworkAPI.h"

namespace
{
    constexpr float         kHalfHeight = 16.0f;
    constexpr float         kFocusBelowTop = 13.0f;
    constexpr float         kFaceFocusOffset = 0.0f;
    constexpr float         kHumanHeadWidth = 12.6f;
    constexpr float         kPlaneY = -500.0f;
    constexpr float         kPlaneHalfSpan = 130.0f;
    constexpr float         kSaturation = 1.0f;
    constexpr float         kContrast = 1.08f;
    constexpr float         kExposure = 1.0f;
    constexpr float         kOutputGamma = 1.0f;
    constexpr std::uint32_t kToneMapping = 1;
    constexpr std::uint32_t kMsaa = 4;
    constexpr float         kSkinSoftness = 0.5f;
    constexpr float         kSkinSpecular = 0.35f;
    constexpr float         kHairShine = 1.0f;
    constexpr float         kEyeReflection = 0.25f;
    // Live Portraits includes the displayed outfit and skin, not just the
    // FaceGen head. Flip this off to fall back to head-only portraits.
    constexpr bool          kIncludeOutfit = true;
    // Bump when the rendering pipeline changes (lights, framing, MRF, seam
    // handling, outfit capture). Stored signatures no longer match and the
    // portrait regenerates once while the old PNG stays visible.
    constexpr std::uint32_t kPortraitRenderVersion = 22;

    struct RigLight
    {
        float direction[3];
        float color[3];
        float strength;
    };

    // Live Portraits' default [Lighting] rig (Settings.h: kCustom, "Studio").
    constexpr RigLight kKeyLight{ { 0.60f, 0.70f, 0.55f },
        { 1.00f, 0.84f, 0.66f }, 3.2f };
    constexpr RigLight kFillLight{ { -0.75f, 0.60f, 0.00f },
        { 0.55f, 0.62f, 0.75f }, 0.8f };
    constexpr RigLight kRimLight{ { -0.55f, -0.75f, 0.55f },
        { 1.00f, 0.75f, 0.50f }, 2.0f };
    constexpr RigLight kRigLights[] = { kKeyLight, kFillLight, kRimLight };
    constexpr auto          kRetryDelay = std::chrono::minutes(5);
    constexpr auto          kJobCooldown = std::chrono::milliseconds(150);
    constexpr auto          kBaseJobCooldown = std::chrono::milliseconds(600);

    [[nodiscard]] HMODULE Module()
    {
        if (const auto module = GetModuleHandleW(L"MeshRenderingFramework.dll")) {
            return module;
        }
        return GetModuleHandleW(L"MeshRenderingFramework");
    }

    template <class T>
    [[nodiscard]] T Proc(const char* a_name)
    {
        const auto module = Module();
        return module ? reinterpret_cast<T>(GetProcAddress(module, a_name)) :
                        nullptr;
    }

    using CreateFn = decltype(
        &MeshRenderingFrameworkAPI::Internal::IMesh_CreateByNifPathSet);
    using SaveFn = decltype(&MeshRenderingFrameworkAPI::Internal::IMesh_Save);
    using DeleteFn = decltype(&MeshRenderingFrameworkAPI::Internal::IMesh_Delete);
    using PrepareFn = void*(*)(const char* const*, std::uint32_t,
        const char* const*, std::uint32_t, std::uint32_t, std::uint32_t, float);
    using AdoptFn = MeshRenderingFrameworkAPI::Internal::IMesh*(*)(void*);
    using DiscardFn = void (*)(void*);
    using HairTintFn = bool(__stdcall*)(MeshRenderingFrameworkAPI::Internal::IMesh*,
        float, float, float);
    using AmbientFn = bool(__stdcall*)(MeshRenderingFrameworkAPI::Internal::IMesh*,
        float, float, float);
    using AntialiasFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, std::uint32_t);
    using SkinShadingFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, float, float);
    using HairShadingFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, float);
    using EnvMultiplierFn = std::uint32_t(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*, float);
    using ToneMappingFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, std::uint32_t);
    using FaceBoundsFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, float*, float*);
    using ClearLightsFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*);
    using AddLightFn = MeshRenderingFrameworkAPI::Internal::ILight*(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, float, float, float,
        float, float, float, float);
    using ExposureFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, float);
    using ColorGradingFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, float, float);
    using OutputGammaFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, float);
    using SetTextureSetFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*,
        const char* const*, std::uint32_t, bool, bool);
    using HideShapesBelowFn = std::uint32_t(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, float);
    using ShapeAliasFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*,
        std::uint32_t, const char*);
    using ShapeDyeFn = std::uint32_t(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*, const char*,
        int, float, float, float);
    using ShapeMaterialFn = std::uint32_t(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*, const char*,
        float, float, float, float, float, float, std::uint32_t);
    using ShapeOverlayFn = std::uint32_t(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*, const char*,
        std::uint32_t, std::uint32_t, const char*, std::uint32_t, float,
        float, float, float);
    using LiveMorphAliasFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*, const char*);
    using ShapeVisibleFn = std::uint32_t(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*, const char*,
        bool);
    using ShapeTexturePathsFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*, const char*,
        const char* const*, std::uint32_t);
    using ShapeHairTintFn = std::uint32_t(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*, const char*,
        float, float, float);
    using ShapesVisibleMatchingFn = std::uint32_t(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, const char*, bool);
    using BodyWeightFn = void(__stdcall*)(float);
    using FaceMorphSourceFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, RE::Actor*);
    using FaceTintPixelsFn = bool(__stdcall*)(
        MeshRenderingFrameworkAPI::Internal::IMesh*, std::uint32_t,
        std::uint32_t, std::uint32_t, const void*, std::uint32_t,
        std::uint32_t);

    struct Api
    {
        CreateFn  create{};
        SaveFn    save{};
        DeleteFn  del{};
        PrepareFn prepare{};
        AdoptFn   adopt{};
        DiscardFn discard{};
        HairTintFn hairTint{};
        AmbientFn ambient{};
        AntialiasFn antialias{};
        SkinShadingFn skinShading{};
        HairShadingFn hairShading{};
        EnvMultiplierFn envMultiplier{};
        ToneMappingFn toneMapping{};
        FaceBoundsFn  faceBounds{};
        ClearLightsFn clearLights{};
        AddLightFn    addLight{};
        ExposureFn    exposure{};
        ColorGradingFn colorGrading{};
        OutputGammaFn outputGamma{};
        SetTextureSetFn setTextureSet{};
        HideShapesBelowFn hideShapesBelow{};
        ShapeAliasFn shapeAlias{};
        ShapeDyeFn shapeDye{};
        ShapeMaterialFn shapeMaterial{};
        ShapeOverlayFn shapeOverlay{};
        LiveMorphAliasFn liveMorphAlias{};
        ShapeVisibleFn shapeVisible{};
        ShapeTexturePathsFn shapeTexturePaths{};
        ShapeHairTintFn shapeHairTint{};
        ShapesVisibleMatchingFn shapesVisibleMatching{};
        BodyWeightFn setBodyWeight{};
        FaceMorphSourceFn faceMorphSource{};
        FaceTintPixelsFn faceTintPixels{};
    };

    Api               g_api;
    std::atomic<bool> g_probed{ false };
    std::uint32_t     g_extensionLevel{ 0 };

    struct Job
    {
        enum class State
        {
            Queued,
            Working,
            Prepared,
            Saved,
            Failed,
            Canceled
        };

        std::uint32_t formID{ 0 };
        std::uint32_t size{ 256 };
        std::vector<std::string> paths;
        std::string faceGenPath;
        std::string skeletonPath;
        std::string patchedResourcePath;
        std::filesystem::path patchedNifPath;
        std::filesystem::path finalPath;
        std::filesystem::path tempPath;
        float bodyTint[3]{ 1.0f, 1.0f, 1.0f };
        bool useBodyTint{ false };
        float hairTint[3]{ 1.0f, 1.0f, 1.0f };
        bool useHairTint{ false };
        float bodyWeight{ 1.0f };
        bool female{ false };
        bool hideFaceGenHair{ false };
        std::vector<std::string> hiddenFaceGenShapes;
        std::uint64_t signature{ 0 };
        std::vector<MeshRenderingFrameworkAPI::Internal::NpcTextureOverride>
            textureOverrides;
        LiveOutfit::Capture capture;
        bool hasCapture{ false };
        bool skeletonPatched{ false };
        State state{ State::Queued };
        void* prepared{ nullptr };
        bool canceled{ false };
    };

    std::mutex g_mutex;
    std::condition_variable g_cv;
    std::deque<std::shared_ptr<Job>> g_jobs;
    std::unordered_map<std::uint32_t, std::shared_ptr<Job>> g_byId;
    std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point>
        g_retryAfter;
    bool g_workerStarted{ false };

    [[nodiscard]] std::string NormalizeResourcePath(std::string a_path)
    {
        std::replace(a_path.begin(), a_path.end(), '/', '\\');
        while (!a_path.empty() && a_path.front() == '\\') {
            a_path.erase(a_path.begin());
        }
        std::string lower = a_path;
        std::transform(lower.begin(), lower.end(), lower.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower.rfind("meshes\\", 0) != 0) {
            a_path.insert(0, "meshes\\");
        }
        return a_path;
    }

    void NormalizeCapturePath(std::string& a_path)
    {
        if (!a_path.empty()) {
            a_path = NormalizeResourcePath(std::move(a_path));
        }
    }

    // LiveOutfit reports model paths the way the game stores them. MRF is
    // handed normalised "meshes\\..." paths, so every per-shape key must be
    // normalised the same way or SetShapeTexturePaths/Visible silently miss.
    void NormalizeCapturePaths(LiveOutfit::Capture& a_capture)
    {
        for (auto& path : a_capture.nifPaths) {
            NormalizeCapturePath(path);
        }
        NormalizeCapturePath(a_capture.faceGenHead);
        for (auto& entry : a_capture.textures) {
            NormalizeCapturePath(entry.nifPath);
        }
        for (auto& entry : a_capture.hidden) {
            NormalizeCapturePath(entry.nifPath);
        }
        for (auto& entry : a_capture.liveTextures) {
            NormalizeCapturePath(entry.nifPath);
        }
        for (auto& entry : a_capture.hairTints) {
            NormalizeCapturePath(entry.nifPath);
        }
        for (auto& entry : a_capture.dyes) {
            NormalizeCapturePath(entry.nifPath);
        }
        for (auto& entry : a_capture.materials) {
            NormalizeCapturePath(entry.nifPath);
        }
        for (auto& entry : a_capture.aliases) {
            NormalizeCapturePath(entry.nifPath);
        }
        for (auto& [model, liveName] : a_capture.headPartShapes) {
            NormalizeCapturePath(model);
        }
    }

    struct PortraitPaths
    {
        std::uint32_t size{ 256 };
        std::filesystem::path finalPath;
        std::filesystem::path tempPath;
        std::filesystem::path signaturePath;
    };

    [[nodiscard]] bool ResolvePortraitPaths(std::uint32_t a_formID,
        PortraitPaths& a_paths)
    {
        const auto user = OME::Config::Directory();
        if (!user) {
            return false;
        }
        a_paths.size =
            OME::Config::Get().portraits.resolution >= 384 ? 512 : 256;
        const auto dir = *user / "portraits" / "generated";
        a_paths.finalPath = dir /
            std::format("{:08X}_{}.png", a_formID, a_paths.size);
        a_paths.tempPath = dir /
            std::format("{:08X}_{}.tmp.png", a_formID, a_paths.size);
        a_paths.signaturePath = a_paths.finalPath;
        a_paths.signaturePath.replace_extension(".sig");
        return true;
    }

    [[nodiscard]] bool ReadSignature(
        const std::filesystem::path& a_path, std::uint64_t& a_signature)
    {
        std::ifstream input(a_path);
        if (!input) {
            return false;
        }
        std::string text;
        std::getline(input, text);
        try {
            std::size_t consumed = 0;
            a_signature = std::stoull(text, &consumed, 16);
            return consumed == text.size();
        } catch (...) {
            return false;
        }
    }

    [[nodiscard]] bool WriteSignature(
        const std::filesystem::path& a_path, std::uint64_t a_signature)
    {
        std::ofstream output(a_path, std::ios::trunc);
        if (!output) {
            return false;
        }
        output << std::hex << a_signature << '\n';
        return static_cast<bool>(output);
    }

    [[nodiscard]] bool ReadResource(const std::string& a_path,
        std::vector<std::uint8_t>& a_bytes)
    {
        if (a_path.empty()) {
            return false;
        }
        RE::BSResourceNiBinaryStream stream(a_path.c_str());
        if (!stream.good() || !stream.stream || stream.stream->totalSize == 0) {
            return false;
        }
        a_bytes.resize(stream.stream->totalSize);
        return stream.read(reinterpret_cast<char*>(a_bytes.data()),
            stream.stream->totalSize);
    }

    // MugPrep-style fix: FaceGen NIFs store hair/head bone transforms in a
    // space that only the game skeleton resolves. Copy the skeleton's NPC
    // node transforms into the FaceGen copy before MRF renders it.
    [[nodiscard]] bool PatchFaceGenNif(Job& a_job,
        std::string& a_renderPath)
    {
        if (a_job.faceGenPath.empty() || a_job.skeletonPath.empty()) {
            return false;
        }

        const auto facePath = NormalizeResourcePath(a_job.faceGenPath);
        std::vector<std::uint8_t> faceBytes;
        std::vector<std::uint8_t> skeletonBytes;
        if (!ReadResource(facePath, faceBytes)) {
            SKSE::log::warn(
                "OME: portrait {:08X}: could not read FaceGen {}",
                a_job.formID, facePath);
            return false;
        }
        if (!ReadResource(a_job.skeletonPath, skeletonBytes)) {
            SKSE::log::warn(
                "OME: portrait {:08X}: could not read skeleton {}",
                a_job.formID, a_job.skeletonPath);
            return false;
        }

        std::istringstream faceStream(
            std::string(reinterpret_cast<const char*>(faceBytes.data()),
                faceBytes.size()),
            std::ios::binary);
        std::istringstream skeletonStream(
            std::string(reinterpret_cast<const char*>(skeletonBytes.data()),
                skeletonBytes.size()),
            std::ios::binary);
        nifly::NifFile face;
        nifly::NifFile skeleton;
        const int faceLoad = face.Load(faceStream);
        const int skeletonLoad = skeleton.Load(skeletonStream);
        if (faceLoad != 0 || skeletonLoad != 0) {
            SKSE::log::warn(
                "OME: portrait {:08X}: nifly load failed (face {}, "
                "skeleton {})",
                a_job.formID, faceLoad, skeletonLoad);
            return false;
        }

        // Some FaceGen exports use non-breaking spaces or a different
        // bracketed suffix than the skeleton. Match on the letters only:
        // "NPC Head [Head]" -> "npchead".
        const auto boneKey = [](const std::string& a_name) {
            std::string key;
            for (const unsigned char c : a_name) {
                if (c == '[') {
                    break;
                }
                if (!std::isalnum(c)) {
                    continue;
                }
                key.push_back(static_cast<char>(std::tolower(c)));
            }
            return key;
        };

        std::unordered_map<std::string, std::string> skeletonNames;
        for (auto* node : skeleton.GetNodes()) {
            if (node) {
                const std::string name = node->name.get();
                skeletonNames.emplace(boneKey(name), name);
            }
        }

        bool patched = false;
        for (auto* node : face.GetNodes()) {
            if (!node) {
                continue;
            }
            const std::string name = node->name.get();
            if (name.rfind("NPC ", 0) != 0) {
                continue;
            }
            const auto match = skeletonNames.find(boneKey(name));
            if (match == skeletonNames.end()) {
                continue;
            }
            nifly::MatTransform global;
            if (!skeleton.GetNodeTransformToGlobal(match->second, global)) {
                continue;
            }
            auto* parent = face.GetParentNode(node);
            auto local = global;
            if (parent) {
                nifly::MatTransform parentGlobal;
                if (!face.GetNodeTransformToGlobal(parent->name.get(),
                        parentGlobal)) {
                    SKSE::log::warn(
                        "OME: portrait {:08X}: parent transform {} failed",
                        a_job.formID, parent->name.get());
                    continue;
                }
                local = parentGlobal.InverseTransform().ComposeTransforms(
                    global);
            }
            face.SetNodeTransformToParent(name, local);
            patched = true;
        }
        if (!patched) {
            SKSE::log::warn(
                "OME: portrait {:08X}: no matching skeleton bones; "
                "using the original FaceGen NIF",
                a_job.formID);
            return false;
        }

        // With the patched MRF (Live Portraits build), hair colour goes through
        // IMesh_SetHairTint exactly as Live Portraits does; the NIF shader
        // colour stays untouched. The public MRF has no such export, so keep
        // baking the colour into BSLSP_HAIRTINT as a fallback.
        bool hairTintPatched = false;
        if (a_job.useHairTint && !g_api.hairTint) {
            for (auto* shape : face.GetShapes()) {
                if (!shape || !shape->HasShaderProperty()) {
                    continue;
                }
                std::string shapeName = shape->name.get();
                std::transform(shapeName.begin(), shapeName.end(),
                    shapeName.begin(), [](unsigned char c) {
                        return static_cast<char>(std::tolower(c));
                    });
                if (shapeName.find("hair") == std::string::npos) {
                    continue;
                }
                auto* shader = face.GetHeader()
                                   .GetBlock<nifly::BSLightingShaderProperty>(
                                       shape->ShaderPropertyRef()->index);
                if (!shader) {
                    continue;
                }
                shader->hairTintColor = nifly::Vector3{
                    a_job.hairTint[0], a_job.hairTint[1], a_job.hairTint[2]
                };
                hairTintPatched = true;
            }
        }
        if (hairTintPatched) {
            SKSE::log::info(
                "OME: portrait {:08X}: hair tint baked for public MRF "
                "({:.2f}, {:.2f}, {:.2f})",
                a_job.formID, a_job.hairTint[0], a_job.hairTint[1],
                a_job.hairTint[2]);
        }

        if (a_job.hideFaceGenHair) {
            for (auto* shape : face.GetShapes()) {
                if (!shape || !shape->HasShaderProperty()) {
                    continue;
                }
                std::string name = shape->name.get();
                std::string lower = name;
                std::transform(lower.begin(), lower.end(), lower.begin(),
                    [](unsigned char c) {
                        return static_cast<char>(std::tolower(c));
                    });
                if (lower.find("brow") != std::string::npos ||
                    lower.find("beard") != std::string::npos ||
                    lower.find("earring") != std::string::npos ||
                    lower.find("piercing") != std::string::npos ||
                    lower.find("jewel") != std::string::npos) {
                    continue;
                }
                auto* shader = face.GetHeader()
                                   .GetBlock<nifly::BSLightingShaderProperty>(
                                       shape->ShaderPropertyRef()->index);
                if (!shader) {
                    continue;
                }
                if (shader->GetShaderType() == nifly::BSLSP_HAIRTINT ||
                    lower.find("hair") != std::string::npos) {
                    a_job.hiddenFaceGenShapes.push_back(name);
                }
            }
            SKSE::log::info(
                "OME: portrait {:08X}: {} FaceGen hair shape(s) for "
                "headgear",
                a_job.formID, a_job.hiddenFaceGenShapes.size());
        }

        std::error_code ec;
        std::filesystem::create_directories(
            a_job.patchedNifPath.parent_path(), ec);
        if (ec) {
            SKSE::log::warn(
                "OME: portrait {:08X}: could not create {} ({})",
                a_job.formID, a_job.patchedNifPath.parent_path().string(),
                ec.message());
            return false;
        }
        const int saveResult = face.Save(a_job.patchedNifPath);
        if (saveResult != 0) {
            SKSE::log::warn(
                "OME: portrait {:08X}: patched NIF save failed ({})",
                a_job.formID, saveResult);
            return false;
        }
        a_job.skeletonPatched = true;
        a_renderPath = a_job.patchedResourcePath;
        return true;
    }

    void ResolveApi()
    {
        if (g_probed.load(std::memory_order_acquire)) {
            return;
        }
        if (!Module()) {
            return;
        }

        Api api;
        api.create = Proc<CreateFn>("IMesh_CreateByNifPathSet");
        api.save = Proc<SaveFn>("IMesh_Save");
        api.del = Proc<DeleteFn>("IMesh_Delete");
        // IMesh_SetTextureSet appeared with the 1.8 body-tint IMesh layout.
        // Refuse older builds instead of writing past their struct.
        if (!api.create || !api.save || !api.del ||
            !Proc<void*>("IMesh_SetTextureSet")) {
            return;
        }
        api.prepare = Proc<PrepareFn>("MRF_PrepareByNifPathSet");
        api.adopt = Proc<AdoptFn>("IMesh_CreateFromPrepared");
        api.discard = Proc<DiscardFn>("MRF_DiscardPrepared");
        if (!api.prepare || !api.adopt || !api.discard) {
            api.prepare = nullptr;
            api.adopt = nullptr;
            api.discard = nullptr;
        }
        api.hairTint = Proc<HairTintFn>("IMesh_SetHairTint");
        api.ambient = Proc<AmbientFn>("IMesh_SetAmbientColor");
        api.antialias = Proc<AntialiasFn>("IMesh_SetAntialiasing");
        api.skinShading = Proc<SkinShadingFn>("IMesh_SetSkinShading");
        api.hairShading = Proc<HairShadingFn>("IMesh_SetHairShading");
        api.envMultiplier = Proc<EnvMultiplierFn>(
            "IMesh_SetEnvironmentMultiplierMatching");
        api.toneMapping = Proc<ToneMappingFn>("IMesh_SetToneMapping");
        api.faceBounds = Proc<FaceBoundsFn>("IMesh_GetFaceBounds");
        api.clearLights = Proc<ClearLightsFn>("IMesh_ClearLights");
        api.addLight = Proc<AddLightFn>("IMesh_AddLight");
        api.exposure = Proc<ExposureFn>("IMesh_SetExposure");
        api.colorGrading = Proc<ColorGradingFn>("IMesh_SetColorGrading");
        api.outputGamma = Proc<OutputGammaFn>("IMesh_SetOutputGamma");
        api.setTextureSet = Proc<SetTextureSetFn>("IMesh_SetTextureSet");
        api.hideShapesBelow =
            Proc<HideShapesBelowFn>("IMesh_HideShapesBelow");
        api.shapeAlias = Proc<ShapeAliasFn>(
            "IMesh_SetShapeAliasByVertexCount");
        api.shapeDye = Proc<ShapeDyeFn>("IMesh_SetShapeDye");
        api.shapeMaterial = Proc<ShapeMaterialFn>("IMesh_SetShapeMaterial");
        api.shapeOverlay = Proc<ShapeOverlayFn>("IMesh_SetShapeOverlay");
        api.liveMorphAlias =
            Proc<LiveMorphAliasFn>("IMesh_SetLiveMorphAlias");
        api.shapeVisible = Proc<ShapeVisibleFn>("IMesh_SetShapeVisible");
        api.shapeTexturePaths =
            Proc<ShapeTexturePathsFn>("IMesh_SetShapeTexturePaths");
        api.shapeHairTint =
            Proc<ShapeHairTintFn>("IMesh_SetShapeHairTint");
        api.shapesVisibleMatching = Proc<ShapesVisibleMatchingFn>(
            "IMesh_SetShapesVisibleMatching");
        api.setBodyWeight = Proc<BodyWeightFn>("MRF_SetBodyWeight");
        api.faceMorphSource =
            Proc<FaceMorphSourceFn>("IMesh_SetFaceMorphSource");
        api.faceTintPixels =
            Proc<FaceTintPixelsFn>("IMesh_SetFaceTintPixels");

        using ExtensionFn = std::uint32_t (*)();
        if (const auto extension = Proc<ExtensionFn>("MRF_GetExtensionLevel")) {
            g_extensionLevel = extension();
            SKSE::log::info(
                "OME: MRF extension level {} (face bounds {}, lights {})",
                g_extensionLevel, api.faceBounds ? "yes" : "no",
                api.addLight ? "yes" : "no");
        } else {
            g_extensionLevel = 0;
            SKSE::log::info("OME: MRF has no extension exports; public API only");
        }

        g_api = api;
        g_probed.store(true, std::memory_order_release);
    }

    [[nodiscard]] bool HasPrepareApi()
    {
        return g_api.prepare && g_api.adopt && g_api.discard;
    }

    [[nodiscard]] bool ApplyFraming(
        MeshRenderingFrameworkAPI::Internal::IMesh* a_mesh,
        const Job& a_job)
    {
        if (!a_mesh || a_mesh->width == 0 || a_mesh->height == 0) {
            return false;
        }
        const auto aspect = static_cast<float>(a_mesh->width) /
                            static_cast<float>(a_mesh->height);
        const auto midZ = (a_mesh->boundMin.z + a_mesh->boundMax.z) * 0.5f;

        // Exact port of PortraitMesh::Frame (Live Portraits 1.3.7): the face
        // head part's rest-pose bounds anchor the frame, so tall ears,
        // hairstyles or outfits cannot push the face out of shot.
        float faceMin[3]{};
        float faceMax[3]{};
        const bool framedOnFace =
            g_api.faceBounds &&
            g_api.faceBounds(a_mesh, faceMin, faceMax) &&
            std::isfinite(faceMin[0]) && std::isfinite(faceMin[1]) &&
            std::isfinite(faceMin[2]) && std::isfinite(faceMax[0]) &&
            std::isfinite(faceMax[1]) && std::isfinite(faceMax[2]);

        float halfHeight = kHalfHeight;
        float focusOffset = kFaceFocusOffset;
        float headFit = 1.0f;
        if (framedOnFace) {
            const auto width = faceMax[0] - faceMin[0];
            const auto size = width;
            float fit = size / kHumanHeadWidth;
            if (fit > 0.85f && fit < 1.18f) {
                fit = 1.0f;  // human and elf heads keep the framing as set
            }
            headFit = std::isfinite(fit) && size > 1.0f ?
                          std::clamp(fit, 0.4f, 6.0f) :
                          1.0f;
            halfHeight *= headFit;
            focusOffset *= headFit;
        }

        const auto scale = (kPlaneHalfSpan / aspect) / halfHeight;
        const auto focusZ = framedOnFace ?
                                (faceMin[2] + faceMax[2]) * 0.5f +
                                    focusOffset :
                                a_mesh->boundMax.z - kFocusBelowTop +
                                    focusOffset;
        if (!std::isfinite(midZ) || !std::isfinite(focusZ) ||
            !std::isfinite(scale) || scale <= 0.0f) {
            return false;
        }

        // Sideways, centre on the face too, not on the whole mesh: leaning or
        // hip-shot idles put the head off the body's middle. The framework
        // draws rotation * (v * scale) + position, so shift by the face's
        // offset as the yaw turns it (yaw is 0 for ID photos).
        float shiftX = 0.0f;
        if (framedOnFace) {
            const auto faceOffsetX =
                (faceMin[0] + faceMax[0]) * 0.5f -
                (a_mesh->boundMin.x + a_mesh->boundMax.x) * 0.5f;
            shiftX = -faceOffsetX * scale;
        }

        SKSE::log::info(
            "OME: portrait bounds {:08X}: meshZ={:.2f}..{:.2f} "
            "faceZ={:.2f}..{:.2f} focusZ={:.2f} headFit={:.2f} "
            "scale={:.2f} shiftX={:.2f}",
            a_job.formID, a_mesh->boundMin.z, a_mesh->boundMax.z,
            framedOnFace ? faceMin[2] : 0.0f,
            framedOnFace ? faceMax[2] : 0.0f, focusZ, headFit, scale,
            shiftX);

        RE::NiMatrix3 rotation;
        rotation.SetEulerAnglesXYZ(0.0f, 0.0f, 0.0f);
        a_mesh->scale = scale;
        a_mesh->rotation = rotation;
        a_mesh->position =
            RE::NiPoint3{ shiftX, kPlaneY, -(focusZ - midZ) * scale };
        a_mesh->mustUpdate = true;

        // Live Portraits' HideOffFrameShapes: skip geometry entirely below
        // the frame (legs, feet, dropped weapons) before the first render.
        if (g_api.hideShapesBelow) {
            const auto hidden = g_api.hideShapesBelow(
                a_mesh, focusZ - halfHeight * 1.5f);
            if (hidden) {
                SKSE::log::info(
                    "OME: portrait {:08X}: {} shape(s) below frame skipped",
                    a_job.formID, hidden);
            }
        }

        if (a_job.useBodyTint) {
            a_mesh->bodyTintColor[0] = a_job.bodyTint[0];
            a_mesh->bodyTintColor[1] = a_job.bodyTint[1];
            a_mesh->bodyTintColor[2] = a_job.bodyTint[2];
            a_mesh->useBodyTint = true;
        }
        if (a_job.useHairTint && g_api.hairTint) {
            (void)g_api.hairTint(a_mesh, a_job.hairTint[0],
                a_job.hairTint[1], a_job.hairTint[2]);
        }
        if (a_job.hasCapture && g_api.shapeHairTint) {
            for (const auto& tint : a_job.capture.hairTints) {
                (void)g_api.shapeHairTint(a_mesh, tint.nifPath.c_str(),
                    tint.shapeName.empty() ? nullptr :
                                             tint.shapeName.c_str(),
                    tint.color.red, tint.color.green, tint.color.blue);
            }
        }

        // ApplyRig (Live Portraits): custom "Studio" lights, ambient, colour
        // grading, filmic tone curve, exposure and output gamma.
        if (g_api.clearLights) {
            (void)g_api.clearLights(a_mesh);
        }
        if (g_api.addLight) {
            for (const auto& light : kRigLights) {
                if (light.strength <= 0.0f) {
                    continue;
                }
                (void)g_api.addLight(a_mesh, light.direction[0],
                    light.direction[1], light.direction[2], light.color[0],
                    light.color[1], light.color[2], light.strength);
            }
        }
        if (g_api.ambient) {
            (void)g_api.ambient(a_mesh, 0.12f, 0.10f, 0.09f);
        }
        if (g_api.colorGrading) {
            (void)g_api.colorGrading(a_mesh, kSaturation, kContrast);
        }
        if (g_api.toneMapping) {
            (void)g_api.toneMapping(a_mesh, kToneMapping);
        }
        if (g_api.exposure) {
            (void)g_api.exposure(a_mesh, kExposure);
        }
        if (g_api.outputGamma) {
            (void)g_api.outputGamma(a_mesh, kOutputGamma);
        }

        // Live Portraits' quality defaults (Settings.h).
        if (g_api.antialias) {
            (void)g_api.antialias(a_mesh, kMsaa);
        }
        if (g_api.skinShading) {
            (void)g_api.skinShading(a_mesh, kSkinSoftness, kSkinSpecular);
        }
        if (g_api.hairShading) {
            (void)g_api.hairShading(a_mesh, kHairShine);
        }
        if (g_api.envMultiplier) {
            (void)g_api.envMultiplier(a_mesh, "eye", kEyeReflection);
        }
        return true;
    }

    // FinishFromCapture from Live Portraits: aliases first, then per-shape
    // materials, overlays, hidden shapes and file-path texture swaps.
    void ApplyCaptureSetup(const Job& a_job,
        MeshRenderingFrameworkAPI::Internal::IMesh* a_mesh)
    {
        if (!a_job.hasCapture || !a_mesh) {
            return;
        }
        const auto& capture = a_job.capture;

        // The live FaceGen tint mask (skin tone, lip colour, makeup, warpaint)
        // read back on the game thread. MRF renders on its own D3D device, so
        // the game's tint texture can only reach the portrait as pixels.
        if (g_api.faceTintPixels && capture.faceTint) {
            const auto& tint = *capture.faceTint;
            const bool applied = g_api.faceTintPixels(a_mesh, tint.format,
                tint.width, tint.height, tint.pixels.data(), tint.rowPitch,
                tint.rowCount);
            SKSE::log::info(
                "OME: portrait {:08X} live face tint {}x{} format {} "
                "({} bytes) applied={}",
                a_job.formID, tint.width, tint.height, tint.format,
                tint.pixels.size(), applied);
        }

        if (g_api.shapeAlias) {
            for (const auto& alias : capture.aliases) {
                (void)g_api.shapeAlias(a_mesh, alias.nifPath.c_str(),
                    alias.vertexCount, alias.liveName.c_str());
            }
        }
        if (g_api.shapeDye) {
            for (const auto& dye : capture.dyes) {
                (void)g_api.shapeDye(a_mesh, dye.nifPath.c_str(),
                    dye.shapeName.empty() ? nullptr : dye.shapeName.c_str(),
                    dye.mode, dye.color.red, dye.color.green, dye.color.blue);
            }
        }
        if (g_api.shapeMaterial) {
            for (const auto& material : capture.materials) {
                (void)g_api.shapeMaterial(a_mesh, material.nifPath.c_str(),
                    material.shapeName.empty() ? nullptr :
                                                 material.shapeName.c_str(),
                    material.specularColor.red,
                    material.specularColor.green,
                    material.specularColor.blue, material.specularStrength,
                    material.glossiness, material.environmentScale,
                    material.flags);
            }
        }
        if (g_api.shapeOverlay) {
            for (const auto& overlay : capture.overlays) {
                const auto flags = (overlay.face ? 1u : 0u) |
                    static_cast<std::uint32_t>(overlay.tintMode);
                (void)g_api.shapeOverlay(a_mesh, "", "", overlay.vertexCount,
                    overlay.layer, overlay.diffuse.c_str(), flags,
                    overlay.tint.red, overlay.tint.green, overlay.tint.blue,
                    overlay.alpha);
            }
        }
        if (g_api.liveMorphAlias) {
            for (const auto& [model, liveName] : capture.headPartShapes) {
                (void)g_api.liveMorphAlias(a_mesh, model.c_str(),
                    liveName.c_str());
            }
        }
        if (g_api.shapeVisible) {
            for (const auto& hidden : capture.hidden) {
                (void)g_api.shapeVisible(a_mesh, hidden.nifPath.c_str(),
                    hidden.shapeName.empty() ? nullptr :
                                              hidden.shapeName.c_str(),
                    false);
            }
        }
        if (g_api.shapeTexturePaths) {
            for (const auto& entry : capture.textures) {
                std::array<const char*, 8> paths{};
                for (std::size_t index = 0; index < paths.size(); ++index) {
                    paths[index] = entry.paths[index].c_str();
                }
                (void)g_api.shapeTexturePaths(a_mesh, entry.nifPath.c_str(),
                    entry.shapeName.empty() ? nullptr :
                                              entry.shapeName.c_str(),
                    paths.data(), static_cast<std::uint32_t>(paths.size()));
            }
        }
    }

    void ApplyTextureOverrides(Job& a_job,
        MeshRenderingFrameworkAPI::Internal::IMesh* a_mesh)
    {
        if (a_job.hasCapture) {
            return;  // live per-shape texture paths already applied
        }
        if (!g_api.setTextureSet || a_job.textureOverrides.empty()) {
            return;
        }
        for (const auto& overrideEntry : a_job.textureOverrides) {
            std::array<const char*,
                MeshRenderingFrameworkAPI::Internal::NpcTexturePathCount>
                paths{};
            for (std::size_t index = 0; index < paths.size(); ++index) {
                paths[index] =
                    overrideEntry.texturePaths[index].c_str();
            }
            (void)g_api.setTextureSet(a_mesh,
                overrideEntry.nifPath.c_str(), paths.data(),
                static_cast<std::uint32_t>(paths.size()),
                overrideEntry.modelSpaceNormals,
                overrideEntry.includeBodyShape);
        }
    }

    [[nodiscard]] bool SaveAndMove(Job& a_job,
        MeshRenderingFrameworkAPI::Internal::IMesh* a_mesh)
    {
        ApplyCaptureSetup(a_job, a_mesh);
        if (!a_job.hasCapture && g_api.shapesVisibleMatching) {
            constexpr const char* kHeadgearShapes[] = {
                "hood", "helmet", "helm", "hat", "cowl", "mask", "cap",
                "stmf"
            };
            std::uint32_t hiddenHeadgear = 0;
            for (const char* keyword : kHeadgearShapes) {
                hiddenHeadgear += g_api.shapesVisibleMatching(
                    a_mesh, keyword, false);
            }
            if (hiddenHeadgear) {
                SKSE::log::info(
                    "OME: portrait {:08X}: {} headgear shape(s) hidden",
                    a_job.formID, hiddenHeadgear);
            }
        }
        if (!a_job.hasCapture && a_job.hideFaceGenHair &&
            g_api.shapeVisible && !a_job.hiddenFaceGenShapes.empty()) {
            const auto& facePath = a_job.skeletonPatched ?
                a_job.patchedResourcePath :
                a_job.faceGenPath;
            std::uint32_t hidden = 0;
            for (const auto& shapeName : a_job.hiddenFaceGenShapes) {
                hidden += g_api.shapeVisible(a_mesh, facePath.c_str(),
                    shapeName.c_str(), false);
            }
            if (hidden) {
                SKSE::log::info(
                    "OME: portrait {:08X}: {} hair shape(s) hidden under "
                    "headgear",
                    a_job.formID, hidden);
            }
        }
        if (!ApplyFraming(a_mesh, a_job) || !g_api.save) {
            return false;
        }
        ApplyTextureOverrides(a_job, a_mesh);
        if (!g_api.save(a_mesh, a_job.tempPath.string().c_str())) {
            return false;
        }

        std::error_code ec;
        const auto size = std::filesystem::file_size(a_job.tempPath, ec);
        if (ec || size == 0) {
            std::filesystem::remove(a_job.tempPath, ec);
            return false;
        }
        if (!MoveFileExW(a_job.tempPath.c_str(), a_job.finalPath.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            std::filesystem::remove(a_job.tempPath, ec);
            return false;
        }
        if (a_job.signature != 0) {
            auto signaturePath = a_job.finalPath;
            signaturePath.replace_extension(".sig");
            if (!WriteSignature(signaturePath, a_job.signature)) {
                SKSE::log::warn(
                    "OME: portrait {:08X}: could not write signature {}",
                    a_job.formID, signaturePath.string());
            }
        }
        return true;
    }

    void ProcessJob(const std::shared_ptr<Job>& a_job)
    {
        {
            std::lock_guard lock(g_mutex);
            if (a_job->canceled) {
                a_job->state = Job::State::Canceled;
                return;
            }
        }

        std::string renderPath = a_job->faceGenPath;
        if (!renderPath.empty() && PatchFaceGenNif(*a_job, renderPath)) {
            SKSE::log::info("OME: portrait {:08X} skeleton patch applied",
                a_job->formID);
            for (auto& path : a_job->paths) {
                if (path == a_job->faceGenPath) {
                    path = renderPath;
                }
            }
        }
        std::vector<const char*> basePaths{ a_job->paths.front().c_str() };
        std::vector<const char*> attachmentPaths;
        attachmentPaths.reserve(a_job->paths.size() - 1);
        for (std::size_t i = 1; i < a_job->paths.size(); ++i) {
            attachmentPaths.push_back(a_job->paths[i].c_str());
        }

        if (HasPrepareApi()) {
            void* prepared = nullptr;
            try {
                prepared = g_api.prepare(basePaths.data(),
                    static_cast<std::uint32_t>(basePaths.size()),
                    attachmentPaths.data(),
                    static_cast<std::uint32_t>(attachmentPaths.size()),
                    a_job->size, a_job->size, a_job->bodyWeight);
            } catch (...) {
                prepared = nullptr;
            }

            void* discard = nullptr;
            {
                std::lock_guard lock(g_mutex);
                if (a_job->canceled) {
                    discard = prepared;
                    a_job->state = Job::State::Canceled;
                } else {
                    a_job->prepared = prepared;
                    a_job->state = prepared ? Job::State::Prepared :
                                              Job::State::Failed;
                }
            }
            if (discard && g_api.discard) {
                g_api.discard(discard);
            }
            g_cv.notify_all();
            return;
        }

        MeshRenderingFrameworkAPI::Internal::IMesh* mesh = nullptr;
        try {
            if (g_api.setBodyWeight) {
                g_api.setBodyWeight(a_job->bodyWeight);
            }
            mesh = g_api.create(basePaths.data(),
                static_cast<std::uint32_t>(basePaths.size()),
                attachmentPaths.data(),
                static_cast<std::uint32_t>(attachmentPaths.size()),
                a_job->size, a_job->size);
            if (g_api.setBodyWeight) {
                g_api.setBodyWeight(1.0f);
            }
        } catch (...) {
            if (g_api.setBodyWeight) {
                g_api.setBodyWeight(1.0f);
            }
            mesh = nullptr;
        }

        bool saved = false;
        if (mesh) {
            bool canceled = false;
            {
                std::lock_guard lock(g_mutex);
                canceled = a_job->canceled;
                if (canceled) {
                    a_job->state = Job::State::Canceled;
                }
            }
            if (!canceled) {
                saved = SaveAndMove(*a_job, mesh);
            }
            g_api.del(mesh);
        }

        {
            std::lock_guard lock(g_mutex);
            if (a_job->state != Job::State::Canceled) {
                a_job->state = saved ? Job::State::Saved :
                                       Job::State::Failed;
            }
        }
        g_cv.notify_all();
    }

    void WorkerMain()
    {
        (void)SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock lock(g_mutex);
                g_cv.wait(lock, [] {
                    const bool preparedWaiting = std::any_of(
                        g_jobs.begin(), g_jobs.end(), [](const auto& a_job) {
                            return a_job->state == Job::State::Prepared;
                        });
                    if (preparedWaiting) {
                        return false;
                    }
                    return std::any_of(
                        g_jobs.begin(), g_jobs.end(), [](const auto& a_job) {
                            return a_job->state == Job::State::Queued;
                        });
                });
                const auto it = std::find_if(g_jobs.begin(), g_jobs.end(),
                    [](const auto& a_job) {
                        return a_job->state == Job::State::Queued;
                    });
                if (it == g_jobs.end()) {
                    continue;
                }
                job = *it;
                job->state = Job::State::Working;
            }

            ProcessJob(job);
            std::this_thread::sleep_for(HasPrepareApi() ? kJobCooldown :
                                                        kBaseJobCooldown);
        }
    }

    void StartWorkerLocked()
    {
        if (!g_workerStarted) {
            g_workerStarted = true;
            // Deliberately leaked: joining during DLL unload can hang, and the
            // process ending stops the thread anyway.
            auto* worker = new std::thread(WorkerMain);
            (void)worker;
        }
    }

    [[nodiscard]] RE::TESNPC* FaceNpc(RE::TESNPC* a_npc)
    {
        if (!a_npc) {
            return nullptr;
        }
        if (auto* root = a_npc->GetRootFaceNPC()) {
            return root;
        }
        return a_npc;
    }

    // Stable fingerprint of what the portrait should look like. Includes the
    // displayed outfit (live when available, record/default otherwise), head
    // parts, FaceGen, tints, race/sex/level, resolution and renderer version.
    // It deliberately does NOT resolve LVLI variants: the source outfit and
    // level are stable, so a random variant change must not trigger a render.
    [[nodiscard]] std::uint64_t ComputeAppearanceSignature(
        RE::Actor* a_actor, std::uint32_t a_size)
    {
        if (!a_actor) {
            return 0;
        }
        auto* npc = a_actor->GetActorBase();
        if (!npc) {
            return 0;
        }
        auto* race = a_actor->GetRace();
        if (!race) {
            race = npc->GetRace();
        }
        const auto sex = npc->GetSex();
        const auto level = a_actor->GetLevel();

        constexpr std::uint64_t kOffset = 1469598103934665603ull;
        constexpr std::uint64_t kPrime = 1099511628211ull;
        std::uint64_t hash = kOffset;
        const auto mix = [&](std::uint64_t a_value) {
            for (int byte = 0; byte < 8; ++byte) {
                hash ^= (a_value >> (byte * 8)) & 0xFF;
                hash *= kPrime;
            }
        };
        const auto mixString = [&](std::string_view a_text) {
            for (const unsigned char value : a_text) {
                hash ^= value;
                hash *= kPrime;
            }
            hash ^= 0xFF;
            hash *= kPrime;
        };
        const auto mixArmor = [&](RE::TESObjectARMO* a_armor) {
            if (!a_armor) {
                mix(0);
                return;
            }
            mix(a_armor->GetFormID());
            for (auto* addon : a_armor->armorAddons) {
                if (!addon) {
                    continue;
                }
                mix(addon->GetFormID());
                const auto slots = addon->bipedModelData.bipedObjectSlots ?
                    static_cast<std::uint32_t>(
                        *addon->bipedModelData.bipedObjectSlots) :
                    0u;
                mix(slots);
                const char* model = addon->bipedModels[sex].GetModel();
                mixString(model ? model : "");
                auto* textures = addon->skinTextures[sex];
                mix(textures ? textures->GetFormID() : 0);
            }
        };

        mix(kPortraitRenderVersion);
        mix(a_size);
        mix(g_extensionLevel);
        mix(a_actor->GetFormID());
        mix(npc->GetFormID());
        mix(race ? race->GetFormID() : 0);
        mix(static_cast<std::uint32_t>(sex));
        mix(level);
        mix(kIncludeOutfit ? 1 : 0);
        mix(static_cast<std::uint32_t>(npc->weight));

        for (const auto& path :
            MeshRenderingFrameworkAPI::Internal::GetNpcFaceGenPaths(npc)) {
            mixString(path);
        }
        auto* faceNpc = FaceNpc(npc);
        if (faceNpc && faceNpc->headParts) {
            for (std::int8_t index = 0; index < faceNpc->numHeadParts;
                 ++index) {
                auto* part = faceNpc->headParts[index];
                if (!part) {
                    continue;
                }
                mix(part->GetFormID());
                mixString(part->formEditorID.c_str());
                const char* model = part->GetModel();
                mixString(model ? model : "");
            }
        }

        if (npc->defaultOutfit) {
            mix(npc->defaultOutfit->GetFormID());
            for (RE::TESForm* item : npc->defaultOutfit->outfitItems) {
                if (!item) {
                    continue;
                }
                mix(item->GetFormID());
                if (auto* armor = item->As<RE::TESObjectARMO>()) {
                    mixArmor(armor);
                }
            }
        } else {
            mix(0);
        }

        std::vector<RE::FormID> worn;
        for (std::uint32_t slotIndex = 0; slotIndex < 32; ++slotIndex) {
            const auto slot =
                static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(
                    std::uint32_t{ 1 } << slotIndex);
            auto* armor = a_actor->GetWornArmor(slot);
            if (!armor ||
                std::find(worn.begin(), worn.end(), armor->GetFormID()) !=
                    worn.end()) {
                continue;
            }
            worn.push_back(armor->GetFormID());
            mixArmor(armor);
        }

        mixArmor(npc->skin);
        mixArmor(race ? race->skin : nullptr);
        mixArmor(npc->farSkin);

        if (faceNpc && faceNpc->headRelatedData &&
            faceNpc->headRelatedData->hairColor) {
            const auto& hair = faceNpc->headRelatedData->hairColor->color;
            mix(hair.red);
            mix(hair.green);
            mix(hair.blue);
        }
        auto* tintNpc = npc;
        if (tintNpc->bodyTintColor.red == 0 &&
            tintNpc->bodyTintColor.green == 0 &&
            tintNpc->bodyTintColor.blue == 0) {
            if (auto* root = npc->GetRootFaceNPC()) {
                tintNpc = root;
            }
        }
        mix(tintNpc->bodyTintColor.red);
        mix(tintNpc->bodyTintColor.green);
        mix(tintNpc->bodyTintColor.blue);

        if (race) {
            const auto sexIndex = static_cast<std::size_t>(sex);
            const char* skeleton =
                race->skeletonModels[sexIndex].GetModel();
            if (!skeleton || !skeleton[0]) {
                skeleton =
                    race->skeletonModels[RE::SEXES::kMale].GetModel();
            }
            mixString(skeleton ? skeleton : "");
        }

        // Deliberately do not hash LiveOutfit::Signature here: it changes when
        // the actor's 3D/biped loads or culling settles, which caused a second
        // render without an outfit change. The displayed outfit is still read
        // and rendered by LiveOutfit at job time; the record fields above
        // (default outfit, worn armour, head parts, tints, level) are the
        // stable appearance key.

        return hash;
    }

    // Resolved LVLI entries, keyed by actor + list + level. Keeps each NPC's
    // random variant stable across regenerations without recalculating the
    // list. Game thread only (BuildJob).
    std::unordered_map<std::uint64_t, std::vector<RE::TESForm*>>
        g_leveledCache;

    // Appearance signatures are cached briefly so the few UI pushes around a
    // save/3D-load transition cannot enqueue the same portrait twice.
    struct SignatureCacheEntry
    {
        std::uint64_t signature{ 0 };
        std::uint32_t size{ 0 };
        std::chrono::steady_clock::time_point at{};
    };
    std::unordered_map<std::uint32_t, SignatureCacheEntry>
        g_signatureCache;

    void AppendOutfitItem(RE::TESForm* a_item, RE::Actor* a_actor,
        RE::TESNPC* a_npc, RE::TESRace* a_race, RE::SEX a_sex,
        std::uint32_t a_excludedSlots, std::vector<std::string>& a_paths,
        std::uint32_t& a_slots,
        std::vector<MeshRenderingFrameworkAPI::Internal::NpcTextureOverride>&
            a_overrides,
        bool& a_hideHair, int a_depth = 0, bool a_cache = false)
    {
        if (!a_item || a_depth > 4) {
            return;
        }
        if (auto* armor = a_item->As<RE::TESObjectARMO>()) {
            std::string label;
            if (const char* name = armor->GetName()) {
                label = name;
            }
            if (const char* editorID = armor->GetFormEditorID()) {
                label += " ";
                label += editorID;
            }
            std::transform(label.begin(), label.end(), label.begin(),
                [](unsigned char c) {
                    return static_cast<char>(std::tolower(c));
                });
            auto hasHeadgearWord = [&](std::string_view text) {
                return text.find("hood") != std::string_view::npos ||
                       text.find("helmet") != std::string_view::npos ||
                       text.find("helm") != std::string_view::npos ||
                       text.find("cowl") != std::string_view::npos ||
                       text.find("hat") != std::string_view::npos ||
                       text.find("cap") != std::string_view::npos ||
                       text.find("mask") != std::string_view::npos ||
                       text.find("casco") != std::string_view::npos ||
                       text.find("capucha") != std::string_view::npos ||
                       text.find("sombrero") != std::string_view::npos;
            };
            bool headgear = hasHeadgearWord(label);
            if (!headgear) {
                for (auto* addon : armor->armorAddons) {
                    if (!addon) {
                        continue;
                    }
                    const char* model =
                        addon->bipedModels[a_sex].GetModel();
                    if (!model || !model[0]) {
                        continue;
                    }
                    std::string lower = model;
                    std::transform(lower.begin(), lower.end(), lower.begin(),
                        [](unsigned char c) {
                            return static_cast<char>(std::tolower(c));
                        });
                    if (hasHeadgearWord(lower) ||
                        lower.find("stmf") != std::string::npos) {
                        headgear = true;
                        break;
                    }
                }
            }
            // The user wants faces and hair visible; skip hoods, helmets,
            // hats, cowls and masks entirely, even when their modded addon
            // slot masks do not report the head slot.
            if (headgear) {
                return;
            }

            const bool isHelmet =
                label.find("helmet") != std::string::npos ||
                label.find("helm") != std::string::npos ||
                label.find("casco") != std::string::npos;

            const auto excluded = isHelmet ?
                (a_excludedSlots |
                    static_cast<std::uint32_t>(
                        RE::BGSBipedObjectForm::BipedObjectSlot::kHead)) :
                a_excludedSlots;

            if (!isHelmet) {
                for (auto* addon : armor->armorAddons) {
                    if (!addon || !addon->IsValidRace(a_race)) {
                        continue;
                    }
                    const auto slots = addon->bipedModelData.bipedObjectSlots ?
                        static_cast<std::uint32_t>(
                            *addon->bipedModelData.bipedObjectSlots) :
                        0u;
                    if ((slots & static_cast<std::uint32_t>(
                            RE::BGSBipedObjectForm::BipedObjectSlot::kHead)) ==
                        0) {
                        continue;
                    }
                    const char* model =
                        addon->bipedModels[a_sex].GetModel();
                    if (model && model[0]) {
                        a_hideHair = true;
                        break;
                    }
                }
            }
            a_slots |= MeshRenderingFrameworkAPI::Internal::
                           AppendArmorModelPaths(
                               armor, a_race, a_sex, a_paths, excluded,
                               false, &a_overrides, false, a_npc);
            return;
        }
        auto* leveled = a_item->As<RE::TESLevItem>();
        if (!leveled) {
            return;
        }

        // Default outfits often store clothing as LVLI, not ARMO. Resolve it
        // for the actor's level the same way the game does before equipping.
        const auto level = a_actor ?
            a_actor->GetLevel() :
            static_cast<std::uint16_t>(1);
        const auto actorID = a_actor ? a_actor->GetFormID() : 0u;
        std::uint64_t key =
            (static_cast<std::uint64_t>(actorID) << 32) |
            static_cast<std::uint64_t>(leveled->GetFormID());
        key ^= static_cast<std::uint64_t>(level) * 0x9E3779B97F4A7C15ull;

        const auto appendResolved = [&](const std::vector<RE::TESForm*>& forms) {
            for (auto* form : forms) {
                AppendOutfitItem(form, a_actor, a_npc, a_race, a_sex,
                    a_excludedSlots, a_paths, a_slots, a_overrides,
                    a_hideHair, a_depth + 1, a_cache);
            }
        };

        if (a_cache) {
            const auto cached = g_leveledCache.find(key);
            if (cached != g_leveledCache.end()) {
                appendResolved(cached->second);
                return;
            }
        }

        std::vector<RE::TESForm*> resolved;
        RE::BSScrapArray<RE::CALCED_OBJECT> calced;
        leveled->CalculateCurrentFormList(level, 1, calced, 0, false);
        for (const auto& entry : calced) {
            if (entry.form) {
                resolved.push_back(entry.form);
            }
        }
        if (resolved.empty()) {
            // No level-appropriate entry: add every contained armour variant
            // rather than leaving the NPC bare.
            resolved = leveled->GetContainedForms();
        }
        if (a_cache) {
            if (g_leveledCache.size() >= 512) {
                g_leveledCache.clear();
            }
            const auto [inserted, added] =
                g_leveledCache.emplace(key, resolved);
            if (added) {
                appendResolved(inserted->second);
            }
        } else {
            appendResolved(resolved);
        }
    }

    [[nodiscard]] bool BuildJob(RE::Actor* a_actor, Job& a_job)
    {
        auto* npc = a_actor ? a_actor->GetActorBase() : nullptr;
        if (!npc) {
            return false;
        }
        a_job.female = npc->GetSex() == RE::SEX::kFemale;
        a_job.bodyWeight =
            std::clamp(static_cast<float>(npc->weight) / 100.0f, 0.0f, 1.0f);
        SKSE::log::info("OME: portrait {:08X} body weight {:.2f}",
            a_actor->GetFormID(), a_job.bodyWeight);
        const bool cacheOutfit = a_actor &&
            OME::State::InspectManagement(a_actor->GetFormID()).isMilkMaid;

        // Full Live Portraits capture first: the displayed biped (armour,
        // transmog, body, hands, feet), the FaceGen head, live head parts,
        // hidden/culled shapes, per-shape texture paths, dyes, shine and
        // RaceMenu overlays. Falls back to the record collection below when the
        // actor's 3D is not loaded.
        bool captured = false;
        if (kIncludeOutfit && a_actor) {
            LiveOutfit::Filter filter;
            filter.hideHeadgear = true;  // faces and hair stay visible
            LiveOutfit::Capture capture;
            const bool read = LiveOutfit::Read(a_actor, false, capture, filter);
            SKSE::log::info(
                "OME: portrait {:08X} capture read={} paths={} headgear "
                "hidden",
                a_actor->GetFormID(), read, capture.nifPaths.size());
            if (read && !capture.nifPaths.empty()) {
                NormalizeCapturePaths(capture);
                std::vector<std::string> existing;
                existing.reserve(capture.nifPaths.size());
                for (auto& path : capture.nifPaths) {
                    if (MeshRenderingFrameworkAPI::Internal::
                            NifResourceExists(path)) {
                        existing.push_back(std::move(path));
                    }
                }
                capture.nifPaths = std::move(existing);
                if (!capture.nifPaths.empty()) {
                    a_job.faceGenPath = capture.faceGenHead;
                    a_job.capture = std::move(capture);
                    a_job.hasCapture = true;
                    a_job.paths = a_job.capture.nifPaths;
                    captured = true;
                }
            }
        }

        // FaceGen contains the full head. If it is missing, compose the head
        // part NIFs instead. Both lists are read on the game thread and then
        // handed to the worker as plain strings.
        std::string faceGenPath;
        const auto faceGenPaths =
            MeshRenderingFrameworkAPI::Internal::GetNpcFaceGenPaths(npc);
        for (const auto& path : faceGenPaths) {
            if (MeshRenderingFrameworkAPI::Internal::NifResourceExists(path)) {
                faceGenPath = NormalizeResourcePath(path);
                break;
            }
        }

        // Live Portraits builds from the displayed outfit + skin, with the
        // FaceGen head on top. Port the same component list (CreateWholeNpc):
        // outfit first, then uncovered skin, then the patched FaceGen head.
        // The head/hair/circlet/ears/mouth/face-jewellery slots stay on the
        // Hair/wigs stay on the FaceGen head to avoid a double hair layer.
        // Headgear, circlets, ears and face jewellery are worn pieces the
        // game draws, so they must be present in the portrait too (the hood or
        // helmet may cover the neckline). Shields, back gear and tails are not
        // portrait material.
        if (!captured && kIncludeOutfit && !faceGenPath.empty()) {
            if (auto* race = a_actor ? a_actor->GetRace() : npc->GetRace()) {
                const auto sex = npc->GetSex();
                constexpr std::uint32_t kHiddenOutfitSlots =
                    static_cast<std::uint32_t>(
                        RE::BGSBipedObjectForm::BipedObjectSlot::kHead) |
                    static_cast<std::uint32_t>(
                        RE::BGSBipedObjectForm::BipedObjectSlot::kHair) |
                    static_cast<std::uint32_t>(
                        RE::BGSBipedObjectForm::BipedObjectSlot::kLongHair) |
                    static_cast<std::uint32_t>(
                        RE::BGSBipedObjectForm::BipedObjectSlot::kShield) |
                    static_cast<std::uint32_t>(
                        RE::BGSBipedObjectForm::BipedObjectSlot::kModBack) |
                    static_cast<std::uint32_t>(
                        RE::BGSBipedObjectForm::BipedObjectSlot::kTail);

                std::vector<std::string> outfitPaths;
                std::vector<MeshRenderingFrameworkAPI::Internal::
                        NpcTextureOverride>
                    textureOverrides;
                std::uint32_t outfitSlots = 0;
                bool addedOutfit = false;

                // Without live 3D the actor's equipped list can be partial
                // (e.g. boots only) while the game will equip their default
                // outfit on load. Use the default outfit first in that case;
                // it is the outfit the game will actually display.
                const bool hasLive3D =
                    a_actor && a_actor->Get3D(false) != nullptr;
                if (!hasLive3D && npc->defaultOutfit) {
                    for (RE::TESForm* item :
                        npc->defaultOutfit->outfitItems) {
                        AppendOutfitItem(item, a_actor, npc, race, sex,
                            kHiddenOutfitSlots, outfitPaths, outfitSlots,
                            textureOverrides, a_job.hideFaceGenHair, 0,
                            cacheOutfit);
                    }
                    addedOutfit = !outfitPaths.empty();
                }

                if (!addedOutfit && a_actor) {
                    std::vector<RE::TESObjectARMO*> worn;
                    worn.reserve(8);
                    for (std::uint32_t slotIndex = 0; slotIndex < 32;
                         ++slotIndex) {
                        const auto slot =
                            static_cast<
                                RE::BGSBipedObjectForm::BipedObjectSlot>(
                                std::uint32_t{ 1 } << slotIndex);
                        auto* armor = a_actor->GetWornArmor(slot);
                        if (!armor ||
                            std::find(worn.begin(), worn.end(), armor) !=
                                worn.end()) {
                            continue;
                        }
                        worn.push_back(armor);
                        outfitSlots |= MeshRenderingFrameworkAPI::Internal::
                                           AppendArmorModelPaths(
                                               armor, race, sex, outfitPaths,
                                               kHiddenOutfitSlots, false,
                                               &textureOverrides, false, npc);
                        addedOutfit = true;
                    }
                }
                if (!addedOutfit && npc->defaultOutfit) {
                    for (RE::TESForm* item :
                        npc->defaultOutfit->outfitItems) {
                        AppendOutfitItem(item, a_actor, npc, race, sex,
                            kHiddenOutfitSlots, outfitPaths, outfitSlots,
                            textureOverrides, a_job.hideFaceGenHair, 0,
                            cacheOutfit);
                    }
                }

                std::uint32_t covered = outfitSlots;
                covered |= MeshRenderingFrameworkAPI::Internal::
                               AppendArmorModelPaths(
                                   npc->skin, race, sex, outfitPaths, covered,
                                   true, &textureOverrides, true, npc);
                covered |= MeshRenderingFrameworkAPI::Internal::
                               AppendArmorModelPaths(
                                   race->skin, race, sex, outfitPaths, covered,
                                   true, &textureOverrides, true, npc);
                covered |= MeshRenderingFrameworkAPI::Internal::
                               AppendArmorModelPaths(
                                   npc->farSkin, race, sex, outfitPaths,
                                   covered, true, &textureOverrides, true,
                                   npc);

                for (const auto& path : outfitPaths) {
                    if (path.empty()) {
                        continue;
                    }
                    const auto normalized = NormalizeResourcePath(path);
                    if (!MeshRenderingFrameworkAPI::Internal::
                            NifResourceExists(normalized)) {
                        SKSE::log::warn(
                            "OME: portrait {:08X}: outfit NIF missing {}",
                            a_actor->GetFormID(), normalized);
                        continue;
                    }
                    if (std::find(a_job.paths.begin(), a_job.paths.end(),
                            normalized) == a_job.paths.end()) {
                        a_job.paths.emplace_back(normalized);
                    }
                }

                // Texture sets the armor addons actually use (Khajiit fur,
                // skin swaps, outfit recolours). MRF applies these to the
                // matching component before the first render.
                std::vector<MeshRenderingFrameworkAPI::Internal::
                        NpcTextureOverride>
                    uniqueOverrides;
                for (auto& overrideEntry : textureOverrides) {
                    if (overrideEntry.nifPath.empty()) {
                        continue;
                    }
                    overrideEntry.nifPath =
                        NormalizeResourcePath(overrideEntry.nifPath);
                    const auto duplicate = std::find_if(
                        uniqueOverrides.begin(), uniqueOverrides.end(),
                        [&](const auto& a_existing) {
                            return a_existing.nifPath ==
                                   overrideEntry.nifPath;
                        });
                    if (duplicate == uniqueOverrides.end()) {
                        uniqueOverrides.push_back(
                            std::move(overrideEntry));
                    }
                }
                a_job.textureOverrides = std::move(uniqueOverrides);
            }
        }

        if (!captured && !faceGenPath.empty()) {
            a_job.faceGenPath = faceGenPath;
            if (std::find(a_job.paths.begin(), a_job.paths.end(),
                    faceGenPath) == a_job.paths.end()) {
                a_job.paths.push_back(faceGenPath);
            }
        } else if (!captured && npc->headParts) {
            for (std::int8_t i = 0; i < npc->numHeadParts; ++i) {
                auto* headPart = npc->headParts[i];
                if (!headPart) {
                    continue;
                }
                const char* model = headPart->GetModel();
                if (!model || !model[0] ||
                    !MeshRenderingFrameworkAPI::Internal::NifResourceExists(
                        model)) {
                    continue;
                }
                const auto normalized = NormalizeResourcePath(model);
                if (std::find(a_job.paths.begin(), a_job.paths.end(),
                        normalized) == a_job.paths.end()) {
                    a_job.paths.emplace_back(normalized);
                }
            }
        }
        if (a_job.paths.empty()) {
            return false;
        }

        auto* tintNpc = npc;
        if (npc->bodyTintColor.red == 0 && npc->bodyTintColor.green == 0 &&
            npc->bodyTintColor.blue == 0) {
            if (auto* root = npc->GetRootFaceNPC()) {
                tintNpc = root;
            }
        }
        const auto& bodyTint = tintNpc->bodyTintColor;
        if (bodyTint.red != 0 || bodyTint.green != 0 || bodyTint.blue != 0) {
            constexpr float byteToFloat = 1.0f / 255.0f;
            a_job.bodyTint[0] = static_cast<float>(bodyTint.red) * byteToFloat;
            a_job.bodyTint[1] = static_cast<float>(bodyTint.green) * byteToFloat;
            a_job.bodyTint[2] = static_cast<float>(bodyTint.blue) * byteToFloat;
            a_job.useBodyTint = true;
        }

        if (auto* faceNpc = FaceNpc(npc); faceNpc &&
            faceNpc->headRelatedData &&
            faceNpc->headRelatedData->hairColor) {
            const auto& hair = faceNpc->headRelatedData->hairColor->color;
            a_job.hairTint[0] = hair.red / 255.0f;
            a_job.hairTint[1] = hair.green / 255.0f;
            a_job.hairTint[2] = hair.blue / 255.0f;
            a_job.useHairTint = true;
        }

        // Live material colours win over the NPC record: RaceMenu, Fitting
        // Room and similar change them at runtime without touching the record.
        if (a_job.hasCapture) {
            if (a_job.capture.skinTint) {
                a_job.bodyTint[0] = a_job.capture.skinTint->red;
                a_job.bodyTint[1] = a_job.capture.skinTint->green;
                a_job.bodyTint[2] = a_job.capture.skinTint->blue;
                a_job.useBodyTint = true;
            }
            if (a_job.capture.hairTint) {
                a_job.hairTint[0] = a_job.capture.hairTint->red;
                a_job.hairTint[1] = a_job.capture.hairTint->green;
                a_job.hairTint[2] = a_job.capture.hairTint->blue;
                a_job.useHairTint = true;
            }
        }

        const auto data = OME::Config::DataDirectory();
        const auto user = OME::Config::Directory();
        if (!data || !user) {
            return false;
        }
        const auto dir = *user / "portraits" / "generated";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) {
            return false;
        }

        const auto dataRoot =
            data->parent_path().parent_path().parent_path();
        const auto meshDir = dataRoot / "meshes" / "OMilkEconomy" /
                             "portraits";

        a_job.formID = a_actor->GetFormID();
        a_job.size =
            OME::Config::Get().portraits.resolution >= 384 ? 512 : 256;
        a_job.finalPath = dir /
            std::format("{:08X}_{}.png", a_job.formID, a_job.size);
        a_job.tempPath = dir /
            std::format("{:08X}_{}.tmp.png", a_job.formID, a_job.size);
        // Keep the FaceGenData\FaceGeom marker: MRF identifies FaceGen
        // components by this path, then aligns their neck ring to the body
        // (AlignFaceGenToBody) and welds the skin seam normals. A custom
        // "portraits\<id>.nif" path made MRF treat the head as body skin and
        // skip the alignment, which showed as a dark neck seam.
        a_job.patchedNifPath = meshDir / "FaceGenData" / "FaceGeom" /
            std::format("{:08X}.nif", a_job.formID);
        a_job.patchedResourcePath = std::format(
            "meshes\\OMilkEconomy\\portraits\\FaceGenData\\FaceGeom\\"
            "{:08X}.nif",
            a_job.formID);
        std::filesystem::remove(a_job.tempPath, ec);

        if (auto* race = npc->GetRace()) {
            const auto sex = static_cast<std::size_t>(npc->GetSex());
            const char* skeleton = race->skeletonModels[sex].GetModel();
            if (skeleton && skeleton[0]) {
                a_job.skeletonPath = NormalizeResourcePath(skeleton);
            }
        }
        if (a_job.skeletonPath.empty()) {
            a_job.skeletonPath =
                "meshes\\actors\\character\\character assets\\skeleton.nif";
        }
        return true;
    }
}

namespace OME::PortraitRender
{
    bool Available()
    {
        ResolveApi();
        return g_probed.load(std::memory_order_acquire);
    }

    bool Queue(RE::Actor* a_actor)
    {
        if (!a_actor || !Available()) {
            return false;
        }
        const auto id = a_actor->GetFormID();
        {
            std::lock_guard lock(g_mutex);
            if (g_byId.contains(id)) {
                return true;
            }
            const auto retry = g_retryAfter.find(id);
            if (retry != g_retryAfter.end() &&
                std::chrono::steady_clock::now() < retry->second) {
                return false;
            }
        }

        // BuildJob runs here, on the game thread at request time. It resolves
        // the displayed outfit, the per-NPC LVLI cache and the FaceGen paths
        // before the worker is notified, so gameplay never waits on the
        // background render for game data.
        PortraitPaths paths;
        std::uint64_t signature = 0;
        if (ResolvePortraitPaths(id, paths)) {
            const auto now = std::chrono::steady_clock::now();
            const auto cached = g_signatureCache.find(id);
            if (cached != g_signatureCache.end() &&
                cached->second.size == paths.size &&
                now - cached->second.at < std::chrono::seconds(30)) {
                signature = cached->second.signature;
            } else {
                signature =
                    ComputeAppearanceSignature(a_actor, paths.size);
                if (g_signatureCache.size() >= 256) {
                    g_signatureCache.clear();
                }
                g_signatureCache[id] = { signature, paths.size, now };
            }
            std::error_code ec;
            if (signature != 0 &&
                std::filesystem::is_regular_file(paths.finalPath, ec) &&
                !ec) {
                std::uint64_t stored = 0;
                if (ReadSignature(paths.signaturePath, stored) &&
                    stored == signature) {
                    // Appearance unchanged: keep the existing PNG.
                    return false;
                }
            }
        }

        Job job;
        if (!BuildJob(a_actor, job)) {
            std::lock_guard lock(g_mutex);
            g_retryAfter[id] =
                std::chrono::steady_clock::now() + kRetryDelay;
            return false;
        }
        job.signature = signature;
        SKSE::log::info(
            "OME: portrait {:08X} cache ready ({} components, outfit {}, "
            "sig {:016X})",
            id, job.paths.size(), job.hasCapture ? "live" : "record/default",
            signature);
        auto shared = std::make_shared<Job>(std::move(job));
        {
            std::lock_guard lock(g_mutex);
            if (g_byId.contains(id)) {
                return true;
            }
            g_byId[id] = shared;
            g_jobs.push_back(shared);
            StartWorkerLocked();
        }
        g_cv.notify_one();
        SKSE::log::info("OME: queued portrait render for {:08X}", id);
        return true;
    }

    // Debug hook: create Data/SKSE/Plugins/OMilkEconomy/queue_male_test.flag
    // while the management page is open to render one loaded male NPC. Used to
    // compare the neck/body seam against the female 3BA bodies.
    bool QueueTestMale()
    {
        auto* lists = RE::ProcessLists::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!lists || !player) {
            return false;
        }
        RE::Actor* chosen = nullptr;
        lists->ForAllActors([&](RE::Actor* a_actor) {
            if (chosen || !a_actor || a_actor->IsPlayerRef() ||
                a_actor->IsDead()) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            auto* npc = a_actor->GetActorBase();
            if (!npc || npc->GetSex() != RE::SEX::kMale) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            if (a_actor->GetParentCell() != player->GetParentCell() ||
                !a_actor->Get3D(false)) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            if (a_actor->GetWornArmor(
                    RE::BGSBipedObjectForm::BipedObjectSlot::kHead)) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            chosen = a_actor;
            return RE::BSContainer::ForEachResult::kStop;
        });
        if (!chosen) {
            // No loaded male in the current cell: take a unique male from the
            // records. BuildJob then uses the record/default-outfit fallback.
            if (auto* handler = RE::TESDataHandler::GetSingleton()) {
                for (auto* npc : handler->GetFormArray<RE::TESNPC>()) {
                    if (!npc || npc->GetSex() != RE::SEX::kMale) {
                        continue;
                    }
                    auto* actor = npc->GetUniqueActor();
                    if (!actor || actor->IsPlayerRef() || actor->IsDead()) {
                        continue;
                    }
                    chosen = actor;
                    break;
                }
            }
        }
        if (!chosen) {
            SKSE::log::warn("OME: male portrait test: no male found");
            return false;
        }
        SKSE::log::info(
            "OME: male portrait test: {:08X} '{}' race {:08X}",
            chosen->GetFormID(), chosen->GetDisplayFullName(),
            chosen->GetRace() ? chosen->GetRace()->GetFormID() : 0);
        return Queue(chosen);
    }

    bool Poll()
    {
        if (!Available()) {
            return false;
        }
        if (const auto user = OME::Config::Directory()) {
            auto flag = *user / "queue_male_test.flag";
            std::error_code ec;
            if (std::filesystem::is_regular_file(flag, ec) && !ec) {
                std::filesystem::remove(flag, ec);
                (void)QueueTestMale();
            }
        }

        std::shared_ptr<Job> prepared;
        bool savedAny = false;
        {
            std::lock_guard lock(g_mutex);
            const auto now = std::chrono::steady_clock::now();
            for (auto it = g_jobs.begin(); it != g_jobs.end();) {
                const auto& job = *it;
                if (job->state == Job::State::Saved) {
                    savedAny = true;
                    g_byId.erase(job->formID);
                    it = g_jobs.erase(it);
                    continue;
                }
                if (job->state == Job::State::Failed ||
                    job->state == Job::State::Canceled) {
                    g_retryAfter[job->formID] = now + kRetryDelay;
                    g_byId.erase(job->formID);
                    it = g_jobs.erase(it);
                    continue;
                }
                if (job->state == Job::State::Prepared && !prepared) {
                    prepared = job;
                    g_byId.erase(job->formID);
                    it = g_jobs.erase(it);
                    continue;
                }
                ++it;
            }
        }

        bool adopted = false;
        if (prepared) {
            MeshRenderingFrameworkAPI::Internal::IMesh* mesh = nullptr;
            if (prepared->prepared && g_api.adopt) {
                mesh = g_api.adopt(prepared->prepared);
            }
            prepared->prepared = nullptr;
            if (mesh) {
                // RaceMenu/FaceGen sculpts are stored on the live actor. Apply
                // them on the game thread, after the worker prepared the mesh
                // and before framing/saving, so the portrait uses the same face
                // as the character instead of the base FaceGen NIF.
                if (g_api.faceMorphSource) {
                    if (auto* actor =
                            RE::TESForm::LookupByID<RE::Actor>(prepared->formID)) {
                        auto* faceData = actor->GetFaceGenAnimationData();
                        auto* faceNode = actor->GetFaceNodeSkinned();
                        std::uint32_t activeExpression = 0;
                        bool neutralized = false;
                        if (faceData) {
                            activeExpression = faceData->GetActiveExpression();
                            faceData->ClearExpressionOverride();
                            faceData->Reset(0.0f, true, false, false, false);
                            if (faceNode) {
                                faceNode->UpdateBaseMorphs();
                            }
                            neutralized = true;
                        }
                        (void)g_api.faceMorphSource(mesh, actor);
                        if (neutralized && faceData &&
                            activeExpression != 0) {
                            faceData->SetExpressionOverride(
                                activeExpression, 1.0f);
                        }
                        SKSE::log::debug(
                            "OME: portrait {:08X} face morph source applied "
                            "(neutral expression)",
                            prepared->formID);
                    }
                }
                adopted = !prepared->canceled && SaveAndMove(*prepared, mesh);
                if (g_api.del) {
                    g_api.del(mesh);
                }
            }
            if (!adopted) {
                std::lock_guard lock(g_mutex);
                g_retryAfter[prepared->formID] =
                    std::chrono::steady_clock::now() + kRetryDelay;
            }
            SKSE::log::info("OME: portrait for {:08X} {}",
                prepared->formID, adopted ? "saved" : "failed");
        }

        if (prepared) {
            g_cv.notify_all();
        }
        return adopted || savedAny;
    }

    bool IsPending(std::uint32_t a_formID)
    {
        std::lock_guard lock(g_mutex);
        return g_byId.contains(a_formID);
    }

    bool HasPending()
    {
        std::lock_guard lock(g_mutex);
        return !g_jobs.empty();
    }

    void Cancel()
    {
        std::vector<void*> discards;
        {
            std::lock_guard lock(g_mutex);
            for (auto it = g_jobs.begin(); it != g_jobs.end();) {
                const auto& job = *it;
                if (job->state == Job::State::Queued) {
                    g_byId.erase(job->formID);
                    it = g_jobs.erase(it);
                    continue;
                }
                job->canceled = true;
                if (job->state == Job::State::Prepared) {
                    if (job->prepared) {
                        discards.push_back(job->prepared);
                        job->prepared = nullptr;
                    }
                    g_byId.erase(job->formID);
                    it = g_jobs.erase(it);
                    continue;
                }
                ++it;
            }
        }
        for (void* prepared : discards) {
            if (g_api.discard) {
                g_api.discard(prepared);
            }
        }
        g_cv.notify_all();
    }

    void Clear()
    {
        Cancel();
        std::lock_guard lock(g_mutex);
        g_retryAfter.clear();
    }
}
