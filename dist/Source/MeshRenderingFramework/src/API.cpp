#include "API.h"
#include "RenderManager.h"

namespace
{
    void AddRenderTargetReference(uint32_t width, uint32_t height)
    {
        const auto key = RenderTarget::GetKey(width, height);

        std::unique_lock lock(RenderManager::mutex);
        auto renderTargetIt = RenderManager::renderTarget.find(key);
        if (renderTargetIt != RenderManager::renderTarget.end()) {
            renderTargetIt->second->numReferences++;
        } else {
            auto target = new RenderTarget();
            target->width = width;
            target->height = height;
            target->numReferences = 1;
            RenderManager::renderTarget[key] = target;
        }
    }
}

MeshRenderingFrameworkAPI::Internal::IMesh* IMesh_CreateByNifPath(const char* nifPath, uint32_t width, uint32_t height) {
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh = RenderManager::AddByNifPAth(nifPath, width, height);
    if (mesh) {
        AddRenderTargetReference(width, height);
        if (!RenderManager::Render(mesh)) {
            ::IMesh_Delete(mesh);
            return nullptr;
        }
    }
    return mesh;
}

MeshRenderingFrameworkAPI::Internal::IMesh* IMesh_CreateByNifPathSet(
    const char* const* basePaths,
    uint32_t basePathCount,
    const char* const* attachmentPaths,
    uint32_t attachmentPathCount,
    uint32_t width,
    uint32_t height)
{
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh = nullptr;
    try {
        mesh = RenderManager::AddByNifPathSet(
            basePaths,
            basePathCount,
            attachmentPaths,
            attachmentPathCount,
            width,
            height);
    } catch (const std::exception& error) {
        logger::error("IMesh_CreateByNifPathSet failed: {}", error.what());
        return nullptr;
    } catch (...) {
        logger::error("IMesh_CreateByNifPathSet failed with an unknown error");
        return nullptr;
    }
    if (mesh) {
        AddRenderTargetReference(width, height);
        if (!RenderManager::Render(mesh)) {
            ::IMesh_Delete(mesh);
            return nullptr;
        }
    }
    return mesh;
}

void* MRF_PrepareByNifPathSet(
    const char* const* basePaths,
    uint32_t basePathCount,
    const char* const* attachmentPaths,
    uint32_t attachmentPathCount,
    uint32_t width,
    uint32_t height,
    float bodyWeight)
{
    try {
        return RenderManager::PrepareByNifPathSet(basePaths, basePathCount, attachmentPaths, attachmentPathCount, width, height,
                                                  std::clamp(std::isfinite(bodyWeight) ? bodyWeight : 1.0f, 0.0f, 1.0f));
    } catch (const std::exception& error) {
        logger::error("MRF_PrepareByNifPathSet failed: {}", error.what());
    } catch (...) {
        logger::error("MRF_PrepareByNifPathSet failed with an unknown error");
    }
    return nullptr;
}

MeshRenderingFrameworkAPI::Internal::IMesh* IMesh_CreateFromPrepared(void* prepared)
{
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh = RenderManager::AdoptPrepared(static_cast<Mesh*>(prepared));
    if (mesh) {
        AddRenderTargetReference(mesh->width, mesh->height);
        if (!RenderManager::Render(mesh)) {
            ::IMesh_Delete(mesh);
            return nullptr;
        }
    }
    return mesh;
}

void MRF_DiscardPrepared(void* prepared)
{
    delete static_cast<Mesh*>(prepared);
}

MeshRenderingFrameworkAPI::Internal::IMesh* IMesh_CreateByNiAVObjectList(RE::NiAVObject* const* objects, uint32_t objectCount, uint32_t width, uint32_t height) {
    if (!objects || objectCount == 0) {
        return nullptr;
    }

    bool hasObject = false;
    for (uint32_t i = 0; i < objectCount; ++i) {
        if (objects[i]) {
            hasObject = true;
            break;
        }
    }

    if (!hasObject) {
        return nullptr;
    }

    // nifly operates on serialized NIF streams and cannot reconstruct a source
    // file from arbitrary live Creation Engine scene objects.
    return RenderManager::AddByNiAVObjectList(objects, objectCount, width, height);
}

bool IMesh_SetBoneLocalPose(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* const* boneNames,
    const std::int16_t* parentIndices,
    const MeshRenderingFrameworkAPI::BoneTransform* transforms,
    uint32_t transformCount)
{
    return RenderManager::SetBoneLocalPose(
        mesh,
        boneNames,
        parentIndices,
        transforms,
        transformCount);
}

bool IMesh_PlayAnimation(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* animationPath,
    const char* skeletonPath,
    bool loop)
{
    return RenderManager::PlayAnimation(mesh, animationPath, skeletonPath, loop);
}

bool IMesh_SetFaceMorphSource(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    RE::Actor* actor)
{
    return RenderManager::SetFaceMorphSource(mesh, actor);
}

bool IMesh_SetMorph(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* triPath,
    const char* morphName,
    float value)
{
    return RenderManager::SetMorph(mesh, triPath, morphName, value);
}

bool IMesh_ClearFaceMorphs(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    return RenderManager::ClearFaceMorphs(mesh);
}

bool IMesh_SetTextureSet(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* const* texturePaths,
    std::uint32_t texturePathCount,
    bool modelSpaceNormals,
    bool includeBodyShape)
{
    return RenderManager::SetTextureSet(
        mesh,
        nifPath,
        texturePaths,
        texturePathCount,
        modelSpaceNormals,
        includeBodyShape);
}

std::uint32_t IMesh_GetLightCount(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    return RenderManager::GetLightCount(mesh);
}

MeshRenderingFrameworkAPI::Internal::ILight* IMesh_GetLight(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    std::uint32_t lightIndex)
{
    return RenderManager::GetLight(mesh, lightIndex);
}

MeshRenderingFrameworkAPI::Internal::ILight* IMesh_AddLight(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float directionX,
    float directionY,
    float directionZ,
    float red,
    float green,
    float blue,
    float strength)
{
    return RenderManager::AddLight(
        mesh,
        directionX,
        directionY,
        directionZ,
        red,
        green,
        blue,
        strength);
}

bool IMesh_ClearLights(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    return RenderManager::ClearLights(mesh);
}

bool IMesh_SetExposure(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float exposure)
{
    return RenderManager::SetExposure(mesh, exposure);
}

bool IMesh_GetExposure(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float* exposure)
{
    return RenderManager::GetExposure(mesh, exposure);
}

bool IMesh_SetHairTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float red, float green, float blue)
{
    return RenderManager::SetHairTint(mesh, red, green, blue);
}

bool IMesh_SetAmbientColor(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float red, float green, float blue)
{
    return RenderManager::SetAmbientColor(mesh, red, green, blue);
}

bool IMesh_SetUpdateInterval(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t milliseconds)
{
    return RenderManager::SetUpdateInterval(mesh, milliseconds);
}

bool IMesh_SetLiveMorphExcluded(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* keyword, bool excluded)
{
    return RenderManager::SetLiveMorphExcluded(mesh, keyword, excluded);
}

bool IMesh_SetLiveMorphAlias(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* liveShapeName)
{
    return RenderManager::SetLiveMorphAlias(mesh, nifPath, liveShapeName);
}

bool IMesh_SetHairShading(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float specularScale)
{
    return RenderManager::SetHairShading(mesh, specularScale);
}

bool IMesh_SetSkinShading(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float softness, float specularScale)
{
    return RenderManager::SetSkinShading(mesh, softness, specularScale);
}

bool IMesh_SetLiveMorphAllParts(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled)
{
    return RenderManager::SetLiveMorphAllParts(mesh, enabled);
}

bool IMesh_SetAntialiasing(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t samples)
{
    return RenderManager::SetAntialiasing(mesh, samples);
}

bool IMesh_SetRenderOnChange(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled)
{
    return RenderManager::SetRenderOnChange(mesh, enabled);
}

bool IMesh_SetOutputGamma(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float gamma)
{
    return RenderManager::SetOutputGamma(mesh, gamma);
}

void MRF_SetBodyWeight(float weight)
{
    SetLoadBodyWeight(weight);
}

void MRF_SetTextureCacheBudget(std::uint32_t megabytes)
{
    SetTextureCacheBudget(static_cast<std::size_t>(megabytes) * 1024 * 1024);
}

void MRF_SetVerboseLogging(bool verbose)
{
    spdlog::set_level(verbose ? spdlog::level::info : spdlog::level::warn);
}

// Version of the opt-in extensions (live portraits patches). Bumped when new
// exports are added, so callers can tell an older or unpatched build apart.
std::uint32_t MRF_GetExtensionLevel()
{
    return 15;  // 15: IMesh_SetShapeOpacity / IMesh_SetShadows; 14: IMesh_AddGuest / IMesh_RemoveGuest / IMesh_AttachNifToBone / IMesh_DetachNif / IMesh_GetBoneScreenPosition / IMesh_SetMorphAdditive / IMesh_FreezeLiveFace; 13: IMesh_SetShapeOverlay / IMesh_ClearShapeOverlays / IMesh_SetShapeMaterial; 12: MRF_PrepareByNifPathSet / IMesh_CreateFromPrepared / MRF_DiscardPrepared; 11: IMesh_SetShapeAliasByVertexCount; 10: IMesh_SetTexturePixelsByTexture; 9: IMesh_SetShapeDye; 8: IMesh_SetShapeHairTint; 7: IMesh_SetAnimationPhase; 6: MRF_SetBodyWeight; 5: IMesh_SetSkeletonSource; 4: tone curves 2-8
}

bool IMesh_SetAsyncPresent(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled)
{
    return RenderManager::SetAsyncPresent(mesh, enabled);
}

bool IMesh_SetToneMapping(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t mode)
{
    return RenderManager::SetToneMapping(mesh, mode);
}

bool IMesh_SetAnimatedRegions(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* splitBone, bool animateSubtree, bool animateRest)
{
    return RenderManager::SetAnimatedRegions(mesh, splitBone, animateSubtree, animateRest);
}

bool IMesh_SetFreezeBodyPose(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled)
{
    return RenderManager::SetFreezeBodyPose(mesh, enabled);
}

std::uint32_t IMesh_HideShapesBelow(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float z)
{
    return RenderManager::HideShapesBelow(mesh, z);
}

bool IMesh_SetLivePoseSource(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, RE::Actor* actor, const char* anchorBone)
{
    return RenderManager::SetLivePoseSource(mesh, actor, anchorBone);
}

bool IMesh_SetSkeletonSource(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, RE::Actor* actor)
{
    return RenderManager::SetSkeletonSource(mesh, actor);
}

bool IMesh_SetShapeAliasByVertexCount(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, std::uint32_t vertexCount,
                                      const char* alias)
{
    return RenderManager::SetShapeAliasByVertexCount(mesh, nifPath, vertexCount, alias);
}

std::uint32_t IMesh_SetTexturePixelsByTexture(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath,
                                              const char* texturePath, std::uint32_t textureSetSlot, std::uint32_t dxgiFormat,
                                              std::uint32_t width, std::uint32_t height, const void* pixels, std::uint32_t rowPitch,
                                              std::uint32_t rowCount)
{
    return RenderManager::SetTexturePixelsByTexture(mesh, nifPath, texturePath, textureSetSlot, dxgiFormat, width, height, pixels,
                                                    rowPitch, rowCount);
}

std::uint32_t IMesh_SetShapeDye(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName,
                                int mode, float red, float green, float blue)
{
    return RenderManager::SetShapeDye(mesh, nifPath, shapeName, mode, red, green, blue);
}

std::uint32_t IMesh_SetShapeOverlay(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName,
                                    std::uint32_t vertexCount, std::uint32_t layer, const char* diffusePath, std::uint32_t flags,
                                    float red, float green, float blue, float alpha)
{
    return RenderManager::SetShapeOverlay(mesh, nifPath, shapeName, vertexCount, layer, diffusePath, flags, red, green, blue, alpha);
}

std::uint32_t IMesh_ClearShapeOverlays(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    return RenderManager::ClearShapeOverlays(mesh);
}

bool IMesh_AddGuest(MeshRenderingFrameworkAPI::Internal::IMesh* host, MeshRenderingFrameworkAPI::Internal::IMesh* guest)
{
    return RenderManager::AddGuest(host, guest);
}

bool IMesh_RemoveGuest(MeshRenderingFrameworkAPI::Internal::IMesh* host, MeshRenderingFrameworkAPI::Internal::IMesh* guest)
{
    return RenderManager::RemoveGuest(host, guest);
}

std::uint32_t IMesh_AttachNifToBone(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* boneName, const MeshRenderingFrameworkAPI::BoneTransform* offset)
{
    return RenderManager::AttachNifToBone(mesh, nifPath, boneName, offset);
}

bool IMesh_DetachNif(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t attachmentId)
{
    return RenderManager::DetachNif(mesh, attachmentId);
}

bool IMesh_GetBoneScreenPosition(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* boneName, float* xyz)
{
    return RenderManager::GetBoneScreenPosition(mesh, boneName, xyz);
}

bool IMesh_SetMorphAdditive(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* triPath, const char* morphName, float value)
{
    return RenderManager::SetMorphAdditive(mesh, triPath, morphName, value);
}

bool IMesh_FreezeLiveFace(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    return RenderManager::FreezeLiveFace(mesh);
}

bool IMesh_SetShapeOpacity(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName, float opacity)
{
    return RenderManager::SetShapeOpacity(mesh, nifPath, shapeName, opacity);
}

bool IMesh_SetShadows(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled)
{
    return RenderManager::SetShadows(mesh, enabled);
}

std::uint32_t IMesh_SetShapeMaterial(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName,
                                     float specularRed, float specularGreen, float specularBlue, float specularStrength,
                                     float glossiness, float environmentScale, std::uint32_t flags)
{
    return RenderManager::SetShapeMaterial(mesh, nifPath, shapeName, specularRed, specularGreen, specularBlue, specularStrength,
                                           glossiness, environmentScale, flags);
}

std::uint32_t IMesh_SetShapeHairTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName,
                                     float red, float green, float blue)
{
    return RenderManager::SetShapeHairTint(mesh, nifPath, shapeName, red, green, blue);
}

bool IMesh_SetAnimationPhase(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float phase, float speed)
{
    return RenderManager::SetAnimationPhase(mesh, phase, speed);
}

bool IMesh_SetLivePoseSubtree(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* subtreeRootBone)
{
    return RenderManager::SetLivePoseSubtree(mesh, subtreeRootBone);
}

std::uint32_t IMesh_SetEnvironmentMultiplierMatching(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* keyword, float multiplier)
{
    return RenderManager::SetEnvironmentMultiplierMatching(mesh, keyword, multiplier);
}

bool IMesh_SetColorGrading(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float saturation, float contrast)
{
    return RenderManager::SetColorGrading(mesh, saturation, contrast);
}

bool IMesh_ClearHairTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    return RenderManager::ClearHairTint(mesh);
}

bool IMesh_SetFaceTintPixels(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    std::uint32_t dxgiFormat,
    std::uint32_t width,
    std::uint32_t height,
    const void* pixels,
    std::uint32_t rowPitch,
    std::uint32_t rowCount)
{
    return RenderManager::SetFaceTintPixels(mesh, dxgiFormat, width, height, pixels, rowPitch, rowCount);
}

bool IMesh_ClearFaceTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    return RenderManager::ClearFaceTint(mesh);
}

bool IMesh_SetShapeTexturePaths(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    const char* const* texturePaths,
    std::uint32_t texturePathCount)
{
    return RenderManager::SetShapeTexturePaths(mesh, nifPath, shapeName, texturePaths, texturePathCount);
}

std::uint32_t IMesh_SetShapeVisible(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    bool visible)
{
    return RenderManager::SetShapeVisible(mesh, nifPath, shapeName, visible);
}

std::uint32_t IMesh_SetShapeTexturePixels(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    std::uint32_t textureSetSlot,
    std::uint32_t dxgiFormat,
    std::uint32_t width,
    std::uint32_t height,
    const void* pixels,
    std::uint32_t rowPitch,
    std::uint32_t rowCount)
{
    return RenderManager::SetShapeTexturePixels(mesh, nifPath, shapeName, textureSetSlot, dxgiFormat, width, height, pixels, rowPitch, rowCount);
}

std::uint32_t IMesh_SetShapesVisibleMatching(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* keyword,
    bool visible)
{
    return RenderManager::SetShapesVisibleMatching(mesh, keyword, visible);
}

bool IMesh_GetFaceBounds(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float* minimum, float* maximum)
{
    return RenderManager::GetFaceBounds(mesh, minimum, maximum);
}

bool ILight_SetDirection(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float x,
    float y,
    float z)
{
    return RenderManager::SetLightDirection(light, x, y, z);
}

bool ILight_GetDirection(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* x,
    float* y,
    float* z)
{
    return RenderManager::GetLightDirection(light, x, y, z);
}

bool ILight_SetColor(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float red,
    float green,
    float blue)
{
    return RenderManager::SetLightColor(light, red, green, blue);
}

bool ILight_GetColor(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* red,
    float* green,
    float* blue)
{
    return RenderManager::GetLightColor(light, red, green, blue);
}

bool ILight_SetStrength(MeshRenderingFrameworkAPI::Internal::ILight* light, float strength)
{
    return RenderManager::SetLightStrength(light, strength);
}

bool ILight_GetStrength(MeshRenderingFrameworkAPI::Internal::ILight* light, float* strength)
{
    return RenderManager::GetLightStrength(light, strength);
}

void IMesh_Delete(MeshRenderingFrameworkAPI::Internal::IMesh* mesh) { 
    RenderManager::Delete(mesh);
}

FUNCTION_PREFIX MeshRenderingFrameworkAPI::Internal::IMesh* IMesh_Save(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* filePath)
{
    if (!mesh || !filePath) {
        return nullptr;
    }

    return RenderManager::Save(mesh, filePath) ? mesh : nullptr;
}
