#pragma once
#include "MeshRenderingFrameworkAPI.h"

#include <array>
#include <map>
#include <atomic>
#include <memory>
#include <unordered_map>
#include <d3d11.h>

class GameAnimation;

struct MeshVertex {
    float position[3]{};
    float normal[3]{};
    float tangent[4]{1.0f, 0.0f, 0.0f, 1.0f};
    float uv[2]{};
    float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
    // Rotation of the model X and Y axes by the current skin pose, so the
    // shader can turn model-space normal maps with the bones.
    float skinAxisX[3]{1.0f, 0.0f, 0.0f};
    float skinAxisY[3]{0.0f, 1.0f, 0.0f};
};

struct MeshBoneFrame {
    RE::NiPoint3 origin{};
    RE::NiPoint3 axisX{};
    RE::NiPoint3 axisY{};
    RE::NiPoint3 axisZ{};
};

struct MeshSkinWeight {
    std::uint32_t vertexIndex = 0;
    std::uint16_t boneIndex = 0;
    float weight = 0.0f;
};

enum class MeshTextureSlot : std::size_t {
    Diffuse,
    Normal,
    Glow,
    Height,
    Environment,
    EnvironmentMask,
    Subsurface,
    Backlight,
    Specular,
    FaceTint,
    Count
};

inline constexpr std::size_t MeshTextureSlotCount = static_cast<std::size_t>(MeshTextureSlot::Count);
inline constexpr std::size_t MeshLightLimit = 8;

struct MeshLight {
    MeshRenderingFrameworkAPI::Internal::ILight* light = nullptr;
    RE::NiPoint3 direction{};
    RE::NiPoint3 color{1.0f, 1.0f, 1.0f};
    float strength = 1.0f;
};

enum class MeshAlphaMode {
    Opaque,
    Cutout,
    Blend
};

struct MeshMaterialConstants {
    float alphaThreshold = -1.0f;
    float materialAlpha = 1.0f;
    float blendEnabled = 0.0f;
    float specularStrength = 0.0f;
    float specularColor[3]{1.0f, 1.0f, 1.0f};
    float glossiness = 16.0f;
    float emissiveColor[3]{};
    float emissiveMultiple = 0.0f;
    float tintColor[3]{1.0f, 1.0f, 1.0f};
    float environmentScale = 0.0f;
    float uvScale[2]{1.0f, 1.0f};
    float uvOffset[2]{};
    float parallaxScale = 0.0f;
    float backlightPower = 0.0f;
    float rimlightPower = 2.0f;
    float auxiliaryMapMode = 0.0f;
    float hasNormalMap = 0.0f;
    float hasHeightMap = 0.0f;
    float hasEnvironmentMap = 0.0f;
    float hasEnvironmentMask = 0.0f;
    float hasSubsurfaceMap = 0.0f;
    float hasBacklightMap = 0.0f;
    float hasSpecularMap = 0.0f;
    float modelSpaceNormals = 0.0f;
    float useVertexColors = 1.0f;
    float useVertexAlpha = 1.0f;
    float emissiveEnabled = 0.0f;
    float specularEnabled = 1.0f;
    float hasAuxiliaryMap = 0.0f;
    float hasFaceTintMap = 0.0f;
    float faceOrSkin = 0.0f;
    float hairMaterial = 0.0f;
    float skinTinted = 0.0f;
    float useBodyTint = 0.0f;
    // 1 when tintColor is a caller-supplied hair colour to multiply directly,
    // rather than a NIF tint gated by the auxiliary mask.
    float directHairTint = 0.0f;
    // Skin parts: wrap the light/shadow transition (0 = hard Lambert).
    float skinSoftness = 0.0f;
    float bodyTintColor[3]{1.0f, 1.0f, 1.0f};
    // Skin parts: multiplier on specular (1 = unchanged).
    float skinSpecularScale = 1.0f;
    // NIF double-sided flag: otherwise faces seen from behind are skipped.
    float doubleSided = 1.0f;
    float materialPadding[3]{};
};

static_assert(sizeof(MeshMaterialConstants) % 16 == 0);

// Caller-supplied texture for one slot of a part (e.g. a runtime-baked dye
// read back from the game). Pixels live on the CPU until the texture is
// created on the private device, then are freed.
struct MeshPixelOverride {
    std::size_t slot = 0;  // MeshTextureSlot index
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t rowPitch = 0;
    std::vector<std::uint8_t> pixels;
    ID3D11ShaderResourceView* view = nullptr;
};

// A RaceMenu / NiOverride overlay (makeup, tattoo, body paint): a texture
// blended over a part, drawn on the part's own geometry so it follows its
// morphs and pose.
struct MeshOverlay {
    std::uint32_t layer = 0;  // drawn in ascending order
    std::string diffusePath;
    ID3D11ShaderResourceView* view = nullptr;
    bool loadAttempted = false;
    std::uint32_t flags = 0;  // MeshOverlayFlag* bits
    float tint[3]{1.0f, 1.0f, 1.0f};
    float alpha = 1.0f;
};
constexpr std::uint32_t MeshOverlayFlagFaceOnly = 1u;      // only FaceGen (head) parts
constexpr std::uint32_t MeshOverlayFlagRgbTint = 2u;       // tinted like the game's RGB-tint material
constexpr std::uint32_t MeshOverlayFlagMultiplyTint = 4u;  // tinted like its hair-tint material (multiply)

struct MeshPart {
    std::string shapeName;
    std::string sourcePath;
    std::vector<MeshVertex> vertices;
    std::vector<std::uint16_t> indices;
    std::array<std::string, MeshTextureSlotCount> texturePaths;
    ID3D11Buffer* vertexBuffer = nullptr;
    ID3D11Buffer* indexBuffer = nullptr;
    std::array<ID3D11ShaderResourceView*, MeshTextureSlotCount> textureViews{};
    std::array<bool, MeshTextureSlotCount> textureLoadAttempted{};
    MeshAlphaMode alphaMode = MeshAlphaMode::Opaque;
    float alphaThreshold = -1.0f;
    float materialAlpha = 1.0f;
    float opacity = 1.0f;  // IMesh_SetShapeOpacity: below 1 the part is drawn in the blended pass
    float specularColor[3]{1.0f, 1.0f, 1.0f};
    float specularStrength = 1.0f;
    float glossiness = 16.0f;
    float emissiveColor[3]{};
    float emissiveMultiple = 1.0f;
    float tintColor[3]{1.0f, 1.0f, 1.0f};
    float environmentScale = 1.0f;
    float uvScale[2]{1.0f, 1.0f};
    float uvOffset[2]{};
    float parallaxScale = 0.0f;
    float backlightPower = 0.0f;
    float rimlightPower = 2.0f;
    float auxiliaryMapMode = 0.0f;
    bool modelSpaceNormals = false;
    bool useVertexColors = true;
    bool useVertexAlpha = true;
    bool emissiveEnabled = false;
    bool specularEnabled = true;
    bool environmentEnabled = false;
    bool faceOrSkin = false;
    bool hairMaterial = false;
    // This shape's own hair colour (the game gives each hair layer its own);
    // else the mesh-wide hair tint applies.
    bool ownHairTint = false;
    float ownHairTintColor[3]{1.0f, 1.0f, 1.0f};
    // A dye on this shape (Fitting Room): 1 = soft-light overlay like the
    // game's RGB-tint material, 2 = multiply like its hair-tint material.
    int dyeMode = 0;
    float dyeColor[3]{1.0f, 1.0f, 1.0f};
    bool doubleSided = true;  // NIF SLSF2_Double_Sided (true when unknown)
    bool skinTinted = false;
    bool faceGenPart = false;
    // Vertices on a seam with another skin shape (neck ring): face morphs leave
    // them in place so the head and body stay joined.
    std::vector<std::uint8_t> seamLocked;
    // Hidden by the caller (e.g. physics collision proxies, culled shapes).
    bool hidden = false;
    // Added onto what's behind it (NIF blend destination ONE, eye cornea /
    // "outer" layers): a black base then adds only its highlights.
    bool additive = false;
    // Community Shaders True PBR material (ParallaxGen / PBR mods; NIF flag
    // SLSF2_Unused01): its texture slots hold PBR maps (RMAOS, coat, fuzz,
    // displacement) the renderer doesn't understand, so only the base colour,
    // normal and emissive maps are used.
    bool truePbr = false;
    // Caller multiplier on environmentScale (e.g. to tame eye reflections).
    float environmentMultiplier = 1.0f;
    std::vector<MeshPixelOverride> pixelOverrides;
    std::vector<MeshOverlay> overlays;  // sorted by layer
    bool vertexBufferDirty = false;
    RE::NiPoint3 center{};
    std::vector<MeshVertex> bindVertices;
    std::vector<MeshVertex> morphBaseVertices;
    std::vector<RE::NiPoint3> morphSourcePositions;
    MeshBoneFrame morphToBindFrame{};
    std::vector<std::string> skinBoneNames;
    std::vector<MeshBoneFrame> bindBoneFrames;
    std::vector<MeshBoneFrame> morphToBindBoneFrames;
    std::vector<MeshSkinWeight> skinWeights;
    // Built on first partial re-skin: skinWeights sorted by vertex, each
    // vertex's range in it, and the vertices each bone influences.
    std::vector<std::uint32_t> skinWeightOffsets;
    std::vector<std::vector<std::uint32_t>> boneVertexLists;

    MeshPart() = default;
    MeshPart(const MeshPart&) = delete;
    MeshPart& operator=(const MeshPart&) = delete;
    MeshPart(MeshPart&& other) noexcept;
    MeshPart& operator=(MeshPart&& other) noexcept;
    ~MeshPart();

    void ResetGpuResources();
};

class Mesh {
private:
    static inline std::atomic<uint64_t> autoIncrement{0};  // meshes may be prepared off the main thread
    static inline uint64_t lightAutoIncrement = 0;
    float boundingRadius = 0.0f;
    RE::NiPoint3 animationCenter{};
    RE::NiMatrix3 animationRotation{};
    std::unique_ptr<GameAnimation> animation;
    float animationPhase = 0.0f;   // applied to the current and any later animation
    float animationSpeed = 1.0f;
    RE::ActorHandle faceMorphActor;
    // Per part: the base morph (live face or TRI) last applied, and named
    // expression morphs added on top of it.
    std::unordered_map<std::size_t, std::vector<RE::NiPoint3>> partBaseDeltas;
    std::unordered_map<std::size_t, std::map<std::string, std::vector<RE::NiPoint3>>> additiveMorphs;
    std::uint32_t nextAttachmentId = 1;
    RE::ActorHandle livePoseActor;
    std::string livePoseAnchor;
    // The last live pose sent, eased towards each new one so small jitter
    // (head tracking, uneven sampling) doesn't make the portrait twitch.
    std::vector<std::string> smoothedPoseNames;
    std::vector<MeshRenderingFrameworkAPI::BoneTransform> smoothedPose;
    std::chrono::steady_clock::time_point smoothedPoseTime{};
    void SmoothLivePose(const std::vector<std::string>& names, std::vector<MeshRenderingFrameworkAPI::BoneTransform>& transforms);
    // When set, only this bone and its descendants follow the live
    // skeleton; the rest of the body keeps the HKX clip.
    std::string livePoseSubtreeRoot;
    // Retarget the HKX clip onto this actor's skeleton: the clip's rotations,
    // the actor's bone positions and scales, plus the actor's extra bones.
    RE::ActorHandle skeletonActor;
    void Fit(RE::NiPoint2 position, RE::NiPoint2 scale);
    void Initialize(uint32_t width, uint32_t height);
    bool Load(const char* nifPath);
    bool ApplyMorphDeltas(MeshPart& part, const std::vector<RE::NiPoint3>& sourceDeltas);
    bool UpdateFaceMorphs();
    bool UpdateLivePose();
    bool UpdateLivePoseSubtree(RE::Actor* actor);
    // Face bones: bones the head parts are weighted to that `names` lacks
    // (rigged heads, facial-animation skeletons). Appends each with its live
    // local transform, with the live chain up to a bone already in the pose.
    // Returns the number appended.
    std::size_t AppendLiveFaceBones(std::vector<std::string>& names, std::vector<std::int16_t>& parents,
                                    std::vector<MeshRenderingFrameworkAPI::BoneTransform>& transforms);
    std::vector<float> lastLiveFaceBones;  // their last transforms, to re-skin only on change
    bool faceBonesLogged = false;

public:
    Mesh(const char* nifPath, uint32_t width, uint32_t height);
    Mesh(
        const char* const* basePaths,
        uint32_t basePathCount,
        const char* const* attachmentPaths,
        uint32_t attachmentPathCount,
        uint32_t width,
        uint32_t height);
    ~Mesh();

    MeshRenderingFrameworkAPI::Internal::IMesh* mesh = nullptr;
    // Private-device side of the texture shared with mesh->texture.
    ID3D11Texture2D* outputTexture = nullptr;
    std::string sourcePath;
    std::vector<MeshPart> parts;
    std::unordered_map<std::string, MeshBoneFrame> boneFrames;
    std::vector<MeshLight> lights;
    float exposure = 1.0f;

    // Skip the GPU render on automatic updates when nothing changed.
    bool renderOnChange = false;
    // Submit renders without waiting for the GPU on the calling thread; the
    // next automatic render waits (without blocking) until this one finished.
    bool asyncPresent = false;
    bool presentPending = false;
    ID3D11Query* presentQuery = nullptr;
    // 0 = default display curve, 1 = filmic (deeper shadows, richer colour).
    std::uint32_t toneMapping = 0;
    // Final display gamma (1 = unchanged, >1 brightens mid-tones), for HDR or
    // post-processing setups that darken or wash out the overlay.
    float outputGamma = 1.0f;
    // Mirror the live shape of every head part (eyes, brows, mouth), not only
    // the FaceGen face, so RaceMenu sculpts and eye/brow morphs carry over.
    bool liveMorphAllParts = false;
    // Parts whose name or path contains one of these never take live morphs.
    std::vector<std::string> liveMorphExcludes;
    // Source NIF (normalised, lowercase) -> live shape name (lowercase). Head
    // parts' live shapes are named after the head part, not the NIF shape.
    std::unordered_map<std::string, std::string> liveMorphAliases;
    float hairSpecularScale = 1.0f;
    bool morphReportLogged = false;
    // Skin shading for this mesh (applied to face/skin parts).
    float skinSoftness = 0.0f;
    float skinSpecularScale = 1.0f;
    // MSAA sample count for this mesh's render (1 = off).
    std::uint32_t msaaSamples = 1;
    // Sample the HKX clip once and keep that body pose; afterwards only parts
    // whose rest shape changed (live face morphs) are re-skinned.
    bool freezeBodyPose = false;
    bool reskinDirtyOnly = false;
    // Inside UpdateAnimation (the game thread reads the live actor there), the
    // skinning and face-morph work is only recorded; ApplyPending does it, on
    // MRF's worker thread.
    bool deferWork = false;
    struct PendingPose {
        std::vector<std::string> names;
        std::vector<std::int16_t> parents;
        std::vector<MeshRenderingFrameworkAPI::BoneTransform> transforms;
        bool dirtyOnly = false;
        bool valid = false;
    };
    PendingPose pendingPose;
    // The last pose applied, so a morphed part (live face update) is skinned
    // back into it instead of staying at its rest position.
    PendingPose lastPose;
    bool reposeAfterMorph = true;
    std::vector<const char*> lastPoseNamePointers;
    std::vector<std::pair<std::size_t, std::vector<RE::NiPoint3>>> pendingMorphs;
    std::vector<std::uint8_t> partSkinDirty;  // by part index
    // Per part, the bone transforms it was last skinned with (12 floats per
    // bone), so parts whose bones didn't move can skip re-skinning.
    std::vector<std::vector<float>> partLastSkin;
    std::vector<std::vector<RE::NiPoint3>> lastLiveFacePositions;  // by part index
    std::vector<std::string> frozenPoseNames;
    std::vector<std::int16_t> frozenPoseParents;
    std::vector<MeshRenderingFrameworkAPI::BoneTransform> frozenPoseTransforms;
    bool frozenPoseValid = false;
    // Partial animation: bones under animSplitBone follow the clip only if
    // animateSplitSubtree, the others only if animateSplitRest; held bones
    // keep the clip's first sampled frame.
    std::string animSplitBone;
    bool animateSplitSubtree = true;
    bool animateSplitRest = true;
    std::vector<MeshRenderingFrameworkAPI::BoneTransform> splitReference;
    std::vector<std::uint8_t> splitInSubtree;
    // Render timing, logged every 10 s.
    std::chrono::steady_clock::time_point timingWindowStart{};
    double timingTotalMs = 0.0;
    double timingMaxMs = 0.0;
    double timingAnimationMs = 0.0;  // worker: applying morphs and skinning
    double timingWorkerMs = 0.0;     // worker: all of it (skinning and rendering)
    bool workQueued = false;         // captured, waiting for the worker
    std::uint32_t timingCalls = 0;
    std::uint32_t timingRenders = 0;

    // Minimum time between automatic (alwaysUpdate) renders; 0 = every tick.
    std::uint32_t updateIntervalMs = 0;
    std::chrono::steady_clock::time_point lastRenderTime{};
    // Throttled re-renders run on a fixed grid from here, so animation frames
    // stay evenly spaced instead of drifting by a game frame each time.
    std::chrono::steady_clock::time_point nextRenderTime{};

    // Scene ambient colour (linear). The default matches the original renderer.
    float ambientColor[3]{0.30f, 0.32f, 0.36f};
    // Output grading. Saturation 0 keeps the original output stage (luminance
    // tone map with a 50% desaturation); > 0 selects a per-channel gamma
    // output with this saturation and contrast.
    float gradingSaturation = 0.0f;
    float gradingContrast = 1.0f;

    // Caller-supplied hair colour (e.g. the actor's live HCLF colour).
    bool hairTintOverride = false;
    float hairTint[3]{1.0f, 1.0f, 1.0f};

    // Caller-supplied face tint (e.g. the player's runtime-generated tint
    // mask). Pixels are kept on the CPU so the texture can be (re)created on
    // the private device whenever GPU resources are initialised.
    DXGI_FORMAT faceTintFormat = DXGI_FORMAT_UNKNOWN;
    std::uint32_t faceTintWidth = 0;
    std::uint32_t faceTintHeight = 0;
    std::uint32_t faceTintRowPitch = 0;
    std::vector<std::uint8_t> faceTintPixels;
    ID3D11ShaderResourceView* faceTintView = nullptr;

    bool IsValid() const;
    bool InitializeGpuResources(ID3D11Device* device);
    void ResetGpuResources();
    bool SetBoneLocalPose(
        const char* const* boneNames,
        const std::int16_t* parentIndices,
        const MeshRenderingFrameworkAPI::BoneTransform* transforms,
        uint32_t transformCount);
    bool PlayAnimation(const char* animationPath, const char* skeletonPath, bool loop);
    bool SetMorph(const char* triPath, const char* morphName, float value);
    bool ClearFaceMorphs();
    // Extension level 14 (Tabletop Figures).
    bool SetMorphAdditive(const char* triPath, const char* morphName, float value);
    bool FreezeLiveFace();
    std::uint32_t AttachNifToBone(const char* nifPath, const char* boneName, const MeshRenderingFrameworkAPI::BoneTransform* offset);
    bool DetachNif(std::uint32_t attachmentId);
    // A bone's position in render space (before the mesh's own rotation /
    // scale / position): from the last pose, else its rest position.
    bool GetBoneRenderPosition(const char* boneName, RE::NiPoint3* position) const;
    bool SetFaceMorphSource(RE::Actor* actor);
    bool SetTextureSet(
        const char* nifPath,
        const char* const* texturePaths,
        std::uint32_t texturePathCount,
        bool modelSpaceNormals,
        bool includeBodyShape);
    std::uint32_t GetLightCount() const;
    MeshRenderingFrameworkAPI::Internal::ILight* GetLight(std::uint32_t lightIndex) const;
    MeshRenderingFrameworkAPI::Internal::ILight* AddLight(
        float directionX,
        float directionY,
        float directionZ,
        float red,
        float green,
        float blue,
        float strength);
    bool ClearLights();
    bool SetExposure(float value);
    bool GetExposure(float* value) const;
    bool SetHairTint(float red, float green, float blue);
    bool SetAmbientColor(float red, float green, float blue);
    bool SetUpdateInterval(std::uint32_t milliseconds);
    bool SetRenderOnChange(bool enabled);
    bool SetAsyncPresent(bool enabled);
    bool SetOutputGamma(float gamma);
    bool SetToneMapping(std::uint32_t mode);
    bool SetLiveMorphAllParts(bool enabled);
    bool SetLiveMorphExcluded(const char* keyword, bool excluded);
    bool SetSkinShading(float softness, float specularScale);
    bool SetLiveMorphAlias(const char* nifPath, const char* liveShapeName);
    bool SetHairShading(float specularScale);
    bool SetAntialiasing(std::uint32_t samples);
    bool SetFreezeBodyPose(bool enabled);
    bool SetAnimatedRegions(const char* splitBone, bool animateSubtree, bool animateRest);
    std::uint32_t HideShapesBelow(float z);
    void WeldSkinSeamNormals();
    void AlignFaceGenToBody();
    bool shadowCasterPass = false;
    bool posedOnce = false;
    bool emptyPartLogged = false;  // a part without vertices or indices reported once
    bool missingBonesLogged = false;  // bones absent from the animation reported once  // skinned at least once: vertices hold the posed shape  // set by RenderManager while drawing shadow maps
    bool SetLivePoseSource(RE::Actor* actor, const char* anchorBone);
    bool SetLivePoseSubtree(const char* subtreeRootBone);
    bool SetSkeletonSource(RE::Actor* actor);
    bool SetAnimationPhase(float phase, float speed);
    std::uint32_t SetShapeHairTint(const char* nifPath, const char* shapeName, float red, float green, float blue);
    std::uint32_t SetShapeDye(const char* nifPath, const char* shapeName, int mode, float red, float green, float blue);
    std::uint32_t SetShapeOverlay(const char* nifPath, const char* shapeName, std::uint32_t vertexCount, std::uint32_t layer,
                                  const char* diffusePath, std::uint32_t flags, float red, float green, float blue, float alpha);
    std::uint32_t ClearShapeOverlays();
    std::uint32_t SetShapeOpacity(const char* nifPath, const char* shapeName, float opacity);
    bool shadowsEnabled = true;  // IMesh_SetShadows
    std::uint32_t SetShapeMaterial(const char* nifPath, const char* shapeName, float specularRed, float specularGreen,
                                   float specularBlue, float specularStrength, float glossiness, float environmentScale,
                                   std::uint32_t flags);
    // Shape names of `nifPath`'s parts that use `texturePath` (any slot), for
    // callers whose live shape names were changed at runtime.
    std::vector<std::string> ShapesUsingTexture(const char* nifPath, const char* texturePath) const;
    bool SetShapeAliasByVertexCount(const char* nifPath, std::uint32_t vertexCount, const char* alias);
    void RetargetToSkeletonActor(std::vector<std::string>& names, std::vector<std::int16_t>& parents,
                                 std::vector<MeshRenderingFrameworkAPI::BoneTransform>& pose);
    std::uint32_t SetEnvironmentMultiplierMatching(const char* keyword, float multiplier);
    bool GetBoneRestPosition(const char* boneName, RE::NiPoint3* position) const;
    bool SetColorGrading(float saturation, float contrast);
    bool ClearHairTint();
    bool SetFaceTintPixels(
        DXGI_FORMAT format,
        std::uint32_t width,
        std::uint32_t height,
        const void* pixels,
        std::uint32_t rowPitch,
        std::uint32_t rowCount);
    bool ClearFaceTint();
    bool SetShapeTexturePaths(
        const char* nifPath,
        const char* shapeName,
        const char* const* texturePaths,
        std::uint32_t texturePathCount);
    bool GetFaceBounds(RE::NiPoint3* minimum, RE::NiPoint3* maximum) const;
    std::uint32_t SetShapeVisible(const char* nifPath, const char* shapeName, bool visible);
    std::uint32_t SetShapesVisibleMatching(const char* keyword, bool visible);
    std::uint32_t SetShapeTexturePixels(
        const char* nifPath,
        const char* shapeName,
        std::uint32_t textureSetSlot,
        DXGI_FORMAT format,
        std::uint32_t width,
        std::uint32_t height,
        const void* pixels,
        std::uint32_t rowPitch,
        std::uint32_t rowCount);
    static bool IsFaceTintTarget(const MeshPart& part);
    bool SetLightDirection(
        MeshRenderingFrameworkAPI::Internal::ILight* light,
        float x,
        float y,
        float z);
    bool GetLightDirection(
        MeshRenderingFrameworkAPI::Internal::ILight* light,
        float* x,
        float* y,
        float* z) const;
    bool SetLightColor(
        MeshRenderingFrameworkAPI::Internal::ILight* light,
        float red,
        float green,
        float blue);
    bool GetLightColor(
        MeshRenderingFrameworkAPI::Internal::ILight* light,
        float* red,
        float* green,
        float* blue) const;
    bool SetLightStrength(MeshRenderingFrameworkAPI::Internal::ILight* light, float strength);
    bool GetLightStrength(MeshRenderingFrameworkAPI::Internal::ILight* light, float* strength) const;
    bool UpdateAnimation();
    // Do the work UpdateAnimation recorded (worker thread, under the lock).
    // True if any vertices changed.
    bool ApplyPending();
    void Draw(
        ID3D11DeviceContext* context,
        ID3D11ShaderResourceView* const* fallbackTextures,
        ID3D11Buffer* materialConstantBuffer,
        bool transparentPass);
};

// Upper limit for the shared texture cache (textures in use stay loaded).
void SetTextureCacheBudget(std::size_t bytes);
// Forget the parsed NIFs kept to speed up rebuilds (done when a save loads,
// so meshes edited between loads, e.g. in BodySlide, are read again).
void ClearNifCache();
// Body weight (0..1) for meshes loaded on this thread from now on: shapes from
// a "_1.nif" are blended with the matching "_0.nif" shape, as the game does.
void SetLoadBodyWeight(float weight);
