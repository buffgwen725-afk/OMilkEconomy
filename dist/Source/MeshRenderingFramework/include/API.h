#pragma once

#include "MeshRenderingFrameworkAPI.h"

#define FUNCTION_PREFIX extern "C" [[maybe_unused]] __declspec(dllexport)

FUNCTION_PREFIX MeshRenderingFrameworkAPI::Internal::IMesh* IMesh_CreateByNifPath(const char* nifPath, uint32_t width, uint32_t height);
FUNCTION_PREFIX MeshRenderingFrameworkAPI::Internal::IMesh* IMesh_CreateByNifPathSet(
    const char* const* basePaths,
    uint32_t basePathCount,
    const char* const* attachmentPaths,
    uint32_t attachmentPathCount,
    uint32_t width,
    uint32_t height);
FUNCTION_PREFIX MeshRenderingFrameworkAPI::Internal::IMesh* IMesh_CreateByNiAVObjectList(RE::NiAVObject* const* objects, uint32_t objectCount, uint32_t width, uint32_t height);
FUNCTION_PREFIX bool IMesh_SetBoneLocalPose(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* const* boneNames,
    const std::int16_t* parentIndices,
    const MeshRenderingFrameworkAPI::BoneTransform* transforms,
    uint32_t transformCount);
FUNCTION_PREFIX bool IMesh_PlayAnimation(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* animationPath,
    const char* skeletonPath,
    bool loop);
FUNCTION_PREFIX bool IMesh_SetFaceMorphSource(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    RE::Actor* actor);
FUNCTION_PREFIX bool IMesh_SetMorph(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* triPath,
    const char* morphName,
    float value);
FUNCTION_PREFIX bool IMesh_ClearFaceMorphs(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
FUNCTION_PREFIX bool IMesh_SetTextureSet(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* const* texturePaths,
    std::uint32_t texturePathCount,
    bool modelSpaceNormals,
    bool includeBodyShape);
FUNCTION_PREFIX std::uint32_t IMesh_GetLightCount(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
FUNCTION_PREFIX MeshRenderingFrameworkAPI::Internal::ILight* IMesh_GetLight(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    std::uint32_t lightIndex);
FUNCTION_PREFIX MeshRenderingFrameworkAPI::Internal::ILight* IMesh_AddLight(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float directionX,
    float directionY,
    float directionZ,
    float red,
    float green,
    float blue,
    float strength);
FUNCTION_PREFIX bool IMesh_ClearLights(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
FUNCTION_PREFIX bool IMesh_SetExposure(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float exposure);
FUNCTION_PREFIX bool IMesh_GetExposure(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float* exposure);
// Live-actor tints (added in the live-tints patch). Each is additive: older
// callers never look these exports up.
FUNCTION_PREFIX bool IMesh_SetHairTint(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float red,
    float green,
    float blue);
FUNCTION_PREFIX bool IMesh_ClearHairTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
FUNCTION_PREFIX bool IMesh_SetAmbientColor(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float red,
    float green,
    float blue);
FUNCTION_PREFIX bool IMesh_SetUpdateInterval(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    std::uint32_t milliseconds);
FUNCTION_PREFIX bool IMesh_SetLiveMorphExcluded(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* keyword,
    bool excluded);
FUNCTION_PREFIX bool IMesh_SetLiveMorphAlias(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* liveShapeName);
FUNCTION_PREFIX bool IMesh_SetHairShading(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float specularScale);
FUNCTION_PREFIX bool IMesh_SetSkinShading(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float softness,
    float specularScale);
FUNCTION_PREFIX bool IMesh_SetLiveMorphAllParts(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    bool enabled);
FUNCTION_PREFIX bool IMesh_SetAntialiasing(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    std::uint32_t samples);
FUNCTION_PREFIX bool IMesh_SetRenderOnChange(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    bool enabled);
FUNCTION_PREFIX bool IMesh_SetAsyncPresent(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    bool enabled);
FUNCTION_PREFIX bool IMesh_SetOutputGamma(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float gamma);
FUNCTION_PREFIX void MRF_SetTextureCacheBudget(std::uint32_t megabytes);
FUNCTION_PREFIX void MRF_SetBodyWeight(float weight);
FUNCTION_PREFIX void MRF_SetVerboseLogging(bool verbose);
FUNCTION_PREFIX std::uint32_t MRF_GetExtensionLevel();
FUNCTION_PREFIX void* MRF_PrepareByNifPathSet(
    const char* const* basePaths,
    uint32_t basePathCount,
    const char* const* attachmentPaths,
    uint32_t attachmentPathCount,
    uint32_t width,
    uint32_t height,
    float bodyWeight);
FUNCTION_PREFIX MeshRenderingFrameworkAPI::Internal::IMesh* IMesh_CreateFromPrepared(void* prepared);
FUNCTION_PREFIX void MRF_DiscardPrepared(void* prepared);
FUNCTION_PREFIX bool IMesh_SetToneMapping(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    std::uint32_t mode);
FUNCTION_PREFIX bool IMesh_SetAnimatedRegions(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* splitBone,
    bool animateSubtree,
    bool animateRest);
FUNCTION_PREFIX bool IMesh_SetFreezeBodyPose(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    bool enabled);
FUNCTION_PREFIX std::uint32_t IMesh_HideShapesBelow(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float z);
FUNCTION_PREFIX bool IMesh_SetLivePoseSource(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    RE::Actor* actor,
    const char* anchorBone);
FUNCTION_PREFIX bool IMesh_SetSkeletonSource(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    RE::Actor* actor);
FUNCTION_PREFIX bool IMesh_SetShapeAliasByVertexCount(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    std::uint32_t vertexCount,
    const char* alias);
FUNCTION_PREFIX std::uint32_t IMesh_SetTexturePixelsByTexture(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* texturePath,
    std::uint32_t textureSetSlot,
    std::uint32_t dxgiFormat,
    std::uint32_t width,
    std::uint32_t height,
    const void* pixels,
    std::uint32_t rowPitch,
    std::uint32_t rowCount);
FUNCTION_PREFIX std::uint32_t IMesh_SetShapeDye(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    int mode,
    float red,
    float green,
    float blue);
FUNCTION_PREFIX std::uint32_t IMesh_SetShapeOverlay(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    std::uint32_t vertexCount,
    std::uint32_t layer,
    const char* diffusePath,
    std::uint32_t flags,
    float red,
    float green,
    float blue,
    float alpha);
FUNCTION_PREFIX std::uint32_t IMesh_ClearShapeOverlays(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
FUNCTION_PREFIX bool IMesh_AddGuest(MeshRenderingFrameworkAPI::Internal::IMesh* host, MeshRenderingFrameworkAPI::Internal::IMesh* guest);
FUNCTION_PREFIX bool IMesh_RemoveGuest(MeshRenderingFrameworkAPI::Internal::IMesh* host, MeshRenderingFrameworkAPI::Internal::IMesh* guest);
FUNCTION_PREFIX std::uint32_t IMesh_AttachNifToBone(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* boneName, const MeshRenderingFrameworkAPI::BoneTransform* offset);
FUNCTION_PREFIX bool IMesh_DetachNif(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t attachmentId);
FUNCTION_PREFIX bool IMesh_GetBoneScreenPosition(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* boneName, float* xyz);
FUNCTION_PREFIX bool IMesh_SetMorphAdditive(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* triPath, const char* morphName, float value);
FUNCTION_PREFIX bool IMesh_FreezeLiveFace(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
FUNCTION_PREFIX bool IMesh_SetShapeOpacity(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName, float opacity);
FUNCTION_PREFIX bool IMesh_SetShadows(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled);
FUNCTION_PREFIX std::uint32_t IMesh_SetShapeMaterial(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    float specularRed,
    float specularGreen,
    float specularBlue,
    float specularStrength,
    float glossiness,
    float environmentScale,
    std::uint32_t flags);
FUNCTION_PREFIX std::uint32_t IMesh_SetShapeHairTint(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    float red,
    float green,
    float blue);
FUNCTION_PREFIX bool IMesh_SetAnimationPhase(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float phase,
    float speed);
FUNCTION_PREFIX bool IMesh_SetLivePoseSubtree(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* subtreeRootBone);
FUNCTION_PREFIX std::uint32_t IMesh_SetEnvironmentMultiplierMatching(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* keyword,
    float multiplier);
FUNCTION_PREFIX bool IMesh_SetColorGrading(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float saturation,
    float contrast);
FUNCTION_PREFIX bool IMesh_SetFaceTintPixels(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    std::uint32_t dxgiFormat,
    std::uint32_t width,
    std::uint32_t height,
    const void* pixels,
    std::uint32_t rowPitch,
    std::uint32_t rowCount);
FUNCTION_PREFIX bool IMesh_ClearFaceTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
FUNCTION_PREFIX bool IMesh_SetShapeTexturePaths(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    const char* const* texturePaths,
    std::uint32_t texturePathCount);
// Return the number of shapes whose visibility changed.
FUNCTION_PREFIX std::uint32_t IMesh_SetShapeVisible(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    bool visible);
FUNCTION_PREFIX std::uint32_t IMesh_SetShapeTexturePixels(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    std::uint32_t textureSetSlot,
    std::uint32_t dxgiFormat,
    std::uint32_t width,
    std::uint32_t height,
    const void* pixels,
    std::uint32_t rowPitch,
    std::uint32_t rowCount);
FUNCTION_PREFIX std::uint32_t IMesh_SetShapesVisibleMatching(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* keyword,
    bool visible);
FUNCTION_PREFIX bool IMesh_GetFaceBounds(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float* minimum,
    float* maximum);
FUNCTION_PREFIX bool ILight_SetDirection(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float x,
    float y,
    float z);
FUNCTION_PREFIX bool ILight_GetDirection(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* x,
    float* y,
    float* z);
FUNCTION_PREFIX bool ILight_SetColor(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float red,
    float green,
    float blue);
FUNCTION_PREFIX bool ILight_GetColor(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* red,
    float* green,
    float* blue);
FUNCTION_PREFIX bool ILight_SetStrength(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float strength);
FUNCTION_PREFIX bool ILight_GetStrength(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* strength);
FUNCTION_PREFIX void IMesh_Delete(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
FUNCTION_PREFIX MeshRenderingFrameworkAPI::Internal::IMesh* IMesh_Save(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* filePath);
