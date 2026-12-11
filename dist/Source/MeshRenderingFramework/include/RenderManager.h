#pragma once
#include <shared_mutex>
#include <condition_variable>
#include <mutex>
#include <stop_token>
#include <thread>
#include "Mesh.h"
#include "MeshRenderingFrameworkAPI.h"

struct RenderTarget {
    ID3D11Texture2D* texture = nullptr;
    ID3D11RenderTargetView* renderTargetView = nullptr;
    ID3D11Texture2D* depthTexture = nullptr;
    ID3D11DepthStencilView* depthStencilView = nullptr;
    // Optional multisampled colour/depth, resolved into `texture` after drawing.
    ID3D11Texture2D* msaaTexture = nullptr;
    ID3D11RenderTargetView* msaaRenderTargetView = nullptr;
    ID3D11Texture2D* msaaDepthTexture = nullptr;
    ID3D11DepthStencilView* msaaDepthStencilView = nullptr;
    uint32_t msaaSamples = 0;
    uint32_t numReferences = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    bool initialized = false;
    void ReleaseMsaa() {
        if (msaaDepthStencilView) {
            msaaDepthStencilView->Release();
            msaaDepthStencilView = nullptr;
        }
        if (msaaDepthTexture) {
            msaaDepthTexture->Release();
            msaaDepthTexture = nullptr;
        }
        if (msaaRenderTargetView) {
            msaaRenderTargetView->Release();
            msaaRenderTargetView = nullptr;
        }
        if (msaaTexture) {
            msaaTexture->Release();
            msaaTexture = nullptr;
        }
        msaaSamples = 0;
    }
    ~RenderTarget() {
        ReleaseMsaa();
        if (depthStencilView) {
            depthStencilView->Release();
        }
        if (depthTexture) {
            depthTexture->Release();
        }
        if (renderTargetView) {
            renderTargetView->Release();
        }
        if (texture) {
            texture->Release();
        }
    }
    static std::string GetKey(uint32_t width, uint32_t height);
};

class RenderManager {
    // Skyrim's device is used only to open shared output textures for API consumers.
    static inline ID3D11Device* presentationDevice;
    // All framework rendering and synchronization use this private device and context.
    static inline ID3D11Device* device;
    static inline ID3D11DeviceContext* renderContext;
    static inline ID3D11Query* completionQuery;
    static inline ID3D11VertexShader* vertexShader = nullptr;
    static inline ID3D11PixelShader* pixelShader = nullptr;
    static inline ID3D11VertexShader* shadowVertexShader = nullptr;
    static inline ID3D11PixelShader* shadowPixelShader = nullptr;
    static inline ID3D11InputLayout* inputLayout = nullptr;
    static inline ID3D11Buffer* constantBuffer = nullptr;
    static inline ID3D11Buffer* materialConstantBuffer = nullptr;
    static inline ID3D11SamplerState* samplerState = nullptr;
    static inline ID3D11SamplerState* shadowSamplerState = nullptr;
    static inline ID3D11RasterizerState* rasterizerState = nullptr;
    static inline ID3D11RasterizerState* shadowRasterizerState = nullptr;
    static inline ID3D11BlendState* opaqueBlendState = nullptr;
    static inline ID3D11BlendState* alphaBlendState = nullptr;
    static inline ID3D11DepthStencilState* depthWriteState = nullptr;
    static inline ID3D11DepthStencilState* depthReadState = nullptr;
    static inline ID3D11ShaderResourceView* fallbackWhiteTexture = nullptr;
    static inline ID3D11ShaderResourceView* fallbackNormalTexture = nullptr;
    static inline ID3D11ShaderResourceView* fallbackBlackTexture = nullptr;
    static inline ID3D11ShaderResourceView* fallbackEnvironmentTexture = nullptr;
    static inline ID3D11Texture2D* shadowTexture = nullptr;
    static inline ID3D11ShaderResourceView* shadowTextureView = nullptr;
    static inline std::array<ID3D11DepthStencilView*, MeshLightLimit> shadowDepthViews{};

    static bool InitializePipeline();
    static void ReleasePipeline();
    static bool RenderMesh(Mesh* mesh, RenderTarget* target);
    static bool CopyRenderTargetToMesh(Mesh* mesh, RenderTarget* target);
    static bool ExecuteCommands();
    static bool RenderLocked(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    // The worker thread: skins and renders what the game thread captured.
    static void WorkerLoop(std::stop_token stopToken);
    static void StartWorker();
    static bool RenderCapturedLocked(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    static inline std::mutex workMutex;
    static inline std::condition_variable_any workReady;
    static inline std::vector<MeshRenderingFrameworkAPI::Internal::IMesh*> workQueue;
    static bool SaveLocked(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* filename);
    static void DeleteLocked(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    // Meshes drawn into another mesh's render target (shared depth buffer).
    static inline std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, std::vector<MeshRenderingFrameworkAPI::Internal::IMesh*>> guestsOf;
    static inline std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, MeshRenderingFrameworkAPI::Internal::IMesh*> hostOf;
    static std::vector<Mesh*> GuestMeshesLocked(MeshRenderingFrameworkAPI::Internal::IMesh* host);

public:

    static MeshRenderingFrameworkAPI::Internal::IMesh* AddByNifPAth(const char* nifPath, uint32_t width, uint32_t height);
    static MeshRenderingFrameworkAPI::Internal::IMesh* AddByNifPathSet(
        const char* const* basePaths,
        uint32_t basePathCount,
        const char* const* attachmentPaths,
        uint32_t attachmentPathCount,
        uint32_t width,
        uint32_t height);
    // Build a mesh (files, vertices and GPU resources) without registering
    // it: safe on any thread, so the slow part of a rebuild can run off the
    // main thread. AdoptPrepared registers it (main thread); delete discards.
    static Mesh* PrepareByNifPathSet(
        const char* const* basePaths,
        uint32_t basePathCount,
        const char* const* attachmentPaths,
        uint32_t attachmentPathCount,
        uint32_t width,
        uint32_t height,
        float bodyWeight);
    static MeshRenderingFrameworkAPI::Internal::IMesh* AdoptPrepared(Mesh* prepared);
    static MeshRenderingFrameworkAPI::Internal::IMesh* AddByNiAVObjectList(RE::NiAVObject* const* objects, uint32_t objectCount, uint32_t width, uint32_t height);
    static bool SetBoneLocalPose(
        MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
        const char* const* boneNames,
        const std::int16_t* parentIndices,
        const MeshRenderingFrameworkAPI::BoneTransform* transforms,
        uint32_t transformCount);
    static bool PlayAnimation(
        MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
        const char* animationPath,
        const char* skeletonPath,
        bool loop);
    static bool SetFaceMorphSource(
        MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
        RE::Actor* actor);
    static bool SetMorph(
        MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
        const char* triPath,
        const char* morphName,
        float value);
    static bool ClearFaceMorphs(
        MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    static bool SetTextureSet(
        MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
        const char* nifPath,
        const char* const* texturePaths,
        std::uint32_t texturePathCount,
        bool modelSpaceNormals,
        bool includeBodyShape);
    static std::uint32_t GetLightCount(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    static MeshRenderingFrameworkAPI::Internal::ILight* GetLight(
        MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
        std::uint32_t lightIndex);
    static MeshRenderingFrameworkAPI::Internal::ILight* AddLight(
        MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
        float directionX,
        float directionY,
        float directionZ,
        float red,
        float green,
        float blue,
        float strength);
    static bool ClearLights(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    static bool SetExposure(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float exposure);
    static bool GetExposure(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float* exposure);
    static bool SetHairTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float red, float green, float blue);
    static bool SetAmbientColor(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float red, float green, float blue);
    static bool SetUpdateInterval(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t milliseconds);
    static bool SetRenderOnChange(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled);
    static bool SetAsyncPresent(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled);
    static bool SetOutputGamma(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float gamma);
    static bool SetToneMapping(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t mode);
    static bool SetLiveMorphAllParts(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled);
    static bool SetLiveMorphExcluded(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* keyword, bool excluded);
    static bool SetSkinShading(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float softness, float specularScale);
    static bool SetLiveMorphAlias(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* liveShapeName);
    static bool SetHairShading(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float specularScale);
    static bool SetAntialiasing(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t samples);
    static bool SetFreezeBodyPose(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled);
    static bool SetSkeletonSource(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, RE::Actor* actor);
    static bool SetAnimationPhase(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float phase, float speed);
    static bool SetShapeAliasByVertexCount(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath,
                                           std::uint32_t vertexCount, const char* alias);
    static std::uint32_t SetTexturePixelsByTexture(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath,
                                                   const char* texturePath, std::uint32_t textureSetSlot, std::uint32_t dxgiFormat,
                                                   std::uint32_t width, std::uint32_t height, const void* pixels,
                                                   std::uint32_t rowPitch, std::uint32_t rowCount);
    static std::uint32_t SetShapeDye(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName,
                                     int mode, float red, float green, float blue);
    static std::uint32_t SetShapeOverlay(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName,
                                         std::uint32_t vertexCount, std::uint32_t layer, const char* diffusePath, std::uint32_t flags,
                                         float red, float green, float blue, float alpha);
    static std::uint32_t ClearShapeOverlays(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    static std::uint32_t SetShapeMaterial(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName,
                                          float specularRed, float specularGreen, float specularBlue, float specularStrength,
                                          float glossiness, float environmentScale, std::uint32_t flags);
    static std::uint32_t SetShapeHairTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName,
                                          float red, float green, float blue);
    static bool SetAnimatedRegions(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* splitBone, bool animateSubtree, bool animateRest);
    static std::uint32_t HideShapesBelow(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float z);
    static bool SetLivePoseSource(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, RE::Actor* actor, const char* anchorBone);
    static bool SetLivePoseSubtree(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* subtreeRootBone);
    static std::uint32_t SetEnvironmentMultiplierMatching(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* keyword, float multiplier);
    static bool SetColorGrading(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float saturation, float contrast);
    static bool ClearHairTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    static bool SetFaceTintPixels(
        MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
        std::uint32_t dxgiFormat,
        std::uint32_t width,
        std::uint32_t height,
        const void* pixels,
        std::uint32_t rowPitch,
        std::uint32_t rowCount);
    static bool ClearFaceTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    static bool SetShapeTexturePaths(
        MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
        const char* nifPath,
        const char* shapeName,
        const char* const* texturePaths,
        std::uint32_t texturePathCount);
    static std::uint32_t SetShapeVisible(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName, bool visible);
    static std::uint32_t SetShapesVisibleMatching(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* keyword, bool visible);
    static std::uint32_t SetShapeTexturePixels(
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
    static bool GetFaceBounds(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float* minimum, float* maximum);
    static bool SetLightDirection(
        MeshRenderingFrameworkAPI::Internal::ILight* light,
        float x,
        float y,
        float z);
    static bool GetLightDirection(
        MeshRenderingFrameworkAPI::Internal::ILight* light,
        float* x,
        float* y,
        float* z);
    static bool SetLightColor(
        MeshRenderingFrameworkAPI::Internal::ILight* light,
        float red,
        float green,
        float blue);
    static bool GetLightColor(
        MeshRenderingFrameworkAPI::Internal::ILight* light,
        float* red,
        float* green,
        float* blue);
    static bool SetLightStrength(
        MeshRenderingFrameworkAPI::Internal::ILight* light,
        float strength);
    static bool GetLightStrength(
        MeshRenderingFrameworkAPI::Internal::ILight* light,
        float* strength);

    static bool Render(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    static bool AddGuest(MeshRenderingFrameworkAPI::Internal::IMesh* host, MeshRenderingFrameworkAPI::Internal::IMesh* guest);
    static bool RemoveGuest(MeshRenderingFrameworkAPI::Internal::IMesh* host, MeshRenderingFrameworkAPI::Internal::IMesh* guest);
    static std::uint32_t AttachNifToBone(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* boneName, const MeshRenderingFrameworkAPI::BoneTransform* offset);
    static bool DetachNif(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t attachmentId);
    static bool GetBoneScreenPosition(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* boneName, float* xyz);
    static bool SetMorphAdditive(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* triPath, const char* morphName, float value);
    static bool FreezeLiveFace(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    static bool SetShapeOpacity(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName, float opacity);
    static bool SetShadows(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled);
    static void RenderPending();
    static void Delete(MeshRenderingFrameworkAPI::Internal::IMesh* mesh);
    static void InitRenderTarget(RenderTarget* target);
    static bool Init(ID3D11Device* device, ID3D11DeviceContext* context);
    static bool EnsureMsaa(RenderTarget* target, uint32_t samples);

    static bool Save(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* filename);

    static inline std::map<std::string, RenderTarget*> renderTarget;
    static inline std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*> meshes;
    static inline std::shared_mutex mutex;
};
