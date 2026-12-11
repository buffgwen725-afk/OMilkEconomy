#pragma once

#include <d3d11.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#define ENABLE_MENU_FRAMEWORK

#ifdef ENABLE_MENU_FRAMEWORK
    #include "SKSEMenuFramework.h"
#endif

namespace MeshRenderingFrameworkAPI {

    struct BoneTransform {
        float translation[3]{};
        float rotation[4]{0.0f, 0.0f, 0.0f, 1.0f};
        float scale[3]{1.0f, 1.0f, 1.0f};
    };

    namespace Internal {
        class ILight {
        public:
            uint64_t id = 0;
        };

        class IMesh {
        public:
            uint64_t id;
            RE::NiMatrix3 rotation;
            RE::NiPoint3 position;
            RE::NiPoint3 boundMin;
            RE::NiPoint3 boundMax;
            float scale = 1;
            uint32_t width;
            uint32_t height;
            ID3D11Texture2D* texture = nullptr;
            ID3D11ShaderResourceView* SRV = nullptr;
            bool saveNextFrame = false;
            bool deleteAfterSave = false;
            const char* savePath = nullptr;
            bool mustUpdate = true;
            bool alwaysUpdate = false;
            float bodyTintColor[3]{1.0f, 1.0f, 1.0f};
            bool useBodyTint = false;
        };

        template <class T>
        T GetFunction(LPCSTR name) {
            static auto meshRenderer = GetModuleHandle(L"MeshRenderingFramework");
            if (!meshRenderer) {
                return nullptr;
            }
            return reinterpret_cast<T>(GetProcAddress(meshRenderer, name));
        }

        inline IMesh* __stdcall IMesh_CreateByNifPath(const char* nifPath, uint32_t width, uint32_t height) {
            auto function = GetFunction<decltype(&IMesh_CreateByNifPath)>("IMesh_CreateByNifPath");
            if (!function) {
                return nullptr;
            }
            return function(nifPath, width, height);
        }

        inline IMesh* __stdcall IMesh_CreateByNifPathSet(const char* const* basePaths, uint32_t basePathCount, const char* const* attachmentPaths, uint32_t attachmentPathCount, uint32_t width, uint32_t height) {
            auto function = GetFunction<decltype(&IMesh_CreateByNifPathSet)>("IMesh_CreateByNifPathSet");
            if (!function) {
                return nullptr;
            }
            return function(basePaths, basePathCount, attachmentPaths, attachmentPathCount, width, height);
        }

        inline IMesh* __stdcall IMesh_CreateByNiAVObjectList(RE::NiAVObject* const* objects, uint32_t objectCount, uint32_t width, uint32_t height) {
            auto function = GetFunction<decltype(&IMesh_CreateByNiAVObjectList)>("IMesh_CreateByNiAVObjectList");
            if (!function) {
                return nullptr;
            }
            return function(objects, objectCount, width, height);
        }

        inline bool __stdcall IMesh_SetBoneLocalPose(IMesh* mesh, const char* const* boneNames, const std::int16_t* parentIndices, const BoneTransform* transforms, uint32_t transformCount) {
            auto function = GetFunction<decltype(&IMesh_SetBoneLocalPose)>("IMesh_SetBoneLocalPose");
            return function && function(mesh, boneNames, parentIndices, transforms, transformCount);
        }

        inline bool __stdcall IMesh_PlayAnimation(IMesh* mesh, const char* animationPath, const char* skeletonPath, bool loop) {
            auto function = GetFunction<decltype(&IMesh_PlayAnimation)>("IMesh_PlayAnimation");
            return function && function(mesh, animationPath, skeletonPath, loop);
        }

        inline bool __stdcall IMesh_SetFaceMorphSource(IMesh* mesh, RE::Actor* actor) {
            auto function = GetFunction<decltype(&IMesh_SetFaceMorphSource)>("IMesh_SetFaceMorphSource");
            return function && function(mesh, actor);
        }

        inline bool __stdcall IMesh_SetMorph(IMesh* mesh, const char* triPath, const char* morphName, float value) {
            auto function = GetFunction<decltype(&IMesh_SetMorph)>("IMesh_SetMorph");
            return function && function(mesh, triPath, morphName, value);
        }

        inline bool __stdcall IMesh_ClearFaceMorphs(IMesh* mesh) {
            auto function = GetFunction<decltype(&IMesh_ClearFaceMorphs)>("IMesh_ClearFaceMorphs");
            return function && function(mesh);
        }

        inline bool __stdcall IMesh_SetTextureSet(IMesh* mesh, const char* nifPath, const char* const* texturePaths, std::uint32_t texturePathCount, bool modelSpaceNormals, bool includeBodyShape) {
            auto function = GetFunction<decltype(&IMesh_SetTextureSet)>("IMesh_SetTextureSet");
            return function && function(mesh, nifPath, texturePaths, texturePathCount, modelSpaceNormals, includeBodyShape);
        }

        inline std::uint32_t __stdcall IMesh_GetLightCount(IMesh* mesh) {
            auto function = GetFunction<decltype(&IMesh_GetLightCount)>("IMesh_GetLightCount");
            return function ? function(mesh) : 0;
        }

        inline ILight* __stdcall IMesh_GetLight(IMesh* mesh, std::uint32_t lightIndex) {
            auto function = GetFunction<decltype(&IMesh_GetLight)>("IMesh_GetLight");
            return function ? function(mesh, lightIndex) : nullptr;
        }

        inline ILight* __stdcall IMesh_AddLight(
            IMesh* mesh,
            float directionX,
            float directionY,
            float directionZ,
            float red,
            float green,
            float blue,
            float strength)
        {
            auto function = GetFunction<decltype(&IMesh_AddLight)>("IMesh_AddLight");
            return function
                ? function(mesh, directionX, directionY, directionZ, red, green, blue, strength)
                : nullptr;
        }

        inline bool __stdcall IMesh_ClearLights(IMesh* mesh) {
            auto function = GetFunction<decltype(&IMesh_ClearLights)>("IMesh_ClearLights");
            return function && function(mesh);
        }

        inline bool __stdcall IMesh_SetExposure(IMesh* mesh, float exposure) {
            auto function = GetFunction<decltype(&IMesh_SetExposure)>("IMesh_SetExposure");
            return function && function(mesh, exposure);
        }

        inline bool __stdcall IMesh_GetExposure(IMesh* mesh, float* exposure) {
            auto function = GetFunction<decltype(&IMesh_GetExposure)>("IMesh_GetExposure");
            return function && function(mesh, exposure);
        }

        // Live-actor tints. These return false on a framework build without
        // the live-tints patch, so callers degrade gracefully.
        inline bool __stdcall IMesh_SetHairTint(IMesh* mesh, float red, float green, float blue) {
            auto function = GetFunction<decltype(&IMesh_SetHairTint)>("IMesh_SetHairTint");
            return function && function(mesh, red, green, blue);
        }

        // Scene ambient colour for this mesh (linear RGB, default 0.30/0.32/0.36).
        inline bool __stdcall IMesh_SetAmbientColor(IMesh* mesh, float red, float green, float blue) {
            auto function = GetFunction<decltype(&IMesh_SetAmbientColor)>("IMesh_SetAmbientColor");
            return function && function(mesh, red, green, blue);
        }

        // Minimum milliseconds between automatic (alwaysUpdate) re-renders of
        // this mesh; 0 (default) renders every framework tick (10 ms).
        // Explicit changes (mustUpdate) still render on the next tick.
        inline bool __stdcall IMesh_SetUpdateInterval(IMesh* mesh, std::uint32_t milliseconds) {
            auto function = GetFunction<decltype(&IMesh_SetUpdateInterval)>("IMesh_SetUpdateInterval");
            return function && function(mesh, milliseconds);
        }

        // Mirror the live shape of every head part (eyes, brows, mouth), not
        // only the FaceGen face, so RaceMenu sculpts and eye/brow morphs carry
        // over. Parts match live head shapes by name.
        inline bool __stdcall IMesh_SetLiveMorphAllParts(IMesh* mesh, bool enabled) {
            auto function = GetFunction<decltype(&IMesh_SetLiveMorphAllParts)>("IMesh_SetLiveMorphAllParts");
            return function && function(mesh, enabled);
        }

        // Exclude parts whose name or path contains `keyword` from live morphs
        // (e.g. "eye" to keep eyes looking ahead), or include them again.
        inline bool __stdcall IMesh_SetLiveMorphExcluded(IMesh* mesh, const char* keyword, bool excluded) {
            auto function = GetFunction<decltype(&IMesh_SetLiveMorphExcluded)>("IMesh_SetLiveMorphExcluded");
            return function && function(mesh, keyword, excluded);
        }

        // Pair the parts loaded from `nifPath` with the live shape named
        // `liveShapeName` for live morphs. Live head-part shapes are named after
        // the head part (e.g. "MikanEyes_F122"), not the NIF's shape.
        inline bool __stdcall IMesh_SetLiveMorphAlias(IMesh* mesh, const char* nifPath, const char* liveShapeName) {
            auto function = GetFunction<decltype(&IMesh_SetLiveMorphAlias)>("IMesh_SetLiveMorphAlias");
            return function && function(mesh, nifPath, liveShapeName);
        }

        // Multiplier on hair (HairTint) specular. 1 = unchanged.
        inline bool __stdcall IMesh_SetHairShading(IMesh* mesh, float specularScale) {
            auto function = GetFunction<decltype(&IMesh_SetHairShading)>("IMesh_SetHairShading");
            return function && function(mesh, specularScale);
        }

        // Skin shading for face/skin parts: `softness` (0-1) wraps light past
        // the shadow edge, `specularScale` multiplies their specular. 0 / 1
        // (the defaults) keep the original look.
        inline bool __stdcall IMesh_SetSkinShading(IMesh* mesh, float softness, float specularScale) {
            auto function = GetFunction<decltype(&IMesh_SetSkinShading)>("IMesh_SetSkinShading");
            return function && function(mesh, softness, specularScale);
        }

        // Multisample anti-aliasing for this mesh's render: 1 (off), 2, 4 or 8.
        // Falls back to what the device supports.
        inline bool __stdcall IMesh_SetAntialiasing(IMesh* mesh, std::uint32_t samples) {
            auto function = GetFunction<decltype(&IMesh_SetAntialiasing)>("IMesh_SetAntialiasing");
            return function && function(mesh, samples);
        }

        // Skip the GPU render on automatic (alwaysUpdate) updates when nothing
        // changed: no new pose and no new live face shape.
        inline bool __stdcall IMesh_SetRenderOnChange(IMesh* mesh, bool enabled) {
            auto function = GetFunction<decltype(&IMesh_SetRenderOnChange)>("IMesh_SetRenderOnChange");
            return function && function(mesh, enabled);
        }

        // Don't block the calling thread until the GPU finishes each render;
        // a new automatic render waits until the previous one completed.
        inline bool __stdcall IMesh_SetAsyncPresent(IMesh* mesh, bool enabled) {
            auto function = GetFunction<decltype(&IMesh_SetAsyncPresent)>("IMesh_SetAsyncPresent");
            return function && function(mesh, enabled);
        }

        // Final display gamma (1 = unchanged, >1 brightens mid-tones).
        inline bool __stdcall IMesh_SetOutputGamma(IMesh* mesh, float gamma) {
            auto function = GetFunction<decltype(&IMesh_SetOutputGamma)>("IMesh_SetOutputGamma");
            return function && function(mesh, gamma);
        }

        // Body weight (0..1) for meshes created on this thread from now on:
        // "_1.nif" shapes blend with their "_0.nif" twins, as the game does.
        // Set it before creating a mesh, and back to 1 after. Extension level 6.
        inline void __stdcall MRF_SetBodyWeight(float weight) {
            auto function = GetFunction<decltype(&MRF_SetBodyWeight)>("MRF_SetBodyWeight");
            if (function) {
                function(weight);
            }
        }

        // Shared texture cache size (textures in use always stay loaded).
        inline void __stdcall MRF_SetTextureCacheBudget(std::uint32_t megabytes) {
            auto function = GetFunction<decltype(&MRF_SetTextureCacheBudget)>("MRF_SetTextureCacheBudget");
            if (function) {
                function(megabytes);
            }
        }

        // Info-level logging (timings, per-shape details) or warnings only.
        inline void __stdcall MRF_SetVerboseLogging(bool verbose) {
            auto function = GetFunction<decltype(&MRF_SetVerboseLogging)>("MRF_SetVerboseLogging");
            if (function) {
                function(verbose);
            }
        }

        // 0 when the framework predates the opt-in extensions.
        inline std::uint32_t __stdcall MRF_GetExtensionLevel() {
            auto function = GetFunction<decltype(&MRF_GetExtensionLevel)>("MRF_GetExtensionLevel");
            return function ? function() : 0;
        }

        // Display curve used with SetColorGrading: 0 = default, 1 = filmic.
        inline bool __stdcall IMesh_SetToneMapping(IMesh* mesh, std::uint32_t mode) {
            auto function = GetFunction<decltype(&IMesh_SetToneMapping)>("IMesh_SetToneMapping");
            return function && function(mesh, mode);
        }

        // Animate only part of the HKX clip: bones under `splitBone` (e.g.
        // "NPC Neck [Neck]") follow it if `animateSubtree`, all other bones if
        // `animateRest`; held bones keep the clip's first frame.
        inline bool __stdcall IMesh_SetAnimatedRegions(IMesh* mesh, const char* splitBone, bool animateSubtree, bool animateRest) {
            auto function = GetFunction<decltype(&IMesh_SetAnimatedRegions)>("IMesh_SetAnimatedRegions");
            return function && function(mesh, splitBone, animateSubtree, animateRest);
        }

        // Sample the HKX clip once and hold that body pose; afterwards only
        // parts whose rest shape changes (live face morphs) are re-skinned.
        inline bool __stdcall IMesh_SetFreezeBodyPose(IMesh* mesh, bool enabled) {
            auto function = GetFunction<decltype(&IMesh_SetFreezeBodyPose)>("IMesh_SetFreezeBodyPose");
            return function && function(mesh, enabled);
        }

        // Hide every shape whose rest-pose top is below `z` (NIF space, as
        // IMesh::boundMin/boundMax): e.g. legs and feet under a portrait frame.
        // Hidden shapes are neither skinned nor drawn.
        inline std::uint32_t __stdcall IMesh_HideShapesBelow(IMesh* mesh, float z) {
            auto function = GetFunction<decltype(&IMesh_HideShapesBelow)>("IMesh_HideShapesBelow");
            return function ? function(mesh, z) : 0;
        }

        // Mirror `actor`'s live third-person skeleton pose every update,
        // replacing any HKX clip while the actor's 3D exists. If `anchorBone`
        // (e.g. "NPC Head [Head]") is given, the whole pose is shifted so that
        // bone stays at its rest position: rotations come through, but the
        // subject doesn't drift out of frame. Pass a null actor to stop.
        inline bool __stdcall IMesh_SetLivePoseSource(IMesh* mesh, RE::Actor* actor, const char* anchorBone) {
            auto function = GetFunction<decltype(&IMesh_SetLivePoseSource)>("IMesh_SetLivePoseSource");
            return function && function(mesh, actor, anchorBone);
        }

        // Limit the live pose to one bone and its descendants (e.g.
        // "NPC Neck [Neck]" for neck, head and hair physics); the rest of the
        // body keeps the HKX clip set with IMesh_PlayAnimation. Requires a clip;
        // an empty name restores whole-body mirroring.
        // Pose with the clip's rotations on this actor's skeleton (bone
        // positions, scales and extra bones), so worn meshes built for that
        // skeleton fit together. nullptr turns it off. Extension level 5.
        inline bool __stdcall IMesh_SetSkeletonSource(IMesh* mesh, RE::Actor* actor) {
            auto function = GetFunction<decltype(&IMesh_SetSkeletonSource)>("IMesh_SetSkeletonSource");
            return function && function(mesh, actor);
        }

        // Give the one shape of `nifPath` with `vertexCount` vertices the name
        // `alias` (a name it was given at runtime), so later per-shape calls
        // with that name reach it. False if none or several match. Level 11.
        inline bool __stdcall IMesh_SetShapeAliasByVertexCount(IMesh* mesh, const char* nifPath, std::uint32_t vertexCount, const char* alias) {
            auto function = GetFunction<decltype(&IMesh_SetShapeAliasByVertexCount)>("IMesh_SetShapeAliasByVertexCount");
            return function && function(mesh, nifPath, vertexCount, alias);
        }

        // Build a mesh like IMesh_CreateByNifPathSet (blending _0/_1 meshes at
        // `bodyWeight`) without registering it. Safe on any thread, so the slow
        // part of a build can run in the background. Hand the result to
        // IMesh_CreateFromPrepared on the main thread, or MRF_DiscardPrepared.
        // nullptr if it couldn't be built. Extension level 12.
        inline void* __stdcall MRF_PrepareByNifPathSet(const char* const* basePaths, uint32_t basePathCount, const char* const* attachmentPaths,
                                                       uint32_t attachmentPathCount, uint32_t width, uint32_t height, float bodyWeight) {
            auto function = GetFunction<decltype(&MRF_PrepareByNifPathSet)>("MRF_PrepareByNifPathSet");
            return function ? function(basePaths, basePathCount, attachmentPaths, attachmentPathCount, width, height, bodyWeight) : nullptr;
        }

        // Register and first-render a prepared mesh (main thread). Takes
        // ownership either way; nullptr on failure. Extension level 12.
        inline IMesh* __stdcall IMesh_CreateFromPrepared(void* prepared) {
            auto function = GetFunction<decltype(&IMesh_CreateFromPrepared)>("IMesh_CreateFromPrepared");
            return function ? function(prepared) : nullptr;
        }

        // Free a prepared mesh that won't be used (any thread). Level 12.
        inline void __stdcall MRF_DiscardPrepared(void* prepared) {
            auto function = GetFunction<decltype(&MRF_DiscardPrepared)>("MRF_DiscardPrepared");
            if (function) {
                function(prepared);
            }
        }

        // Like IMesh_SetShapeTexturePixels, but for the shapes of `nifPath` that
        // use `texturePath` (case-insensitive, "|..." suffixes ignored): for
        // shapes renamed at runtime. Returns the shapes changed. Extension level 10.
        inline std::uint32_t __stdcall IMesh_SetTexturePixelsByTexture(IMesh* mesh, const char* nifPath, const char* texturePath,
                                                                       std::uint32_t textureSetSlot, std::uint32_t dxgiFormat,
                                                                       std::uint32_t width, std::uint32_t height, const void* pixels,
                                                                       std::uint32_t rowPitch, std::uint32_t rowCount) {
            auto function = GetFunction<decltype(&IMesh_SetTexturePixelsByTexture)>("IMesh_SetTexturePixelsByTexture");
            return function ? function(mesh, nifPath, texturePath, textureSetSlot, dxgiFormat, width, height, pixels, rowPitch, rowCount) : 0;
        }

        // Dye shapes in `nifPath` (all its shapes if shapeName is empty, every
        // shape if nifPath is empty): mode 1 = soft-light overlay (the game's
        // RGB-tint material), 2 = multiply (its hair-tint material), 0 = clear.
        // Returns the shapes changed. Extension level 9.
        inline std::uint32_t __stdcall IMesh_SetShapeDye(IMesh* mesh, const char* nifPath, const char* shapeName, int mode, float red, float green, float blue) {
            auto function = GetFunction<decltype(&IMesh_SetShapeDye)>("IMesh_SetShapeDye");
            return function ? function(mesh, nifPath, shapeName, mode, red, green, blue) : 0;
        }

        // Blend a RaceMenu / NiOverride overlay texture (makeup, tattoo) over
        // matching shapes, drawn on their own geometry: shapes in `nifPath`
        // (any NIF if empty) named `shapeName` (any if empty) with
        // `vertexCount` vertices (any if 0). Flags: 1 = head (FaceGen) shapes
        // only, 2 = tint like the game's RGB-tint material, 4 = multiply tint.
        // Layers draw in ascending order; an empty texture removes that layer.
        // Returns the shapes changed. Extension level 13.
        inline std::uint32_t __stdcall IMesh_SetShapeOverlay(IMesh* mesh, const char* nifPath, const char* shapeName, std::uint32_t vertexCount,
                                                             std::uint32_t layer, const char* diffusePath, std::uint32_t flags,
                                                             float red, float green, float blue, float alpha) {
            auto function = GetFunction<decltype(&IMesh_SetShapeOverlay)>("IMesh_SetShapeOverlay");
            return function ? function(mesh, nifPath, shapeName, vertexCount, layer, diffusePath, flags, red, green, blue, alpha) : 0;
        }

        // Remove every overlay layer. Extension level 13.
        inline std::uint32_t __stdcall IMesh_ClearShapeOverlays(IMesh* mesh) {
            auto function = GetFunction<decltype(&IMesh_ClearShapeOverlays)>("IMesh_ClearShapeOverlays");
            return function ? function(mesh) : 0;
        }

        // Draw `guest` into `host`'s render target in the same pass (shared
        // depth buffer, so bodies occlude each other), with the host's camera,
        // lights and grading and the guest's own rotation / scale / position,
        // pose and materials. The guest's own target isn't drawn while it is a
        // guest; a change to a guest re-renders its host. Several guests per
        // host; a guest can't host and a host can't be a guest. Returns false
        // if either mesh is unknown. Extension level 14.
        inline bool __stdcall IMesh_AddGuest(IMesh* host, IMesh* guest) {
            auto function = GetFunction<decltype(&IMesh_AddGuest)>("IMesh_AddGuest");
            return function && function(host, guest);
        }

        // Stop drawing `guest` (every guest if nullptr) into `host`; it draws
        // into its own target again. Extension level 14.
        inline bool __stdcall IMesh_RemoveGuest(IMesh* host, IMesh* guest) {
            auto function = GetFunction<decltype(&IMesh_RemoveGuest)>("IMesh_RemoveGuest");
            return function && function(host, guest);
        }

        // Load `nifPath` (unskinned shapes, e.g. a weapon or shield) and draw
        // it rigidly on `boneName` of this mesh's skeleton, at `offset` from
        // the bone (nullptr = none). The bone may be a skeleton-only node
        // (WEAPON, SHIELD) as long as the poses given to
        // IMesh_SetBoneLocalPose include it. Returns an attachment id, 0 if
        // it failed. Extension level 14.
        inline std::uint32_t __stdcall IMesh_AttachNifToBone(IMesh* mesh, const char* nifPath, const char* boneName, const BoneTransform* offset) {
            auto function = GetFunction<decltype(&IMesh_AttachNifToBone)>("IMesh_AttachNifToBone");
            return function ? function(mesh, nifPath, boneName, offset) : 0;
        }

        // Remove an attachment (0 = every attachment). Extension level 14.
        inline bool __stdcall IMesh_DetachNif(IMesh* mesh, std::uint32_t attachmentId) {
            auto function = GetFunction<decltype(&IMesh_DetachNif)>("IMesh_DetachNif");
            return function && function(mesh, attachmentId);
        }

        // A bone's position in the render target after pose, placement and
        // camera: xyz[0..1] in pixels from the top left, xyz[2] the distance
        // from the camera. Extension level 14.
        inline bool __stdcall IMesh_GetBoneScreenPosition(IMesh* mesh, const char* boneName, float* xyz) {
            auto function = GetFunction<decltype(&IMesh_GetBoneScreenPosition)>("IMesh_GetBoneScreenPosition");
            return function && function(mesh, boneName, xyz);
        }

        // Add TRI morph `morphName` (0..1) on top of whatever shapes the face
        // part (live face source or IMesh_SetMorph); 0 removes it. Unlike
        // IMesh_SetMorph it keeps a live face. Extension level 14.
        inline bool __stdcall IMesh_SetMorphAdditive(IMesh* mesh, const char* triPath, const char* morphName, float value) {
            auto function = GetFunction<decltype(&IMesh_SetMorphAdditive)>("IMesh_SetMorphAdditive");
            return function && function(mesh, triPath, morphName, value);
        }

        // Keep the face's current live shape and stop mirroring the face
        // source. Extension level 14.
        inline bool __stdcall IMesh_FreezeLiveFace(IMesh* mesh) {
            auto function = GetFunction<decltype(&IMesh_FreezeLiveFace)>("IMesh_FreezeLiveFace");
            return function && function(mesh);
        }

        // Opacity of the shapes loaded from `nifPath` named `shapeName`
        // (nullptr/"" = all its shapes; nifPath nullptr/"" = every part),
        // 0..1, 1 = solid (default). Below 1 the part is drawn in the blended
        // pass after every opaque part (and opaque guests): depth test on,
        // depth write off, sorted back to front by part centre, no shadow
        // cast, overlays skipped. Opaque parts ignore their texture alpha;
        // blended and cut-out parts keep it. The render target holds
        // premultiplied colour with alpha = coverage. False if no part
        // matched. Extension level 15.
        inline bool __stdcall IMesh_SetShapeOpacity(IMesh* mesh, const char* nifPath, const char* shapeName, float opacity) {
            auto function = GetFunction<decltype(&IMesh_SetShapeOpacity)>("IMesh_SetShapeOpacity");
            return function && function(mesh, nifPath, shapeName, opacity);
        }

        // Shadow maps for this mesh (and its guests) on or off; default on.
        // Off = no shadow pass, lit as if unshadowed. The guests follow their
        // host's setting while hosted. Extension level 15.
        inline bool __stdcall IMesh_SetShadows(IMesh* mesh, bool enabled) {
            auto function = GetFunction<decltype(&IMesh_SetShadows)>("IMesh_SetShadows");
            return function && function(mesh, enabled);
        }

        // Replace a shape's shine with a live material's (runtime recolours
        // such as Fitting Room dyes change it): specular colour, strength and
        // glossiness, and environment (reflection) strength. Flags: 1 =
        // specular on, 2 = environment map on. Shapes in `nifPath` named
        // `shapeName` (all its shapes if empty). Extension level 13.
        inline std::uint32_t __stdcall IMesh_SetShapeMaterial(IMesh* mesh, const char* nifPath, const char* shapeName, float specularRed,
                                                              float specularGreen, float specularBlue, float specularStrength,
                                                              float glossiness, float environmentScale, std::uint32_t flags) {
            auto function = GetFunction<decltype(&IMesh_SetShapeMaterial)>("IMesh_SetShapeMaterial");
            return function ? function(mesh, nifPath, shapeName, specularRed, specularGreen, specularBlue, specularStrength, glossiness,
                                       environmentScale, flags) : 0;
        }

        // Give hair shapes in `nifPath` (all its shapes if shapeName is empty,
        // every shape if nifPath is empty) their own hair colour, replacing the
        // mesh-wide hair tint; a negative red clears it. Returns the shapes
        // changed. Extension level 8.
        inline std::uint32_t __stdcall IMesh_SetShapeHairTint(IMesh* mesh, const char* nifPath, const char* shapeName, float red, float green, float blue) {
            auto function = GetFunction<decltype(&IMesh_SetShapeHairTint)>("IMesh_SetShapeHairTint");
            return function ? function(mesh, nifPath, shapeName, red, green, blue) : 0;
        }

        // Start the playing (and any later) animation at `phase` (0..1 of the
        // clip) and play it at `speed` (1 = normal). Extension level 7.
        inline bool __stdcall IMesh_SetAnimationPhase(IMesh* mesh, float phase, float speed) {
            auto function = GetFunction<decltype(&IMesh_SetAnimationPhase)>("IMesh_SetAnimationPhase");
            return function && function(mesh, phase, speed);
        }

        inline bool __stdcall IMesh_SetLivePoseSubtree(IMesh* mesh, const char* subtreeRootBone) {
            auto function = GetFunction<decltype(&IMesh_SetLivePoseSubtree)>("IMesh_SetLivePoseSubtree");
            return function && function(mesh, subtreeRootBone);
        }

        // Multiply the environment (reflection) strength of every shape whose
        // name or source path contains `keyword` (case-insensitive). Returns the
        // number of shapes affected.
        inline std::uint32_t __stdcall IMesh_SetEnvironmentMultiplierMatching(IMesh* mesh, const char* keyword, float multiplier) {
            auto function = GetFunction<decltype(&IMesh_SetEnvironmentMultiplierMatching)>("IMesh_SetEnvironmentMultiplierMatching");
            return function ? function(mesh, keyword, multiplier) : 0;
        }

        // Opt into a colour-accurate output stage: per-channel gamma encoding
        // with the given saturation (1 = neutral) and contrast (1 = neutral,
        // pivot 0.45). Saturation 0 restores the original output stage.
        inline bool __stdcall IMesh_SetColorGrading(IMesh* mesh, float saturation, float contrast) {
            auto function = GetFunction<decltype(&IMesh_SetColorGrading)>("IMesh_SetColorGrading");
            return function && function(mesh, saturation, contrast);
        }

        inline bool __stdcall IMesh_ClearHairTint(IMesh* mesh) {
            auto function = GetFunction<decltype(&IMesh_ClearHairTint)>("IMesh_ClearHairTint");
            return function && function(mesh);
        }

        // Pixels are mip 0 of a texture in `dxgiFormat` (a DXGI_FORMAT value);
        // `rowCount` is the number of rows of `rowPitch` bytes (block rows for
        // BC formats). The data is copied, so the caller may free it after.
        inline bool __stdcall IMesh_SetFaceTintPixels(IMesh* mesh, std::uint32_t dxgiFormat, std::uint32_t width, std::uint32_t height, const void* pixels, std::uint32_t rowPitch, std::uint32_t rowCount) {
            auto function = GetFunction<decltype(&IMesh_SetFaceTintPixels)>("IMesh_SetFaceTintPixels");
            return function && function(mesh, dxgiFormat, width, height, pixels, rowPitch, rowCount);
        }

        inline bool __stdcall IMesh_ClearFaceTint(IMesh* mesh) {
            auto function = GetFunction<decltype(&IMesh_ClearFaceTint)>("IMesh_ClearFaceTint");
            return function && function(mesh);
        }

        // Replace texture paths on the parts loaded from `nifPath` (and, if
        // `shapeName` is non-empty, only the shape of that name). Paths are in
        // Bethesda texture-set order (diffuse, normal, glow/skin, height, env,
        // env mask, subsurface/inner, backlight/specular); empty entries keep the
        // NIF's own texture. Unlike IMesh_SetTextureSet this changes no material
        // flags, so it suits armour as well as skin.
        inline bool __stdcall IMesh_SetShapeTexturePaths(IMesh* mesh, const char* nifPath, const char* shapeName, const char* const* texturePaths, std::uint32_t texturePathCount) {
            auto function = GetFunction<decltype(&IMesh_SetShapeTexturePaths)>("IMesh_SetShapeTexturePaths");
            return function && function(mesh, nifPath, shapeName, texturePaths, texturePathCount);
        }

        // Show or hide the shapes loaded from `nifPath` (one named shape if
        // `shapeName` is non-empty). Hidden shapes are not drawn, cast no
        // shadow and are ignored by IMesh_GetFaceBounds. Returns the number of
        // shapes changed (0 on a framework build without this export).
        inline std::uint32_t __stdcall IMesh_SetShapeVisible(IMesh* mesh, const char* nifPath, const char* shapeName, bool visible) {
            auto function = GetFunction<decltype(&IMesh_SetShapeVisible)>("IMesh_SetShapeVisible");
            return function ? function(mesh, nifPath, shapeName, visible) : 0;
        }

        // Replace one texture-set slot (0 diffuse, 1 normal, ... 7 backlight /
        // specular) of the parts loaded from `nifPath` (one named shape if
        // `shapeName` is non-empty) with caller-supplied pixels: mip 0 of a
        // texture in `dxgiFormat`, `rowCount` rows of `rowPitch` bytes (block
        // rows for BCn). Colour slots are created as sRGB. For textures that only
        // exist on the GPU, e.g. runtime-baked dyes. Returns the parts changed.
        inline std::uint32_t __stdcall IMesh_SetShapeTexturePixels(IMesh* mesh, const char* nifPath, const char* shapeName, std::uint32_t textureSetSlot, std::uint32_t dxgiFormat, std::uint32_t width, std::uint32_t height, const void* pixels, std::uint32_t rowPitch, std::uint32_t rowCount) {
            auto function = GetFunction<decltype(&IMesh_SetShapeTexturePixels)>("IMesh_SetShapeTexturePixels");
            return function ? function(mesh, nifPath, shapeName, textureSetSlot, dxgiFormat, width, height, pixels, rowPitch, rowCount) : 0;
        }

        // Show or hide every shape whose name or source NIF path contains
        // `keyword` (case-insensitive), e.g. "virtual" for physics proxies.
        inline std::uint32_t __stdcall IMesh_SetShapesVisibleMatching(IMesh* mesh, const char* keyword, bool visible) {
            auto function = GetFunction<decltype(&IMesh_SetShapesVisibleMatching)>("IMesh_SetShapesVisibleMatching");
            return function ? function(mesh, keyword, visible) : 0;
        }

        // Rest-pose bounds of the face head part, in the same NIF space as
        // IMesh::boundMin/boundMax. `minimum` and `maximum` are float[3].
        inline bool __stdcall IMesh_GetFaceBounds(IMesh* mesh, float* minimum, float* maximum) {
            auto function = GetFunction<decltype(&IMesh_GetFaceBounds)>("IMesh_GetFaceBounds");
            return function && function(mesh, minimum, maximum);
        }

        inline bool __stdcall ILight_SetDirection(ILight* light, float x, float y, float z) {
            auto function = GetFunction<decltype(&ILight_SetDirection)>("ILight_SetDirection");
            return function && function(light, x, y, z);
        }

        inline bool __stdcall ILight_GetDirection(ILight* light, float* x, float* y, float* z) {
            auto function = GetFunction<decltype(&ILight_GetDirection)>("ILight_GetDirection");
            return function && function(light, x, y, z);
        }

        inline bool __stdcall ILight_SetColor(ILight* light, float red, float green, float blue) {
            auto function = GetFunction<decltype(&ILight_SetColor)>("ILight_SetColor");
            return function && function(light, red, green, blue);
        }

        inline bool __stdcall ILight_GetColor(ILight* light, float* red, float* green, float* blue) {
            auto function = GetFunction<decltype(&ILight_GetColor)>("ILight_GetColor");
            return function && function(light, red, green, blue);
        }

        inline bool __stdcall ILight_SetStrength(ILight* light, float strength) {
            auto function = GetFunction<decltype(&ILight_SetStrength)>("ILight_SetStrength");
            return function && function(light, strength);
        }

        inline bool __stdcall ILight_GetStrength(ILight* light, float* strength) {
            auto function = GetFunction<decltype(&ILight_GetStrength)>("ILight_GetStrength");
            return function && function(light, strength);
        }

        inline void __stdcall IMesh_Delete(IMesh* mesh) {
            auto function = GetFunction<decltype(&IMesh_Delete)>("IMesh_Delete");
            if (!function) {
                return;
            }
            return function(mesh);
        }

        inline IMesh* __stdcall IMesh_Save(IMesh* mesh, const char* filePath) {
            auto function = GetFunction<decltype(&IMesh_Save)>("IMesh_Save");
            if (!function) {
                return nullptr;
            }
            return function(mesh, filePath);
        }

        inline std::vector<std::string> GetNpcFaceGenPaths(RE::TESNPC* npc) {
            if (!npc) {
                return {};
            }

            RE::TESNPC* faceNpc = npc->GetRootFaceNPC();
            if (!faceNpc) {
                faceNpc = npc;
            }

            RE::TESFileArray* faceFiles = faceNpc->sourceFiles.array;
            if (!faceFiles || faceFiles->empty() || !(*faceFiles)[0]) {
                return {};
            }

            char formId[9]{};
            const int written = std::snprintf(formId, sizeof(formId), "%08X", static_cast<unsigned int>(faceNpc->GetLocalFormID()));
            if (written != 8) {
                return {};
            }

            std::vector<std::string> paths;
            paths.reserve(faceFiles->size());
            // FaceGen files live under the plugin that exported them. Prefer the
            // winning override, then fall back through its masters.
            for (std::size_t fileIndex = faceFiles->size(); fileIndex > 0; --fileIndex) {
                RE::TESFile* faceFile = (*faceFiles)[fileIndex - 1];
                if (!faceFile) {
                    continue;
                }

                const std::string_view fileName = faceFile->GetFilename();
                if (fileName.empty()) {
                    continue;
                }

                std::string path = "actors\\character\\FaceGenData\\FaceGeom\\";
                path.append(fileName);
                path.push_back('\\');
                path.append(formId);
                path.append(".nif");
                paths.push_back(std::move(path));
            }
            return paths;
        }

        inline void AppendUniqueNifPath(std::vector<std::string>& paths, const char* path) {
            if (!path || !path[0]) {
                return;
            }

            const std::string value(path);
            if (std::find(paths.begin(), paths.end(), value) == paths.end()) {
                paths.push_back(value);
            }
        }

        inline constexpr std::size_t NpcTexturePathCount = static_cast<std::size_t>(RE::BSTextureSet::Textures::kUsedTotal);

        struct NpcTextureOverride {
            std::string nifPath;
            std::array<std::string, NpcTexturePathCount> texturePaths;
            bool modelSpaceNormals = false;
            bool includeBodyShape = false;
        };

        inline void AppendNpcTextureOverride(std::vector<NpcTextureOverride>* overrides, const char* nifPath, RE::BGSTextureSet* textureSet, bool includeBodyShape) {
            if (!overrides || !nifPath || !nifPath[0] || !textureSet) {
                return;
            }

            NpcTextureOverride textureOverride;
            textureOverride.nifPath = nifPath;
            textureOverride.modelSpaceNormals = textureSet->flags.any(RE::BGSTextureSet::Flag::kHasModelSpaceNormalMap);
            textureOverride.includeBodyShape = includeBodyShape;
            for (std::size_t textureIndex = 0; textureIndex < NpcTexturePathCount; ++textureIndex) {
                const char* texturePath = textureSet->GetTexturePath(static_cast<RE::BSTextureSet::Texture>(textureIndex));
                if (texturePath) {
                    textureOverride.texturePaths[textureIndex] = texturePath;
                }
            }
            overrides->push_back(std::move(textureOverride));
        }

        inline RE::BGSTextureSet* GetNpcHeadTextureSet(RE::TESNPC* npc, RE::TESRace* race, RE::SEX sex, RE::BGSHeadPart* headPart) {
            if (!headPart) {
                return nullptr;
            }

            if (headPart->type != RE::BGSHeadPart::HeadPartType::kFace) {
                return headPart->textureSet;
            }

            RE::TESNPC* faceNpc = npc ? npc->GetRootFaceNPC() : nullptr;
            if (!faceNpc) {
                faceNpc = npc;
            }
            if (faceNpc &&
                faceNpc->GetRace() == race &&
                faceNpc->headRelatedData &&
                faceNpc->headRelatedData->faceDetails) {
                return faceNpc->headRelatedData->faceDetails;
            }

            RE::TESRace::FaceRelatedData* faceData = race ? race->faceRelatedData[sex] : nullptr;
            if (faceData && faceData->defaultFaceDetailsTextureSet) {
                return faceData->defaultFaceDetailsTextureSet;
            }
            return headPart->textureSet;
        }

        inline RE::BGSTextureSet* GetNpcSkinTextureSet(RE::TESNPC* npc, RE::TESRace* race, RE::SEX sex, std::uint32_t slots) {
            if (!race) {
                return nullptr;
            }

            const auto getArmorTextureSet = [race, sex, slots](RE::TESObjectARMO* skinArmor) -> RE::BGSTextureSet* {
                if (!skinArmor) {
                    return nullptr;
                }

                for (RE::TESObjectARMA* armorAddon : skinArmor->armorAddons) {
                    if (!armorAddon || !armorAddon->IsValidRace(race)) {
                        continue;
                    }

                    const std::uint32_t addonSlots = static_cast<std::uint32_t>(*armorAddon->bipedModelData.bipedObjectSlots);
                    if ((addonSlots & slots) != 0 && armorAddon->skinTextures[sex]) {
                        return armorAddon->skinTextures[sex];
                    }
                }
                return nullptr;
            };

            RE::BGSTextureSet* textureSet = npc ? getArmorTextureSet(npc->skin) : nullptr;
            if (!textureSet && race) {
                textureSet = getArmorTextureSet(race->skin);
            }
            if (!textureSet && npc) {
                textureSet = getArmorTextureSet(npc->farSkin);
            }
            return textureSet;
        }

        inline std::uint32_t GetSkinCoverageSlots(std::uint32_t addonSlots) {
            constexpr std::array<RE::BGSBipedObjectForm::BipedObjectSlot, 4> anatomicalSlots{
                RE::BGSBipedObjectForm::BipedObjectSlot::kBody,
                RE::BGSBipedObjectForm::BipedObjectSlot::kHands,
                RE::BGSBipedObjectForm::BipedObjectSlot::kFeet,
                RE::BGSBipedObjectForm::BipedObjectSlot::kTail
            };
            for (const RE::BGSBipedObjectForm::BipedObjectSlot slot : anatomicalSlots) {
                const std::uint32_t slotMask = static_cast<std::uint32_t>(slot);
                if ((addonSlots & slotMask) != 0) {
                    return slotMask;
                }
            }
            return addonSlots;
        }

        inline std::uint32_t AppendArmorModelPaths(RE::TESObjectARMO* armor, RE::TESRace* race, RE::SEX sex, std::vector<std::string>& paths, std::uint32_t excludedSlots = 0, bool excludeOnAnyOverlap = false,
                                                   std::vector<NpcTextureOverride>* textureOverrides = nullptr, bool textureSetIncludesBodyShape = false, RE::TESNPC* skinNpc = nullptr) {
            if (!armor || !race) {
                return 0;
            }

            std::uint32_t addedSlots = 0;
            for (RE::TESObjectARMA* armorAddon : armor->armorAddons) {
                if (!armorAddon || !armorAddon->IsValidRace(race)) {
                    continue;
                }
                const std::uint32_t addonSlots = static_cast<std::uint32_t>(*armorAddon->bipedModelData.bipedObjectSlots);
                const std::uint32_t coverageSlots = textureSetIncludesBodyShape ? GetSkinCoverageSlots(addonSlots) : addonSlots;
                const std::uint32_t overlappingSlots = coverageSlots & excludedSlots;
                if ((excludeOnAnyOverlap && overlappingSlots != 0) || (!excludeOnAnyOverlap && (coverageSlots & ~excludedSlots) == 0)) {
                    continue;
                }

                const char* modelPath = armorAddon->bipedModels[sex].GetModel();
                if (modelPath && modelPath[0]) {
                    AppendUniqueNifPath(paths, modelPath);
                    RE::BGSTextureSet* textureSet = armorAddon->skinTextures[sex];
                    if (skinNpc) {
                        // Exposed skin embedded in an outfit uses the actor's skin armor,
                        // including its race-specific body, hand, or foot texture set.
                        RE::BGSTextureSet* npcSkinTextureSet = GetNpcSkinTextureSet(skinNpc, race, sex, addonSlots);
                        if (npcSkinTextureSet) {
                            textureSet = npcSkinTextureSet;
                        }
                    }
                    AppendNpcTextureOverride(textureOverrides, modelPath, textureSet, textureSetIncludesBodyShape);
                    addedSlots |= addonSlots;
                }
            }
            return addedSlots;
        }

        inline bool NifResourceExists(const std::string& path) {
            if (path.empty()) {
                return false;
            }

            std::string resourcePath = path;
            std::replace(resourcePath.begin(), resourcePath.end(), '/', '\\');
            std::string lowerPath = resourcePath;
            std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(), [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
            if (!lowerPath.starts_with("meshes\\")) {
                resourcePath.insert(0, "meshes\\");
            }

            RE::BSResourceNiBinaryStream stream(resourcePath);
            return stream.good() && stream.stream && stream.stream->totalSize > 0;
        }

        inline void AttachNpcFaceMorphSource(IMesh* mesh, RE::TESNPC* npc) {
            if (!mesh || !npc) {
                return;
            }

            RE::Actor* actor = npc->GetUniqueActor();
            if (actor) {
                IMesh_SetFaceMorphSource(mesh, actor);
            }
        }

        inline IMesh* CreateWholeNpc(RE::TESNPC* npc, uint32_t width, uint32_t height, bool includeDefaultOutfit = true, RE::Actor* actor = nullptr) {
            if (!npc) {
                return nullptr;
            }

            RE::TESRace* race = actor ? actor->GetRace() : npc->GetRace();
            if (!race) {
                return nullptr;
            }
            const RE::SEX sex = npc->GetSex();
            std::vector<std::string> componentPaths;
            std::vector<NpcTextureOverride> textureOverrides;

            std::uint32_t outfitSlots = 0;
            if (actor) {
                std::vector<RE::TESObjectARMO*> wornArmors;
                wornArmors.reserve(8);
                for (std::uint32_t slotIndex = 0; slotIndex < 32; ++slotIndex) {
                    const auto slot = static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(std::uint32_t{1} << slotIndex);
                    RE::TESObjectARMO* armor = actor->GetWornArmor(slot);
                    if (!armor || std::find(wornArmors.begin(), wornArmors.end(), armor) != wornArmors.end()) {
                        continue;
                    }

                    wornArmors.push_back(armor);
                    outfitSlots |= AppendArmorModelPaths(armor, race, sex, componentPaths, 0, false, &textureOverrides, false, npc);
                }
            } else if (includeDefaultOutfit && npc->defaultOutfit) {
                for (RE::TESForm* outfitItem : npc->defaultOutfit->outfitItems) {
                    RE::TESObjectARMO* armor = outfitItem ? outfitItem->As<RE::TESObjectARMO>() : nullptr;
                    outfitSlots |= AppendArmorModelPaths(armor, race, sex, componentPaths, 0, false, &textureOverrides, false, npc);
                }
            }

            std::uint32_t coveredSlots = outfitSlots;
            coveredSlots |= AppendArmorModelPaths(npc->skin, race, sex, componentPaths, coveredSlots, true, &textureOverrides, true);
            coveredSlots |= AppendArmorModelPaths(race->skin, race, sex, componentPaths, coveredSlots, true, &textureOverrides, true);
            coveredSlots |= AppendArmorModelPaths(npc->farSkin, race, sex, componentPaths, coveredSlots, true, &textureOverrides, true);

            bool addedFaceGen = false;
            if (!actor) {
                const std::vector<std::string> faceGenPaths = GetNpcFaceGenPaths(npc);
                for (const std::string& faceGenPath : faceGenPaths) {
                    if (NifResourceExists(faceGenPath)) {
                        AppendUniqueNifPath(componentPaths, faceGenPath.c_str());
                        addedFaceGen = true;
                        break;
                    }
                }
            }

            if (!addedFaceGen && npc->headParts && npc->numHeadParts > 0) {
                for (std::int8_t headPartIndex = 0; headPartIndex < npc->numHeadParts; ++headPartIndex) {
                    RE::BGSHeadPart* headPart = npc->headParts[headPartIndex];
                    if (headPart) {
                        const char* headPartPath = headPart->GetModel();
                        AppendUniqueNifPath(componentPaths, headPartPath);
                        AppendNpcTextureOverride(&textureOverrides, headPartPath, GetNpcHeadTextureSet(npc, race, sex, headPart), false);
                    }
                }
            }

            if (componentPaths.empty()) {
                return nullptr;
            }

            const char* basePath = componentPaths.front().c_str();
            std::vector<const char*> attachmentPaths;
            attachmentPaths.reserve(componentPaths.size() - 1);
            for (std::size_t pathIndex = 1; pathIndex < componentPaths.size(); ++pathIndex) {
                attachmentPaths.push_back(componentPaths[pathIndex].c_str());
            }

            IMesh* mesh = IMesh_CreateByNifPathSet(&basePath, 1, attachmentPaths.data(), static_cast<uint32_t>(attachmentPaths.size()), width, height);
            if (!mesh) {
                return nullptr;
            }

            for (const NpcTextureOverride& textureOverride : textureOverrides) {
                std::array<const char*, NpcTexturePathCount> texturePaths{};
                for (std::size_t textureIndex = 0; textureIndex < texturePaths.size(); ++textureIndex) {
                    texturePaths[textureIndex] = textureOverride.texturePaths[textureIndex].c_str();
                }
                IMesh_SetTextureSet(mesh, textureOverride.nifPath.c_str(), texturePaths.data(), static_cast<std::uint32_t>(texturePaths.size()), textureOverride.modelSpaceNormals, textureOverride.includeBodyShape);
            }

            RE::TESNPC* tintNpc = npc;
            if (tintNpc->bodyTintColor.red == 0 && tintNpc->bodyTintColor.green == 0 && tintNpc->bodyTintColor.blue == 0) {
                RE::TESNPC* rootFaceNpc = npc->GetRootFaceNPC();
                if (rootFaceNpc) {
                    tintNpc = rootFaceNpc;
                }
            }

            const RE::Color& bodyTint = tintNpc->bodyTintColor;
            if (bodyTint.red != 0 || bodyTint.green != 0 || bodyTint.blue != 0) {
                constexpr float byteToFloat = 1.0f / 255.0f;
                mesh->bodyTintColor[0] = static_cast<float>(bodyTint.red) * byteToFloat;
                mesh->bodyTintColor[1] = static_cast<float>(bodyTint.green) * byteToFloat;
                mesh->bodyTintColor[2] = static_cast<float>(bodyTint.blue) * byteToFloat;
                mesh->useBodyTint = true;
                mesh->mustUpdate = true;
            }
            if (actor) {
                IMesh_SetFaceMorphSource(mesh, actor);
            } else {
                AttachNpcFaceMorphSource(mesh, npc);
            }
            return mesh;
        }

        inline IMesh* CreateFromBaseObject(RE::TESBoundObject* base, uint32_t width, uint32_t height) {
            if (!base) {
                return nullptr;
            }
            if (auto weapon = base->As<RE::TESObjectWEAP>()) {
                if (auto first = weapon->firstPersonModelObject) {
                    return IMesh_CreateByNifPath(first->GetModel(), width, height);
                }
            }

            if (auto npc = base->As<RE::TESNPC>()) {
                auto sex = npc->GetSex();
                auto race = npc->GetRace();

                const std::vector<std::string> faceGenPaths = GetNpcFaceGenPaths(npc);
                std::vector<const char*> basePaths;
                std::vector<const char*> attachmentPaths;
                basePaths.reserve(faceGenPaths.size() + 1);
                for (const std::string& faceGenPath : faceGenPaths) {
                    basePaths.push_back(faceGenPath.c_str());
                }

                if (npc->headParts && npc->numHeadParts > 0) {
                    for (std::int8_t i = 0; i < npc->numHeadParts; ++i) {
                        RE::BGSHeadPart* headPart = npc->headParts[i];
                        if (!headPart) {
                            continue;
                        }

                        const char* path = headPart->GetModel();
                        if (!path || !path[0]) {
                            continue;
                        }

                        if (headPart->type == RE::BGSHeadPart::HeadPartType::kFace) {
                            basePaths.push_back(path);
                        } else {
                            attachmentPaths.push_back(path);
                        }
                    }
                }

                if (!basePaths.empty()) {
                    if (IMesh* mesh = IMesh_CreateByNifPathSet(basePaths.data(), static_cast<uint32_t>(basePaths.size()), attachmentPaths.data(), static_cast<uint32_t>(attachmentPaths.size()), width, height)) {
                        AttachNpcFaceMorphSource(mesh, npc);
                        return mesh;
                    }
                }

                auto createFromArmor = [&](RE::TESObjectARMO* armor) -> IMesh* {
                    if (!armor || !race) {
                        return nullptr;
                    }

                    if (auto arma = armor->GetArmorAddon(race)) {
                        auto path = arma->bipedModels[sex].GetModel();
                        if (path && path[0]) {
                            return IMesh_CreateByNifPath(path, width, height);
                        }
                    }

                    return nullptr;
                };

                if (auto mesh = createFromArmor(npc->skin)) {
                    return mesh;
                }

                if (race) {
                    if (auto mesh = createFromArmor(race->skin)) {
                        return mesh;
                    }
                }

                if (auto mesh = createFromArmor(npc->farSkin)) {
                    return mesh;
                }
            }

            auto swap = base->As<RE::TESModel>();

            if (swap) {
                return IMesh_CreateByNifPath(swap->GetModel(), width, height);
            }
            if (auto biped = base->As<RE::TESBipedModelForm>()) {
                auto player = RE::PlayerCharacter::GetSingleton();
                auto playerBase = player->GetActorBase();
                auto sex = playerBase->GetSex();
                auto& worldModel = biped->worldModels[sex];
                return IMesh_CreateByNifPath(worldModel.GetModel(), width, height);
            }

            if (auto spell = base->As<RE::SpellItem>()) {
                if (auto obj = spell->GetMenuDisplayObject()) {
                    if (auto model = obj->As<RE::TESModel>()) {
                        return IMesh_CreateByNifPath(model->GetModel(), width, height);
                    }
                }
            }

            return nullptr;
        }

        inline IMesh* CreateFromNiAVObjectList(RE::NiAVObject* const* objects, uint32_t objectCount, uint32_t width, uint32_t height) {
            // Retained for ABI compatibility. The nifly renderer requires a NIF
            // resource path, so live scene-object lists are not renderable.
            if (!objects || objectCount == 0) {
                return nullptr;
            }

            return IMesh_CreateByNiAVObjectList(objects, objectCount, width, height);
        }

        inline IMesh* CreateFromActor(RE::Actor* actor, uint32_t width, uint32_t height) {
            if (!actor) {
                return nullptr;
            }

            return CreateWholeNpc(actor->GetActorBase(), width, height, false, actor);
        }

    }

    class Mesh {
    protected:
        Internal::IMesh* mesh;
        RE::TESBoundObject* base;

    public:
        static void Render(const char* filePath, RE::TESBoundObject* base, uint32_t width, uint32_t height) {
            std::filesystem::path path(filePath);
            if (std::filesystem::exists(path)) {
                return;
            }
            auto mesh = new Mesh(base, width, height);
            mesh->Save(filePath);
            if (mesh->mesh) {
                mesh->mesh->deleteAfterSave = true;
            }
        }
        static void Render(const char* filePath, RE::FormID id, uint32_t width, uint32_t height) {
            std::filesystem::path path(filePath);
            if (std::filesystem::exists(path)) {
                return;
            }
            auto mesh = new Mesh(id, width, height);
            mesh->Save(filePath);
            if (mesh->mesh) {
                mesh->mesh->deleteAfterSave = true;
            }
        }
        static void Render(const char* filePath, const char* nifPath, uint32_t width, uint32_t height) {
            std::filesystem::path path(filePath);
            if (std::filesystem::exists(path)) {
                return;
            }
            auto mesh = new Mesh(nifPath, width, height);
            mesh->Save(filePath);
            if (mesh->mesh) {
                mesh->mesh->deleteAfterSave = true;
            }
        }
        void Save(const char* filePath) {
            if (!mesh) {
                return;
            }
            if (mesh->SRV) {
                Internal::IMesh_Save(mesh, filePath);
            } else {
                mesh->savePath = strdup(filePath);
                mesh->saveNextFrame = true;
            }
        }
        ID3D11ShaderResourceView* GetResourceView() {
            if (!mesh) {
                return nullptr;
            }
            return mesh->SRV;
        }
        RE::TESBoundObject* GetBase() { return base; }
        void SetRotation(RE::NiMatrix3 rotation) {
            if (!mesh) {
                return;
            }
            mesh->rotation = rotation;
            mesh->mustUpdate = true;
        }
        void SetPosition(RE::NiPoint3 position) {
            if (!mesh) {
                return;
            }
            mesh->position = position;
            mesh->mustUpdate = true;
        }
        void ScaleUp(float scale) {
            if (!mesh) {
                return;
            }
            mesh->scale *= scale;
            mesh->mustUpdate = true;
        }
        void SetAlwaysUpdate(bool value) {
            if (!mesh) {
                return;
            }
            mesh->alwaysUpdate = value;
        }
        std::uint32_t GetLightCount() const {
            return mesh ? Internal::IMesh_GetLightCount(mesh) : 0;
        }
        Internal::ILight* GetLight(std::uint32_t lightIndex) const {
            return mesh ? Internal::IMesh_GetLight(mesh, lightIndex) : nullptr;
        }
        Internal::ILight* AddLight(
            float directionX,
            float directionY,
            float directionZ,
            float red,
            float green,
            float blue,
            float strength = 1.0f)
        {
            return mesh
                ? Internal::IMesh_AddLight(
                      mesh,
                      directionX,
                      directionY,
                      directionZ,
                      red,
                      green,
                      blue,
                      strength)
                : nullptr;
        }
        bool ClearLights() {
            return mesh && Internal::IMesh_ClearLights(mesh);
        }
        bool SetExposure(float exposure) {
            return mesh && Internal::IMesh_SetExposure(mesh, exposure);
        }
        bool GetExposure(float& exposure) const {
            return mesh && Internal::IMesh_GetExposure(mesh, &exposure);
        }
        bool SetHairTint(float red, float green, float blue) {
            return mesh && Internal::IMesh_SetHairTint(mesh, red, green, blue);
        }
        bool ClearHairTint() { return mesh && Internal::IMesh_ClearHairTint(mesh); }
        bool SetAmbientColor(float red, float green, float blue) { return mesh && Internal::IMesh_SetAmbientColor(mesh, red, green, blue); }
        bool SetUpdateInterval(std::uint32_t milliseconds) { return mesh && Internal::IMesh_SetUpdateInterval(mesh, milliseconds); }
        bool SetRenderOnChange(bool enabled) { return mesh && Internal::IMesh_SetRenderOnChange(mesh, enabled); }
        bool SetAsyncPresent(bool enabled) { return mesh && Internal::IMesh_SetAsyncPresent(mesh, enabled); }
        bool SetOutputGamma(float gamma) { return mesh && Internal::IMesh_SetOutputGamma(mesh, gamma); }
        bool SetToneMapping(std::uint32_t mode) { return mesh && Internal::IMesh_SetToneMapping(mesh, mode); }
        bool SetLiveMorphAllParts(bool enabled) { return mesh && Internal::IMesh_SetLiveMorphAllParts(mesh, enabled); }
        bool SetLiveMorphExcluded(const char* keyword, bool excluded) { return mesh && Internal::IMesh_SetLiveMorphExcluded(mesh, keyword, excluded); }
        bool SetSkinShading(float softness, float specularScale) { return mesh && Internal::IMesh_SetSkinShading(mesh, softness, specularScale); }
        bool SetLiveMorphAlias(const char* nifPath, const char* liveShapeName) { return mesh && Internal::IMesh_SetLiveMorphAlias(mesh, nifPath, liveShapeName); }
        bool SetHairShading(float specularScale) { return mesh && Internal::IMesh_SetHairShading(mesh, specularScale); }
        bool SetAntialiasing(std::uint32_t samples) { return mesh && Internal::IMesh_SetAntialiasing(mesh, samples); }
        bool SetFreezeBodyPose(bool enabled) { return mesh && Internal::IMesh_SetFreezeBodyPose(mesh, enabled); }
        bool SetAnimatedRegions(const char* splitBone, bool animateSubtree, bool animateRest) { return mesh && Internal::IMesh_SetAnimatedRegions(mesh, splitBone, animateSubtree, animateRest); }
        std::uint32_t HideShapesBelow(float z) { return mesh ? Internal::IMesh_HideShapesBelow(mesh, z) : 0; }
        bool SetLivePoseSubtree(const char* subtreeRootBone) { return mesh && Internal::IMesh_SetLivePoseSubtree(mesh, subtreeRootBone); }
        bool SetSkeletonSource(RE::Actor* actor) { return mesh && Internal::IMesh_SetSkeletonSource(mesh, actor); }
        bool SetAnimationPhase(float phase, float speed = 1.0f) { return mesh && Internal::IMesh_SetAnimationPhase(mesh, phase, speed); }
        bool SetShapeAliasByVertexCount(const char* nifPath, std::uint32_t vertexCount, const char* alias) {
            return mesh && Internal::IMesh_SetShapeAliasByVertexCount(mesh, nifPath, vertexCount, alias);
        }
        std::uint32_t SetTexturePixelsByTexture(const char* nifPath, const char* texturePath, std::uint32_t textureSetSlot,
                                                std::uint32_t dxgiFormat, std::uint32_t width, std::uint32_t height,
                                                const void* pixels, std::uint32_t rowPitch, std::uint32_t rowCount) {
            return mesh ? Internal::IMesh_SetTexturePixelsByTexture(mesh, nifPath, texturePath, textureSetSlot, dxgiFormat, width, height,
                                                                     pixels, rowPitch, rowCount) : 0;
        }
        std::uint32_t SetShapeDye(const char* nifPath, const char* shapeName, int mode, float red, float green, float blue) {
            return mesh ? Internal::IMesh_SetShapeDye(mesh, nifPath, shapeName, mode, red, green, blue) : 0;
        }
        std::uint32_t SetShapeOverlay(const char* nifPath, const char* shapeName, std::uint32_t vertexCount, std::uint32_t layer,
                                      const char* diffusePath, std::uint32_t flags, float red, float green, float blue, float alpha) {
            return mesh ? Internal::IMesh_SetShapeOverlay(mesh, nifPath, shapeName, vertexCount, layer, diffusePath, flags, red, green, blue, alpha) : 0;
        }
        std::uint32_t ClearShapeOverlays() { return mesh ? Internal::IMesh_ClearShapeOverlays(mesh) : 0; }
        bool SetShapeOpacity(const char* nifPath, const char* shapeName, float opacity) {
            return mesh && Internal::IMesh_SetShapeOpacity(mesh, nifPath, shapeName, opacity);
        }
        bool SetShadows(bool enabled) { return mesh && Internal::IMesh_SetShadows(mesh, enabled); }
        std::uint32_t SetShapeMaterial(const char* nifPath, const char* shapeName, float specularRed, float specularGreen, float specularBlue,
                                       float specularStrength, float glossiness, float environmentScale, std::uint32_t flags) {
            return mesh ? Internal::IMesh_SetShapeMaterial(mesh, nifPath, shapeName, specularRed, specularGreen, specularBlue,
                                                           specularStrength, glossiness, environmentScale, flags) : 0;
        }
        std::uint32_t SetShapeHairTint(const char* nifPath, const char* shapeName, float red, float green, float blue) {
            return mesh ? Internal::IMesh_SetShapeHairTint(mesh, nifPath, shapeName, red, green, blue) : 0;
        }
        std::uint32_t SetEnvironmentMultiplierMatching(const char* keyword, float multiplier) { return mesh ? Internal::IMesh_SetEnvironmentMultiplierMatching(mesh, keyword, multiplier) : 0; }
        bool SetLivePoseSource(RE::Actor* actor, const char* anchorBone = "NPC Head [Head]") { return mesh && Internal::IMesh_SetLivePoseSource(mesh, actor, anchorBone); }
        bool SetColorGrading(float saturation, float contrast) { return mesh && Internal::IMesh_SetColorGrading(mesh, saturation, contrast); }
        bool SetFaceTintPixels(std::uint32_t dxgiFormat, std::uint32_t width, std::uint32_t height, const void* pixels, std::uint32_t rowPitch, std::uint32_t rowCount) {
            return mesh && Internal::IMesh_SetFaceTintPixels(mesh, dxgiFormat, width, height, pixels, rowPitch, rowCount);
        }
        bool ClearFaceTint() { return mesh && Internal::IMesh_ClearFaceTint(mesh); }
        std::uint32_t SetShapeVisible(const char* nifPath, const char* shapeName, bool visible) {
            return mesh ? Internal::IMesh_SetShapeVisible(mesh, nifPath, shapeName, visible) : 0;
        }
        std::uint32_t SetShapeTexturePixels(const char* nifPath, const char* shapeName, std::uint32_t textureSetSlot, std::uint32_t dxgiFormat, std::uint32_t width, std::uint32_t height, const void* pixels, std::uint32_t rowPitch, std::uint32_t rowCount) {
            return mesh ? Internal::IMesh_SetShapeTexturePixels(mesh, nifPath, shapeName, textureSetSlot, dxgiFormat, width, height, pixels, rowPitch, rowCount) : 0;
        }
        std::uint32_t SetShapesVisibleMatching(const char* keyword, bool visible) {
            return mesh ? Internal::IMesh_SetShapesVisibleMatching(mesh, keyword, visible) : 0;
        }
        bool SetShapeTexturePaths(const char* nifPath, const char* shapeName, const char* const* texturePaths, std::uint32_t texturePathCount) {
            return mesh && Internal::IMesh_SetShapeTexturePaths(mesh, nifPath, shapeName, texturePaths, texturePathCount);
        }
        bool GetFaceBounds(RE::NiPoint3& minimum, RE::NiPoint3& maximum) const {
            float low[3]{};
            float high[3]{};
            if (!mesh || !Internal::IMesh_GetFaceBounds(mesh, low, high)) {
                return false;
            }
            minimum = RE::NiPoint3{low[0], low[1], low[2]};
            maximum = RE::NiPoint3{high[0], high[1], high[2]};
            return true;
        }
        bool SetBoneLocalPose(const char* const* boneNames, const std::int16_t* parentIndices, const BoneTransform* transforms, uint32_t transformCount) {
            if (!mesh) {
                return false;
            }
            return Internal::IMesh_SetBoneLocalPose(mesh, boneNames, parentIndices, transforms, transformCount);
        }
        bool PlayAnimation(const char* animationPath, bool loop = true, const char* skeletonPath = "meshes\\actors\\character\\character assets\\skeleton.hkx") {
            if (!mesh) {
                return false;
            }
            return Internal::IMesh_PlayAnimation(mesh, animationPath, skeletonPath, loop);
        }
        bool SetFaceMorphSource(RE::Actor* actor) {
            if (!mesh || !actor) {
                return false;
            }
            return Internal::IMesh_SetFaceMorphSource(mesh, actor);
        }
        bool SetMorph(const char* triPath, const char* morphName, float value = 1.0f) {
            if (!mesh || !triPath || !morphName) {
                return false;
            }
            return Internal::IMesh_SetMorph(mesh, triPath, morphName, value);
        }
        bool ClearFaceMorphs() { return mesh && Internal::IMesh_ClearFaceMorphs(mesh); }
        bool SetExpression(RE::BSFaceGenKeyframeMultiple::Expression expression, float value = 1.0f) {
            if (!mesh || !base) {
                return false;
            }

            RE::TESNPC* npc = base->As<RE::TESNPC>();
            if (!npc) {
                return false;
            }

            const bool cleared = ClearFaceMorphs();
            if (expression == RE::BSFaceGenKeyframeMultiple::MoodNeutral) {
                return cleared;
            }

            const char* expressionName = RE::BSFaceGenKeyframeMultiple::GetExpressionName(static_cast<std::uint32_t>(expression));
            if (!expressionName || !expressionName[0]) {
                return false;
            }

            RE::TESNPC* faceNpc = npc->GetRootFaceNPC();
            if (!faceNpc) {
                faceNpc = npc;
            }

            std::vector<RE::BGSHeadPart*> pending;
            std::vector<RE::BGSHeadPart*> processed;
            pending.reserve(faceNpc->numHeadParts + npc->numHeadParts);
            RE::TESNPC* faceSources[2]{faceNpc, npc};
            for (RE::TESNPC* faceSource : faceSources) {
                if (!faceSource || !faceSource->headParts || faceSource->numHeadParts <= 0) {
                    continue;
                }
                for (std::int8_t headPartIndex = 0; headPartIndex < faceSource->numHeadParts; ++headPartIndex) {
                    if (faceSource->headParts[headPartIndex]) {
                        pending.push_back(faceSource->headParts[headPartIndex]);
                    }
                }
            }

            bool applied = false;
            while (!pending.empty()) {
                RE::BGSHeadPart* headPart = pending.back();
                pending.pop_back();
                if (!headPart || std::find(processed.begin(), processed.end(), headPart) != processed.end()) {
                    continue;
                }
                processed.push_back(headPart);

                const char* triPath = headPart->morphs[RE::BGSHeadPart::MorphIndices::kDefaultMorph].GetModel();
                if (triPath && triPath[0]) {
                    applied = SetMorph(triPath, expressionName, value) || applied;
                }

                for (RE::BGSHeadPart* extraPart : headPart->extraParts) {
                    if (extraPart) {
                        pending.push_back(extraPart);
                    }
                }
            }
            return applied;
        }
        ~Mesh() {
            if (mesh) {
                Internal::IMesh_Delete(mesh);
            }
        }

        Mesh(RE::TESBoundObject* base, uint32_t width, uint32_t height) {
            this->base = base;
            mesh = Internal::CreateFromBaseObject(base, width, height);
        }

        Mesh(RE::FormID id, uint32_t width, uint32_t height) {
            base = RE::TESForm::LookupByID<RE::TESBoundObject>(id);
            if (!base) {
                mesh = nullptr;
                return;
            }
            mesh = Internal::CreateFromBaseObject(base, width, height);
        }
        // The meshes\ prefix is optional.
        Mesh(const char* path, uint32_t width, uint32_t height) {
            base = nullptr;
            mesh = Internal::IMesh_CreateByNifPath(path, width, height);
        }
        Mesh(RE::NiAVObject* const* objects, uint32_t objectCount, uint32_t width, uint32_t height) {
            base = nullptr;
            mesh = Internal::CreateFromNiAVObjectList(objects, objectCount, width, height);
        }
        Mesh(const std::vector<RE::NiAVObject*>& objects, uint32_t width, uint32_t height) {
            base = nullptr;
            mesh = Internal::CreateFromNiAVObjectList(objects.data(), static_cast<uint32_t>(objects.size()), width, height);
        }
        Mesh(RE::Actor* actor, uint32_t width, uint32_t height) {
            base = actor ? actor->GetActorBase() : nullptr;
            mesh = Internal::CreateFromActor(actor, width, height);
        }

    protected:
        Mesh(Internal::IMesh* createdMesh, RE::TESBoundObject* sourceBase) : mesh(createdMesh), base(sourceBase) {}
    };

    class WholeNpcMesh : public Mesh {
    public:
        WholeNpcMesh(RE::TESNPC* npc, uint32_t width, uint32_t height, bool includeDefaultOutfit = true) : Mesh(Internal::CreateWholeNpc(npc, width, height, includeDefaultOutfit), npc) {}

        WholeNpcMesh(RE::FormID id, uint32_t width, uint32_t height, bool includeDefaultOutfit = true) : WholeNpcMesh(RE::TESForm::LookupByID<RE::TESNPC>(id), width, height, includeDefaultOutfit) {}
    };

#ifdef ENABLE_MENU_FRAMEWORK
    class OrbitMesh : public Mesh {
        RE::NiMatrix3 orientation;
        bool orientationChanged = true;
        uint32_t renderWidth;
        uint32_t renderHeight;

    protected:
        OrbitMesh(Internal::IMesh* createdMesh, RE::TESBoundObject* sourceBase, uint32_t width, uint32_t height) : Mesh(createdMesh, sourceBase), renderWidth(width), renderHeight(height) { ScaleUp(0.8f); }

    public:
        void SetOrbitOrientation(RE::NiMatrix3 orientation) {
            if (!mesh) {
                return;
            }

            this->orientation = orientation;
            orientationChanged = true;
        }

        OrbitMesh(RE::TESBoundObject* base, uint32_t width, uint32_t height) : Mesh(base, width, height), renderWidth(width), renderHeight(height) { ScaleUp(0.8f); }

        OrbitMesh(RE::FormID id, uint32_t width, uint32_t height) : Mesh(id, width, height), renderWidth(width), renderHeight(height) { ScaleUp(0.8f); }

        OrbitMesh(const char* path, uint32_t width, uint32_t height) : Mesh(path, width, height), renderWidth(width), renderHeight(height) { ScaleUp(0.8f); }

        OrbitMesh(RE::NiAVObject* const* objects, uint32_t objectCount, uint32_t width, uint32_t height) : Mesh(objects, objectCount, width, height), renderWidth(width), renderHeight(height) { ScaleUp(0.8f); }

        OrbitMesh(const std::vector<RE::NiAVObject*>& objects, uint32_t width, uint32_t height) : Mesh(objects, width, height), renderWidth(width), renderHeight(height) { ScaleUp(0.8f); }

        OrbitMesh(RE::Actor* actor, uint32_t width, uint32_t height) : Mesh(actor, width, height), renderWidth(width), renderHeight(height) { ScaleUp(0.8f); }

        void Render(const char* name) {
            const ImGuiMCP::ImVec2 imageSize{static_cast<float>(renderWidth), static_cast<float>(renderHeight)};

            ImGuiMCP::InvisibleButton(name, imageSize);
            const auto imageMin = ImGuiMCP::GetItemRectMin();
            const auto imageMax = ImGuiMCP::GetItemRectMax();
            ImGuiMCP::ImDrawList* drawList = ImGuiMCP::GetWindowDrawList();
            ID3D11ShaderResourceView* resourceView = GetResourceView();

            if (resourceView) {
                ImGuiMCP::ImDrawListManager::AddImage(drawList, (ImGuiMCP::ImTextureID)resourceView, imageMin, imageMax, {0, 0}, {1, 1}, IM_COL32_WHITE);

                if (ImGuiMCP::IsItemActive() && ImGuiMCP::IsMouseDown(ImGuiMCP::ImGuiMouseButton_Left)) {
                    const auto delta = ImGuiMCP::GetIO()->MouseDelta;

                    if (delta.x != 0.0f || delta.y != 0.0f) {
                        const auto camera = RE::UI3DSceneManager::GetSingleton()->camera;

                        RE::NiMatrix3 yaw;
                        yaw.SetEulerAnglesXYZ(0.0f, -delta.x * 0.01f, 0.0f);

                        RE::NiMatrix3 pitch;
                        pitch.SetEulerAnglesXYZ(0.0f, 0.0f, -delta.y * 0.01f);

                        const auto cameraRotation = camera->world.rotate;
                        const auto cameraDelta = cameraRotation * pitch * yaw * cameraRotation.Transpose();

                        orientation = cameraDelta * orientation;
                        orientationChanged = true;
                    }
                }

                if (orientationChanged) {
                    SetRotation(orientation);
                    orientationChanged = false;
                }
            } else {
                ImGuiMCP::ImDrawListManager::AddRectFilled(drawList, imageMin, imageMax, IM_COL32(32, 32, 32, 255), 0.0f, 0);
                ImGuiMCP::ImDrawListManager::AddRect(drawList, imageMin, imageMax, IM_COL32(96, 96, 96, 255), 0.0f, 0, 1.0f);
                ImGuiMCP::ImDrawListManager::AddText(drawList, {imageMin.x + 8.0f, imageMin.y + 8.0f}, IM_COL32(192, 192, 192, 255), "Mesh unavailable");
            }
        }
    };

    class WholeNpcOrbitMesh : public OrbitMesh {
    public:
        WholeNpcOrbitMesh(RE::TESNPC* npc, uint32_t width, uint32_t height, bool includeDefaultOutfit = true) : OrbitMesh(Internal::CreateWholeNpc(npc, width, height, includeDefaultOutfit), npc, width, height) {}

        WholeNpcOrbitMesh(RE::FormID id, uint32_t width, uint32_t height, bool includeDefaultOutfit = true) : WholeNpcOrbitMesh(RE::TESForm::LookupByID<RE::TESNPC>(id), width, height, includeDefaultOutfit) {}
    };
#endif
}
