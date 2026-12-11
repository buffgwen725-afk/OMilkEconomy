#include "Mesh.h"

#include "GameAnimation.h"
#include "MeshMath.h"

#include "RE/N/NiMath.h"

#include <DirectXTex.h>
#include <ExtraData.hpp>
#include <Geometry.hpp>
#include <NifFile.hpp>
#include <Shaders.hpp>
#include <d3d11.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <atomic>
#include <list>
#include <set>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace
{
    struct LiveFaceShape
    {
        std::string name;
        std::vector<RE::NiPoint3> positions;
        bool used = false;
    };

    struct TriMorph
    {
        std::vector<RE::NiPoint3> basePositions;
        std::vector<RE::NiPoint3> deltas;
    };

    template <class T>
    bool ReadBinaryValue(
        const std::vector<std::uint8_t>& bytes,
        std::size_t& offset,
        T& value)
    {
        if (offset > bytes.size() || sizeof(T) > bytes.size() - offset) {
            return false;
        }
        std::memcpy(&value, bytes.data() + offset, sizeof(T));
        offset += sizeof(T);
        return true;
    }

    bool SkipBinaryValues(
        const std::vector<std::uint8_t>& bytes,
        std::size_t& offset,
        std::size_t count,
        std::size_t valueSize)
    {
        if (valueSize > 0 && count > std::numeric_limits<std::size_t>::max() / valueSize) {
            return false;
        }
        const std::size_t byteCount = count * valueSize;
        if (offset > bytes.size() || byteCount > bytes.size() - offset) {
            return false;
        }
        offset += byteCount;
        return true;
    }

    template <class T>
    void ReleaseResource(T*& resource)
    {
        if (resource) {
            resource->Release();
            resource = nullptr;
        }
    }

    bool ReadGameResource(const std::string& path, std::vector<std::uint8_t>& bytes)
    {
        const std::filesystem::path loosePath(path);
        if (std::filesystem::exists(loosePath)) {
            std::ifstream file(loosePath, std::ios::binary | std::ios::ate);
            if (!file) {
                return false;
            }

            const std::streamsize size = file.tellg();
            if (size <= 0) {
                return false;
            }

            bytes.resize(static_cast<std::size_t>(size));
            file.seekg(0, std::ios::beg);
            return file.read(reinterpret_cast<char*>(bytes.data()), size).good();
        }

        RE::BSResourceNiBinaryStream stream(path);
        if (!stream.good() || !stream.stream || stream.stream->totalSize == 0) {
            return false;
        }

        bytes.resize(stream.stream->totalSize);
        return stream.read(reinterpret_cast<char*>(bytes.data()), stream.stream->totalSize);
    }

    std::string Lowercase(std::string value)
    {
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        return value;
    }

    // Parsed NIFs, most recently used first. Reading a piece from a BSA and
    // parsing it is most of what a portrait rebuild costs, and a rebuild
    // (an outfit change, a new cell) mostly reloads the same pieces; a copy
    // of the parsed file is much cheaper. Copies are handed out, so loading
    // can change its file freely. Cleared when a save loads.
    struct CachedNif {
        std::string key;
        std::unique_ptr<nifly::NifFile> file;
        std::size_t bytes = 0;
    };
    std::mutex nifCacheLock;
    std::list<CachedNif> nifCache;
    std::unordered_map<std::string, std::list<CachedNif>::iterator> nifCacheIndex;
    std::size_t nifCacheBytes = 0;
    std::atomic<std::uint32_t> nifCacheHits{0};
    std::atomic<std::uint32_t> nifCacheMisses{0};
    constexpr std::size_t NifCacheBudget = 256ull * 1024 * 1024;
    constexpr std::size_t NifCacheMaxEntries = 512;

    // Parse `path` into `out`, from the cache when it was parsed before.
    bool LoadNifCached(const std::string& path, nifly::NifFile& out)
    {
        const std::string key = Lowercase(path);
        {
            std::scoped_lock lock(nifCacheLock);
            const auto found = nifCacheIndex.find(key);
            if (found != nifCacheIndex.end()) {
                nifCache.splice(nifCache.begin(), nifCache, found->second);
                out.CopyFrom(*found->second->file);
                ++nifCacheHits;
                return out.IsValid();
            }
        }
        ++nifCacheMisses;
        std::vector<std::uint8_t> bytes;
        if (!ReadGameResource(path, bytes)) {
            return false;
        }
        {
            const std::string data(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            std::istringstream stream(data, std::ios::in | std::ios::binary);
            if (out.Load(stream) != 0 || !out.IsValid()) {
                return false;
            }
        }
        // Parsed, a NIF takes roughly twice its file size.
        const std::size_t size = bytes.size() * 2 + 4096;
        if (size > NifCacheBudget / 8) {
            return true;  // too big to be worth keeping
        }
        auto copy = std::make_unique<nifly::NifFile>(out);
        std::scoped_lock lock(nifCacheLock);
        if (nifCacheIndex.contains(key)) {
            return true;
        }
        nifCache.push_front(CachedNif{key, std::move(copy), size});
        nifCacheIndex.emplace(key, nifCache.begin());
        nifCacheBytes += size;
        while (!nifCache.empty() && (nifCacheBytes > NifCacheBudget || nifCache.size() > NifCacheMaxEntries)) {
            auto last = std::prev(nifCache.end());
            nifCacheBytes -= last->bytes;
            nifCacheIndex.erase(last->key);
            nifCache.erase(last);
        }
        return true;
    }

    void CollectLiveFaceShapes(RE::NiAVObject* object, std::vector<LiveFaceShape>& shapes)
    {
        if (!object) {
            return;
        }

        RE::BSDynamicTriShape* dynamicShape = object->AsDynamicTriShape();
        if (dynamicShape) {
            RE::BSDynamicTriShape::DYNAMIC_TRISHAPE_RUNTIME_DATA& dynamicData =
                dynamicShape->GetDynamicTrishapeRuntimeData();
            const std::uint16_t vertexCount =
                dynamicShape->GetTrishapeRuntimeData().vertexCount;
            const std::size_t requiredSize =
                static_cast<std::size_t>(vertexCount) * sizeof(float) * 4;
            if (dynamicData.dynamicData && vertexCount > 0 && dynamicData.dataSize >= requiredSize) {
                LiveFaceShape shape;
                shape.name = Lowercase(dynamicShape->name.c_str());
                shape.positions.resize(vertexCount);

                RE::BSSpinLockGuard lock(dynamicData.lock);
                const float* source = static_cast<const float*>(dynamicData.dynamicData);
                for (std::size_t vertexIndex = 0; vertexIndex < vertexCount; ++vertexIndex) {
                    shape.positions[vertexIndex] = {
                        source[vertexIndex * 4],
                        source[vertexIndex * 4 + 1],
                        source[vertexIndex * 4 + 2]
                    };
                }
                shapes.push_back(std::move(shape));
            }
        }

        RE::NiNode* node = object->AsNode();
        if (!node) {
            return;
        }
        for (const RE::NiPointer<RE::NiAVObject>& child : node->GetChildren()) {
            CollectLiveFaceShapes(child.get(), shapes);
        }
    }

    bool GameResourceExists(const std::string& path)
    {
        if (path.empty()) {
            return false;
        }

        if (std::filesystem::exists(std::filesystem::path(path))) {
            return true;
        }

        RE::BSResourceNiBinaryStream stream(path);
        return stream.good() && stream.stream && stream.stream->totalSize > 0;
    }

    std::string NormalizeResourcePath(std::string path, const std::string& rootDirectory)
    {
        if (path.empty() || std::filesystem::path(path).is_absolute()) {
            return path;
        }

        std::replace(path.begin(), path.end(), '/', '\\');
        while (path.starts_with(".\\")) {
            path.erase(0, 2);
        }
        while (!path.empty() && path.front() == '\\') {
            path.erase(path.begin());
        }

        std::string lowerPath = path;
        std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(), [](unsigned char value) {
            return static_cast<char>(std::tolower(value));
        });

        if (lowerPath.starts_with("data\\")) {
            path.erase(0, 5);
            lowerPath.erase(0, 5);
        }
        const std::string lowerRoot = rootDirectory + "\\";
        if (!lowerPath.starts_with(lowerRoot)) {
            path.insert(0, rootDirectory + "\\");
        }
        return path;
    }

    std::string NormalizeNifPath(const std::string& path)
    {
        return NormalizeResourcePath(path, "meshes");
    }

    bool ReadTriMorph(
        const std::string& triPath,
        const std::string& morphName,
        TriMorph& morph)
    {
        const std::string resolvedPath = NormalizeNifPath(triPath);
        std::vector<std::uint8_t> bytes;
        if (!ReadGameResource(resolvedPath, bytes) || bytes.size() < 64) {
            logger::warn("Could not read TRI resource {} (resolved as {})", triPath, resolvedPath);
            return false;
        }

        constexpr std::string_view signature = "FRTRI003";
        if (std::memcmp(bytes.data(), signature.data(), signature.size()) != 0) {
            logger::warn("Unsupported TRI signature in {}", resolvedPath);
            return false;
        }

        std::size_t offset = signature.size();
        std::array<std::uint32_t, 10> header{};
        for (std::uint32_t& value : header) {
            if (!ReadBinaryValue(bytes, offset, value)) {
                return false;
            }
        }
        if (!SkipBinaryValues(bytes, offset, 16, sizeof(std::uint8_t))) {
            return false;
        }

        const std::uint32_t vertexCount = header[0];
        const std::uint32_t faceCount = header[1];
        const std::uint32_t quadCount = header[2];
        const std::uint32_t labelledVertexCount = header[3];
        const std::uint32_t labelledSurfacePointCount = header[4];
        const std::uint32_t uvCount = header[5];
        const std::uint32_t morphCount = header[7];
        const std::uint32_t additionalVertexCount = header[9];
        if (vertexCount == 0 ||
            quadCount != 0 ||
            labelledVertexCount != 0 ||
            labelledSurfacePointCount != 0) {
            logger::warn("Unsupported TRI layout in {}", resolvedPath);
            return false;
        }

        morph.basePositions.resize(vertexCount);
        for (RE::NiPoint3& position : morph.basePositions) {
            if (!ReadBinaryValue(bytes, offset, position.x) ||
                !ReadBinaryValue(bytes, offset, position.y) ||
                !ReadBinaryValue(bytes, offset, position.z)) {
                return false;
            }
        }

        if (!SkipBinaryValues(bytes, offset, additionalVertexCount, sizeof(float) * 3) ||
            !SkipBinaryValues(bytes, offset, faceCount, sizeof(std::uint32_t) * 3) ||
            !SkipBinaryValues(bytes, offset, uvCount, sizeof(float) * 2) ||
            !SkipBinaryValues(bytes, offset, faceCount, sizeof(std::uint32_t) * 3)) {
            return false;
        }

        const std::string targetName = Lowercase(morphName);
        for (std::uint32_t morphIndex = 0; morphIndex < morphCount; ++morphIndex) {
            std::uint32_t nameLength = 0;
            if (!ReadBinaryValue(bytes, offset, nameLength) ||
                offset > bytes.size() ||
                nameLength > bytes.size() - offset) {
                return false;
            }

            std::string name(
                reinterpret_cast<const char*>(bytes.data() + offset),
                nameLength);
            offset += nameLength;
            while (!name.empty() && name.back() == '\0') {
                name.pop_back();
            }

            float scale = 0.0f;
            if (!ReadBinaryValue(bytes, offset, scale)) {
                return false;
            }

            if (Lowercase(name) != targetName) {
                if (!SkipBinaryValues(bytes, offset, vertexCount, sizeof(std::int16_t) * 3)) {
                    return false;
                }
                continue;
            }

            morph.deltas.resize(vertexCount);
            for (RE::NiPoint3& delta : morph.deltas) {
                std::int16_t x = 0;
                std::int16_t y = 0;
                std::int16_t z = 0;
                if (!ReadBinaryValue(bytes, offset, x) ||
                    !ReadBinaryValue(bytes, offset, y) ||
                    !ReadBinaryValue(bytes, offset, z)) {
                    morph.deltas.clear();
                    return false;
                }
                delta = {
                    static_cast<float>(x) * scale,
                    static_cast<float>(y) * scale,
                    static_cast<float>(z) * scale
                };
            }
            return true;
        }

        logger::warn("TRI morph {} was not found in {}", morphName, resolvedPath);
        return false;
    }

    std::string NormalizeTexturePath(const std::string& path)
    {
        return NormalizeResourcePath(path, "textures");
    }

    std::string GetFaceTintPath(const std::string& nifPath)
    {
        std::string normalizedPath = nifPath;
        std::replace(normalizedPath.begin(), normalizedPath.end(), '/', '\\');

        std::string lowerPath = normalizedPath;
        std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(), [](unsigned char value) {
            return static_cast<char>(std::tolower(value));
        });

        constexpr std::string_view faceGeomMarker = "facegendata\\facegeom\\";
        const std::size_t markerPosition = lowerPath.find(faceGeomMarker);
        if (markerPosition == std::string::npos) {
            return {};
        }

        const std::size_t suffixPosition = markerPosition + faceGeomMarker.size();
        std::string suffix = normalizedPath.substr(suffixPosition);
        const std::size_t extensionPosition = suffix.find_last_of('.');
        if (extensionPosition == std::string::npos) {
            return {};
        }

        suffix.erase(extensionPosition);
        suffix.append(".dds");
        return "textures\\actors\\character\\FaceGenData\\FaceTint\\" + suffix;
    }

    ID3D11ShaderResourceView* LoadTextureUncached(
        ID3D11Device* device,
        const std::string& path,
        bool colorTexture,
        std::size_t& bytesUsed);

    // Textures shared between parts and kept across rebuilds (an outfit change
    // rebuilds the whole portrait, but usually only one piece's textures are
    // new). Least recently used entries beyond the budget are dropped; parts
    // still using them keep their own reference.
    struct CachedTexture {
        std::string key;
        ID3D11Device* device = nullptr;
        ID3D11ShaderResourceView* view = nullptr;  // null = known missing
        std::size_t bytes = 0;
    };
    std::mutex textureCacheLock;
    std::list<CachedTexture> textureCache;  // most recently used first
    std::unordered_map<std::string, std::list<CachedTexture>::iterator> textureCacheIndex;
    std::size_t textureCacheBytes = 0;
    std::atomic<std::size_t> TextureCacheBudget{384ull * 1024 * 1024};
    constexpr std::size_t TextureCacheMaxEntries = 256;

    void DropCachedTexture(std::list<CachedTexture>::iterator entry)
    {
        textureCacheBytes -= entry->bytes;
        if (entry->view) {
            entry->view->Release();
        }
        textureCacheIndex.erase(entry->key);
        textureCache.erase(entry);
    }

    ID3D11ShaderResourceView* LoadTexture(
        ID3D11Device* device,
        const std::string& path,
        bool colorTexture)
    {
        if (!device || path.empty()) {
            return nullptr;
        }
        const std::string key = Lowercase(NormalizeTexturePath(path)) + (colorTexture ? "|srgb" : "|linear");
        {
            std::scoped_lock lock(textureCacheLock);
            const auto found = textureCacheIndex.find(key);
            if (found != textureCacheIndex.end()) {
                if (found->second->device == device) {
                    textureCache.splice(textureCache.begin(), textureCache, found->second);
                    ID3D11ShaderResourceView* view = found->second->view;
                    if (view) {
                        view->AddRef();
                    }
                    return view;
                }
                DropCachedTexture(found->second);  // from an old device
            }
        }

        std::size_t bytes = 0;
        ID3D11ShaderResourceView* view = LoadTextureUncached(device, path, colorTexture, bytes);

        std::scoped_lock lock(textureCacheLock);
        if (textureCacheIndex.find(key) == textureCacheIndex.end()) {
            if (view) {
                view->AddRef();  // the cache's reference
            }
            textureCache.push_front({key, device, view, bytes});
            textureCacheIndex[key] = textureCache.begin();
            textureCacheBytes += bytes;
            while ((textureCacheBytes > TextureCacheBudget || textureCache.size() > TextureCacheMaxEntries) &&
                   textureCache.size() > 1) {
                DropCachedTexture(std::prev(textureCache.end()));
            }
        }
        return view;
    }

    ID3D11ShaderResourceView* LoadTextureUncached(
        ID3D11Device* device,
        const std::string& path,
        bool colorTexture,
        std::size_t& bytesUsed)
    {
        bytesUsed = 0;
        const std::string resolvedPath = NormalizeTexturePath(path);
        std::vector<std::uint8_t> bytes;
        if (!ReadGameResource(resolvedPath, bytes)) {
            logger::warn("Could not read texture resource {} (resolved as {})", path, resolvedPath);
            return nullptr;
        }

        DirectX::ScratchImage image;
        DirectX::TexMetadata metadata{};
        HRESULT result = DirectX::LoadFromDDSMemory(
            bytes.data(), bytes.size(), DirectX::DDS_FLAGS_NONE, &metadata, image);
        if (FAILED(result)) {
            result = DirectX::LoadFromWICMemory(
                bytes.data(),
                bytes.size(),
                colorTexture ? DirectX::WIC_FLAGS_FORCE_SRGB : DirectX::WIC_FLAGS_IGNORE_SRGB,
                &metadata,
                image);
        }
        if (FAILED(result)) {
            logger::warn(
                "Could not decode texture resource {}: {:08X}",
                resolvedPath,
                static_cast<std::uint32_t>(result));
            return nullptr;
        }

        bytesUsed = image.GetPixelsSize();
        ID3D11ShaderResourceView* textureView = nullptr;
        const DirectX::CREATETEX_FLAGS creationFlags = colorTexture
            ? DirectX::CREATETEX_FORCE_SRGB
            : DirectX::CREATETEX_IGNORE_SRGB;
        result = DirectX::CreateShaderResourceViewEx(
            device,
            image.GetImages(),
            image.GetImageCount(),
            metadata,
            D3D11_USAGE_DEFAULT,
            D3D11_BIND_SHADER_RESOURCE,
            0,
            0,
            creationFlags,
            &textureView);
        if (FAILED(result)) {
            logger::warn(
                "Could not create texture resource view for {}: {:08X}",
                resolvedPath,
                static_cast<std::uint32_t>(result));
        }
        return SUCCEEDED(result) ? textureView : nullptr;
    }

    nifly::MatTransform GetShapeTransform(nifly::NifFile& file, nifly::NiShape* shape)
    {
        if (shape && shape->IsSkinned()) {
            nifly::MatTransform globalToSkin;
            if (file.CalcShapeTransformGlobalToSkin(shape, globalToSkin)) {
                return globalToSkin.InverseTransform();
            }
        }

        nifly::MatTransform transform = shape->GetTransformToParent();
        nifly::NiNode* parent = file.GetParentNode(shape);
        while (parent) {
            transform = parent->GetTransformToParent().ComposeTransforms(transform);
            parent = file.GetParentNode(parent);
        }
        return transform;
    }

    bool PoseSkinnedShape(
        nifly::NifFile& file,
        nifly::NiShape* shape,
        const std::vector<nifly::Vector3>& positions,
        const std::vector<nifly::Vector3>* normals,
        std::vector<nifly::Vector3>& posedPositions,
        std::vector<nifly::Vector3>& posedNormals)
    {
        if (!shape || !shape->IsSkinned() || positions.empty()) {
            return false;
        }

        std::vector<std::string> boneNames;
        if (file.GetShapeBoneList(shape, boneNames) == 0) {
            return false;
        }

        posedPositions.assign(positions.size(), {});
        if (normals) {
            posedNormals.assign(positions.size(), {});
        } else {
            posedNormals.clear();
        }
        std::vector<float> accumulatedWeights(positions.size(), 0.0f);
        std::size_t appliedBoneCount = 0;

        for (std::uint32_t boneIndex = 0; boneIndex < boneNames.size(); ++boneIndex) {
            nifly::MatTransform boneToGlobal;
            nifly::MatTransform skinToBone;
            if (!file.GetNodeTransformToGlobal(boneNames[boneIndex], boneToGlobal) ||
                !file.GetShapeTransformSkinToBone(shape, boneIndex, skinToBone)) {
                continue;
            }

            std::unordered_map<std::uint16_t, float> weights;
            if (file.GetShapeBoneWeights(shape, boneIndex, weights) == 0) {
                continue;
            }

            const nifly::MatTransform skinToGlobal = boneToGlobal.ComposeTransforms(skinToBone);
            for (const auto& [vertexIndex, weight] : weights) {
                if (vertexIndex >= positions.size() || weight <= 0.0f) {
                    continue;
                }

                posedPositions[vertexIndex] += skinToGlobal.ApplyTransform(positions[vertexIndex]) * weight;
                if (normals && vertexIndex < normals->size()) {
                    posedNormals[vertexIndex] += skinToGlobal.ApplyTransformToDir(normals->at(vertexIndex)) * weight;
                }
                accumulatedWeights[vertexIndex] += weight;
            }
            ++appliedBoneCount;
        }

        if (appliedBoneCount == 0) {
            posedPositions.clear();
            posedNormals.clear();
            return false;
        }

        const nifly::MatTransform fallbackTransform = GetShapeTransform(file, shape);
        for (std::size_t vertexIndex = 0; vertexIndex < positions.size(); ++vertexIndex) {
            const float weight = accumulatedWeights[vertexIndex];
            if (weight > 0.00001f) {
                posedPositions[vertexIndex] /= weight;
                if (normals && vertexIndex < normals->size()) {
                    posedNormals[vertexIndex] /= weight;
                    posedNormals[vertexIndex].Normalize();
                }
            } else {
                posedPositions[vertexIndex] = fallbackTransform.ApplyTransform(positions[vertexIndex]);
                if (normals && vertexIndex < normals->size()) {
                    posedNormals[vertexIndex] = fallbackTransform.ApplyTransformToDir(normals->at(vertexIndex));
                    posedNormals[vertexIndex].Normalize();
                }
            }
        }

        logger::info(
            "nifly posed skinned shape {} using {} bone(s)",
            shape->name.get(),
            appliedBoneCount);
        return true;
    }

    bool IsShapeVisible(nifly::NifFile& file, nifly::NiShape* shape)
    {
        // No material, nothing the game draws: SMP collision shapes (BodyCol,
        // HairCol, VirtualGround in physics hair) ship like this.
        if (!file.GetShader(shape)) {
            return false;
        }
        constexpr std::uint32_t appCulledFlag = 1u;
        nifly::NiAVObject* object = shape;
        while (object) {
            if ((object->flags & appCulledFlag) != 0) {
                return false;
            }
            object = file.GetParentNode(object);
        }
        return true;
    }

    // Set while loading one piece of a worn outfit: the BSInvMarker rotation
    // only orients an item for the inventory menu, and applied to a worn piece
    // it lays it on its side (vanilla male clothes carry one).
    thread_local bool loadingOutfitComponent = false;

    thread_local float loadBodyWeight = 1.0f;

    RE::NiMatrix3 GetInventoryRotation(nifly::NifFile& file)
    {
        if (loadingOutfitComponent) {
            return RE::NiMatrix3{};
        }
        RE::NiMatrix3 rotation;
        nifly::NiHeader& header = file.GetHeader();
        for (std::uint32_t index = 0; index < header.GetNumBlocks(); ++index) {
            nifly::BSInvMarker* marker = header.GetBlock<nifly::BSInvMarker>(index);
            if (!marker) {
                continue;
            }

            rotation.SetEulerAnglesXYZ(
                RE::fixed_range_to_radians(marker->rotationX),
                RE::fixed_range_to_radians(marker->rotationY),
                RE::fixed_range_to_radians(marker->rotationZ));
            break;
        }
        return rotation;
    }

    RE::NiPoint3 TransformPoint(
        const RE::NiMatrix3& inventoryRotation,
        const nifly::Vector3& point)
    {
        return inventoryRotation * RE::NiPoint3{point.x, point.y, point.z};
    }

    RE::NiPoint3 TransformNormal(
        const RE::NiMatrix3& inventoryRotation,
        const nifly::Vector3& normal)
    {
        RE::NiPoint3 result = inventoryRotation * RE::NiPoint3{normal.x, normal.y, normal.z};
        const float length = std::sqrt(result.x * result.x + result.y * result.y + result.z * result.z);
        if (length > 0.00001f) {
            result /= length;
        }
        return result;
    }

    float DotProduct(const RE::NiPoint3& left, const RE::NiPoint3& right)
    {
        return left.x * right.x + left.y * right.y + left.z * right.z;
    }

    RE::NiPoint3 CrossProduct(const RE::NiPoint3& left, const RE::NiPoint3& right)
    {
        return {
            left.y * right.z - left.z * right.y,
            left.z * right.x - left.x * right.z,
            left.x * right.y - left.y * right.x
        };
    }

    MeshBoneFrame CreateBoneFrame(
        const RE::NiMatrix3& inventoryRotation,
        const nifly::MatTransform& boneToGlobal)
    {
        const nifly::Vector3 origin = boneToGlobal.ApplyTransform({0.0f, 0.0f, 0.0f});
        const nifly::Vector3 x = boneToGlobal.ApplyTransform({1.0f, 0.0f, 0.0f});
        const nifly::Vector3 y = boneToGlobal.ApplyTransform({0.0f, 1.0f, 0.0f});
        const nifly::Vector3 z = boneToGlobal.ApplyTransform({0.0f, 0.0f, 1.0f});

        MeshBoneFrame frame;
        frame.origin = TransformPoint(inventoryRotation, origin);
        frame.axisX = TransformPoint(inventoryRotation, x) - frame.origin;
        frame.axisY = TransformPoint(inventoryRotation, y) - frame.origin;
        frame.axisZ = TransformPoint(inventoryRotation, z) - frame.origin;
        return frame;
    }

    RE::NiPoint3 TransformBetweenBoneFrames(
        const RE::NiPoint3& value,
        const MeshBoneFrame& source,
        const MeshBoneFrame& target,
        bool direction)
    {
        const RE::NiPoint3 relativeValue = direction ? value : value - source.origin;
        const RE::NiPoint3 axisYCrossAxisZ = CrossProduct(source.axisY, source.axisZ);
        const float determinant = DotProduct(source.axisX, axisYCrossAxisZ);
        if (std::abs(determinant) <= 0.00001f) {
            return value;
        }

        const RE::NiPoint3 local{
            DotProduct(relativeValue, axisYCrossAxisZ) / determinant,
            DotProduct(relativeValue, CrossProduct(source.axisZ, source.axisX)) / determinant,
            DotProduct(relativeValue, CrossProduct(source.axisX, source.axisY)) / determinant
        };
        RE::NiPoint3 transformed =
            target.axisX * local.x +
            target.axisY * local.y +
            target.axisZ * local.z;
        if (!direction) {
            transformed += target.origin;
        }
        return transformed;
    }

    RE::NiPoint3 NormalizeDirection(RE::NiPoint3 direction)
    {
        const float length = std::sqrt(DotProduct(direction, direction));
        if (length > 0.00001f) {
            direction /= length;
        }
        return direction;
    }

    RE::NiPoint3 ApplyBoneFrame(
        const MeshBoneFrame& frame,
        const RE::NiPoint3& value,
        bool direction)
    {
        RE::NiPoint3 result =
            frame.axisX * value.x +
            frame.axisY * value.y +
            frame.axisZ * value.z;
        if (!direction) {
            result += frame.origin;
        }
        return result;
    }

    MeshBoneFrame CreateBoneFrame(const MeshRenderingFrameworkAPI::BoneTransform& transform)
    {
        float x = transform.rotation[0];
        float y = transform.rotation[1];
        float z = transform.rotation[2];
        float w = transform.rotation[3];
        const float quaternionLength = std::sqrt(x * x + y * y + z * z + w * w);
        if (quaternionLength > 0.00001f) {
            x /= quaternionLength;
            y /= quaternionLength;
            z /= quaternionLength;
            w /= quaternionLength;
        } else {
            x = 0.0f;
            y = 0.0f;
            z = 0.0f;
            w = 1.0f;
        }

        MeshBoneFrame frame;
        frame.origin = {
            transform.translation[0],
            transform.translation[1],
            transform.translation[2]
        };
        frame.axisX = RE::NiPoint3{
            1.0f - 2.0f * (y * y + z * z),
            2.0f * (x * y + z * w),
            2.0f * (x * z - y * w)
        } * transform.scale[0];
        frame.axisY = RE::NiPoint3{
            2.0f * (x * y - z * w),
            1.0f - 2.0f * (x * x + z * z),
            2.0f * (y * z + x * w)
        } * transform.scale[1];
        frame.axisZ = RE::NiPoint3{
            2.0f * (x * z + y * w),
            2.0f * (y * z - x * w),
            1.0f - 2.0f * (x * x + y * y)
        } * transform.scale[2];
        return frame;
    }

    MeshBoneFrame ComposeBoneFrames(const MeshBoneFrame& parent, const MeshBoneFrame& local)
    {
        MeshBoneFrame result;
        result.origin = ApplyBoneFrame(parent, local.origin, false);
        result.axisX = ApplyBoneFrame(parent, local.axisX, true);
        result.axisY = ApplyBoneFrame(parent, local.axisY, true);
        result.axisZ = ApplyBoneFrame(parent, local.axisZ, true);
        return result;
    }

    MeshBoneFrame RotateBoneFrame(
        const RE::NiMatrix3& rotation,
        const MeshBoneFrame& frame)
    {
        MeshBoneFrame result;
        result.origin = rotation * frame.origin;
        result.axisX = rotation * frame.axisX;
        result.axisY = rotation * frame.axisY;
        result.axisZ = rotation * frame.axisZ;
        return result;
    }

    std::size_t TextureSlotIndex(MeshTextureSlot slot)
    {
        return static_cast<std::size_t>(slot);
    }

    void CalculateTangents(MeshPart& part)
    {
        std::vector<RE::NiPoint3> tangentSums(part.vertices.size());
        std::vector<RE::NiPoint3> bitangentSums(part.vertices.size());

        for (std::size_t index = 0; index + 2 < part.indices.size(); index += 3) {
            const std::uint16_t index0 = part.indices[index];
            const std::uint16_t index1 = part.indices[index + 1];
            const std::uint16_t index2 = part.indices[index + 2];
            const MeshVertex& vertex0 = part.vertices[index0];
            const MeshVertex& vertex1 = part.vertices[index1];
            const MeshVertex& vertex2 = part.vertices[index2];

            const RE::NiPoint3 edge1{
                vertex1.position[0] - vertex0.position[0],
                vertex1.position[1] - vertex0.position[1],
                vertex1.position[2] - vertex0.position[2]
            };
            const RE::NiPoint3 edge2{
                vertex2.position[0] - vertex0.position[0],
                vertex2.position[1] - vertex0.position[1],
                vertex2.position[2] - vertex0.position[2]
            };
            const float deltaU1 = vertex1.uv[0] - vertex0.uv[0];
            const float deltaV1 = vertex1.uv[1] - vertex0.uv[1];
            const float deltaU2 = vertex2.uv[0] - vertex0.uv[0];
            const float deltaV2 = vertex2.uv[1] - vertex0.uv[1];
            const float determinant = deltaU1 * deltaV2 - deltaU2 * deltaV1;
            if (std::abs(determinant) < 0.000001f) {
                continue;
            }

            const float reciprocal = 1.0f / determinant;
            const RE::NiPoint3 tangent = (edge1 * deltaV2 - edge2 * deltaV1) * reciprocal;
            const RE::NiPoint3 bitangent = (edge2 * deltaU1 - edge1 * deltaU2) * reciprocal;
            for (const std::uint16_t vertexIndex : {index0, index1, index2}) {
                tangentSums[vertexIndex] += tangent;
                bitangentSums[vertexIndex] += bitangent;
            }
        }

        for (std::size_t index = 0; index < part.vertices.size(); ++index) {
            MeshVertex& vertex = part.vertices[index];
            const RE::NiPoint3 normal{vertex.normal[0], vertex.normal[1], vertex.normal[2]};
            RE::NiPoint3 tangent = tangentSums[index] - normal * normal.Dot(tangentSums[index]);
            if (tangent.SqrLength() < 0.000001f) {
                const RE::NiPoint3 reference = std::abs(normal.z) < 0.999f
                    ? RE::NiPoint3{0.0f, 0.0f, 1.0f}
                    : RE::NiPoint3{0.0f, 1.0f, 0.0f};
                tangent = reference.Cross(normal);
            }
            tangent.Unitize();
            const RE::NiPoint3 generatedBitangent = normal.Cross(tangent);
            const float handedness = generatedBitangent.Dot(bitangentSums[index]) < 0.0f ? -1.0f : 1.0f;
            vertex.tangent[0] = tangent.x;
            vertex.tangent[1] = tangent.y;
            vertex.tangent[2] = tangent.z;
            vertex.tangent[3] = handedness;
        }
    }
}

MeshPart::MeshPart(MeshPart&& other) noexcept
    : shapeName(std::move(other.shapeName)),
      sourcePath(std::move(other.sourcePath)),
      vertices(std::move(other.vertices)),
      indices(std::move(other.indices)),
      texturePaths(std::move(other.texturePaths)),
      vertexBuffer(std::exchange(other.vertexBuffer, nullptr)),
      indexBuffer(std::exchange(other.indexBuffer, nullptr)),
      textureViews(std::exchange(
          other.textureViews,
          std::array<ID3D11ShaderResourceView*, MeshTextureSlotCount>{})),
      textureLoadAttempted(std::exchange(
          other.textureLoadAttempted,
          std::array<bool, MeshTextureSlotCount>{})),
      alphaMode(other.alphaMode),
      alphaThreshold(other.alphaThreshold),
      materialAlpha(other.materialAlpha),
      opacity(other.opacity),
      specularStrength(other.specularStrength),
      glossiness(other.glossiness),
      emissiveMultiple(other.emissiveMultiple),
      environmentScale(other.environmentScale),
      parallaxScale(other.parallaxScale),
      backlightPower(other.backlightPower),
      rimlightPower(other.rimlightPower),
      auxiliaryMapMode(other.auxiliaryMapMode),
      modelSpaceNormals(other.modelSpaceNormals),
      useVertexColors(other.useVertexColors),
      useVertexAlpha(other.useVertexAlpha),
      emissiveEnabled(other.emissiveEnabled),
      specularEnabled(other.specularEnabled),
      environmentEnabled(other.environmentEnabled),
      faceOrSkin(other.faceOrSkin),
      hairMaterial(other.hairMaterial),
      ownHairTint(other.ownHairTint),
      dyeMode(other.dyeMode),
      doubleSided(other.doubleSided),
      skinTinted(other.skinTinted),
      faceGenPart(other.faceGenPart),
      seamLocked(std::move(other.seamLocked)),
      hidden(other.hidden),
      additive(other.additive),
      truePbr(other.truePbr),
      environmentMultiplier(other.environmentMultiplier),
      pixelOverrides(std::move(other.pixelOverrides)),
      overlays(std::move(other.overlays)),
      vertexBufferDirty(other.vertexBufferDirty),
      center(other.center),
      bindVertices(std::move(other.bindVertices)),
      morphBaseVertices(std::move(other.morphBaseVertices)),
      morphSourcePositions(std::move(other.morphSourcePositions)),
      morphToBindFrame(other.morphToBindFrame),
      skinBoneNames(std::move(other.skinBoneNames)),
      bindBoneFrames(std::move(other.bindBoneFrames)),
      morphToBindBoneFrames(std::move(other.morphToBindBoneFrames)),
      skinWeights(std::move(other.skinWeights)),
      skinWeightOffsets(std::move(other.skinWeightOffsets)),
      boneVertexLists(std::move(other.boneVertexLists))
{
    std::copy(std::begin(other.specularColor), std::end(other.specularColor), specularColor);
    std::copy(std::begin(other.emissiveColor), std::end(other.emissiveColor), emissiveColor);
    std::copy(std::begin(other.tintColor), std::end(other.tintColor), tintColor);
    std::copy(std::begin(other.uvScale), std::end(other.uvScale), uvScale);
    std::copy(std::begin(other.uvOffset), std::end(other.uvOffset), uvOffset);
    std::copy(std::begin(other.ownHairTintColor), std::end(other.ownHairTintColor), ownHairTintColor);
    std::copy(std::begin(other.dyeColor), std::end(other.dyeColor), dyeColor);
}

MeshPart& MeshPart::operator=(MeshPart&& other) noexcept
{
    if (this != &other) {
        ResetGpuResources();
        shapeName = std::move(other.shapeName);
        sourcePath = std::move(other.sourcePath);
        vertices = std::move(other.vertices);
        indices = std::move(other.indices);
        texturePaths = std::move(other.texturePaths);
        vertexBuffer = std::exchange(other.vertexBuffer, nullptr);
        indexBuffer = std::exchange(other.indexBuffer, nullptr);
        textureViews = std::exchange(
            other.textureViews,
            std::array<ID3D11ShaderResourceView*, MeshTextureSlotCount>{});
        textureLoadAttempted = std::exchange(
            other.textureLoadAttempted,
            std::array<bool, MeshTextureSlotCount>{});
        alphaMode = other.alphaMode;
        alphaThreshold = other.alphaThreshold;
        materialAlpha = other.materialAlpha;
        opacity = other.opacity;
        std::copy(std::begin(other.specularColor), std::end(other.specularColor), specularColor);
        specularStrength = other.specularStrength;
        glossiness = other.glossiness;
        std::copy(std::begin(other.emissiveColor), std::end(other.emissiveColor), emissiveColor);
        emissiveMultiple = other.emissiveMultiple;
        std::copy(std::begin(other.tintColor), std::end(other.tintColor), tintColor);
        environmentScale = other.environmentScale;
        std::copy(std::begin(other.uvScale), std::end(other.uvScale), uvScale);
        std::copy(std::begin(other.uvOffset), std::end(other.uvOffset), uvOffset);
        parallaxScale = other.parallaxScale;
        backlightPower = other.backlightPower;
        rimlightPower = other.rimlightPower;
        auxiliaryMapMode = other.auxiliaryMapMode;
        modelSpaceNormals = other.modelSpaceNormals;
        useVertexColors = other.useVertexColors;
        useVertexAlpha = other.useVertexAlpha;
        emissiveEnabled = other.emissiveEnabled;
        specularEnabled = other.specularEnabled;
        environmentEnabled = other.environmentEnabled;
        faceOrSkin = other.faceOrSkin;
        hairMaterial = other.hairMaterial;
        ownHairTint = other.ownHairTint;
        std::copy(std::begin(other.ownHairTintColor), std::end(other.ownHairTintColor), ownHairTintColor);
        dyeMode = other.dyeMode;
        std::copy(std::begin(other.dyeColor), std::end(other.dyeColor), dyeColor);
        doubleSided = other.doubleSided;
        skinTinted = other.skinTinted;
        faceGenPart = other.faceGenPart;
        seamLocked = std::move(other.seamLocked);
        hidden = other.hidden;
        additive = other.additive;
        truePbr = other.truePbr;
        environmentMultiplier = other.environmentMultiplier;
        pixelOverrides = std::move(other.pixelOverrides);
        for (MeshOverlay& overlay : overlays) {
            ReleaseResource(overlay.view);
        }
        overlays = std::move(other.overlays);
        vertexBufferDirty = other.vertexBufferDirty;
        center = other.center;
        bindVertices = std::move(other.bindVertices);
        morphBaseVertices = std::move(other.morphBaseVertices);
        morphSourcePositions = std::move(other.morphSourcePositions);
        morphToBindFrame = other.morphToBindFrame;
        skinBoneNames = std::move(other.skinBoneNames);
        bindBoneFrames = std::move(other.bindBoneFrames);
        morphToBindBoneFrames = std::move(other.morphToBindBoneFrames);
        skinWeights = std::move(other.skinWeights);
        skinWeightOffsets = std::move(other.skinWeightOffsets);
        boneVertexLists = std::move(other.boneVertexLists);
    }
    return *this;
}

MeshPart::~MeshPart()
{
    ResetGpuResources();
}

void MeshPart::ResetGpuResources()
{
    for (ID3D11ShaderResourceView*& textureView : textureViews) {
        ReleaseResource(textureView);
    }
    for (MeshPixelOverride& pixelOverride : pixelOverrides) {
        ReleaseResource(pixelOverride.view);
    }
    for (MeshOverlay& overlay : overlays) {
        ReleaseResource(overlay.view);
        overlay.loadAttempted = false;
    }
    ReleaseResource(indexBuffer);
    ReleaseResource(vertexBuffer);
    textureLoadAttempted.fill(false);
    vertexBufferDirty = false;
}

void Mesh::Fit(RE::NiPoint2 position, RE::NiPoint2 rectSize)
{
    const RE::NiPoint2 renderSize{
        static_cast<float>(mesh->width),
        static_cast<float>(mesh->height)
    };
    const RE::NiPoint2 screenRatio = MeshMath::PositionToScreenRatio(position + rectSize / 2, renderSize);
    constexpr float horizontalHalfSpan = 130.0f;
    const float aspect = renderSize.x / renderSize.y;
    const float verticalHalfSpan = horizontalHalfSpan / aspect;
    mesh->position = RE::NiPoint3{
        -screenRatio.x * horizontalHalfSpan,
        -500.0f,
        -screenRatio.y * verticalHalfSpan
    };

    const float availableHalfWidth = horizontalHalfSpan * (rectSize.x / renderSize.x);
    const float availableHalfHeight = verticalHalfSpan * (rectSize.y / renderSize.y);
    constexpr float fitMargin = 0.9f;
    constexpr float cameraDistance = 820.0f;
    const float limitingHalfSpan = std::min(availableHalfWidth, availableHalfHeight);
    const float fittedRadius = fitMargin * limitingHalfSpan * cameraDistance /
                               (cameraDistance + fitMargin * limitingHalfSpan);
    mesh->scale = boundingRadius > 0.00001f
        ? fittedRadius / boundingRadius
        : 1.0f;
}

void Mesh::Initialize(uint32_t width, uint32_t height)
{
    mesh = new MeshRenderingFrameworkAPI::Internal::IMesh();
    mesh->width = width;
    mesh->height = height;
    mesh->id = autoIncrement++;
    lights.reserve(MeshLightLimit);
    AddLight(-0.45f, 0.55f, 0.70f, 1.05f, 0.98f, 0.88f, 3.0f);
    AddLight(0.65f, 0.35f, 0.25f, 0.42f, 0.50f, 0.62f, 1.0f);
    AddLight(0.10f, -0.65f, 0.55f, 0.30f, 0.35f, 0.42f, 1.0f);
}

bool Mesh::Load(const char* nifPath)
{
    if (!nifPath || !nifPath[0]) {
        return false;
    }
    sourcePath = NormalizeNifPath(nifPath);

    nifly::NifFile file;
    if (!LoadNifCached(sourcePath, file)) {
        logger::error("nifly could not open or parse NIF resource: {} (resolved as {})", nifPath, sourcePath);
        return false;
    }

    const RE::NiMatrix3 inventoryRotation = GetInventoryRotation(file);
    animationRotation = inventoryRotation;
    boneFrames.clear();

    // Weighted armour and body meshes come in pairs (_0 thin, _1 heavy). The
    // game blends them by the actor's weight, and NPC FaceGen necks are made
    // for that blend: using _1 alone leaves a gap at the neck seam.
    std::unique_ptr<nifly::NifFile> thinFile;
    const float bodyWeight = loadBodyWeight;
    if (bodyWeight < 0.999f) {
        std::string lower = sourcePath;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower.size() > 6 && lower.compare(lower.size() - 6, 6, "_1.nif") == 0) {
            std::string thinPath = sourcePath;
            thinPath[thinPath.size() - 5] = '0';
            thinFile = std::make_unique<nifly::NifFile>();
            if (!LoadNifCached(thinPath, *thinFile)) {
                thinFile.reset();
            }
        }
    }
    const std::string faceTintPath = GetFaceTintPath(sourcePath);
    const bool hasFaceTintTexture = !faceTintPath.empty() && GameResourceExists(faceTintPath);
    RE::NiPoint3 minimum{};
    RE::NiPoint3 maximum{};
    bool hasBounds = false;
    std::size_t totalVertexCount = 0;
    std::size_t totalTriangleCount = 0;

    for (nifly::NiShape* shape : file.GetShapes()) {
        if (!shape || !IsShapeVisible(file, shape)) {
            continue;
        }

        // Head and FaceGen meshes commonly use BSDynamicTriShape, which keeps
        // positions in dynamicData and intentionally clears the VF_VERTEX flag.
        const bool hasReadableVertices = shape->HasVertices() ||
                                         dynamic_cast<nifly::BSDynamicTriShape*>(shape) != nullptr;
        if (!hasReadableVertices) {
            continue;
        }

        std::vector<nifly::Vector3> dynamicPositions;
        const std::vector<nifly::Vector3>* positions = nullptr;
        nifly::BSDynamicTriShape* dynamicShape =
            dynamic_cast<nifly::BSDynamicTriShape*>(shape);
        if (dynamicShape && !dynamicShape->dynamicData.empty()) {
            dynamicPositions.reserve(dynamicShape->dynamicData.size());
            for (const nifly::Vector4& dynamicPosition : dynamicShape->dynamicData) {
                dynamicPositions.push_back({
                    dynamicPosition.x,
                    dynamicPosition.y,
                    dynamicPosition.z
                });
            }
            positions = &dynamicPositions;
        } else {
            positions = file.GetVertsForShape(shape);
        }
        std::vector<nifly::Vector3> weightedPositions;
        if (thinFile && positions) {
            nifly::NiShape* thinShape = nullptr;
            for (nifly::NiShape* candidate : thinFile->GetShapes()) {
                if (candidate && candidate->name.get() == shape->name.get()) {
                    thinShape = candidate;
                    break;
                }
            }
            std::vector<nifly::Vector3> thinDynamic;
            const std::vector<nifly::Vector3>* thinPositions = nullptr;
            if (auto* thinDynamicShape = dynamic_cast<nifly::BSDynamicTriShape*>(thinShape);
                thinDynamicShape && !thinDynamicShape->dynamicData.empty()) {
                for (const nifly::Vector4& p : thinDynamicShape->dynamicData) {
                    thinDynamic.push_back({p.x, p.y, p.z});
                }
                thinPositions = &thinDynamic;
            } else if (thinShape) {
                thinPositions = thinFile->GetVertsForShape(thinShape);
            }
            if (thinPositions && thinPositions->size() == positions->size()) {
                weightedPositions.resize(positions->size());
                for (std::size_t i = 0; i < positions->size(); ++i) {
                    const nifly::Vector3& thin = (*thinPositions)[i];
                    const nifly::Vector3& heavy = (*positions)[i];
                    weightedPositions[i] = thin + (heavy - thin) * bodyWeight;
                }
                positions = &weightedPositions;
            }
        }
        if (!positions || positions->empty()) {
            continue;
        }

        std::vector<nifly::Triangle> triangles;
        if (!shape->GetTriangles(triangles) || triangles.empty()) {
            continue;
        }

        const std::vector<nifly::Vector3>* normals = file.GetNormalsForShape(shape);
        const std::vector<nifly::Vector2>* uvs = file.GetUvsForShape(shape);
        const std::vector<nifly::Color4>* colors = file.GetColorsForShape(shape);
        std::vector<std::string> boneNames;
        if (file.GetShapeBoneList(shape, boneNames) > 0) {
            for (const std::string& boneName : boneNames) {
                if (boneFrames.contains(boneName)) {
                    continue;
                }

                nifly::MatTransform boneToGlobal;
                if (file.GetNodeTransformToGlobal(boneName, boneToGlobal)) {
                    boneFrames.emplace(boneName, CreateBoneFrame(inventoryRotation, boneToGlobal));
                }
            }
        }
        const nifly::MatTransform transform = GetShapeTransform(file, shape);
        std::vector<nifly::Vector3> posedPositions;
        std::vector<nifly::Vector3> posedNormals;
        const bool hasSkinPose = PoseSkinnedShape(
            file,
            shape,
            *positions,
            normals,
            posedPositions,
            posedNormals);

        MeshPart part;
        part.shapeName = Lowercase(shape->name.get());
        part.sourcePath = sourcePath;
        part.faceGenPart = !faceTintPath.empty();
        part.morphToBindFrame = CreateBoneFrame(inventoryRotation, transform);
        part.vertices.reserve(positions->size());
        for (std::size_t index = 0; index < positions->size(); ++index) {
            const nifly::Vector3 transformedPosition = hasSkinPose
                ? posedPositions[index]
                : transform.ApplyTransform(positions->at(index));
            const RE::NiPoint3 position = TransformPoint(inventoryRotation, transformedPosition);

            nifly::Vector3 transformedNormal;
            if (normals && index < normals->size()) {
                transformedNormal = hasSkinPose
                    ? posedNormals[index]
                    : transform.ApplyTransformToDir(normals->at(index));
            }
            const RE::NiPoint3 normal = normals && index < normals->size()
                ? TransformNormal(inventoryRotation, transformedNormal)
                : RE::NiPoint3{0.0f, 1.0f, 0.0f};

            MeshVertex vertex{};
            vertex.position[0] = position.x;
            vertex.position[1] = position.y;
            vertex.position[2] = position.z;
            vertex.normal[0] = normal.x;
            vertex.normal[1] = normal.y;
            vertex.normal[2] = normal.z;

            if (uvs && index < uvs->size()) {
                vertex.uv[0] = uvs->at(index).u;
                vertex.uv[1] = uvs->at(index).v;
            }
            if (colors && index < colors->size()) {
                vertex.color[0] = colors->at(index).r;
                vertex.color[1] = colors->at(index).g;
                vertex.color[2] = colors->at(index).b;
                vertex.color[3] = colors->at(index).a;
            }
            part.vertices.push_back(vertex);
        }

        if (hasSkinPose) {
            for (std::uint32_t sourceBoneIndex = 0; sourceBoneIndex < boneNames.size(); ++sourceBoneIndex) {
                nifly::MatTransform boneToGlobal;
                nifly::MatTransform skinToBone;
                if (!file.GetNodeTransformToGlobal(boneNames[sourceBoneIndex], boneToGlobal) ||
                    !file.GetShapeTransformSkinToBone(shape, sourceBoneIndex, skinToBone)) {
                    continue;
                }

                std::unordered_map<std::uint16_t, float> weights;
                if (file.GetShapeBoneWeights(shape, sourceBoneIndex, weights) == 0) {
                    continue;
                }

                const std::uint16_t partBoneIndex =
                    static_cast<std::uint16_t>(part.skinBoneNames.size());
                part.skinBoneNames.push_back(boneNames[sourceBoneIndex]);
                part.bindBoneFrames.push_back(CreateBoneFrame(inventoryRotation, boneToGlobal));
                const nifly::MatTransform skinToGlobal = boneToGlobal.ComposeTransforms(skinToBone);
                part.morphToBindBoneFrames.push_back(
                    CreateBoneFrame(inventoryRotation, skinToGlobal));
                for (const auto& [vertexIndex, weight] : weights) {
                    if (vertexIndex >= part.vertices.size() || weight <= 0.0f) {
                        continue;
                    }
                    part.skinWeights.push_back({vertexIndex, partBoneIndex, weight});
                }
            }
            // A shape weighted only to its own bones (SMP hair on physics
            // bones, no "NPC Head" among them) has nothing the animation
            // skeleton can pose, so it would stay at rest while the head moves.
            // Add the skeleton bones those bones hang from in the NIF (with no
            // weights) so the missing-bone fallback in skinning follows them.
            const auto isSkeletonBone = [](const std::string& name) { return name.rfind("NPC ", 0) == 0; };
            if (!part.skinBoneNames.empty() &&
                std::none_of(part.skinBoneNames.begin(), part.skinBoneNames.end(), isSkeletonBone)) {
                const std::size_t ownBones = part.skinBoneNames.size();
                for (std::size_t boneIndex = 0; boneIndex < ownBones; ++boneIndex) {
                    nifly::NiNode* node = file.FindBlockByName<nifly::NiNode>(part.skinBoneNames[boneIndex]);
                    nifly::NiNode* ancestor = node ? file.GetParentNode(node) : nullptr;
                    while (ancestor && !isSkeletonBone(ancestor->name.get())) {
                        ancestor = file.GetParentNode(ancestor);
                    }
                    if (!ancestor) {
                        continue;
                    }
                    const std::string ancestorName = ancestor->name.get();
                    if (std::find(part.skinBoneNames.begin(), part.skinBoneNames.end(), ancestorName) != part.skinBoneNames.end()) {
                        continue;
                    }
                    nifly::MatTransform ancestorToGlobal;
                    if (!file.GetNodeTransformToGlobal(ancestorName, ancestorToGlobal)) {
                        continue;
                    }
                    part.skinBoneNames.push_back(ancestorName);
                    part.bindBoneFrames.push_back(CreateBoneFrame(inventoryRotation, ancestorToGlobal));
                    part.morphToBindBoneFrames.push_back(CreateBoneFrame(inventoryRotation, ancestorToGlobal));
                }
            }
        }

        RE::NiPoint3 partMinimum{
            part.vertices.front().position[0],
            part.vertices.front().position[1],
            part.vertices.front().position[2]
        };
        RE::NiPoint3 partMaximum = partMinimum;
        for (const MeshVertex& vertex : part.vertices) {
            partMinimum.x = std::min(partMinimum.x, vertex.position[0]);
            partMinimum.y = std::min(partMinimum.y, vertex.position[1]);
            partMinimum.z = std::min(partMinimum.z, vertex.position[2]);
            partMaximum.x = std::max(partMaximum.x, vertex.position[0]);
            partMaximum.y = std::max(partMaximum.y, vertex.position[1]);
            partMaximum.z = std::max(partMaximum.z, vertex.position[2]);
        }
        part.center = (partMinimum + partMaximum) * 0.5f;

        constexpr std::uint16_t alphaBlendFlag = 1u << 0;
        constexpr std::uint16_t alphaTestFlag = 1u << 9;
        nifly::NiAlphaProperty* alphaProperty = file.GetAlphaProperty(shape);
        if (alphaProperty) {
            const bool alphaBlend = (alphaProperty->flags & alphaBlendFlag) != 0;
            const bool alphaTest = (alphaProperty->flags & alphaTestFlag) != 0;
            // Hair commonly enables both blending and testing. Prefer the
            // tested, depth-writing pass so overlapping hair cards do not
            // expose their individual triangles through one another.
            part.alphaMode = alphaTest
                ? MeshAlphaMode::Cutout
                : (alphaBlend ? MeshAlphaMode::Blend : MeshAlphaMode::Opaque);
            part.alphaThreshold = alphaTest
                ? static_cast<float>(alphaProperty->threshold) / 255.0f
                : -1.0f;
            // Soft overlay layers (eye shadows, wetness, occlusion) are
            // meant to blend; cutting them would draw them as solid patches.
            const bool softOverlay = part.shapeName.find("shadow") != std::string::npos ||
                                     part.shapeName.find("wet") != std::string::npos ||
                                     part.shapeName.find("occlu") != std::string::npos ||
                                     part.shapeName.find("_ao") != std::string::npos ||
                                     part.shapeName.find("outer") != std::string::npos ||
                                     part.shapeName.find("tear") != std::string::npos ||
                                     part.shapeName.find("cornea") != std::string::npos;
            // Destination factor ONE: an additive layer (glows, reflections).
            if (alphaBlend && ((alphaProperty->flags >> 5) & 15u) == 0u) {
                part.additive = true;
                part.alphaMode = MeshAlphaMode::Blend;
            }
            if (alphaTest && alphaBlend && softOverlay) {
                part.alphaMode = MeshAlphaMode::Blend;
            } else if (alphaTest && alphaBlend && part.alphaThreshold < 0.05f) {
                // Blend + test at ~0 (eyelash strips): the game hides the
                // near-zero texels by blending; as a pure cut-out they'd be
                // drawn opaque black, so cut at half instead.
                part.alphaThreshold = 0.5f;
            }
        }

        nifly::NiShader* shader = file.GetShader(shape);
        if (shader) {
            part.materialAlpha = std::clamp(shader->GetAlpha(), 0.0f, 1.0f);
            if (part.materialAlpha < 0.999f && part.alphaMode != MeshAlphaMode::Cutout) {
                part.alphaMode = MeshAlphaMode::Blend;
            }

            const nifly::Vector3 specularColor = shader->GetSpecularColor();
            part.specularColor[0] = specularColor.x;
            part.specularColor[1] = specularColor.y;
            part.specularColor[2] = specularColor.z;
            part.specularStrength = std::max(shader->GetSpecularStrength(), 0.0f);
            part.glossiness = std::clamp(shader->GetGlossiness(), 1.0f, 128.0f);

            const nifly::Color4 emissiveColor = shader->GetEmissiveColor();
            part.emissiveColor[0] = emissiveColor.r;
            part.emissiveColor[1] = emissiveColor.g;
            part.emissiveColor[2] = emissiveColor.b;
            part.emissiveMultiple = std::max(shader->GetEmissiveMultiple(), 0.0f);
            part.environmentScale = std::max(shader->GetEnvironmentMapScale(), 0.0f);
            part.backlightPower = std::max(shader->GetBacklightPower(), 0.0f);
            part.rimlightPower = std::max(shader->GetRimlightPower(), 0.01f);
            part.modelSpaceNormals = shader->IsModelSpace();
            part.doubleSided = shader->IsDoubleSided();
            part.useVertexColors = shader->HasVertexColors();
            part.useVertexAlpha = shader->HasVertexAlpha();
            part.emissiveEnabled = shader->IsEmissive() || shader->HasGlowmap();
            part.specularEnabled = shader->HasSpecular();
            part.environmentEnabled = shader->HasEnvironmentMapping();

            const nifly::Vector2 uvScale = shader->GetUVScale();
            const nifly::Vector2 uvOffset = shader->GetUVOffset();
            part.uvScale[0] = uvScale.u;
            part.uvScale[1] = uvScale.v;
            part.uvOffset[0] = uvOffset.u;
            part.uvOffset[1] = uvOffset.v;

            nifly::BSLightingShaderProperty* lightingShader =
                dynamic_cast<nifly::BSLightingShaderProperty*>(shader);
            if (lightingShader) {
                const std::uint32_t shaderType = lightingShader->GetShaderType();
                part.hairMaterial = shaderType == nifly::BSLSP_HAIRTINT;
                const bool eyeMesh = shaderType == nifly::BSLSP_EYE ||
                                     (part.shapeName.find("eye") != std::string::npos && !lightingShader->IsFaceTinted() &&
                                      !lightingShader->IsSkinTinted() && shaderType != nifly::BSLSP_HAIRTINT);
                const bool eyeOverlay = part.shapeName.find("shadow") != std::string::npos ||
                                        part.shapeName.find("wet") != std::string::npos ||
                                        part.shapeName.find("occlu") != std::string::npos ||
                                        part.shapeName.find("outer") != std::string::npos ||
                                        part.shapeName.find("cornea") != std::string::npos;
                if (eyeMesh && !eyeOverlay && part.alphaMode == MeshAlphaMode::Opaque) {
                    // Some eye meshes carry eyelash strips mapped to an
                    // alpha-masked part of the eye texture; cut them out by
                    // the texture's alpha (not the vertex alpha, which eye
                    // meshes leave at zero). Vanilla eye textures are opaque.
                    part.alphaMode = MeshAlphaMode::Cutout;
                    part.alphaThreshold = 0.5f;
                    part.useVertexAlpha = false;
                }
                {
                    // Eye cornea / "outer" shells (UBE's eyesfemale_outer) carry a
                    // black base and exist for their reflections; drawn as a
                    // normal layer they paint the whole eye black.
                    std::string lowerName = part.shapeName;
                    std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (lowerName.find("eye") != std::string::npos &&
                        (lowerName.find("outer") != std::string::npos || lowerName.find("cornea") != std::string::npos) &&
                        !lightingShader->IsFaceTinted() && !lightingShader->IsSkinTinted() &&
                        shaderType != nifly::BSLSP_HAIRTINT) {
                        part.additive = true;
                        part.alphaMode = MeshAlphaMode::Blend;
                    }
                }
                part.skinTinted = lightingShader->IsSkinTinted();
                const bool faceOrSkinTinted =
                    lightingShader->IsFaceTinted() ||
                    lightingShader->IsSkinTinted() ||
                    (lightingShader->shaderFlags1 & nifly::SLSF1_FACEGEN_RGB_TINT) != 0;
                part.faceOrSkin = faceOrSkinTinted;
                part.faceGenPart = part.faceGenPart ||
                                   lightingShader->IsFaceTinted() ||
                                   (lightingShader->shaderFlags1 & nifly::SLSF1_FACEGEN_RGB_TINT) != 0;
                if (faceOrSkinTinted) {
                    // The external skin lighting map carries subtle variation;
                    // it still needs a dielectric base strength to remain visible.
                    part.specularStrength = std::max(part.specularStrength, 0.5f);
                    if (part.specularColor[0] + part.specularColor[1] + part.specularColor[2] < 0.0001f) {
                        part.specularColor[0] = 1.0f;
                        part.specularColor[1] = 1.0f;
                        part.specularColor[2] = 1.0f;
                    }
                }
                const bool hasParallax = shaderType == nifly::BSLSP_PARALLAX ||
                                         shaderType == nifly::BSLSP_PARALLAXOCC ||
                                         shaderType == nifly::BSLSP_MULTILAYERPARALLAX;
                if (hasParallax) {
                    part.parallaxScale = lightingShader->parallaxInnerLayerThickness > 0.0f
                        ? std::clamp(lightingShader->parallaxInnerLayerThickness, 0.005f, 0.1f)
                        : 0.03f;
                }

                if (lightingShader->HasGlowmap()) {
                    part.auxiliaryMapMode = 1.0f;
                    if (part.emissiveColor[0] + part.emissiveColor[1] + part.emissiveColor[2] < 0.0001f) {
                        part.emissiveColor[0] = 1.0f;
                        part.emissiveColor[1] = 1.0f;
                        part.emissiveColor[2] = 1.0f;
                    }
                    part.emissiveMultiple = std::max(part.emissiveMultiple, 1.0f);
                } else if (lightingShader->IsSkinTinted() || lightingShader->IsFaceTinted() ||
                           shaderType == nifly::BSLSP_HAIRTINT) {
                    const nifly::Vector3 tint = shaderType == nifly::BSLSP_HAIRTINT
                        ? lightingShader->hairTintColor
                        : lightingShader->skinTintColor;
                    part.tintColor[0] = tint.x;
                    part.tintColor[1] = tint.y;
                    part.tintColor[2] = tint.z;
                    part.auxiliaryMapMode = 2.0f;
                } else if (lightingShader->HasSoftlight() || lightingShader->HasRimlight()) {
                    part.auxiliaryMapMode = 3.0f;
                }
                part.environmentEnabled = part.environmentEnabled ||
                                          shaderType == nifly::BSLSP_ENVMAP ||
                                          shaderType == nifly::BSLSP_EYE;
            }
        }

        part.indices.reserve(triangles.size() * 3);
        for (const nifly::Triangle& triangle : triangles) {
            if (triangle.p1 >= part.vertices.size() ||
                triangle.p2 >= part.vertices.size() ||
                triangle.p3 >= part.vertices.size()) {
                continue;
            }
            part.indices.push_back(triangle.p1);
            part.indices.push_back(triangle.p2);
            part.indices.push_back(triangle.p3);
        }
        if (part.indices.empty()) {
            continue;
        }
        CalculateTangents(part);

        for (const MeshVertex& vertex : part.vertices) {
            const RE::NiPoint3 position{
                vertex.position[0],
                vertex.position[1],
                vertex.position[2]
            };
            if (!hasBounds) {
                minimum = position;
                maximum = position;
                hasBounds = true;
            } else {
                minimum.x = std::min(minimum.x, position.x);
                minimum.y = std::min(minimum.y, position.y);
                minimum.z = std::min(minimum.z, position.z);
                maximum.x = std::max(maximum.x, position.x);
                maximum.y = std::max(maximum.y, position.y);
                maximum.z = std::max(maximum.z, position.z);
            }
        }

        std::array<std::string, MeshTextureSlotCount> rawTexturePaths;
        std::array<std::uint32_t, MeshTextureSlotCount> textureSources{};
        for (std::size_t textureIndex = 0; textureIndex < MeshTextureSlotCount; ++textureIndex) {
            textureSources[textureIndex] = file.GetTextureSlot(
                shape,
                rawTexturePaths[textureIndex],
                static_cast<std::uint32_t>(textureIndex));
        }

        // Older NiTexturingProperty slots have different meanings. Convert them to
        // the Bethesda shader layout used by the renderer.
        if (textureSources[0] == 3) {
            part.texturePaths[TextureSlotIndex(MeshTextureSlot::Diffuse)] = rawTexturePaths[0];
            part.texturePaths[TextureSlotIndex(MeshTextureSlot::Subsurface)] = rawTexturePaths[2];
            part.texturePaths[TextureSlotIndex(MeshTextureSlot::Specular)] = rawTexturePaths[3];
            part.texturePaths[TextureSlotIndex(MeshTextureSlot::Glow)] = rawTexturePaths[4];
            part.texturePaths[TextureSlotIndex(MeshTextureSlot::Normal)] = rawTexturePaths[5];
            if (!rawTexturePaths[4].empty()) {
                part.auxiliaryMapMode = 1.0f;
                part.emissiveEnabled = true;
                part.emissiveColor[0] = 1.0f;
                part.emissiveColor[1] = 1.0f;
                part.emissiveColor[2] = 1.0f;
                part.emissiveMultiple = std::max(part.emissiveMultiple, 1.0f);
            }
        } else {
            part.texturePaths = std::move(rawTexturePaths);
        }

        if (part.modelSpaceNormals) {
            // Bethesda shader slot 7 is context-sensitive: model-space-normal
            // materials use it as an external specular map, while other
            // materials use it as a backlight mask.
            const std::size_t backlightSlot = TextureSlotIndex(MeshTextureSlot::Backlight);
            const std::size_t specularSlot = TextureSlotIndex(MeshTextureSlot::Specular);
            part.texturePaths[specularSlot] = std::move(part.texturePaths[backlightSlot]);
            part.texturePaths[backlightSlot].clear();
            if (!part.texturePaths[specularSlot].empty()) {
                part.specularEnabled = true;
            }
        }

        nifly::BSLightingShaderProperty* lightingShader =
            dynamic_cast<nifly::BSLightingShaderProperty*>(shader);
        if (lightingShader && (lightingShader->shaderFlags2 & nifly::SLSF2_UNUSED01) != 0) {
            // True PBR: slot 2 emissive, 3 displacement, 4/5 RMAOS and friends,
            // 6/7 coat / fuzz. Read as vanilla maps they blow out to white or
            // tint purple (reflection masks, backlight, glow), so keep the
            // base colour and normal map, the emissive map only when glowing,
            // and give it a plain, moderate shine.
            part.truePbr = true;
            const bool glows = lightingShader->HasGlowmap();
            for (std::size_t slot = 0; slot < MeshTextureSlotCount; ++slot) {
                if (slot == TextureSlotIndex(MeshTextureSlot::Diffuse) || slot == TextureSlotIndex(MeshTextureSlot::Normal) ||
                    (glows && slot == TextureSlotIndex(MeshTextureSlot::Glow))) {
                    continue;
                }
                part.texturePaths[slot].clear();
            }
            part.modelSpaceNormals = false;
            part.environmentEnabled = false;
            part.environmentScale = 0.0f;
            part.parallaxScale = 0.0f;
            part.backlightPower = 0.0f;
            part.auxiliaryMapMode = glows ? 1.0f : 0.0f;
            part.emissiveEnabled = glows;
            part.specularEnabled = true;
            part.specularStrength = 0.35f;
            part.glossiness = 40.0f;
            part.specularColor[0] = 1.0f;
            part.specularColor[1] = 1.0f;
            part.specularColor[2] = 1.0f;
        }
        if (hasFaceTintTexture && lightingShader && part.faceOrSkin) {
            // FaceTint is a neutral detail/tint layer. The face's actual base
            // diffuse remains texture slot 0 and the two are combined in HLSL.
            part.texturePaths[TextureSlotIndex(MeshTextureSlot::FaceTint)] = faceTintPath;
            part.texturePaths[TextureSlotIndex(MeshTextureSlot::Environment)].clear();
            part.faceOrSkin = true;
        }

        nifly::BSEffectShaderProperty* effectShader =
            dynamic_cast<nifly::BSEffectShaderProperty*>(shader);
        if (effectShader) {
            const std::size_t glowSlot = TextureSlotIndex(MeshTextureSlot::Glow);
            const std::size_t heightSlot = TextureSlotIndex(MeshTextureSlot::Height);
            const std::size_t subsurfaceSlot = TextureSlotIndex(MeshTextureSlot::Subsurface);
            const std::size_t backlightSlot = TextureSlotIndex(MeshTextureSlot::Backlight);
            const std::size_t specularSlot = TextureSlotIndex(MeshTextureSlot::Specular);

            part.texturePaths[subsurfaceSlot] = std::move(part.texturePaths[heightSlot]);
            part.texturePaths[heightSlot].clear();
            if (!effectShader->emitGradientTexture.get().empty()) {
                part.texturePaths[glowSlot] = effectShader->emitGradientTexture.get();
                part.emissiveEnabled = true;
            }
            if (!effectShader->lightingTexture.get().empty()) {
                part.texturePaths[backlightSlot] = effectShader->lightingTexture.get();
            }
            if (!effectShader->reflectanceTexture.get().empty()) {
                part.texturePaths[specularSlot] = effectShader->reflectanceTexture.get();
                part.specularEnabled = true;
                part.specularStrength = std::max(part.specularStrength, 1.0f);
                if (part.specularColor[0] + part.specularColor[1] + part.specularColor[2] < 0.0001f) {
                    part.specularColor[0] = 1.0f;
                    part.specularColor[1] = 1.0f;
                    part.specularColor[2] = 1.0f;
                }
            }
            part.tintColor[0] = part.emissiveColor[0];
            part.tintColor[1] = part.emissiveColor[1];
            part.tintColor[2] = part.emissiveColor[2];
            part.auxiliaryMapMode = 4.0f;
            part.environmentEnabled = part.environmentEnabled ||
                                      !part.texturePaths[TextureSlotIndex(MeshTextureSlot::Environment)].empty();
        }
        // Morph source data for every part: FaceGen parts always mirror their
        // live shape; others (eyes, brows, mouth) can opt in via
        // IMesh_SetLiveMorphAllParts.
        part.morphSourcePositions.reserve(positions->size());
        for (const nifly::Vector3& sourcePosition : *positions) {
            part.morphSourcePositions.push_back({
                sourcePosition.x,
                sourcePosition.y,
                sourcePosition.z
            });
        }
        totalVertexCount += part.vertices.size();
        totalTriangleCount += part.indices.size() / 3;
        parts.push_back(std::move(part));
    }

    if (!hasBounds || parts.empty()) {
        logger::error("nifly found no renderable shapes in NIF resource: {}", sourcePath);
        return false;
    }

    logger::info(
        "nifly loaded {}: {} shape(s), {} vertices, {} triangles",
        sourcePath,
        parts.size(),
        totalVertexCount,
        totalTriangleCount);

    mesh->boundMin = minimum;
    mesh->boundMax = maximum;
    const RE::NiPoint3 center = (minimum + maximum) * 0.5f;
    animationCenter = center;
    for (MeshPart& part : parts) {
        part.center -= center;
        for (MeshBoneFrame& bindBoneFrame : part.bindBoneFrames) {
            bindBoneFrame.origin -= center;
        }
        for (MeshVertex& vertex : part.vertices) {
            vertex.position[0] -= center.x;
            vertex.position[1] -= center.y;
            vertex.position[2] -= center.z;
            const float radius = std::sqrt(
                vertex.position[0] * vertex.position[0] +
                vertex.position[1] * vertex.position[1] +
                vertex.position[2] * vertex.position[2]);
            boundingRadius = std::max(boundingRadius, radius);
        }
        if (!part.skinWeights.empty()) {
            part.bindVertices = part.vertices;
        }
        if (part.faceGenPart) {
            part.morphBaseVertices = part.vertices;
            if (part.bindVertices.empty()) {
                part.bindVertices = part.vertices;
            }
        }
    }
    return true;
}

Mesh::Mesh(const char* nifPath, uint32_t width, uint32_t height)
{
    Initialize(width, height);
    // A malformed or unusual NIF can make nifly throw; skip that file instead
    // of letting the exception unwind into the game.
    bool loaded = false;
    try {
        loaded = Load(nifPath);
    } catch (const std::exception& error) {
        logger::error("Skipping NIF {}: {}", nifPath ? nifPath : "", error.what());
        parts.clear();
    } catch (...) {
        logger::error("Skipping NIF {}: unknown error while loading", nifPath ? nifPath : "");
        parts.clear();
    }
    if (loaded && !parts.empty()) {
        Fit(RE::NiPoint2{0.0f, 0.0f}, RE::NiPoint2{static_cast<float>(width), static_cast<float>(height)});
    }
}

Mesh::Mesh(
    const char* const* basePaths,
    uint32_t basePathCount,
    const char* const* attachmentPaths,
    uint32_t attachmentPathCount,
    uint32_t width,
    uint32_t height)
{
    Initialize(width, height);

    RE::NiPoint3 minimum{};
    RE::NiPoint3 maximum{};
    bool hasBounds = false;
    std::unordered_map<std::string, MeshBoneFrame> bodyBoneFrames;
    // Top of the body skin added so far (the neck), to check FaceGen placement.
    float bodySkinTop = std::numeric_limits<float>::lowest();

    auto appendComponent = [&](const char* path) {
        if (!path || !path[0]) {
            return false;
        }

        loadingOutfitComponent = true;
        Mesh component(path, width, height);
        loadingOutfitComponent = false;
        if (!component.IsValid()) {
            return false;
        }

        if (parts.empty()) {
            animationRotation = component.animationRotation;
        }

        const RE::NiPoint3 componentCenter = (component.mesh->boundMin + component.mesh->boundMax) * 0.5f;
        MeshBoneFrame bodyAlignmentFrame{};
        MeshBoneFrame componentAlignmentFrame{};
        bool hasBoneAlignment = false;
        const bool faceGenComponent = !GetFaceTintPath(component.sourcePath).empty();
        if (faceGenComponent) {
            constexpr std::array<std::string_view, 3> alignmentBones{
                "NPC Spine2 [Spn2]",
                "NPC L Clavicle [LClv]",
                "NPC R Clavicle [RClv]"
            };
            for (const std::string_view boneName : alignmentBones) {
                const std::string key(boneName);
                const auto bodyBone = bodyBoneFrames.find(key);
                const auto faceBone = component.boneFrames.find(key);
                if (bodyBone == bodyBoneFrames.end() || faceBone == component.boneFrames.end()) {
                    continue;
                }

                bodyAlignmentFrame = bodyBone->second;
                componentAlignmentFrame = faceBone->second;
                hasBoneAlignment = true;
                logger::info(
                    "Aligned FaceGen component {} to the complete {} bone frame",
                    component.sourcePath,
                    key);
                break;
            }
        } else {
            for (const auto& [boneName, boneFrame] : component.boneFrames) {
                bodyBoneFrames.try_emplace(boneName, boneFrame);
            }
        }
        for (MeshPart& part : component.parts) {
            {
                // A broken shape (non-finite or absurdly large vertices, e.g. a
                // bad skin transform) would wreck the whole mesh's bounds and
                // framing, so leave that one shape out.
                bool finite = !part.vertices.empty();
                float low[3]{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
                float high[3]{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
                for (const MeshVertex& vertex : part.vertices) {
                    for (int axis = 0; axis < 3; ++axis) {
                        const float value = vertex.position[axis];
                        if (!std::isfinite(value)) {
                            finite = false;
                            break;
                        }
                        low[axis] = std::min(low[axis], value);
                        high[axis] = std::max(high[axis], value);
                    }
                    if (!finite) {
                        break;
                    }
                }
                const bool tooLarge = finite && (high[0] - low[0] > 600.0f || high[1] - low[1] > 600.0f || high[2] - low[2] > 600.0f);
                if (!finite || tooLarge) {
                    logger::warn("Skipped shape '{}' in {}: {}", part.shapeName, component.sourcePath,
                                 finite ? "its size is unrealistic (bad skin data?)" : "it has invalid vertex positions");
                    continue;
                }
            }
            part.center += componentCenter;
            for (MeshBoneFrame& bindBoneFrame : part.bindBoneFrames) {
                bindBoneFrame.origin += componentCenter;
            }
            if (hasBoneAlignment) {
                part.center = TransformBetweenBoneFrames(
                    part.center,
                    componentAlignmentFrame,
                    bodyAlignmentFrame,
                    false);
                for (MeshBoneFrame& bindBoneFrame : part.bindBoneFrames) {
                    bindBoneFrame.origin = TransformBetweenBoneFrames(
                        bindBoneFrame.origin,
                        componentAlignmentFrame,
                        bodyAlignmentFrame,
                        false);
                    bindBoneFrame.axisX = TransformBetweenBoneFrames(
                        bindBoneFrame.axisX,
                        componentAlignmentFrame,
                        bodyAlignmentFrame,
                        true);
                    bindBoneFrame.axisY = TransformBetweenBoneFrames(
                        bindBoneFrame.axisY,
                        componentAlignmentFrame,
                        bodyAlignmentFrame,
                        true);
                    bindBoneFrame.axisZ = TransformBetweenBoneFrames(
                        bindBoneFrame.axisZ,
                        componentAlignmentFrame,
                        bodyAlignmentFrame,
                        true);
                }
                part.morphToBindFrame.axisX = TransformBetweenBoneFrames(
                    part.morphToBindFrame.axisX,
                    componentAlignmentFrame,
                    bodyAlignmentFrame,
                    true);
                part.morphToBindFrame.axisY = TransformBetweenBoneFrames(
                    part.morphToBindFrame.axisY,
                    componentAlignmentFrame,
                    bodyAlignmentFrame,
                    true);
                part.morphToBindFrame.axisZ = TransformBetweenBoneFrames(
                    part.morphToBindFrame.axisZ,
                    componentAlignmentFrame,
                    bodyAlignmentFrame,
                    true);
                for (MeshBoneFrame& morphFrame : part.morphToBindBoneFrames) {
                    morphFrame.axisX = TransformBetweenBoneFrames(
                        morphFrame.axisX,
                        componentAlignmentFrame,
                        bodyAlignmentFrame,
                        true);
                    morphFrame.axisY = TransformBetweenBoneFrames(
                        morphFrame.axisY,
                        componentAlignmentFrame,
                        bodyAlignmentFrame,
                        true);
                    morphFrame.axisZ = TransformBetweenBoneFrames(
                        morphFrame.axisZ,
                        componentAlignmentFrame,
                        bodyAlignmentFrame,
                        true);
                }
            }
            for (MeshVertex& vertex : part.vertices) {
                RE::NiPoint3 position{
                    vertex.position[0] + componentCenter.x,
                    vertex.position[1] + componentCenter.y,
                    vertex.position[2] + componentCenter.z
                };
                if (hasBoneAlignment) {
                    position = TransformBetweenBoneFrames(
                        position,
                        componentAlignmentFrame,
                        bodyAlignmentFrame,
                        false);
                    const RE::NiPoint3 normal = NormalizeDirection(TransformBetweenBoneFrames(
                        {vertex.normal[0], vertex.normal[1], vertex.normal[2]},
                        componentAlignmentFrame,
                        bodyAlignmentFrame,
                        true));
                    vertex.normal[0] = normal.x;
                    vertex.normal[1] = normal.y;
                    vertex.normal[2] = normal.z;

                    const RE::NiPoint3 tangent = NormalizeDirection(TransformBetweenBoneFrames(
                        {vertex.tangent[0], vertex.tangent[1], vertex.tangent[2]},
                        componentAlignmentFrame,
                        bodyAlignmentFrame,
                        true));
                    vertex.tangent[0] = tangent.x;
                    vertex.tangent[1] = tangent.y;
                    vertex.tangent[2] = tangent.z;
                }
                vertex.position[0] = position.x;
                vertex.position[1] = position.y;
                vertex.position[2] = position.z;

                if (!hasBounds) {
                    minimum = position;
                    maximum = position;
                    hasBounds = true;
                } else {
                    minimum.x = std::min(minimum.x, position.x);
                    minimum.y = std::min(minimum.y, position.y);
                    minimum.z = std::min(minimum.z, position.z);
                    maximum.x = std::max(maximum.x, position.x);
                    maximum.y = std::max(maximum.y, position.y);
                    maximum.z = std::max(maximum.z, position.z);
                }
            }
            if (!faceGenComponent && (part.faceOrSkin || part.skinTinted) && !part.hairMaterial) {
                for (const MeshVertex& vertex : part.vertices) {
                    bodySkinTop = std::max(bodySkinTop, vertex.position[2]);
                }
            }
            parts.push_back(std::move(part));
        }

        if (!sourcePath.empty()) {
            sourcePath.append("; ");
        }
        sourcePath.append(component.sourcePath);
        return true;
    };

    bool loadedBase = false;
    if (basePaths) {
        for (uint32_t pathIndex = 0; pathIndex < basePathCount; ++pathIndex) {
            if (appendComponent(basePaths[pathIndex])) {
                loadedBase = true;
                break;
            }
        }
    }
    if (!loadedBase) {
        return;
    }

    const bool baseIncludesHeadParts = !GetFaceTintPath(sourcePath).empty();
    if (attachmentPaths && !baseIncludesHeadParts) {
        for (uint32_t pathIndex = 0; pathIndex < attachmentPathCount; ++pathIndex) {
            appendComponent(attachmentPaths[pathIndex]);
        }
    }
    if (!hasBounds || parts.empty()) {
        return;
    }

    AlignFaceGenToBody();
    hasBounds = false;
    for (const MeshPart& part : parts) {
        for (const MeshVertex& vertex : part.vertices) {
            const RE::NiPoint3 position{vertex.position[0], vertex.position[1], vertex.position[2]};
            if (!hasBounds) {
                minimum = position;
                maximum = position;
                hasBounds = true;
                continue;
            }
            minimum.x = std::min(minimum.x, position.x);
            minimum.y = std::min(minimum.y, position.y);
            minimum.z = std::min(minimum.z, position.z);
            maximum.x = std::max(maximum.x, position.x);
            maximum.y = std::max(maximum.y, position.y);
            maximum.z = std::max(maximum.z, position.z);
        }
    }
    WeldSkinSeamNormals();
    for (const MeshPart& part : parts) {
        // Detailed logging: where each shape ended up, to debug framing.
        RE::NiPoint3 low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        RE::NiPoint3 high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
        for (const MeshVertex& vertex : part.vertices) {
            low.x = std::min(low.x, vertex.position[0]);
            low.y = std::min(low.y, vertex.position[1]);
            low.z = std::min(low.z, vertex.position[2]);
            high.x = std::max(high.x, vertex.position[0]);
            high.y = std::max(high.y, vertex.position[1]);
            high.z = std::max(high.z, vertex.position[2]);
        }
        float greenSum = 0.0f;
        for (const MeshVertex& vertex : part.vertices) {
            greenSum += vertex.color[1];
        }
        const float meanGreen = part.vertices.empty() ? 0.0f : greenSum / static_cast<float>(part.vertices.size());
        logger::info("  shape '{}' ({}): z {:.1f}..{:.1f}, x {:.1f}..{:.1f}, y {:.1f}..{:.1f}; alpha mode {} at {:.2f}, "
                     "material alpha {:.2f}, hair tint {}, vertex colours {} (mean green {:.2f}), vertex alpha {}",
                     part.shapeName, part.sourcePath, low.z, high.z, low.x, high.x, low.y, high.y,
                     static_cast<int>(part.alphaMode), part.alphaThreshold, part.materialAlpha, part.hairMaterial,
                     part.useVertexColors, meanGreen, part.useVertexAlpha);
    }

    mesh->boundMin = minimum;
    mesh->boundMax = maximum;
    const RE::NiPoint3 center = (minimum + maximum) * 0.5f;
    animationCenter = center;
    for (MeshPart& part : parts) {
        part.center -= center;
        for (MeshBoneFrame& bindBoneFrame : part.bindBoneFrames) {
            bindBoneFrame.origin -= center;
        }
        for (MeshVertex& vertex : part.vertices) {
            vertex.position[0] -= center.x;
            vertex.position[1] -= center.y;
            vertex.position[2] -= center.z;
            const float radius = std::sqrt(
                vertex.position[0] * vertex.position[0] +
                vertex.position[1] * vertex.position[1] +
                vertex.position[2] * vertex.position[2]);
            boundingRadius = std::max(boundingRadius, radius);
        }
        if (!part.skinWeights.empty()) {
            part.bindVertices = part.vertices;
        }
        if (part.faceGenPart) {
            part.morphBaseVertices = part.vertices;
            if (part.bindVertices.empty()) {
                part.bindVertices = part.vertices;
            }
        }
    }

    logger::info("nifly assembled composite mesh from {}", sourcePath);
    Fit(RE::NiPoint2{0.0f, 0.0f}, RE::NiPoint2{static_cast<float>(width), static_cast<float>(height)});
}

// A FaceGen head's rest pose can sit far from the body's (female FaceGen files
// put it ~24 units low against CBBE/UUNP bodies). Skinning hides that while
// animating, since the head follows its bones, but framing and the neck seam
// work on the rest pose. Find the offset that lands the head's neck ring on
// the body's (most vertex pairs agreeing) and move the head's rest geometry and
// bind bones together, which leaves the animated result unchanged.
void Mesh::AlignFaceGenToBody()
{
    auto isBodySkin = [](const MeshPart& part) {
        return (part.faceOrSkin || part.skinTinted) && !part.hairMaterial && GetFaceTintPath(part.sourcePath).empty();
    };
    std::vector<RE::NiPoint3> bodyRing;
    float bodyTop = std::numeric_limits<float>::lowest();
    for (const MeshPart& part : parts) {
        if (isBodySkin(part)) {
            for (const MeshVertex& vertex : part.vertices) {
                bodyTop = std::max(bodyTop, vertex.position[2]);
            }
        }
    }
    if (bodyTop == std::numeric_limits<float>::lowest()) {
        return;
    }
    for (const MeshPart& part : parts) {
        if (isBodySkin(part)) {
            for (const MeshVertex& vertex : part.vertices) {
                if (vertex.position[2] > bodyTop - 12.0f) {
                    bodyRing.push_back({vertex.position[0], vertex.position[1], vertex.position[2]});
                }
            }
        }
    }
    std::set<std::string> done;
    for (const MeshPart& face : parts) {
        if (!face.faceOrSkin || face.skinTinted || face.hairMaterial || GetFaceTintPath(face.sourcePath).empty() ||
            done.contains(face.sourcePath) || face.vertices.empty()) {
            continue;
        }
        done.insert(face.sourcePath);
        float faceBottom = std::numeric_limits<float>::max();
        for (const MeshVertex& vertex : face.vertices) {
            faceBottom = std::min(faceBottom, vertex.position[2]);
        }
        // Vote: offsets that map a neck vertex of the head exactly onto one of
        // the body's. The true offset collects the whole shared ring.
        std::unordered_map<std::int64_t, int> votes;
        constexpr float step = 0.05f;
        auto quantize = [&](float value) { return static_cast<std::int64_t>(std::lround(value / step)); };
        for (const MeshVertex& vertex : face.vertices) {
            if (vertex.position[2] > faceBottom + 8.0f) {
                continue;
            }
            for (const RE::NiPoint3& body : bodyRing) {
                const float dx = body.x - vertex.position[0];
                const float dy = body.y - vertex.position[1];
                const float dz = body.z - vertex.position[2];
                if (std::abs(dx) > 40.0f || std::abs(dy) > 40.0f || std::abs(dz) > 40.0f) {
                    continue;
                }
                const std::int64_t key = ((quantize(dx) & 0xFFFFF) << 40) | ((quantize(dy) & 0xFFFFF) << 20) | (quantize(dz) & 0xFFFFF);
                ++votes[key];
            }
        }
        std::int64_t bestKey = 0;
        int best = 0;
        for (const auto& [key, count] : votes) {
            if (count > best) {
                best = count;
                bestKey = key;
            }
        }
        auto unpack = [&](std::int64_t bits) {
            std::int64_t value = bits & 0xFFFFF;
            if (value & 0x80000) {
                value -= 0x100000;
            }
            return static_cast<float>(value) * step;
        };
        const RE::NiPoint3 offset{unpack(bestKey >> 40), unpack(bestKey >> 20), unpack(bestKey)};
        if (best < 12 || offset.Length() < 0.2f) {
            logger::info("FaceGen {}: rest pose already matches the body (best ring match {} vertices)", face.sourcePath, best);
            continue;
        }
        logger::info("FaceGen {}: moved rest pose by ({:.2f}, {:.2f}, {:.2f}) to meet the body ({} neck vertices agree)",
                     face.sourcePath, offset.x, offset.y, offset.z, best);
        for (MeshPart& part : parts) {
            if (part.sourcePath != face.sourcePath) {
                continue;
            }
            for (MeshVertex& vertex : part.vertices) {
                vertex.position[0] += offset.x;
                vertex.position[1] += offset.y;
                vertex.position[2] += offset.z;
            }
            part.center += offset;
            for (MeshBoneFrame& frame : part.bindBoneFrames) {
                frame.origin += offset;
            }
        }
    }
}

// The head and the body are separate shapes whose neck rings share
// positions but not normals, so lighting shows a line where they meet (the game
// hides it with matched normal maps). Give coincident skin vertices one shared,
// averaged normal.
void Mesh::WeldSkinSeamNormals()
{
    constexpr float cell = 0.25f;
    constexpr float tolerance = 0.05f;
    auto isSkin = [](const MeshPart& part) { return (part.faceOrSkin || part.skinTinted) && !part.hairMaterial; };
    struct Ref {
        std::size_t part;
        std::size_t vertex;
    };
    auto key = [&](const float* p) {
        const auto q = [&](float v) { return static_cast<std::int64_t>(std::floor(v / cell)) & 0x1FFFFF; };
        return (q(p[0]) << 42) | (q(p[1]) << 21) | q(p[2]);
    };
    std::unordered_map<std::int64_t, std::vector<Ref>> grid;
    for (std::size_t partIndex = 0; partIndex < parts.size(); ++partIndex) {
        if (!isSkin(parts[partIndex])) {
            continue;
        }
        const MeshPart& part = parts[partIndex];
        const std::vector<MeshVertex>& vertices = part.vertices;
        // FaceGen decals (scars, war paint) use the skin-tint shader but ride
        // on the face; pinning them would freeze half the mouth when talking.
        if (part.faceGenPart && part.skinTinted) {
            continue;
        }
        // Head parts only join at their neck ring (the lowest few units).
        // Anything else that happens to touch body skin in the rest pose
        // (FaceGen heads can rest down in the chest) must stay free, or the
        // mouth and chin would be pinned and stop moving with speech.
        const bool head = part.faceOrSkin && !part.skinTinted;
        float lowest = std::numeric_limits<float>::max();
        if (head) {
            for (const MeshVertex& vertex : vertices) {
                lowest = std::min(lowest, vertex.position[2]);
            }
        }
        for (std::size_t vertexIndex = 0; vertexIndex < vertices.size(); ++vertexIndex) {
            if (head && vertices[vertexIndex].position[2] > lowest + 3.0f) {
                continue;
            }
            grid[key(vertices[vertexIndex].position)].push_back({partIndex, vertexIndex});
        }
    }
    std::uint32_t welded = 0;
    std::vector<Ref> group;
    for (auto& [cellKey, refs] : grid) {
        if (refs.size() < 2) {
            continue;
        }
        std::vector<bool> done(refs.size(), false);
        for (std::size_t a = 0; a < refs.size(); ++a) {
            if (done[a]) {
                continue;
            }
            const float* pa = parts[refs[a].part].vertices[refs[a].vertex].position;
            group.clear();
            group.push_back(refs[a]);
            bool crossesParts = false;
            for (std::size_t b = a + 1; b < refs.size(); ++b) {
                if (done[b]) {
                    continue;
                }
                const float* pb = parts[refs[b].part].vertices[refs[b].vertex].position;
                if (std::abs(pa[0] - pb[0]) <= tolerance && std::abs(pa[1] - pb[1]) <= tolerance && std::abs(pa[2] - pb[2]) <= tolerance) {
                    done[b] = true;
                    group.push_back(refs[b]);
                    crossesParts |= refs[b].part != refs[a].part;
                }
            }
            if (!crossesParts) {
                continue;  // only seams between shapes; a shape's own hard edges stay
            }
            float sum[3]{};
            for (const Ref& ref : group) {
                const float* n = parts[ref.part].vertices[ref.vertex].normal;
                sum[0] += n[0];
                sum[1] += n[1];
                sum[2] += n[2];
            }
            const float length = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
            if (length < 1e-5f) {
                continue;
            }
            for (const Ref& ref : group) {
                MeshPart& seamPart = parts[ref.part];
                float* n = seamPart.vertices[ref.vertex].normal;
                n[0] = sum[0] / length;
                n[1] = sum[1] / length;
                n[2] = sum[2] / length;
                if (seamPart.seamLocked.size() != seamPart.vertices.size()) {
                    seamPart.seamLocked.assign(seamPart.vertices.size(), 0);
                }
                seamPart.seamLocked[ref.vertex] = 1;
            }
            welded += static_cast<std::uint32_t>(group.size());
        }
    }
    if (welded) {
        logger::info("Welded normals of {} vertices along skin seams", welded);
    }
}

Mesh::~Mesh()
{
    for (MeshLight& light : lights) {
        delete light.light;
    }
    lights.clear();
    if (mesh) {
        ReleaseResource(mesh->SRV);
        ReleaseResource(mesh->texture);
        mesh->savePath = nullptr;
    }
    ReleaseResource(outputTexture);
    ReleaseResource(presentQuery);
    presentPending = false;
    ReleaseResource(faceTintView);
    delete mesh;
}

std::uint32_t Mesh::GetLightCount() const
{
    return static_cast<std::uint32_t>(lights.size());
}

MeshRenderingFrameworkAPI::Internal::ILight* Mesh::GetLight(std::uint32_t lightIndex) const
{
    return lightIndex < lights.size() ? lights[lightIndex].light : nullptr;
}

MeshRenderingFrameworkAPI::Internal::ILight* Mesh::AddLight(
    float directionX,
    float directionY,
    float directionZ,
    float red,
    float green,
    float blue,
    float strength)
{
    const float directionLengthSquared =
        directionX * directionX + directionY * directionY + directionZ * directionZ;
    if (!mesh || lights.size() >= MeshLightLimit ||
        !std::isfinite(directionX) || !std::isfinite(directionY) || !std::isfinite(directionZ) ||
        !std::isfinite(directionLengthSquared) || directionLengthSquared <= 0.0f ||
        !std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue) ||
        red < 0.0f || green < 0.0f || blue < 0.0f ||
        !std::isfinite(strength) || strength < 0.0f) {
        return nullptr;
    }

    MeshLight lightData{};
    lightData.light = new MeshRenderingFrameworkAPI::Internal::ILight();
    lightData.light->id = lightAutoIncrement++;
    lightData.direction = RE::NiPoint3{directionX, directionY, directionZ};
    lightData.color = RE::NiPoint3{red, green, blue};
    lightData.strength = strength;
    lights.push_back(lightData);
    mesh->mustUpdate = true;
    return lightData.light;
}

bool Mesh::ClearLights()
{
    if (!mesh) {
        return false;
    }
    for (MeshLight& light : lights) {
        delete light.light;
    }
    lights.clear();
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetExposure(float value)
{
    if (!mesh || !std::isfinite(value) || value < 0.0f) {
        return false;
    }
    exposure = value;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::GetExposure(float* value) const
{
    if (!mesh || !value) {
        return false;
    }
    *value = exposure;
    return true;
}

bool Mesh::SetLiveMorphExcluded(const char* keyword, bool excluded)
{
    if (!mesh || !keyword || !keyword[0]) {
        return false;
    }
    const std::string needle = Lowercase(keyword);
    std::erase(liveMorphExcludes, needle);
    if (excluded) {
        liveMorphExcludes.push_back(needle);
    }
    lastLiveFacePositions.clear();
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetLiveMorphAlias(const char* nifPath, const char* liveShapeName)
{
    if (!mesh || !nifPath || !nifPath[0] || !liveShapeName || !liveShapeName[0]) {
        return false;
    }
    liveMorphAliases[Lowercase(NormalizeNifPath(nifPath))] = Lowercase(liveShapeName);
    lastLiveFacePositions.clear();
    morphReportLogged = false;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetHairShading(float specularScale)
{
    if (!mesh || !std::isfinite(specularScale) || specularScale < 0.0f) {
        return false;
    }
    hairSpecularScale = specularScale;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetSkinShading(float softness, float specularScale)
{
    if (!mesh || !std::isfinite(softness) || !std::isfinite(specularScale) || softness < 0.0f || specularScale < 0.0f) {
        return false;
    }
    skinSoftness = std::min(softness, 1.0f);
    skinSpecularScale = specularScale;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetLiveMorphAllParts(bool enabled)
{
    if (!mesh) {
        return false;
    }
    liveMorphAllParts = enabled;
    lastLiveFacePositions.clear();  // re-apply everything on the next update
    morphReportLogged = false;      // and report the matches with this setting
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetAntialiasing(std::uint32_t samples)
{
    if (!mesh) {
        return false;
    }
    msaaSamples = samples >= 8 ? 8 : (samples >= 4 ? 4 : (samples >= 2 ? 2 : 1));
    mesh->mustUpdate = true;
    return true;
}

void SetLoadBodyWeight(float weight)
{
    loadBodyWeight = std::isfinite(weight) ? std::clamp(weight, 0.0f, 1.0f) : 1.0f;
}

void ClearNifCache()
{
    std::scoped_lock lock(nifCacheLock);
    if (!nifCache.empty()) {
        logger::info("NIF cache: {} files ({} MB) dropped; {} reused, {} read from disk since the last clear",
                     nifCache.size(), nifCacheBytes / (1024 * 1024), nifCacheHits.load(), nifCacheMisses.load());
    }
    nifCache.clear();
    nifCacheIndex.clear();
    nifCacheBytes = 0;
    nifCacheHits = 0;
    nifCacheMisses = 0;
}

void SetTextureCacheBudget(std::size_t bytes)
{
    TextureCacheBudget = bytes;
    std::scoped_lock lock(textureCacheLock);
    while (textureCacheBytes > TextureCacheBudget && !textureCache.empty()) {
        DropCachedTexture(std::prev(textureCache.end()));
    }
}

bool Mesh::SetOutputGamma(float gamma)
{
    if (!mesh || !std::isfinite(gamma) || gamma < 0.2f || gamma > 5.0f) {
        return false;
    }
    outputGamma = gamma;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetAsyncPresent(bool enabled)
{
    if (!mesh) {
        return false;
    }
    asyncPresent = enabled;
    return true;
}

bool Mesh::SetToneMapping(std::uint32_t mode)
{
    if (!mesh || mode > 8) {
        return false;
    }
    toneMapping = mode;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetRenderOnChange(bool enabled)
{
    if (!mesh) {
        return false;
    }
    renderOnChange = enabled;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetAnimatedRegions(const char* splitBone, bool animateSubtree, bool animateRest)
{
    if (!mesh) {
        return false;
    }
    animSplitBone = splitBone ? splitBone : "";
    animateSplitSubtree = animateSubtree;
    animateSplitRest = animateRest;
    splitReference.clear();
    splitInSubtree.clear();
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetFreezeBodyPose(bool enabled)
{
    if (!mesh) {
        return false;
    }
    freezeBodyPose = enabled;
    if (animation) {
        animation->SetContinuous(!enabled);
    }
    frozenPoseValid = false;
    mesh->mustUpdate = true;
    return true;
}

std::uint32_t Mesh::HideShapesBelow(float z)
{
    if (!mesh) {
        return 0;
    }
    // Rest-pose top of each part, in the NIF space of IMesh::boundMin/boundMax.
    const float loadCenterZ = (mesh->boundMin.z + mesh->boundMax.z) * 0.5f;
    std::uint32_t changed = 0;
    for (MeshPart& part : parts) {
        // Posed shape once skinned (a FaceGen head's rest pose can sit far
        // below where it's drawn); head parts are never culled.
        const std::vector<MeshVertex>& rest = posedOnce || part.bindVertices.empty() ? part.vertices : part.bindVertices;
        if (rest.empty() || part.hidden || part.faceGenPart) {
            continue;
        }
        float top = std::numeric_limits<float>::lowest();
        for (const MeshVertex& vertex : rest) {
            top = std::max(top, vertex.position[2]);
        }
        if (top + loadCenterZ < z) {
            part.hidden = true;
            ++changed;
        }
    }
    if (changed) {
        mesh->mustUpdate = true;
    }
    return changed;
}

bool Mesh::SetUpdateInterval(std::uint32_t milliseconds)
{
    if (!mesh) {
        return false;
    }
    updateIntervalMs = milliseconds;
    return true;
}

bool Mesh::SetLivePoseSource(RE::Actor* actor, const char* anchorBone)
{
    if (!mesh) {
        return false;
    }
    if (!actor) {
        livePoseActor.reset();
        livePoseAnchor.clear();
        mesh->mustUpdate = true;
        return true;
    }
    livePoseActor = actor->GetHandle();
    livePoseAnchor = anchorBone ? anchorBone : "";
    mesh->alwaysUpdate = true;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetSkeletonSource(RE::Actor* actor)
{
    if (!mesh) {
        return false;
    }
    skeletonActor = actor ? actor->GetHandle() : RE::ActorHandle();
    frozenPoseValid = false;
    splitReference.clear();
    mesh->mustUpdate = true;
    return true;
}

namespace
{
    void MatrixToQuaternion(const RE::NiMatrix3& m, float* quaternion);  // defined below
}

void Mesh::RetargetToSkeletonActor(std::vector<std::string>& names, std::vector<std::int16_t>& parents,
                                   std::vector<MeshRenderingFrameworkAPI::BoneTransform>& pose)
{
    RE::NiPointer<RE::Actor> actor = skeletonActor.get();
    RE::NiAVObject* root = actor ? actor->Get3D(false) : nullptr;
    RE::NiAVObject* skeletonRoot = root ? root->GetObjectByName("NPC Root [Root]") : nullptr;
    if (!skeletonRoot || !skeletonRoot->AsNode()) {
        return;
    }
    std::unordered_map<std::string, std::int16_t> indexByName;
    for (std::size_t index = 0; index < names.size(); ++index) {
        indexByName.emplace(names[index], static_cast<std::int16_t>(index));
    }
    // Depth-first over the actor's skeleton (parents before children).
    constexpr std::size_t maxBones = 1024;
    std::vector<RE::NiAVObject*> stack{skeletonRoot};
    std::size_t visited = 0;
    while (!stack.empty() && visited++ < maxBones) {
        RE::NiAVObject* object = stack.back();
        stack.pop_back();
        RE::NiNode* node = object ? object->AsNode() : nullptr;
        if (!node) {
            continue;
        }
        for (RE::NiPointer<RE::NiAVObject>& child : node->GetChildren()) {
            if (child && child->AsNode()) {
                stack.push_back(child.get());
            }
        }
        if (node == skeletonRoot) {
            continue;
        }
        const std::string name = node->name.c_str();
        const auto existing = indexByName.find(name);
        if (existing != indexByName.end()) {
            // The clip's rotation, the actor's bone offset and scale: the
            // proportions every worn mesh was built for.
            MeshRenderingFrameworkAPI::BoneTransform& transform = pose[existing->second];
            transform.translation[0] = node->local.translate.x;
            transform.translation[1] = node->local.translate.y;
            transform.translation[2] = node->local.translate.z;
            transform.scale[0] = node->local.scale;
            transform.scale[1] = node->local.scale;
            transform.scale[2] = node->local.scale;
            continue;
        }
        // A bone only the actor's skeleton has (breasts, pecs, physics):
        // attach it under its parent with the actor's local transform.
        RE::NiNode* parentNode = node->parent;
        const auto parent = parentNode ? indexByName.find(parentNode->name.c_str()) : indexByName.end();
        if (parent == indexByName.end() || names.size() >= 0x7FFF) {
            continue;
        }
        MeshRenderingFrameworkAPI::BoneTransform transform;
        transform.translation[0] = node->local.translate.x;
        transform.translation[1] = node->local.translate.y;
        transform.translation[2] = node->local.translate.z;
        MatrixToQuaternion(node->local.rotate, transform.rotation);
        transform.scale[0] = node->local.scale;
        transform.scale[1] = node->local.scale;
        transform.scale[2] = node->local.scale;
        const std::int16_t index = static_cast<std::int16_t>(names.size());
        names.push_back(name);
        parents.push_back(parent->second);
        pose.push_back(transform);
        indexByName.emplace(name, index);
    }
}

bool Mesh::SetLivePoseSubtree(const char* subtreeRootBone)
{
    if (!mesh) {
        return false;
    }
    livePoseSubtreeRoot = subtreeRootBone ? subtreeRootBone : "";
    mesh->mustUpdate = true;
    return true;
}

std::uint32_t Mesh::SetEnvironmentMultiplierMatching(const char* keyword, float multiplier)
{
    if (!mesh || !keyword || !keyword[0] || !std::isfinite(multiplier) || multiplier < 0.0f) {
        return 0;
    }
    const std::string needle = Lowercase(keyword);
    std::uint32_t changed = 0;
    for (MeshPart& part : parts) {
        if (Lowercase(part.shapeName).find(needle) == std::string::npos &&
            Lowercase(part.sourcePath).find(needle) == std::string::npos) {
            continue;
        }
        part.environmentMultiplier = multiplier;
        ++changed;
    }
    if (changed) {
        mesh->mustUpdate = true;
    }
    return changed;
}

bool Mesh::GetBoneRestPosition(const char* boneName, RE::NiPoint3* position) const
{
    if (!mesh || !boneName || !boneName[0] || !position) {
        return false;
    }
    // Bind frames are stored rotated by animationRotation and re-centred on
    // animationCenter (see Load); undo both to get skeleton space, the space
    // SetBoneLocalPose consumes.
    const RE::NiMatrix3 inverseRotation = animationRotation.Transpose();
    for (const MeshPart& part : parts) {
        for (std::size_t boneIndex = 0; boneIndex < part.skinBoneNames.size() && boneIndex < part.bindBoneFrames.size(); ++boneIndex) {
            if (part.skinBoneNames[boneIndex] == boneName) {
                *position = inverseRotation * (part.bindBoneFrames[boneIndex].origin + animationCenter);
                return true;
            }
        }
    }
    return false;
}

namespace
{
    // Rotation matrix (column-vector convention, as NiMatrix3 * NiPoint3 and
    // CreateBoneFrame use) to an (x, y, z, w) quaternion.
    void MatrixToQuaternion(const RE::NiMatrix3& m, float* quaternion)
    {
        const float trace = m.entry[0][0] + m.entry[1][1] + m.entry[2][2];
        float x, y, z, w;
        if (trace > 0.0f) {
            const float s = std::sqrt(trace + 1.0f) * 2.0f;
            w = 0.25f * s;
            x = (m.entry[2][1] - m.entry[1][2]) / s;
            y = (m.entry[0][2] - m.entry[2][0]) / s;
            z = (m.entry[1][0] - m.entry[0][1]) / s;
        } else if (m.entry[0][0] > m.entry[1][1] && m.entry[0][0] > m.entry[2][2]) {
            const float s = std::sqrt(1.0f + m.entry[0][0] - m.entry[1][1] - m.entry[2][2]) * 2.0f;
            w = (m.entry[2][1] - m.entry[1][2]) / s;
            x = 0.25f * s;
            y = (m.entry[0][1] + m.entry[1][0]) / s;
            z = (m.entry[0][2] + m.entry[2][0]) / s;
        } else if (m.entry[1][1] > m.entry[2][2]) {
            const float s = std::sqrt(1.0f + m.entry[1][1] - m.entry[0][0] - m.entry[2][2]) * 2.0f;
            w = (m.entry[0][2] - m.entry[2][0]) / s;
            x = (m.entry[0][1] + m.entry[1][0]) / s;
            y = 0.25f * s;
            z = (m.entry[1][2] + m.entry[2][1]) / s;
        } else {
            const float s = std::sqrt(1.0f + m.entry[2][2] - m.entry[0][0] - m.entry[1][1]) * 2.0f;
            w = (m.entry[1][0] - m.entry[0][1]) / s;
            x = (m.entry[0][2] + m.entry[2][0]) / s;
            y = (m.entry[1][2] + m.entry[2][1]) / s;
            z = 0.25f * s;
        }
        quaternion[0] = x;
        quaternion[1] = y;
        quaternion[2] = z;
        quaternion[3] = w;
    }
}

std::size_t Mesh::AppendLiveFaceBones(std::vector<std::string>& names, std::vector<std::int16_t>& parents,
                                      std::vector<MeshRenderingFrameworkAPI::BoneTransform>& transforms)
{
    RE::NiPointer<RE::Actor> actor = faceMorphActor.get();
    RE::NiAVObject* root = actor ? actor->Get3D(false) : nullptr;
    if (!root || names.size() != parents.size() || names.size() != transforms.size()) {
        return 0;
    }
    std::unordered_map<std::string, std::int16_t> indexByName;
    for (std::size_t index = 0; index < names.size(); ++index) {
        indexByName.emplace(names[index], static_cast<std::int16_t>(index));
    }
    std::unordered_set<std::string> missing;
    for (const MeshPart& part : parts) {
        if (!part.faceGenPart || part.hidden) {
            continue;
        }
        for (const std::string& bone : part.skinBoneNames) {
            if (!indexByName.contains(bone)) {
                missing.insert(bone);
            }
        }
    }
    if (missing.empty()) {
        return 0;
    }
    // Each missing bone and its live ancestors up to one the pose has.
    std::unordered_map<RE::NiNode*, int> include;  // node -> depth below that posed ancestor
    for (const std::string& bone : missing) {
        RE::NiAVObject* object = root->GetObjectByName(bone.c_str());
        std::vector<RE::NiNode*> chain;
        for (RE::NiNode* node = object ? object->AsNode() : nullptr; node; node = node->parent) {
            if (indexByName.contains(node->name.c_str())) {
                for (std::size_t step = 0; step < chain.size(); ++step) {
                    include.emplace(chain[step], static_cast<int>(chain.size() - step));
                }
                break;
            }
            chain.push_back(node);
        }
    }
    std::vector<std::pair<int, RE::NiNode*>> ordered;
    ordered.reserve(include.size());
    for (const auto& [node, depth] : include) {
        ordered.emplace_back(depth, node);
    }
    std::ranges::sort(ordered, [](const auto& a, const auto& b) { return a.first < b.first; });
    std::size_t appended = 0;
    for (const auto& [depth, node] : ordered) {
        const auto parent = node->parent ? indexByName.find(node->parent->name.c_str()) : indexByName.end();
        if (parent == indexByName.end() || indexByName.contains(node->name.c_str())) {
            continue;
        }
        MeshRenderingFrameworkAPI::BoneTransform transform;
        transform.translation[0] = node->local.translate.x;
        transform.translation[1] = node->local.translate.y;
        transform.translation[2] = node->local.translate.z;
        MatrixToQuaternion(node->local.rotate, transform.rotation);
        transform.scale[0] = node->local.scale;
        transform.scale[1] = node->local.scale;
        transform.scale[2] = node->local.scale;
        indexByName.emplace(node->name.c_str(), static_cast<std::int16_t>(names.size()));
        names.emplace_back(node->name.c_str());
        parents.push_back(parent->second);
        transforms.push_back(transform);
        ++appended;
    }
    if (appended && !faceBonesLogged) {
        faceBonesLogged = true;
        std::string list;
        for (std::size_t index = names.size() - appended; index < names.size(); ++index) {
            list += (list.empty() ? "" : ", ") + names[index];
        }
        logger::info("Live face bones (not in the pose, copied from the live skeleton): {}", list);
    }
    return appended;
}

bool Mesh::UpdateLivePoseSubtree(RE::Actor* actor)
{
    // Body from the HKX clip, the subtree (e.g. neck, head, hair physics)
    // from the live skeleton: sample the clip, overwrite matching bones' local
    // transforms with the live ones, and append live-only bones under their
    // live parents.
    std::vector<MeshRenderingFrameworkAPI::BoneTransform> transforms;
    if (!animation || !animation->Sample(transforms) || transforms.empty()) {
        return false;
    }
    const std::vector<const char*>& clipNames = animation->GetBoneNames();
    const std::vector<std::int16_t>& clipParents = animation->GetParentIndices();
    if (clipNames.size() != transforms.size() || clipParents.size() != transforms.size()) {
        return false;
    }

    std::vector<std::string> names;
    names.reserve(transforms.size() + 64);
    std::vector<std::int16_t> parents(clipParents.begin(), clipParents.end());
    std::unordered_map<std::string, std::int16_t> indexByName;
    for (std::size_t index = 0; index < clipNames.size(); ++index) {
        names.emplace_back(clipNames[index] ? clipNames[index] : "");
        indexByName.emplace(names.back(), static_cast<std::int16_t>(index));
    }

    RE::NiAVObject* actorRoot = actor->Get3D(false);
    RE::NiAVObject* subtreeRoot = actorRoot ? actorRoot->GetObjectByName(livePoseSubtreeRoot.c_str()) : nullptr;
    if (!subtreeRoot || !subtreeRoot->AsNode() || !indexByName.contains(livePoseSubtreeRoot)) {
        return false;
    }

    constexpr std::size_t maxBones = 1024;
    std::vector<RE::NiAVObject*> stack{subtreeRoot};
    while (!stack.empty() && names.size() < maxBones) {
        RE::NiAVObject* object = stack.back();
        stack.pop_back();
        RE::NiNode* node = object ? object->AsNode() : nullptr;
        if (!node) {
            continue;
        }
        const std::string name = node->name.c_str();
        MeshRenderingFrameworkAPI::BoneTransform transform;
        transform.translation[0] = node->local.translate.x;
        transform.translation[1] = node->local.translate.y;
        transform.translation[2] = node->local.translate.z;
        MatrixToQuaternion(node->local.rotate, transform.rotation);
        transform.scale[0] = node->local.scale;
        transform.scale[1] = node->local.scale;
        transform.scale[2] = node->local.scale;

        const auto existing = indexByName.find(name);
        if (existing != indexByName.end()) {
            transforms[existing->second] = transform;
        } else {
            // Live-only bone (e.g. a physics bone): attach under its live parent,
            // which DFS order guarantees is already in the list.
            RE::NiNode* parentNode = node->parent;
            const auto parent = parentNode ? indexByName.find(parentNode->name.c_str()) : indexByName.end();
            if (parent == indexByName.end()) {
                continue;
            }
            const std::int16_t index = static_cast<std::int16_t>(names.size());
            names.push_back(name);
            parents.push_back(parent->second);
            transforms.push_back(transform);
            indexByName.emplace(name, index);
        }
        for (RE::NiPointer<RE::NiAVObject>& child : node->GetChildren()) {
            if (child && child->AsNode()) {
                stack.push_back(child.get());
            }
        }
    }

    AppendLiveFaceBones(names, parents, transforms);
    std::vector<const char*> namePointers(names.size());
    for (std::size_t index = 0; index < names.size(); ++index) {
        namePointers[index] = names[index].c_str();
    }
    return SetBoneLocalPose(namePointers.data(), parents.data(), transforms.data(), static_cast<std::uint32_t>(names.size()));
}

bool Mesh::UpdateLivePose()
{
    RE::NiPointer<RE::Actor> actor = livePoseActor.get();
    if (!actor) {
        return false;
    }
    if (!livePoseSubtreeRoot.empty()) {
        return UpdateLivePoseSubtree(actor.get());
    }
    RE::NiAVObject* actorRoot = actor->Get3D(false);
    RE::NiAVObject* skeletonRoot = actorRoot ? actorRoot->GetObjectByName("NPC Root [Root]") : nullptr;
    if (!skeletonRoot && actorRoot) {
        // Some creature skeletons name their root differently ("Canine_Root",
        // "HorseRoot", ...): take the first node whose name contains "root".
        std::vector<RE::NiAVObject*> queue{actorRoot};
        for (std::size_t next = 0; next < queue.size() && next < 256 && !skeletonRoot; ++next) {
            RE::NiNode* node = queue[next]->AsNode();
            if (!node) {
                continue;
            }
            for (RE::NiPointer<RE::NiAVObject>& child : node->GetChildren()) {
                if (!child || !child->AsNode()) {
                    continue;
                }
                std::string lower = child->name.c_str();
                std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (lower.find("root") != std::string::npos) {
                    skeletonRoot = child.get();
                    break;
                }
                queue.push_back(child.get());
            }
        }
    }
    if (!skeletonRoot || !skeletonRoot->AsNode()) {
        return false;
    }

    // Depth-first over the live skeleton (parents before children), taking
    // each node's local transform. The skeleton root becomes the identity so
    // the pose is in skeleton space, like an HKX sample.
    constexpr std::size_t maxBones = 1024;
    std::vector<RE::NiAVObject*> nodes;
    std::vector<std::int16_t> parents;
    std::vector<std::pair<RE::NiAVObject*, std::int16_t>> stack;
    stack.emplace_back(skeletonRoot, static_cast<std::int16_t>(-1));
    while (!stack.empty() && nodes.size() < maxBones) {
        const std::pair<RE::NiAVObject*, std::int16_t> item = stack.back();
        stack.pop_back();
        RE::NiNode* node = item.first ? item.first->AsNode() : nullptr;
        if (!node) {
            continue;
        }
        const std::int16_t index = static_cast<std::int16_t>(nodes.size());
        nodes.push_back(node);
        parents.push_back(item.second);
        for (RE::NiPointer<RE::NiAVObject>& child : node->GetChildren()) {
            if (child && child->AsNode()) {
                stack.emplace_back(child.get(), index);
            }
        }
    }

    const std::size_t count = nodes.size();
    std::vector<std::string> names(count);
    std::vector<const char*> namePointers(count);
    std::vector<MeshRenderingFrameworkAPI::BoneTransform> transforms(count);
    std::vector<RE::NiTransform> globals(count);
    std::int16_t anchorIndex = -1;
    for (std::size_t index = 0; index < count; ++index) {
        RE::NiAVObject* node = nodes[index];
        names[index] = node->name.c_str();
        namePointers[index] = names[index].c_str();

        RE::NiTransform local = node->local;
        if (index == 0) {
            local = RE::NiTransform();
        }
        MeshRenderingFrameworkAPI::BoneTransform& transform = transforms[index];
        transform.translation[0] = local.translate.x;
        transform.translation[1] = local.translate.y;
        transform.translation[2] = local.translate.z;
        MatrixToQuaternion(local.rotate, transform.rotation);
        transform.scale[0] = local.scale;
        transform.scale[1] = local.scale;
        transform.scale[2] = local.scale;

        if (parents[index] >= 0) {
            const RE::NiTransform& parent = globals[parents[index]];
            RE::NiTransform global;
            global.rotate = parent.rotate * local.rotate;
            global.scale = parent.scale * local.scale;
            global.translate = parent.rotate * (local.translate * parent.scale) + parent.translate;
            globals[index] = global;
        } else {
            globals[index] = local;
        }
        if (!livePoseAnchor.empty() && anchorIndex < 0 && names[index] == livePoseAnchor) {
            anchorIndex = static_cast<std::int16_t>(index);
        }
    }

    // Pin the anchor bone's position to its rest position by shifting the
    // whole pose, so rotations (head turns, nods, gestures) come through but
    // the subject stays where the caller framed it even when sitting or
    // crouching.
    RE::NiPoint3 restAnchor;
    if (anchorIndex >= 0 && GetBoneRestPosition(livePoseAnchor.c_str(), &restAnchor)) {
        const RE::NiPoint3 offset = restAnchor - globals[anchorIndex].translate;
        transforms[0].translation[0] += offset.x;
        transforms[0].translation[1] += offset.y;
        transforms[0].translation[2] += offset.z;
    }

    SmoothLivePose(names, transforms);
    return SetBoneLocalPose(namePointers.data(), parents.data(), transforms.data(), static_cast<std::uint32_t>(count));
}

void Mesh::SmoothLivePose(const std::vector<std::string>& names, std::vector<MeshRenderingFrameworkAPI::BoneTransform>& transforms)
{
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const float seconds = std::chrono::duration<float>(now - smoothedPoseTime).count();
    smoothedPoseTime = now;
    // A new skeleton, or a long gap (paused, rebuilt): start from this pose.
    if (smoothedPoseNames != names || smoothedPose.size() != transforms.size() || seconds > 0.5f || seconds <= 0.0f) {
        smoothedPoseNames = names;
        smoothedPose = transforms;
        return;
    }
    // Ease with a ~50 ms time constant: a frame-rate-independent low-pass that
    // still follows real movement (turns, gestures) closely.
    constexpr float TimeConstant = 0.05f;
    const float keep = std::exp(-seconds / TimeConstant);
    const float take = 1.0f - keep;
    for (std::size_t index = 0; index < transforms.size(); ++index) {
        MeshRenderingFrameworkAPI::BoneTransform& target = transforms[index];
        MeshRenderingFrameworkAPI::BoneTransform& previous = smoothedPose[index];
        for (int axis = 0; axis < 3; ++axis) {
            target.translation[axis] = previous.translation[axis] * keep + target.translation[axis] * take;
            target.scale[axis] = previous.scale[axis] * keep + target.scale[axis] * take;
        }
        // Normalised lerp on the shorter arc.
        float dot = 0.0f;
        for (int i = 0; i < 4; ++i) {
            dot += previous.rotation[i] * target.rotation[i];
        }
        const float sign = dot < 0.0f ? -1.0f : 1.0f;
        float length = 0.0f;
        float blended[4];
        for (int i = 0; i < 4; ++i) {
            blended[i] = previous.rotation[i] * keep * sign + target.rotation[i] * take;
            length += blended[i] * blended[i];
        }
        if (length > 1e-12f) {
            length = std::sqrt(length);
            for (int i = 0; i < 4; ++i) {
                target.rotation[i] = blended[i] / length;
            }
        }
        previous = target;
    }
}

bool Mesh::SetAmbientColor(float red, float green, float blue)
{
    if (!mesh || !std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue) ||
        red < 0.0f || green < 0.0f || blue < 0.0f) {
        return false;
    }
    ambientColor[0] = red;
    ambientColor[1] = green;
    ambientColor[2] = blue;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetColorGrading(float saturation, float contrast)
{
    if (!mesh || !std::isfinite(saturation) || !std::isfinite(contrast) || saturation < 0.0f || contrast <= 0.0f) {
        return false;
    }
    gradingSaturation = saturation;
    gradingContrast = contrast;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetHairTint(float red, float green, float blue)
{
    if (!mesh || !std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue) ||
        red < 0.0f || green < 0.0f || blue < 0.0f) {
        return false;
    }
    hairTint[0] = red;
    hairTint[1] = green;
    hairTint[2] = blue;
    hairTintOverride = true;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::ClearHairTint()
{
    if (!mesh) {
        return false;
    }
    hairTintOverride = false;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::IsFaceTintTarget(const MeshPart& part)
{
    // The face head part uses the FaceGen (face-tinted) lighting shader. Body
    // skin is skin-tinted and hair has its own shader; neither takes the mask.
    return part.faceOrSkin && !part.skinTinted && !part.hairMaterial;
}

bool Mesh::SetFaceTintPixels(
    DXGI_FORMAT format,
    std::uint32_t width,
    std::uint32_t height,
    const void* pixels,
    std::uint32_t rowPitch,
    std::uint32_t rowCount)
{
    if (!mesh || !pixels || format == DXGI_FORMAT_UNKNOWN || width == 0 || height == 0 ||
        rowPitch == 0 || rowCount == 0 || rowCount > height) {
        return false;
    }
    const std::size_t byteCount = static_cast<std::size_t>(rowPitch) * rowCount;
    const std::uint8_t* source = static_cast<const std::uint8_t*>(pixels);
    faceTintPixels.assign(source, source + byteCount);
    faceTintFormat = format;
    faceTintWidth = width;
    faceTintHeight = height;
    faceTintRowPitch = rowPitch;
    // Recreated from the new pixels by the next InitializeGpuResources call.
    ReleaseResource(faceTintView);
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::ClearFaceTint()
{
    if (!mesh) {
        return false;
    }
    faceTintPixels.clear();
    faceTintFormat = DXGI_FORMAT_UNKNOWN;
    ReleaseResource(faceTintView);
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetShapeTexturePaths(
    const char* nifPath,
    const char* shapeName,
    const char* const* texturePaths,
    std::uint32_t texturePathCount)
{
    if (!mesh || !nifPath || !nifPath[0] || !texturePaths) {
        return false;
    }

    // Bethesda texture-set slots 0-7 match MeshTextureSlot 0-7, except that
    // slot 7 is the specular map for model-space-normal materials (as in Load).
    const std::string targetPath = Lowercase(NormalizeNifPath(nifPath));
    const std::string targetShape = shapeName && shapeName[0] ? Lowercase(shapeName) : std::string();
    const std::uint32_t slotCount = std::min<std::uint32_t>(texturePathCount, 8);
    bool updated = false;
    for (MeshPart& part : parts) {
        if (Lowercase(part.sourcePath) != targetPath ||
            (!targetShape.empty() && Lowercase(part.shapeName) != targetShape)) {
            continue;
        }
        for (std::uint32_t sourceIndex = 0; sourceIndex < slotCount; ++sourceIndex) {
            const char* texturePath = texturePaths[sourceIndex];
            if (!texturePath || !texturePath[0]) {
                continue;  // empty keeps the NIF's own texture
            }
            if (part.truePbr && sourceIndex != 0 && sourceIndex != 1 && !(sourceIndex == 2 && part.emissiveEnabled)) {
                continue;  // a PBR map (see truePbr)
            }
            MeshTextureSlot destinationSlot = static_cast<MeshTextureSlot>(sourceIndex);
            if (sourceIndex == 7 && part.modelSpaceNormals) {
                destinationSlot = MeshTextureSlot::Specular;
            }
            const std::size_t destinationIndex = TextureSlotIndex(destinationSlot);
            if (part.texturePaths[destinationIndex] == texturePath) {
                continue;
            }
            part.texturePaths[destinationIndex] = texturePath;
            ReleaseResource(part.textureViews[destinationIndex]);
            part.textureLoadAttempted[destinationIndex] = false;
            updated = true;
        }
    }
    if (updated) {
        mesh->mustUpdate = true;
    }
    return updated;
}

namespace
{
    // "Data\Textures\A\b.dds", "textures/a/b.dds|1F1F1F|ovr|c" -> "a\b.dds".
    std::string TextureKey(std::string path)
    {
        if (const std::size_t bar = path.find('|'); bar != std::string::npos) {
            path.resize(bar);
        }
        std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) {
            return c == '/' ? '\\' : static_cast<char>(std::tolower(c));
        });
        if (const std::size_t at = path.find("textures\\"); at != std::string::npos) {
            path = path.substr(at + 9);
        }
        while (!path.empty() && path.front() == '\\') {
            path.erase(path.begin());
        }
        return path;
    }
}

bool Mesh::SetShapeAliasByVertexCount(const char* nifPath, std::uint32_t vertexCount, const char* alias)
{
    if (!mesh || !nifPath || !nifPath[0] || !alias || !alias[0] || vertexCount == 0) {
        return false;
    }
    // The one shape of this NIF with that many vertices takes the live name,
    // so per-shape calls made with the live name reach it.
    const std::string targetPath = Lowercase(NormalizeNifPath(nifPath));
    MeshPart* match = nullptr;
    for (MeshPart& part : parts) {
        if (Lowercase(part.sourcePath) != targetPath || part.vertices.size() != vertexCount) {
            continue;
        }
        if (match) {
            return false;  // ambiguous
        }
        match = &part;
    }
    if (!match) {
        return false;
    }
    match->shapeName = alias;
    return true;
}

std::vector<std::string> Mesh::ShapesUsingTexture(const char* nifPath, const char* texturePath) const
{
    std::vector<std::string> names;
    if (!mesh || !nifPath || !nifPath[0] || !texturePath || !texturePath[0]) {
        return names;
    }
    const std::string targetPath = Lowercase(NormalizeNifPath(nifPath));
    const std::string key = TextureKey(texturePath);
    for (const MeshPart& part : parts) {
        if (Lowercase(part.sourcePath) != targetPath) {
            continue;
        }
        for (const std::string& used : part.texturePaths) {
            if (!used.empty() && TextureKey(used) == key) {
                names.push_back(part.shapeName);
                break;
            }
        }
    }
    return names;
}

std::uint32_t Mesh::SetShapeDye(const char* nifPath, const char* shapeName, int mode, float red, float green, float blue)
{
    if (!mesh || !std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue)) {
        return 0;
    }
    // Mode 0 clears; an empty path matches every shape.
    const std::string targetPath = nifPath && nifPath[0] ? Lowercase(NormalizeNifPath(nifPath)) : std::string();
    const std::string targetShape = shapeName && shapeName[0] ? Lowercase(shapeName) : std::string();
    std::uint32_t changed = 0;
    for (MeshPart& part : parts) {
        if ((!targetPath.empty() && Lowercase(part.sourcePath) != targetPath) ||
            (!targetShape.empty() && Lowercase(part.shapeName) != targetShape)) {
            continue;
        }
        part.dyeMode = std::clamp(mode, 0, 2);
        part.dyeColor[0] = std::max(red, 0.0f);
        part.dyeColor[1] = std::max(green, 0.0f);
        part.dyeColor[2] = std::max(blue, 0.0f);
        ++changed;
    }
    if (changed) {
        mesh->mustUpdate = true;
    }
    return changed;
}

std::uint32_t Mesh::SetShapeOverlay(const char* nifPath, const char* shapeName, std::uint32_t vertexCount, std::uint32_t layer,
                                    const char* diffusePath, std::uint32_t flags, float red, float green, float blue, float alpha)
{
    if (!mesh || !std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue) || !std::isfinite(alpha)) {
        return 0;
    }
    // Empty path / shape / 0 vertices match anything; an empty texture removes the layer.
    const std::string targetPath = nifPath && nifPath[0] ? Lowercase(NormalizeNifPath(nifPath)) : std::string();
    const std::string targetShape = shapeName && shapeName[0] ? Lowercase(shapeName) : std::string();
    const bool remove = !diffusePath || !diffusePath[0];
    std::uint32_t changed = 0;
    for (MeshPart& part : parts) {
        if ((!targetPath.empty() && Lowercase(part.sourcePath) != targetPath) ||
            (!targetShape.empty() && Lowercase(part.shapeName) != targetShape) ||
            (vertexCount != 0 && part.vertices.size() != vertexCount) ||
            ((flags & MeshOverlayFlagFaceOnly) != 0 && !part.faceGenPart)) {
            continue;
        }
        auto existing = std::find_if(part.overlays.begin(), part.overlays.end(),
                                     [layer](const MeshOverlay& overlay) { return overlay.layer == layer; });
        if (remove) {
            if (existing != part.overlays.end()) {
                ReleaseResource(existing->view);
                part.overlays.erase(existing);
                ++changed;
            }
            continue;
        }
        if (existing == part.overlays.end()) {
            MeshOverlay added;
            added.layer = layer;
            existing = part.overlays.insert(
                std::upper_bound(part.overlays.begin(), part.overlays.end(), layer,
                                 [](std::uint32_t value, const MeshOverlay& overlay) { return value < overlay.layer; }),
                std::move(added));
        }
        if (existing->diffusePath != diffusePath) {
            existing->diffusePath = diffusePath;
            ReleaseResource(existing->view);
            existing->loadAttempted = false;
        }
        existing->flags = flags;
        existing->tint[0] = std::max(red, 0.0f);
        existing->tint[1] = std::max(green, 0.0f);
        existing->tint[2] = std::max(blue, 0.0f);
        existing->alpha = std::clamp(alpha, 0.0f, 1.0f);
        ++changed;
    }
    if (changed) {
        mesh->mustUpdate = true;
    }
    return changed;
}

std::uint32_t Mesh::SetShapeMaterial(const char* nifPath, const char* shapeName, float specularRed, float specularGreen,
                                     float specularBlue, float specularStrength, float glossiness, float environmentScale,
                                     std::uint32_t flags)
{
    if (!mesh || !nifPath || !nifPath[0]) {
        return 0;
    }
    for (float value : {specularRed, specularGreen, specularBlue, specularStrength, glossiness, environmentScale}) {
        if (!std::isfinite(value)) {
            return 0;
        }
    }
    const std::string targetPath = Lowercase(NormalizeNifPath(nifPath));
    const std::string targetShape = shapeName && shapeName[0] ? Lowercase(shapeName) : std::string();
    std::uint32_t changed = 0;
    for (MeshPart& part : parts) {
        if (Lowercase(part.sourcePath) != targetPath ||
            (!targetShape.empty() && Lowercase(part.shapeName) != targetShape)) {
            continue;
        }
        part.specularColor[0] = std::max(specularRed, 0.0f);
        part.specularColor[1] = std::max(specularGreen, 0.0f);
        part.specularColor[2] = std::max(specularBlue, 0.0f);
        part.specularStrength = std::max(specularStrength, 0.0f);
        part.glossiness = std::clamp(glossiness, 1.0f, 128.0f);
        part.environmentScale = std::max(environmentScale, 0.0f);
        part.specularEnabled = (flags & 1u) != 0;
        part.environmentEnabled = (flags & 2u) != 0 && !part.truePbr;
        ++changed;
    }
    if (changed) {
        mesh->mustUpdate = true;
    }
    return changed;
}

std::uint32_t Mesh::SetShapeOpacity(const char* nifPath, const char* shapeName, float opacity)
{
    if (!mesh || !std::isfinite(opacity)) {
        return 0;
    }
    const std::string targetPath = nifPath && nifPath[0] ? Lowercase(NormalizeNifPath(nifPath)) : std::string();
    const std::string targetShape = shapeName && shapeName[0] ? Lowercase(shapeName) : std::string();
    const float value = std::clamp(opacity, 0.0f, 1.0f);
    std::uint32_t matched = 0;
    for (MeshPart& part : parts) {
        if ((!targetPath.empty() && Lowercase(part.sourcePath) != targetPath) ||
            (!targetShape.empty() && Lowercase(part.shapeName) != targetShape)) {
            continue;
        }
        part.opacity = value;
        ++matched;
    }
    if (matched) {
        mesh->mustUpdate = true;
    }
    return matched;
}

std::uint32_t Mesh::ClearShapeOverlays()
{
    std::uint32_t changed = 0;
    for (MeshPart& part : parts) {
        for (MeshOverlay& overlay : part.overlays) {
            ReleaseResource(overlay.view);
            ++changed;
        }
        part.overlays.clear();
    }
    if (changed && mesh) {
        mesh->mustUpdate = true;
    }
    return changed;
}

std::uint32_t Mesh::SetShapeHairTint(const char* nifPath, const char* shapeName, float red, float green, float blue)
{
    if (!mesh || !std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue)) {
        return 0;
    }
    // A negative red clears the shape's own colour; an empty path matches every shape.
    const bool clear = red < 0.0f;
    const std::string targetPath = nifPath && nifPath[0] ? Lowercase(NormalizeNifPath(nifPath)) : std::string();
    const std::string targetShape = shapeName && shapeName[0] ? Lowercase(shapeName) : std::string();
    std::uint32_t changed = 0;
    for (MeshPart& part : parts) {
        if ((!targetPath.empty() && Lowercase(part.sourcePath) != targetPath) ||
            (!targetShape.empty() && Lowercase(part.shapeName) != targetShape)) {
            continue;
        }
        part.ownHairTint = !clear;
        if (!clear) {
            part.ownHairTintColor[0] = std::max(red, 0.0f);
            part.ownHairTintColor[1] = std::max(green, 0.0f);
            part.ownHairTintColor[2] = std::max(blue, 0.0f);
        }
        ++changed;
    }
    if (changed) {
        mesh->mustUpdate = true;
    }
    return changed;
}

std::uint32_t Mesh::SetShapeVisible(const char* nifPath, const char* shapeName, bool visible)
{
    if (!mesh || !nifPath || !nifPath[0]) {
        return 0;
    }
    const std::string targetPath = Lowercase(NormalizeNifPath(nifPath));
    const std::string targetShape = shapeName && shapeName[0] ? Lowercase(shapeName) : std::string();
    std::uint32_t changed = 0;
    for (MeshPart& part : parts) {
        if (Lowercase(part.sourcePath) != targetPath ||
            (!targetShape.empty() && Lowercase(part.shapeName) != targetShape)) {
            continue;
        }
        if (part.hidden == !visible) {
            continue;
        }
        part.hidden = !visible;
        ++changed;
    }
    if (changed) {
        mesh->mustUpdate = true;
    }
    return changed;
}

std::uint32_t Mesh::SetShapeTexturePixels(
    const char* nifPath,
    const char* shapeName,
    std::uint32_t textureSetSlot,
    DXGI_FORMAT format,
    std::uint32_t width,
    std::uint32_t height,
    const void* pixels,
    std::uint32_t rowPitch,
    std::uint32_t rowCount)
{
    if (!mesh || !nifPath || !nifPath[0] || !pixels || textureSetSlot >= 8 || format == DXGI_FORMAT_UNKNOWN ||
        width == 0 || height == 0 || rowPitch == 0 || rowCount == 0 || rowCount > height) {
        return 0;
    }
    const std::string targetPath = Lowercase(NormalizeNifPath(nifPath));
    const std::string targetShape = shapeName && shapeName[0] ? Lowercase(shapeName) : std::string();
    const std::uint8_t* source = static_cast<const std::uint8_t*>(pixels);
    const std::size_t byteCount = static_cast<std::size_t>(rowPitch) * rowCount;
    std::uint32_t changed = 0;
    for (MeshPart& part : parts) {
        if (Lowercase(part.sourcePath) != targetPath ||
            (!targetShape.empty() && Lowercase(part.shapeName) != targetShape)) {
            continue;
        }
        if (part.truePbr && textureSetSlot != 0 && textureSetSlot != 1 && !(textureSetSlot == 2 && part.emissiveEnabled)) {
            continue;  // a PBR map (see truePbr)
        }
        MeshTextureSlot destinationSlot = static_cast<MeshTextureSlot>(textureSetSlot);
        if (textureSetSlot == 7 && part.modelSpaceNormals) {
            destinationSlot = MeshTextureSlot::Specular;
        }
        const std::size_t slot = TextureSlotIndex(destinationSlot);
        MeshPixelOverride* target = nullptr;
        for (MeshPixelOverride& existing : part.pixelOverrides) {
            if (existing.slot == slot) {
                target = &existing;
                break;
            }
        }
        if (!target) {
            part.pixelOverrides.emplace_back();
            target = &part.pixelOverrides.back();
            target->slot = slot;
        }
        ReleaseResource(target->view);
        target->format = format;
        target->width = width;
        target->height = height;
        target->rowPitch = rowPitch;
        target->pixels.assign(source, source + byteCount);
        ++changed;
    }
    if (changed) {
        mesh->mustUpdate = true;
    }
    return changed;
}

std::uint32_t Mesh::SetShapesVisibleMatching(const char* keyword, bool visible)
{
    if (!mesh || !keyword || !keyword[0]) {
        return 0;
    }
    // Case-insensitive substring of the shape name or its source NIF path.
    const std::string needle = Lowercase(keyword);
    std::uint32_t changed = 0;
    for (MeshPart& part : parts) {
        if (Lowercase(part.shapeName).find(needle) == std::string::npos &&
            Lowercase(part.sourcePath).find(needle) == std::string::npos) {
            continue;
        }
        if (part.hidden == !visible) {
            continue;
        }
        part.hidden = !visible;
        ++changed;
    }
    if (changed) {
        mesh->mustUpdate = true;
    }
    return changed;
}

bool Mesh::GetFaceBounds(RE::NiPoint3* minimum, RE::NiPoint3* maximum) const
{
    if (!mesh || !minimum || !maximum) {
        return false;
    }

    // Use the rest pose (bind or pre-morph vertices) so the result does not
    // drift with animation, and translate back from the load-time centring to
    // the NIF's own space, matching IMesh::boundMin/boundMax.
    const RE::NiPoint3 loadCenter = (mesh->boundMin + mesh->boundMax) * 0.5f;
    bool found = false;
    RE::NiPoint3 low{};
    RE::NiPoint3 high{};
    for (const MeshPart& part : parts) {
        if (part.hidden || !IsFaceTintTarget(part)) {
            continue;
        }
        // Once posed, use where the face really is: some FaceGen heads' rest
        // pose sits far from the body's (female FaceGen on CBBE/UUNP bodies),
        // while skinning still puts them on the neck.
        const std::vector<MeshVertex>& restVertices = posedOnce && !part.vertices.empty() ? part.vertices : !part.bindVertices.empty()
            ? part.bindVertices
            : (!part.morphBaseVertices.empty() ? part.morphBaseVertices : part.vertices);
        for (const MeshVertex& vertex : restVertices) {
            const RE::NiPoint3 point{vertex.position[0], vertex.position[1], vertex.position[2]};
            if (!found) {
                low = point;
                high = point;
                found = true;
                continue;
            }
            low.x = std::min(low.x, point.x);
            low.y = std::min(low.y, point.y);
            low.z = std::min(low.z, point.z);
            high.x = std::max(high.x, point.x);
            high.y = std::max(high.y, point.y);
            high.z = std::max(high.z, point.z);
        }
    }
    if (!found) {
        // No FaceGen face (creatures, werewolves, vampire lords): use the
        // vertices mostly skinned to a head bone ("NPC Head [Head]",
        // "Canine_Head", "HorseHead", ...), as posed once posed.
        auto isHeadBone = [](const std::string& name) {
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return lower.find("head") != std::string::npos && lower.find("magic") == std::string::npos &&
                   lower.find("camera") == std::string::npos && lower.find("track") == std::string::npos &&
                   lower.find("fx") == std::string::npos && lower.find("look") == std::string::npos;
        };
        for (const MeshPart& part : parts) {
            if (part.hidden || part.skinWeights.empty()) {
                continue;
            }
            std::vector<bool> headBones(part.skinBoneNames.size());
            bool anyHeadBone = false;
            for (std::size_t bone = 0; bone < part.skinBoneNames.size(); ++bone) {
                headBones[bone] = isHeadBone(part.skinBoneNames[bone]);
                anyHeadBone = anyHeadBone || headBones[bone];
            }
            if (!anyHeadBone) {
                continue;
            }
            const std::vector<MeshVertex>& vertices = posedOnce && !part.vertices.empty() ? part.vertices
                : (!part.bindVertices.empty() ? part.bindVertices : part.vertices);
            std::vector<float> headWeight(vertices.size(), 0.0f);
            for (const MeshSkinWeight& skin : part.skinWeights) {
                if (skin.vertexIndex < headWeight.size() && skin.boneIndex < headBones.size() && headBones[skin.boneIndex]) {
                    headWeight[skin.vertexIndex] += skin.weight;
                }
            }
            for (std::size_t index = 0; index < vertices.size(); ++index) {
                if (headWeight[index] < 0.5f) {
                    continue;
                }
                const RE::NiPoint3 point{vertices[index].position[0], vertices[index].position[1], vertices[index].position[2]};
                if (!found) {
                    low = point;
                    high = point;
                    found = true;
                    continue;
                }
                low.x = std::min(low.x, point.x);
                low.y = std::min(low.y, point.y);
                low.z = std::min(low.z, point.z);
                high.x = std::max(high.x, point.x);
                high.y = std::max(high.y, point.y);
                high.z = std::max(high.z, point.z);
            }
        }
    }
    if (!found) {
        return false;
    }
    *minimum = low + loadCenter;
    *maximum = high + loadCenter;
    return true;
}

bool Mesh::SetLightDirection(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float x,
    float y,
    float z)
{
    const float directionLengthSquared = x * x + y * y + z * z;
    if (!mesh || !light || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
        !std::isfinite(directionLengthSquared) || directionLengthSquared <= 0.0f) {
        return false;
    }
    for (MeshLight& lightData : lights) {
        if (lightData.light == light) {
            lightData.direction = RE::NiPoint3{x, y, z};
            mesh->mustUpdate = true;
            return true;
        }
    }
    return false;
}

bool Mesh::GetLightDirection(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* x,
    float* y,
    float* z) const
{
    if (!mesh || !light || !x || !y || !z) {
        return false;
    }
    for (const MeshLight& lightData : lights) {
        if (lightData.light == light) {
            *x = lightData.direction.x;
            *y = lightData.direction.y;
            *z = lightData.direction.z;
            return true;
        }
    }
    return false;
}

bool Mesh::SetLightColor(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float red,
    float green,
    float blue)
{
    if (!mesh || !light || !std::isfinite(red) || !std::isfinite(green) ||
        !std::isfinite(blue) || red < 0.0f || green < 0.0f || blue < 0.0f) {
        return false;
    }
    for (MeshLight& lightData : lights) {
        if (lightData.light == light) {
            lightData.color = RE::NiPoint3{red, green, blue};
            mesh->mustUpdate = true;
            return true;
        }
    }
    return false;
}

bool Mesh::GetLightColor(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* red,
    float* green,
    float* blue) const
{
    if (!mesh || !light || !red || !green || !blue) {
        return false;
    }
    for (const MeshLight& lightData : lights) {
        if (lightData.light == light) {
            *red = lightData.color.x;
            *green = lightData.color.y;
            *blue = lightData.color.z;
            return true;
        }
    }
    return false;
}

bool Mesh::SetLightStrength(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float strength)
{
    if (!mesh || !light || !std::isfinite(strength) || strength < 0.0f) {
        return false;
    }
    for (MeshLight& lightData : lights) {
        if (lightData.light == light) {
            lightData.strength = strength;
            mesh->mustUpdate = true;
            return true;
        }
    }
    return false;
}

bool Mesh::GetLightStrength(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* strength) const
{
    if (!mesh || !light || !strength) {
        return false;
    }
    for (const MeshLight& lightData : lights) {
        if (lightData.light == light) {
            *strength = lightData.strength;
            return true;
        }
    }
    return false;
}

bool Mesh::IsValid() const
{
    return mesh && !parts.empty();
}

bool Mesh::SetBoneLocalPose(
    const char* const* boneNames,
    const std::int16_t* parentIndices,
    const MeshRenderingFrameworkAPI::BoneTransform* transforms,
    uint32_t transformCount)
{
    if (!mesh || !boneNames || !parentIndices || !transforms || transformCount == 0) {
        return false;
    }
    if (deferWork) {
        pendingPose.names.assign(boneNames, boneNames + transformCount);
        pendingPose.parents.assign(parentIndices, parentIndices + transformCount);
        pendingPose.transforms.assign(transforms, transforms + transformCount);
        pendingPose.dirtyOnly = reskinDirtyOnly;
        pendingPose.valid = true;
        return true;
    }
    if (boneNames != lastPoseNamePointers.data()) {
        lastPose.names.assign(boneNames, boneNames + transformCount);
        lastPose.parents.assign(parentIndices, parentIndices + transformCount);
        lastPose.transforms.assign(transforms, transforms + transformCount);
        lastPose.valid = true;
    }

    std::vector<MeshBoneFrame> globalFrames(transformCount);
    std::unordered_map<std::string, MeshBoneFrame> animatedBoneFrames;
    animatedBoneFrames.reserve(transformCount);
    for (std::uint32_t boneIndex = 0; boneIndex < transformCount; ++boneIndex) {
        MeshBoneFrame globalFrame = CreateBoneFrame(transforms[boneIndex]);
        const std::int16_t parentIndex = parentIndices[boneIndex];
        if (parentIndex >= 0 && static_cast<std::uint32_t>(parentIndex) < boneIndex) {
            globalFrame = ComposeBoneFrames(globalFrames[parentIndex], globalFrame);
        }
        globalFrames[boneIndex] = globalFrame;

        if (!boneNames[boneIndex] || !boneNames[boneIndex][0]) {
            continue;
        }
        MeshBoneFrame renderFrame = RotateBoneFrame(animationRotation, globalFrame);
        renderFrame.origin -= animationCenter;
        animatedBoneFrames.insert_or_assign(boneNames[boneIndex], renderFrame);
    }

    constexpr std::string_view headBoneName = "NPC Head [Head]";
    bool updated = false;
    if (partSkinDirty.size() != parts.size()) {
        partSkinDirty.assign(parts.size(), 1);
    }
    for (MeshPart& part : parts) {
        const std::size_t partIndex = static_cast<std::size_t>(&part - parts.data());
        if (part.hidden ||
            (reskinDirtyOnly && !partSkinDirty[partIndex]) ||
            part.bindVertices.size() != part.vertices.size() ||
            part.skinBoneNames.size() != part.bindBoneFrames.size() ||
            part.skinWeights.empty()) {
            continue;
        }
        const bool wasDirty = partSkinDirty[partIndex] != 0;
        partSkinDirty[partIndex] = 0;

        const MeshBoneFrame* fallbackBindFrame = nullptr;
        const MeshBoneFrame* fallbackAnimatedFrame = nullptr;
        const auto animatedHead = animatedBoneFrames.find(std::string(headBoneName));
        if (animatedHead != animatedBoneFrames.end()) {
            for (std::size_t boneIndex = 0; boneIndex < part.skinBoneNames.size(); ++boneIndex) {
                if (part.skinBoneNames[boneIndex] == headBoneName) {
                    fallbackBindFrame = &part.bindBoneFrames[boneIndex];
                    fallbackAnimatedFrame = &animatedHead->second;
                    break;
                }
            }
        }

        // Once per bone (not per weight): look up its target frame and fold
        // "inverse rest frame, then target frame" into one 3x3 + translation.
        // Same maths as TransformBetweenBoneFrames, without the per-weight
        // string lookup and matrix inversion.
        struct BoneSkin {
            RE::NiPoint3 columnX;
            RE::NiPoint3 columnY;
            RE::NiPoint3 columnZ;
            RE::NiPoint3 translation;
            bool identity = true;
        };
        std::vector<BoneSkin> boneSkins(part.skinBoneNames.size());
        std::vector<std::uint8_t> boneAnimated(boneSkins.size(), 0);
        std::vector<float> skinSignature;
        skinSignature.reserve(boneSkins.size() * 12);
        auto computeSkin = [&](BoneSkin& skin, const MeshBoneFrame* sourceFrame, const MeshBoneFrame* targetFrame) {
            if (sourceFrame && targetFrame) {
                const RE::NiPoint3 yz = CrossProduct(sourceFrame->axisY, sourceFrame->axisZ);
                const RE::NiPoint3 zx = CrossProduct(sourceFrame->axisZ, sourceFrame->axisX);
                const RE::NiPoint3 xy = CrossProduct(sourceFrame->axisX, sourceFrame->axisY);
                const float determinant = DotProduct(sourceFrame->axisX, yz);
                if (std::abs(determinant) > 0.00001f) {
                    // Rows of the inverse rest frame.
                    const RE::NiPoint3 row0 = yz / determinant;
                    const RE::NiPoint3 row1 = zx / determinant;
                    const RE::NiPoint3 row2 = xy / determinant;
                    skin.columnX = targetFrame->axisX * row0.x + targetFrame->axisY * row1.x + targetFrame->axisZ * row2.x;
                    skin.columnY = targetFrame->axisX * row0.y + targetFrame->axisY * row1.y + targetFrame->axisZ * row2.y;
                    skin.columnZ = targetFrame->axisX * row0.z + targetFrame->axisY * row1.z + targetFrame->axisZ * row2.z;
                    skin.translation = targetFrame->origin -
                        (skin.columnX * sourceFrame->origin.x + skin.columnY * sourceFrame->origin.y + skin.columnZ * sourceFrame->origin.z);
                    skin.identity = false;
                }
            }
        };
        for (std::size_t boneIndex = 0; boneIndex < boneSkins.size(); ++boneIndex) {
            const auto animatedBone = animatedBoneFrames.find(part.skinBoneNames[boneIndex]);
            if (animatedBone != animatedBoneFrames.end()) {
                computeSkin(boneSkins[boneIndex], &part.bindBoneFrames[boneIndex], &animatedBone->second);
                boneAnimated[boneIndex] = boneSkins[boneIndex].identity ? 0 : 1;
            }
        }
        // Bones the animation skeleton lacks (body mods' pec, breast, butt and
        // belly bones, ...) follow the nearest animated bone of the same shape
        // rigidly. Left unposed, their vertices stay at rest while the cloth
        // around them moves with the spine, opening gaps at collars and seams.
        for (std::size_t boneIndex = 0; boneIndex < boneSkins.size(); ++boneIndex) {
            if (boneAnimated[boneIndex]) {
                continue;
            }
            const RE::NiPoint3& origin = part.bindBoneFrames[boneIndex].origin;
            std::size_t nearest = boneSkins.size();
            // Body-mod bones ride their natural parent when the shape has it.
            {
                std::string lower = part.skinBoneNames[boneIndex];
                std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                const char* parent = nullptr;
                if (lower.find("breast") != std::string::npos || lower.find("pec") != std::string::npos ||
                    lower.find("chest") != std::string::npos) {
                    parent = "NPC Spine2 [Spn2]";
                } else if (lower.find("butt") != std::string::npos || lower.find("pussy") != std::string::npos ||
                           lower.find("vagina") != std::string::npos || lower.find("clitor") != std::string::npos ||
                           lower.find("anus") != std::string::npos || lower.find("genital") != std::string::npos ||
                           lower.find("penis") != std::string::npos || lower.find("scrot") != std::string::npos) {
                    parent = "NPC Pelvis [Pelv]";
                } else if (lower.find("belly") != std::string::npos) {
                    parent = "NPC Spine [Spn0]";
                }
                for (std::size_t other = 0; parent && other < boneSkins.size(); ++other) {
                    if (boneAnimated[other] && part.skinBoneNames[other] == parent) {
                        nearest = other;
                        break;
                    }
                }
            }
            const bool haveParent = nearest < boneSkins.size();
            float nearestDistance = std::numeric_limits<float>::max();
            for (std::size_t other = 0; !haveParent && other < boneSkins.size(); ++other) {
                if (!boneAnimated[other]) {
                    continue;
                }
                const float distance = (part.bindBoneFrames[other].origin - origin).Length();
                if (distance < nearestDistance) {
                    nearestDistance = distance;
                    nearest = other;
                }
            }
            if (nearest < boneSkins.size()) {
                boneSkins[boneIndex] = boneSkins[nearest];
            } else if (fallbackBindFrame && fallbackAnimatedFrame) {
                computeSkin(boneSkins[boneIndex], fallbackBindFrame, fallbackAnimatedFrame);
            }
            if (!missingBonesLogged) {
                logger::info("Skinning: bone '{}' isn't in the animation skeleton; it follows '{}'", part.skinBoneNames[boneIndex],
                             nearest < boneSkins.size() ? part.skinBoneNames[nearest] : std::string("the head (or stays at rest)"));
            }
        }
        for (const BoneSkin& skin : boneSkins) {
            for (const RE::NiPoint3* value : {&skin.columnX, &skin.columnY, &skin.columnZ, &skin.translation}) {
                skinSignature.push_back(value->x);
                skinSignature.push_back(value->y);
                skinSignature.push_back(value->z);
            }
        }
        if (partLastSkin.size() != parts.size()) {
            partLastSkin.assign(parts.size(), {});
        }
        if (!wasDirty && partLastSkin[partIndex] == skinSignature) {
            continue;  // none of this part's bones moved: vertices are current
        }
        auto ensureSkinIndex = [&]() {
            const std::size_t vertexCount = part.vertices.size();
            if (part.skinWeightOffsets.size() == vertexCount + 1 && part.boneVertexLists.size() == boneSkins.size()) {
                return;
            }
            std::stable_sort(part.skinWeights.begin(), part.skinWeights.end(),
                             [](const MeshSkinWeight& a, const MeshSkinWeight& b) { return a.vertexIndex < b.vertexIndex; });
            part.skinWeightOffsets.assign(vertexCount + 1, 0);
            part.boneVertexLists.assign(boneSkins.size(), {});
            for (const MeshSkinWeight& skinWeight : part.skinWeights) {
                if (skinWeight.vertexIndex < vertexCount) {
                    ++part.skinWeightOffsets[skinWeight.vertexIndex + 1];
                    if (skinWeight.boneIndex < boneSkins.size() && skinWeight.weight > 0.0f) {
                        part.boneVertexLists[skinWeight.boneIndex].push_back(skinWeight.vertexIndex);
                    }
                }
            }
            for (std::size_t vertexIndex = 0; vertexIndex < vertexCount; ++vertexIndex) {
                part.skinWeightOffsets[vertexIndex + 1] += part.skinWeightOffsets[vertexIndex];
            }
        };
        // Every bone of the part has the same transform (hair, jewellery and
        // head parts that follow the head rigidly, their physics bones riding
        // it): the weighted sum is that one transform, so move the rest shape
        // by it directly. Same result, without the per-weight accumulation.
        if (!wasDirty && !boneSkins.empty() && !boneSkins.front().identity && boneSkins.size() > 1 &&
            std::all_of(boneSkins.begin(), boneSkins.end(), [&](const BoneSkin& skin) { return !skin.identity; })) {
            bool rigid = true;
            for (std::size_t boneIndex = 1; rigid && boneIndex < boneSkins.size(); ++boneIndex) {
                const auto first = static_cast<std::ptrdiff_t>(boneIndex * 12);
                rigid = std::equal(skinSignature.begin(), skinSignature.begin() + 12, skinSignature.begin() + first);
            }
            if (rigid) {
                ensureSkinIndex();
                const BoneSkin& skin = boneSkins.front();
                const bool skinAxes = part.modelSpaceNormals;
                const RE::NiPoint3 axisX = NormalizeDirection(skin.columnX);
                const RE::NiPoint3 axisY = NormalizeDirection(skin.columnY - axisX * DotProduct(axisX, skin.columnY));
                RE::NiPoint3 partMinimum{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
                RE::NiPoint3 partMaximum{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                                         std::numeric_limits<float>::lowest()};
                for (std::size_t vertexIndex = 0; vertexIndex < part.vertices.size(); ++vertexIndex) {
                    const MeshVertex& bindVertex = part.bindVertices[vertexIndex];
                    MeshVertex& vertex = part.vertices[vertexIndex];
                    if (part.skinWeightOffsets[vertexIndex] == part.skinWeightOffsets[vertexIndex + 1]) {
                        vertex = bindVertex;  // unweighted: stays at rest, as below
                    } else {
                        const RE::NiPoint3 bindPosition{bindVertex.position[0], bindVertex.position[1], bindVertex.position[2]};
                        const RE::NiPoint3 bindNormal{bindVertex.normal[0], bindVertex.normal[1], bindVertex.normal[2]};
                        const RE::NiPoint3 bindTangent{bindVertex.tangent[0], bindVertex.tangent[1], bindVertex.tangent[2]};
                        const RE::NiPoint3 position =
                            skin.columnX * bindPosition.x + skin.columnY * bindPosition.y + skin.columnZ * bindPosition.z + skin.translation;
                        const RE::NiPoint3 normal = NormalizeDirection(skin.columnX * bindNormal.x + skin.columnY * bindNormal.y + skin.columnZ * bindNormal.z);
                        const RE::NiPoint3 posedTangent = skin.columnX * bindTangent.x + skin.columnY * bindTangent.y + skin.columnZ * bindTangent.z;
                        const RE::NiPoint3 tangent = NormalizeDirection(posedTangent - normal * DotProduct(normal, posedTangent));
                        vertex.position[0] = position.x;
                        vertex.position[1] = position.y;
                        vertex.position[2] = position.z;
                        vertex.normal[0] = normal.x;
                        vertex.normal[1] = normal.y;
                        vertex.normal[2] = normal.z;
                        vertex.tangent[0] = tangent.x;
                        vertex.tangent[1] = tangent.y;
                        vertex.tangent[2] = tangent.z;
                        if (skinAxes) {
                            vertex.skinAxisX[0] = axisX.x;
                            vertex.skinAxisX[1] = axisX.y;
                            vertex.skinAxisX[2] = axisX.z;
                            vertex.skinAxisY[0] = axisY.x;
                            vertex.skinAxisY[1] = axisY.y;
                            vertex.skinAxisY[2] = axisY.z;
                        }
                    }
                    partMinimum.x = std::min(partMinimum.x, vertex.position[0]);
                    partMinimum.y = std::min(partMinimum.y, vertex.position[1]);
                    partMinimum.z = std::min(partMinimum.z, vertex.position[2]);
                    partMaximum.x = std::max(partMaximum.x, vertex.position[0]);
                    partMaximum.y = std::max(partMaximum.y, vertex.position[1]);
                    partMaximum.z = std::max(partMaximum.z, vertex.position[2]);
                }
                part.center = (partMinimum + partMaximum) * 0.5f;
                partLastSkin[partIndex] = std::move(skinSignature);
                part.vertexBufferDirty = true;
                updated = true;
                continue;
            }
        }
        // Only some of its bones moved (idle head motion moves the neck and
        // head, not the spine): recompute just the vertices those bones
        // influence, the same way as below. A body weighted slightly to the
        // neck then costs its neck ring, not all of it.
        if (!wasDirty && partLastSkin[partIndex].size() == skinSignature.size()) {
            const std::vector<float>& last = partLastSkin[partIndex];
            std::vector<std::uint8_t> boneChanged(boneSkins.size(), 0);
            std::size_t changedBones = 0;
            for (std::size_t boneIndex = 0; boneIndex < boneSkins.size(); ++boneIndex) {
                const auto first = static_cast<std::ptrdiff_t>(boneIndex * 12);
                if (!std::equal(last.begin() + first, last.begin() + first + 12, skinSignature.begin() + first)) {
                    boneChanged[boneIndex] = 1;
                    ++changedBones;
                }
            }
            if (changedBones < boneSkins.size()) {
                const std::size_t vertexCount = part.vertices.size();
                ensureSkinIndex();
                std::vector<std::uint8_t> marked(vertexCount, 0);
                std::vector<std::uint32_t> affected;
                for (std::size_t boneIndex = 0; boneIndex < boneSkins.size(); ++boneIndex) {
                    if (!boneChanged[boneIndex]) {
                        continue;
                    }
                    for (const std::uint32_t vertexIndex : part.boneVertexLists[boneIndex]) {
                        if (!marked[vertexIndex]) {
                            marked[vertexIndex] = 1;
                            affected.push_back(vertexIndex);
                        }
                    }
                }
                if (affected.size() * 2 < vertexCount) {
                    const bool skinAxes = part.modelSpaceNormals;
                    for (const std::uint32_t vertexIndex : affected) {
                        RE::NiPoint3 positionSum{};
                        RE::NiPoint3 normalSum{};
                        RE::NiPoint3 tangentSum{};
                        RE::NiPoint3 axisXSum{};
                        RE::NiPoint3 axisYSum{};
                        float weightSum = 0.0f;
                        const MeshVertex& bindVertex = part.bindVertices[vertexIndex];
                        const RE::NiPoint3 bindPosition{bindVertex.position[0], bindVertex.position[1], bindVertex.position[2]};
                        const RE::NiPoint3 bindNormal{bindVertex.normal[0], bindVertex.normal[1], bindVertex.normal[2]};
                        const RE::NiPoint3 bindTangent{bindVertex.tangent[0], bindVertex.tangent[1], bindVertex.tangent[2]};
                        for (std::uint32_t weightIndex = part.skinWeightOffsets[vertexIndex];
                             weightIndex < part.skinWeightOffsets[vertexIndex + 1]; ++weightIndex) {
                            const MeshSkinWeight& skinWeight = part.skinWeights[weightIndex];
                            if (skinWeight.boneIndex >= boneSkins.size() || skinWeight.weight <= 0.0f) {
                                continue;
                            }
                            const BoneSkin& skin = boneSkins[skinWeight.boneIndex];
                            const RE::NiPoint3 posedPosition = skin.identity
                                ? bindPosition
                                : skin.columnX * bindPosition.x + skin.columnY * bindPosition.y + skin.columnZ * bindPosition.z + skin.translation;
                            const RE::NiPoint3 posedNormal = skin.identity
                                ? bindNormal
                                : skin.columnX * bindNormal.x + skin.columnY * bindNormal.y + skin.columnZ * bindNormal.z;
                            const RE::NiPoint3 posedTangent = skin.identity
                                ? bindTangent
                                : skin.columnX * bindTangent.x + skin.columnY * bindTangent.y + skin.columnZ * bindTangent.z;
                            positionSum += posedPosition * skinWeight.weight;
                            normalSum += posedNormal * skinWeight.weight;
                            tangentSum += posedTangent * skinWeight.weight;
                            weightSum += skinWeight.weight;
                            if (skinAxes) {
                                axisXSum += (skin.identity ? RE::NiPoint3{1.0f, 0.0f, 0.0f} : skin.columnX) * skinWeight.weight;
                                axisYSum += (skin.identity ? RE::NiPoint3{0.0f, 1.0f, 0.0f} : skin.columnY) * skinWeight.weight;
                            }
                        }
                        MeshVertex& vertex = part.vertices[vertexIndex];
                        if (weightSum <= 0.00001f) {
                            vertex = bindVertex;
                            continue;
                        }
                        const RE::NiPoint3 position = positionSum / weightSum;
                        const RE::NiPoint3 normal = NormalizeDirection(normalSum / weightSum);
                        const RE::NiPoint3 weightedTangent = tangentSum / weightSum;
                        const RE::NiPoint3 tangent = NormalizeDirection(weightedTangent - normal * DotProduct(normal, weightedTangent));
                        vertex.position[0] = position.x;
                        vertex.position[1] = position.y;
                        vertex.position[2] = position.z;
                        vertex.normal[0] = normal.x;
                        vertex.normal[1] = normal.y;
                        vertex.normal[2] = normal.z;
                        vertex.tangent[0] = tangent.x;
                        vertex.tangent[1] = tangent.y;
                        vertex.tangent[2] = tangent.z;
                        if (skinAxes) {
                            const RE::NiPoint3 axisX = NormalizeDirection(axisXSum);
                            const RE::NiPoint3 axisY = NormalizeDirection(axisYSum - axisX * DotProduct(axisX, axisYSum));
                            vertex.skinAxisX[0] = axisX.x;
                            vertex.skinAxisX[1] = axisX.y;
                            vertex.skinAxisX[2] = axisX.z;
                            vertex.skinAxisY[0] = axisY.x;
                            vertex.skinAxisY[1] = axisY.y;
                            vertex.skinAxisY[2] = axisY.z;
                        }
                    }
                    partLastSkin[partIndex] = std::move(skinSignature);
                    part.vertexBufferDirty = true;
                    updated = true;
                    continue;
                }
            }
        }
        partLastSkin[partIndex] = std::move(skinSignature);

        part.vertices = part.bindVertices;
        std::vector<RE::NiPoint3> positionSums(part.vertices.size());
        std::vector<RE::NiPoint3> normalSums(part.vertices.size());
        std::vector<RE::NiPoint3> tangentSums(part.vertices.size());
        std::vector<float> weightSums(part.vertices.size(), 0.0f);
        const bool skinAxes = part.modelSpaceNormals;
        std::vector<RE::NiPoint3> axisXSums(skinAxes ? part.vertices.size() : 0);
        std::vector<RE::NiPoint3> axisYSums(skinAxes ? part.vertices.size() : 0);

        for (const MeshSkinWeight& skinWeight : part.skinWeights) {
            if (skinWeight.vertexIndex >= part.bindVertices.size() ||
                skinWeight.boneIndex >= part.skinBoneNames.size() ||
                skinWeight.weight <= 0.0f) {
                continue;
            }

            const MeshVertex& bindVertex = part.bindVertices[skinWeight.vertexIndex];
            const RE::NiPoint3 bindPosition{
                bindVertex.position[0],
                bindVertex.position[1],
                bindVertex.position[2]
            };
            const RE::NiPoint3 bindNormal{
                bindVertex.normal[0],
                bindVertex.normal[1],
                bindVertex.normal[2]
            };
            const RE::NiPoint3 bindTangent{
                bindVertex.tangent[0],
                bindVertex.tangent[1],
                bindVertex.tangent[2]
            };

            const BoneSkin& skin = boneSkins[skinWeight.boneIndex];
            const RE::NiPoint3 posedPosition = skin.identity
                ? bindPosition
                : skin.columnX * bindPosition.x + skin.columnY * bindPosition.y + skin.columnZ * bindPosition.z + skin.translation;
            const RE::NiPoint3 posedNormal = skin.identity
                ? bindNormal
                : skin.columnX * bindNormal.x + skin.columnY * bindNormal.y + skin.columnZ * bindNormal.z;
            const RE::NiPoint3 posedTangent = skin.identity
                ? bindTangent
                : skin.columnX * bindTangent.x + skin.columnY * bindTangent.y + skin.columnZ * bindTangent.z;
            positionSums[skinWeight.vertexIndex] += posedPosition * skinWeight.weight;
            normalSums[skinWeight.vertexIndex] += posedNormal * skinWeight.weight;
            tangentSums[skinWeight.vertexIndex] += posedTangent * skinWeight.weight;
            weightSums[skinWeight.vertexIndex] += skinWeight.weight;
            if (skinAxes) {
                axisXSums[skinWeight.vertexIndex] += (skin.identity ? RE::NiPoint3{1.0f, 0.0f, 0.0f} : skin.columnX) * skinWeight.weight;
                axisYSums[skinWeight.vertexIndex] += (skin.identity ? RE::NiPoint3{0.0f, 1.0f, 0.0f} : skin.columnY) * skinWeight.weight;
            }
        }

        RE::NiPoint3 partMinimum{
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max()
        };
        RE::NiPoint3 partMaximum{
            std::numeric_limits<float>::lowest(),
            std::numeric_limits<float>::lowest(),
            std::numeric_limits<float>::lowest()
        };
        for (std::size_t vertexIndex = 0; vertexIndex < part.vertices.size(); ++vertexIndex) {
            MeshVertex& vertex = part.vertices[vertexIndex];
            const float weight = weightSums[vertexIndex];
            if (weight > 0.00001f) {
                const RE::NiPoint3 position = positionSums[vertexIndex] / weight;
                const RE::NiPoint3 normal = NormalizeDirection(normalSums[vertexIndex] / weight);
                const RE::NiPoint3 weightedTangent = tangentSums[vertexIndex] / weight;
                const RE::NiPoint3 tangent = NormalizeDirection(
                    weightedTangent - normal * DotProduct(normal, weightedTangent));
                vertex.position[0] = position.x;
                vertex.position[1] = position.y;
                vertex.position[2] = position.z;
                vertex.normal[0] = normal.x;
                vertex.normal[1] = normal.y;
                vertex.normal[2] = normal.z;
                vertex.tangent[0] = tangent.x;
                vertex.tangent[1] = tangent.y;
                vertex.tangent[2] = tangent.z;
                if (skinAxes) {
                    const RE::NiPoint3 axisX = NormalizeDirection(axisXSums[vertexIndex]);
                    const RE::NiPoint3 axisY = NormalizeDirection(
                        axisYSums[vertexIndex] - axisX * DotProduct(axisX, axisYSums[vertexIndex]));
                    vertex.skinAxisX[0] = axisX.x;
                    vertex.skinAxisX[1] = axisX.y;
                    vertex.skinAxisX[2] = axisX.z;
                    vertex.skinAxisY[0] = axisY.x;
                    vertex.skinAxisY[1] = axisY.y;
                    vertex.skinAxisY[2] = axisY.z;
                }
            }
            partMinimum.x = std::min(partMinimum.x, vertex.position[0]);
            partMinimum.y = std::min(partMinimum.y, vertex.position[1]);
            partMinimum.z = std::min(partMinimum.z, vertex.position[2]);
            partMaximum.x = std::max(partMaximum.x, vertex.position[0]);
            partMaximum.y = std::max(partMaximum.y, vertex.position[1]);
            partMaximum.z = std::max(partMaximum.z, vertex.position[2]);
        }
        part.center = (partMinimum + partMaximum) * 0.5f;
        part.vertexBufferDirty = true;
        updated = true;
    }

    missingBonesLogged = true;
    if (updated) {
        posedOnce = true;
        mesh->mustUpdate = true;
    }
    return updated;
}

bool Mesh::PlayAnimation(const char* animationPath, const char* skeletonPath, bool loop)
{
    std::unique_ptr<GameAnimation> loadedAnimation = std::make_unique<GameAnimation>();
    if (!loadedAnimation->Load(animationPath, skeletonPath, loop)) {
        return false;
    }
    loadedAnimation->SetContinuous(!freezeBodyPose);
    loadedAnimation->SetPhase(animationPhase, animationSpeed);
    animation = std::move(loadedAnimation);
    mesh->alwaysUpdate = true;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::SetAnimationPhase(float phase, float speed)
{
    if (!mesh || !std::isfinite(phase) || !std::isfinite(speed) || speed <= 0.0f) {
        return false;
    }
    animationPhase = phase;
    animationSpeed = speed;
    if (animation) {
        animation->SetPhase(phase, speed);
    }
    frozenPoseValid = false;
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::ApplyMorphDeltas(
    MeshPart& part,
    const std::vector<RE::NiPoint3>& baseDeltas)
{
    if (!mesh ||
        part.morphBaseVertices.empty() ||
        part.morphBaseVertices.size() != part.vertices.size() ||
        baseDeltas.size() != part.morphBaseVertices.size()) {
        return false;
    }
    const std::size_t morphPartIndex = static_cast<std::size_t>(&part - parts.data());
    if (deferWork) {
        for (auto& [index, deltas] : pendingMorphs) {
            if (index == morphPartIndex) {
                deltas = baseDeltas;  // the newer capture replaces it
                return true;
            }
        }
        pendingMorphs.emplace_back(morphPartIndex, baseDeltas);
        return true;
    }
    // Remember the base; add any expression morphs on top of it.
    partBaseDeltas[morphPartIndex] = baseDeltas;
    std::vector<RE::NiPoint3> combinedDeltas;
    const auto additive = additiveMorphs.find(morphPartIndex);
    if (additive != additiveMorphs.end() && !additive->second.empty()) {
        combinedDeltas = baseDeltas;
        for (const auto& [name, deltas] : additive->second) {
            for (std::size_t index = 0; index < combinedDeltas.size() && index < deltas.size(); ++index) {
                combinedDeltas[index] += deltas[index];
            }
        }
    }
    const std::vector<RE::NiPoint3>& sourceDeltas = combinedDeltas.empty() ? baseDeltas : combinedDeltas;

    part.bindVertices = part.morphBaseVertices;
    if (!part.skinWeights.empty() &&
        part.morphToBindBoneFrames.size() == part.skinBoneNames.size()) {
        std::vector<RE::NiPoint3> deltaSums(part.vertices.size());
        std::vector<float> weightSums(part.vertices.size(), 0.0f);
        for (const MeshSkinWeight& skinWeight : part.skinWeights) {
            if (skinWeight.vertexIndex >= sourceDeltas.size() ||
                skinWeight.boneIndex >= part.morphToBindBoneFrames.size() ||
                skinWeight.weight <= 0.0f) {
                continue;
            }
            const RE::NiPoint3 transformedDelta = ApplyBoneFrame(
                part.morphToBindBoneFrames[skinWeight.boneIndex],
                sourceDeltas[skinWeight.vertexIndex],
                true);
            deltaSums[skinWeight.vertexIndex] += transformedDelta * skinWeight.weight;
            weightSums[skinWeight.vertexIndex] += skinWeight.weight;
        }
        for (std::size_t vertexIndex = 0; vertexIndex < part.bindVertices.size(); ++vertexIndex) {
            const float weight = weightSums[vertexIndex];
            if (weight <= 0.00001f) {
                continue;
            }
            if (vertexIndex < part.seamLocked.size() && part.seamLocked[vertexIndex]) {
                continue;
            }
            const RE::NiPoint3 delta = deltaSums[vertexIndex] / weight;
            MeshVertex& vertex = part.bindVertices[vertexIndex];
            vertex.position[0] += delta.x;
            vertex.position[1] += delta.y;
            vertex.position[2] += delta.z;
        }
    } else {
        for (std::size_t vertexIndex = 0; vertexIndex < part.bindVertices.size(); ++vertexIndex) {
            if (vertexIndex < part.seamLocked.size() && part.seamLocked[vertexIndex]) {
                continue;
            }
            const RE::NiPoint3 delta = ApplyBoneFrame(
                part.morphToBindFrame,
                sourceDeltas[vertexIndex],
                true);
            MeshVertex& vertex = part.bindVertices[vertexIndex];
            vertex.position[0] += delta.x;
            vertex.position[1] += delta.y;
            vertex.position[2] += delta.z;
        }
    }

    part.vertices = part.bindVertices;
    RE::NiPoint3 minimum{
        part.vertices.front().position[0],
        part.vertices.front().position[1],
        part.vertices.front().position[2]
    };
    RE::NiPoint3 maximum = minimum;
    for (const MeshVertex& vertex : part.vertices) {
        minimum.x = std::min(minimum.x, vertex.position[0]);
        minimum.y = std::min(minimum.y, vertex.position[1]);
        minimum.z = std::min(minimum.z, vertex.position[2]);
        maximum.x = std::max(maximum.x, vertex.position[0]);
        maximum.y = std::max(maximum.y, vertex.position[1]);
        maximum.z = std::max(maximum.z, vertex.position[2]);
    }
    part.center = (minimum + maximum) * 0.5f;
    part.vertexBufferDirty = true;
    mesh->mustUpdate = true;
    // Skin the morphed part back into the current pose (a mesh posed once with
    // SetBoneLocalPose otherwise shows this part at rest: a floating head).
    const std::size_t partIndex = static_cast<std::size_t>(&part - parts.data());
    if (partIndex < partSkinDirty.size()) {
        partSkinDirty[partIndex] = 1;
    }
    if (reposeAfterMorph && lastPose.valid) {
        lastPoseNamePointers.resize(lastPose.names.size());
        for (std::size_t index = 0; index < lastPose.names.size(); ++index) {
            lastPoseNamePointers[index] = lastPose.names[index].c_str();
        }
        const bool previousDirtyOnly = reskinDirtyOnly;
        reskinDirtyOnly = true;
        SetBoneLocalPose(lastPoseNamePointers.data(), lastPose.parents.data(), lastPose.transforms.data(),
                         static_cast<std::uint32_t>(lastPoseNamePointers.size()));
        reskinDirtyOnly = previousDirtyOnly;
    }
    return true;
}

bool Mesh::SetMorph(const char* triPath, const char* morphName, float value)
{
    if (!mesh || !triPath || !triPath[0] || !morphName || !morphName[0] || !std::isfinite(value)) {
        return false;
    }

    TriMorph morph;
    if (!ReadTriMorph(triPath, morphName, morph)) {
        return false;
    }

    MeshPart* matchingPart = nullptr;
    double bestError = std::numeric_limits<double>::max();
    for (MeshPart& part : parts) {
        if (!part.faceGenPart ||
            part.morphSourcePositions.size() != morph.basePositions.size() ||
            part.morphBaseVertices.size() != morph.deltas.size()) {
            continue;
        }

        double error = 0.0;
        for (std::size_t vertexIndex = 0; vertexIndex < morph.basePositions.size(); ++vertexIndex) {
            const RE::NiPoint3 difference =
                part.morphSourcePositions[vertexIndex] - morph.basePositions[vertexIndex];
            error += static_cast<double>(difference.x) * difference.x;
            error += static_cast<double>(difference.y) * difference.y;
            error += static_cast<double>(difference.z) * difference.z;
        }
        if (error < bestError) {
            bestError = error;
            matchingPart = &part;
        }
    }
    if (!matchingPart) {
        logger::warn("Could not match TRI morph {} from {} to a FaceGen mesh part", morphName, triPath);
        return false;
    }

    const float morphValue = std::clamp(value, 0.0f, 1.0f);
    for (RE::NiPoint3& delta : morph.deltas) {
        delta *= morphValue;
    }
    faceMorphActor.reset();
    const bool applied = ApplyMorphDeltas(*matchingPart, morph.deltas);
    if (applied) {
        logger::info("Applied TRI morph {} from {} to {}", morphName, triPath, matchingPart->shapeName);
    }
    return applied;
}

bool Mesh::ClearFaceMorphs()
{
    if (!mesh) {
        return false;
    }

    faceMorphActor.reset();
    bool cleared = false;
    for (MeshPart& part : parts) {
        if (!part.faceGenPart || part.morphBaseVertices.size() != part.vertices.size()) {
            continue;
        }
        const std::vector<RE::NiPoint3> zeroDeltas(part.morphBaseVertices.size());
        cleared = ApplyMorphDeltas(part, zeroDeltas) || cleared;
    }
    return cleared;
}

bool Mesh::SetFaceMorphSource(RE::Actor* actor)
{
    if (!mesh || !actor) {
        return false;
    }

    faceMorphActor = actor->GetHandle();
    mesh->alwaysUpdate = true;
    mesh->mustUpdate = true;
    UpdateFaceMorphs();
    return true;
}

bool Mesh::SetTextureSet(
    const char* nifPath,
    const char* const* texturePaths,
    std::uint32_t texturePathCount,
    bool modelSpaceNormals,
    bool includeBodyShape)
{
    if (!mesh || !nifPath || !nifPath[0] || !texturePaths) {
        return false;
    }

    const std::string targetPath = Lowercase(NormalizeNifPath(nifPath));
    bool updated = false;
    for (MeshPart& part : parts) {
        const bool bodyShape = includeBodyShape && part.shapeName == "body";
        if (Lowercase(part.sourcePath) != targetPath ||
            (!bodyShape && !part.faceOrSkin)) {
            continue;
        }

        if (bodyShape) {
            part.skinTinted = true;
            part.faceOrSkin = true;
            part.auxiliaryMapMode = 2.0f;
        }

        const auto applyTexture = [&](std::uint32_t sourceIndex, MeshTextureSlot destinationSlot) {
            if (sourceIndex >= texturePathCount) {
                return;
            }

            const std::size_t destinationIndex = TextureSlotIndex(destinationSlot);
            const char* texturePath = texturePaths[sourceIndex];
            part.texturePaths[destinationIndex] = texturePath ? texturePath : "";
            ReleaseResource(part.textureViews[destinationIndex]);
            part.textureLoadAttempted[destinationIndex] = false;
        };

        applyTexture(0, MeshTextureSlot::Diffuse);
        applyTexture(1, MeshTextureSlot::Normal);
        // Armor-addon TX02 is the skin subsurface/tint texture. Skin shaders
        // consume it through the renderer's auxiliary texture slot.
        if (texturePathCount > 2 && texturePaths[2] && texturePaths[2][0]) {
            applyTexture(2, MeshTextureSlot::Glow);
        } else {
            applyTexture(3, MeshTextureSlot::Glow);
        }
        applyTexture(4, MeshTextureSlot::Height);
        applyTexture(5, MeshTextureSlot::Environment);
        const bool usesModelSpaceNormals = part.modelSpaceNormals || modelSpaceNormals;
        const bool hasLightingMapOverride =
            texturePathCount > 7 &&
            texturePaths[7] &&
            texturePaths[7][0];
        if (hasLightingMapOverride) {
            applyTexture(
                7,
                usesModelSpaceNormals ? MeshTextureSlot::Specular : MeshTextureSlot::Backlight);
        }
        const bool hasSeparateSpecularMap =
            usesModelSpaceNormals &&
            !part.texturePaths[TextureSlotIndex(MeshTextureSlot::Specular)].empty();
        if (hasSeparateSpecularMap) {
            part.specularEnabled = true;
            part.specularStrength = std::max(part.specularStrength, 0.5f);
            if (part.specularColor[0] + part.specularColor[1] + part.specularColor[2] < 0.0001f) {
                part.specularColor[0] = 1.0f;
                part.specularColor[1] = 1.0f;
                part.specularColor[2] = 1.0f;
            }
        }
        const std::size_t unusedLightingMapIndex = TextureSlotIndex(
            usesModelSpaceNormals ? MeshTextureSlot::Backlight : MeshTextureSlot::Specular);
        part.texturePaths[unusedLightingMapIndex].clear();
        ReleaseResource(part.textureViews[unusedLightingMapIndex]);
        part.textureLoadAttempted[unusedLightingMapIndex] = false;

        part.modelSpaceNormals = usesModelSpaceNormals;
        part.environmentEnabled =
            !part.texturePaths[TextureSlotIndex(MeshTextureSlot::Environment)].empty();
        updated = true;
    }

    if (updated) {
        mesh->mustUpdate = true;
    }
    return updated;
}

bool Mesh::UpdateFaceMorphs()
{
    if (!faceMorphActor) {
        return false;
    }

    RE::NiPointer<RE::Actor> actor = faceMorphActor.get();
    if (!actor) {
        return false;
    }
    RE::BSFaceGenNiNode* faceNode = actor->GetFaceNodeSkinned();
    if (!faceNode) {
        return false;
    }

    std::vector<LiveFaceShape> liveShapes;
    CollectLiveFaceShapes(faceNode, liveShapes);
    if (liveShapes.empty()) {
        return false;
    }

    bool updated = false;
    if (lastLiveFacePositions.size() != parts.size()) {
        lastLiveFacePositions.assign(parts.size(), {});
    }
    if (partSkinDirty.size() != parts.size()) {
        partSkinDirty.assign(parts.size(), 1);
    }
    for (MeshPart& part : parts) {
        const std::size_t partIndex = static_cast<std::size_t>(&part - parts.data());
        bool excluded = false;
        // Eyes excluded (no gaze copy) still follow the sculpt: each eyeball
        // keeps only its mean offset, so a moved eye socket isn't left empty.
        bool eyePositionOnly = false;
        for (const std::string& keyword : liveMorphExcludes) {
            if (Lowercase(part.shapeName).find(keyword) != std::string::npos ||
                Lowercase(part.sourcePath).find(keyword) != std::string::npos) {
                excluded = keyword != "eye";
                eyePositionOnly = keyword == "eye";
                if (excluded) {
                    break;
                }
            }
        }
        if (part.hidden || excluded ||
            (!part.faceGenPart && !liveMorphAllParts) ||
            part.morphSourcePositions.size() != part.vertices.size() ||
            (part.faceGenPart && part.morphBaseVertices.size() != part.vertices.size())) {
            continue;
        }

        LiveFaceShape* matchingShape = nullptr;
        const auto alias = liveMorphAliases.find(Lowercase(part.sourcePath));
        if (alias != liveMorphAliases.end()) {
            for (LiveFaceShape& liveShape : liveShapes) {
                if (!liveShape.used &&
                    liveShape.positions.size() == part.morphSourcePositions.size() &&
                    liveShape.name == alias->second) {
                    matchingShape = &liveShape;
                    break;
                }
            }
        }
        for (LiveFaceShape& liveShape : liveShapes) {
            if (matchingShape) {
                break;
            }
            if (!liveShape.used &&
                liveShape.positions.size() == part.morphSourcePositions.size() &&
                liveShape.name == part.shapeName) {
                matchingShape = &liveShape;
                break;
            }
        }
        if (!matchingShape && part.faceGenPart) {
            // Vertex-count fallback only for FaceGen parts, so an arbitrary
            // outfit shape can never latch onto a live head part.
            LiveFaceShape* countMatch = nullptr;
            for (LiveFaceShape& liveShape : liveShapes) {
                if (liveShape.used ||
                    liveShape.positions.size() != part.morphSourcePositions.size()) {
                    continue;
                }
                if (countMatch) {
                    countMatch = nullptr;
                    break;
                }
                countMatch = &liveShape;
            }
            matchingShape = countMatch;
        }
        if (!matchingShape) {
            continue;
        }
        matchingShape->used = true;

        // Nothing to do if the live face hasn't moved since the last update.
        std::vector<RE::NiPoint3>& lastPositions = lastLiveFacePositions[partIndex];
        if (lastPositions.size() == matchingShape->positions.size() &&
            std::equal(lastPositions.begin(), lastPositions.end(), matchingShape->positions.begin(),
                [](const RE::NiPoint3& a, const RE::NiPoint3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; })) {
            continue;
        }
        if (!morphReportLogged) {
            float total = 0.0f;
            float largest = 0.0f;
            for (std::size_t vertexIndex = 0; vertexIndex < matchingShape->positions.size(); ++vertexIndex) {
                const RE::NiPoint3 delta = matchingShape->positions[vertexIndex] - part.morphSourcePositions[vertexIndex];
                const float length = delta.Length();
                total += length;
                largest = std::max(largest, length);
            }
            logger::info(
                "Live morph: part '{}' ({} verts{}) <- live shape '{}', mean offset {:.2f}, max {:.2f} units",
                part.shapeName,
                part.vertices.size(),
                part.faceGenPart ? ", FaceGen" : "",
                matchingShape->name,
                total / std::max<std::size_t>(matchingShape->positions.size(), 1),
                largest);
        }
        lastPositions = matchingShape->positions;
        partSkinDirty[partIndex] = 1;
        if (part.morphBaseVertices.size() != part.vertices.size()) {
            // Non-FaceGen head part mirrored for the first time: its rest shape
            // is the bind pose (or the vertices, if it isn't skinned).
            part.morphBaseVertices = part.bindVertices.size() == part.vertices.size() ? part.bindVertices : part.vertices;
        }

        std::vector<RE::NiPoint3> sourceDeltas(part.vertices.size());
        RE::NiPoint3 meanDelta{};
        for (std::size_t vertexIndex = 0; vertexIndex < sourceDeltas.size(); ++vertexIndex) {
            sourceDeltas[vertexIndex] =
                matchingShape->positions[vertexIndex] - part.morphSourcePositions[vertexIndex];
            meanDelta += sourceDeltas[vertexIndex];
        }
        if (!sourceDeltas.empty()) {
            meanDelta = meanDelta / static_cast<float>(sourceDeltas.size());
        }
        if (meanDelta.Length() > 5.0f) {
            // Some head part meshes (e.g. TKAA's child eyes, brows and mouth)
            // are authored relative to the head rather than the skeleton, so
            // the live shape sits a whole head-height away. A real sculpt never
            // moves a part that far: keep only the change in shape.
            for (RE::NiPoint3& delta : sourceDeltas) {
                delta -= meanDelta;
            }
            if (!morphReportLogged) {
                logger::info("Live morph: part '{}' is authored in a different frame (offset {:.1f} units); mirroring its shape only",
                             part.shapeName, meanDelta.Length());
            }
        }
        if (eyePositionOnly) {
            // Gaze turns each eyeball about its centre (mean ~0); a sculpt moves
            // it. Keep one offset per eyeball, split by side of the face.
            RE::NiPoint3 sideSums[2]{};
            std::size_t sideCounts[2]{};
            for (std::size_t vertexIndex = 0; vertexIndex < sourceDeltas.size(); ++vertexIndex) {
                const int side = part.morphSourcePositions[vertexIndex].x < 0.0f ? 0 : 1;
                sideSums[side] += sourceDeltas[vertexIndex];
                ++sideCounts[side];
            }
            for (int side = 0; side < 2; ++side) {
                if (sideCounts[side]) {
                    sideSums[side] = sideSums[side] / static_cast<float>(sideCounts[side]);
                }
            }
            for (std::size_t vertexIndex = 0; vertexIndex < sourceDeltas.size(); ++vertexIndex) {
                sourceDeltas[vertexIndex] = sideSums[part.morphSourcePositions[vertexIndex].x < 0.0f ? 0 : 1];
            }
        }

        updated = ApplyMorphDeltas(part, sourceDeltas) || updated;
    }
    if (!morphReportLogged) {
        morphReportLogged = true;
        for (const LiveFaceShape& liveShape : liveShapes) {
            if (!liveShape.used) {
                logger::info("Live morph: live shape '{}' ({} verts) matched no part", liveShape.name, liveShape.positions.size());
            }
        }
    }
    return updated;
}

bool Mesh::ApplyPending()
{
    bool changed = false;
    // A new pose follows: it skins the morphed parts, no need to re-pose each.
    reposeAfterMorph = !pendingPose.valid;
    for (auto& [partIndex, deltas] : pendingMorphs) {
        if (partIndex < parts.size()) {
            changed = ApplyMorphDeltas(parts[partIndex], deltas) || changed;
        }
    }
    reposeAfterMorph = true;
    pendingMorphs.clear();
    if (pendingPose.valid) {
        pendingPose.valid = false;
        std::vector<const char*> names(pendingPose.names.size());
        for (std::size_t index = 0; index < names.size(); ++index) {
            names[index] = pendingPose.names[index].c_str();
        }
        reskinDirtyOnly = pendingPose.dirtyOnly;
        changed = SetBoneLocalPose(names.data(), pendingPose.parents.data(), pendingPose.transforms.data(),
                                   static_cast<std::uint32_t>(names.size())) || changed;
        reskinDirtyOnly = false;
    }
    return changed;
}

bool Mesh::UpdateAnimation()
{
    struct DeferScope {
        bool& flag;
        explicit DeferScope(bool& value) : flag(value) { flag = true; }
        ~DeferScope() { flag = false; }
    } deferScope(deferWork);
    bool updated = UpdateFaceMorphs();
    // A live pose source replaces any HKX clip while its actor's 3D exists.
    if (livePoseActor && UpdateLivePose()) {
        return true;
    }
    if (!animation) {
        return updated;
    }
    if (freezeBodyPose && frozenPoseValid) {
        // Body stays in the cached pose; re-skin only parts whose rest shape
        // changed (live face morphs) or whose live face bones moved. Nothing
        // changed -> nothing to do.
        std::vector<std::string> poseNames = frozenPoseNames;
        std::vector<std::int16_t> poseParents = frozenPoseParents;
        std::vector<MeshRenderingFrameworkAPI::BoneTransform> pose = frozenPoseTransforms;
        if (AppendLiveFaceBones(poseNames, poseParents, pose) > 0) {
            std::vector<float> state;
            for (std::size_t index = frozenPoseTransforms.size(); index < pose.size(); ++index) {
                state.insert(state.end(), std::begin(pose[index].translation), std::end(pose[index].translation));
                state.insert(state.end(), std::begin(pose[index].rotation), std::end(pose[index].rotation));
                state.insert(state.end(), std::begin(pose[index].scale), std::end(pose[index].scale));
            }
            if (state != lastLiveFaceBones) {
                lastLiveFaceBones = std::move(state);
                if (partSkinDirty.size() != parts.size()) {
                    partSkinDirty.assign(parts.size(), 1);
                }
                for (std::size_t partIndex = 0; partIndex < parts.size(); ++partIndex) {
                    if (parts[partIndex].faceGenPart) {
                        partSkinDirty[partIndex] = 1;
                    }
                }
            }
        }
        if (std::find(partSkinDirty.begin(), partSkinDirty.end(), std::uint8_t{1}) == partSkinDirty.end()) {
            return updated;
        }
        std::vector<const char*> frozenNames(poseNames.size());
        for (std::size_t index = 0; index < poseNames.size(); ++index) {
            frozenNames[index] = poseNames[index].c_str();
        }
        reskinDirtyOnly = true;
        const bool reskinned = SetBoneLocalPose(
            frozenNames.data(),
            poseParents.data(),
            pose.data(),
            static_cast<std::uint32_t>(pose.size()));
        reskinDirtyOnly = false;
        return reskinned || updated;
    }
    std::vector<MeshRenderingFrameworkAPI::BoneTransform> pose;
    if (!animation->Sample(pose) || pose.empty()) {
        return updated;
    }
    const std::vector<const char*>& names = animation->GetBoneNames();
    const std::vector<std::int16_t>& parents = animation->GetParentIndices();
    if (names.size() != pose.size() || parents.size() != pose.size()) {
        return updated;
    }
    if (!animSplitBone.empty() && !(animateSplitSubtree && animateSplitRest)) {
        // Hold one region at the clip's first frame and animate the other.
        if (splitReference.size() != pose.size()) {
            splitReference = pose;
            splitInSubtree.assign(pose.size(), 0);
            for (std::size_t index = 0; index < pose.size(); ++index) {
                const bool isSplit = names[index] && animSplitBone == names[index];
                const std::int16_t parent = parents[index];
                const bool parentIn = parent >= 0 && static_cast<std::size_t>(parent) < index && splitInSubtree[parent];
                splitInSubtree[index] = (isSplit || parentIn) ? 1 : 0;
            }
        }
        for (std::size_t index = 0; index < pose.size(); ++index) {
            const bool animate = splitInSubtree[index] ? animateSplitSubtree : animateSplitRest;
            if (!animate) {
                pose[index] = splitReference[index];
            }
        }
    }
    std::vector<std::string> poseNames(names.size());
    for (std::size_t index = 0; index < names.size(); ++index) {
        poseNames[index] = names[index] ? names[index] : "";
    }
    std::vector<std::int16_t> poseParents(parents.begin(), parents.end());
    if (skeletonActor) {
        RetargetToSkeletonActor(poseNames, poseParents, pose);
    }
    if (freezeBodyPose) {
        frozenPoseNames = poseNames;
        frozenPoseParents = poseParents;
        frozenPoseTransforms = pose;
        frozenPoseValid = true;
    }
    AppendLiveFaceBones(poseNames, poseParents, pose);
    std::vector<const char*> poseNamePointers(poseNames.size());
    for (std::size_t index = 0; index < poseNames.size(); ++index) {
        poseNamePointers[index] = poseNames[index].c_str();
    }
    return SetBoneLocalPose(
        poseNamePointers.data(),
        poseParents.data(),
        pose.data(),
        static_cast<std::uint32_t>(pose.size())) || updated;
}

bool Mesh::InitializeGpuResources(ID3D11Device* device)
{
    if (!device || !IsValid()) {
        return false;
    }

    for (MeshPart& part : parts) {
        if (part.vertices.empty() || part.indices.empty()) {
            // Skipped, not fatal: one empty part must not release the whole mesh.
            if (!emptyPartLogged) {
                emptyPartLogged = true;
                logger::warn("Skipping empty part '{}' from {} ({} vertices, {} indices, bind {}, morph base {})",
                             part.shapeName, part.sourcePath, part.vertices.size(), part.indices.size(),
                             part.bindVertices.size(), part.morphBaseVertices.size());
            }
            continue;
        }
        if (!part.vertexBuffer) {
            D3D11_BUFFER_DESC vertexDescription{};
            vertexDescription.ByteWidth = static_cast<UINT>(part.vertices.size() * sizeof(MeshVertex));
            const bool animated = !part.skinWeights.empty() || !part.morphBaseVertices.empty();
            vertexDescription.Usage = animated ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_IMMUTABLE;
            vertexDescription.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            vertexDescription.CPUAccessFlags = animated ? D3D11_CPU_ACCESS_WRITE : 0;
            D3D11_SUBRESOURCE_DATA vertexData{};
            vertexData.pSysMem = part.vertices.data();
            const HRESULT vertexResult = device->CreateBuffer(&vertexDescription, &vertexData, &part.vertexBuffer);
            if (FAILED(vertexResult)) {
                logger::error(
                    "Failed to create nifly vertex buffer for {} vertices: {:08X}",
                    part.vertices.size(),
                    static_cast<std::uint32_t>(vertexResult));
                ResetGpuResources();
                return false;
            }
            part.vertexBufferDirty = false;
        }

        if (!part.indexBuffer) {
            D3D11_BUFFER_DESC indexDescription{};
            indexDescription.ByteWidth = static_cast<UINT>(part.indices.size() * sizeof(std::uint16_t));
            indexDescription.Usage = D3D11_USAGE_IMMUTABLE;
            indexDescription.BindFlags = D3D11_BIND_INDEX_BUFFER;
            D3D11_SUBRESOURCE_DATA indexData{};
            indexData.pSysMem = part.indices.data();
            const HRESULT indexResult = device->CreateBuffer(&indexDescription, &indexData, &part.indexBuffer);
            if (FAILED(indexResult)) {
                logger::error(
                    "Failed to create nifly index buffer for {} indices: {:08X}",
                    part.indices.size(),
                    static_cast<std::uint32_t>(indexResult));
                ResetGpuResources();
                return false;
            }
        }

        for (std::size_t textureIndex = 0; textureIndex < MeshTextureSlotCount; ++textureIndex) {
            if (part.textureLoadAttempted[textureIndex] || part.texturePaths[textureIndex].empty()) {
                continue;
            }

            part.textureLoadAttempted[textureIndex] = true;
            const MeshTextureSlot textureSlot = static_cast<MeshTextureSlot>(textureIndex);
            const bool colorTexture = textureSlot == MeshTextureSlot::Diffuse ||
                                      textureSlot == MeshTextureSlot::Glow ||
                                      textureSlot == MeshTextureSlot::Environment ||
                                      textureSlot == MeshTextureSlot::Subsurface ||
                                      textureSlot == MeshTextureSlot::Backlight ||
                                      textureSlot == MeshTextureSlot::FaceTint;
            part.textureViews[textureIndex] = LoadTexture(
                device,
                part.texturePaths[textureIndex],
                colorTexture);
            if (!part.textureViews[textureIndex]) {
                const std::string resolvedTexturePath = NormalizeTexturePath(part.texturePaths[textureIndex]);
                logger::warn(
                    "Could not load NIF texture {} (resolved as {}) for {}",
                    part.texturePaths[textureIndex],
                    resolvedTexturePath,
                    sourcePath);
            }
        }
    }

    for (MeshPart& part : parts) {
        for (MeshOverlay& overlay : part.overlays) {
            if (overlay.loadAttempted || overlay.diffusePath.empty()) {
                continue;
            }
            overlay.loadAttempted = true;
            overlay.view = LoadTexture(device, overlay.diffusePath, true);
            if (!overlay.view) {
                logger::warn("Could not load overlay texture {} for {}", overlay.diffusePath, part.shapeName);
            }
        }
        for (MeshPixelOverride& pixelOverride : part.pixelOverrides) {
            if (pixelOverride.view || pixelOverride.pixels.empty()) {
                continue;
            }
            const MeshTextureSlot slot = static_cast<MeshTextureSlot>(pixelOverride.slot);
            const bool colorTexture = slot == MeshTextureSlot::Diffuse || slot == MeshTextureSlot::Glow ||
                                      slot == MeshTextureSlot::Environment || slot == MeshTextureSlot::Subsurface ||
                                      slot == MeshTextureSlot::Backlight || slot == MeshTextureSlot::FaceTint;
            DXGI_FORMAT viewFormat = pixelOverride.format;
            if (colorTexture) {
                switch (pixelOverride.format) {
                case DXGI_FORMAT_R8G8B8A8_UNORM: viewFormat = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; break;
                case DXGI_FORMAT_B8G8R8A8_UNORM: viewFormat = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB; break;
                case DXGI_FORMAT_B8G8R8X8_UNORM: viewFormat = DXGI_FORMAT_B8G8R8X8_UNORM_SRGB; break;
                case DXGI_FORMAT_BC1_UNORM: viewFormat = DXGI_FORMAT_BC1_UNORM_SRGB; break;
                case DXGI_FORMAT_BC2_UNORM: viewFormat = DXGI_FORMAT_BC2_UNORM_SRGB; break;
                case DXGI_FORMAT_BC3_UNORM: viewFormat = DXGI_FORMAT_BC3_UNORM_SRGB; break;
                case DXGI_FORMAT_BC7_UNORM: viewFormat = DXGI_FORMAT_BC7_UNORM_SRGB; break;
                default: break;
                }
            }
            D3D11_TEXTURE2D_DESC description{};
            description.Width = pixelOverride.width;
            description.Height = pixelOverride.height;
            description.MipLevels = 1;
            description.ArraySize = 1;
            description.Format = viewFormat;
            description.SampleDesc.Count = 1;
            description.Usage = D3D11_USAGE_IMMUTABLE;
            description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA initialData{};
            initialData.pSysMem = pixelOverride.pixels.data();
            initialData.SysMemPitch = pixelOverride.rowPitch;
            ID3D11Texture2D* texture = nullptr;
            HRESULT result = device->CreateTexture2D(&description, &initialData, &texture);
            if (SUCCEEDED(result)) {
                result = device->CreateShaderResourceView(texture, nullptr, &pixelOverride.view);
            }
            ReleaseResource(texture);
            if (FAILED(result)) {
                logger::warn(
                    "Could not create caller-supplied texture for {} slot {} ({}x{}, format {}): {:08X}",
                    part.shapeName,
                    pixelOverride.slot,
                    pixelOverride.width,
                    pixelOverride.height,
                    static_cast<std::uint32_t>(pixelOverride.format),
                    static_cast<std::uint32_t>(result));
                pixelOverride.pixels.clear();
                continue;
            }
            // Bind it in place of the slot's file texture: the part keeps its own
            // reference, so drawing and the has-map flags need no special case.
            ReleaseResource(part.textureViews[pixelOverride.slot]);
            pixelOverride.view->AddRef();
            part.textureViews[pixelOverride.slot] = pixelOverride.view;
            part.textureLoadAttempted[pixelOverride.slot] = true;
            pixelOverride.pixels.clear();
            pixelOverride.pixels.shrink_to_fit();
        }
    }

    if (!faceTintView && !faceTintPixels.empty()) {
        // FaceGen tint files are loaded as sRGB colour textures; create the
        // caller's copy the same way so the shader sees identical values.
        DXGI_FORMAT viewFormat = faceTintFormat;
        switch (faceTintFormat) {
        case DXGI_FORMAT_R8G8B8A8_UNORM:
            viewFormat = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            break;
        case DXGI_FORMAT_B8G8R8A8_UNORM:
            viewFormat = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
            break;
        case DXGI_FORMAT_B8G8R8X8_UNORM:
            viewFormat = DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
            break;
        case DXGI_FORMAT_BC1_UNORM:
            viewFormat = DXGI_FORMAT_BC1_UNORM_SRGB;
            break;
        case DXGI_FORMAT_BC2_UNORM:
            viewFormat = DXGI_FORMAT_BC2_UNORM_SRGB;
            break;
        case DXGI_FORMAT_BC3_UNORM:
            viewFormat = DXGI_FORMAT_BC3_UNORM_SRGB;
            break;
        case DXGI_FORMAT_BC7_UNORM:
            viewFormat = DXGI_FORMAT_BC7_UNORM_SRGB;
            break;
        default:
            break;
        }

        D3D11_TEXTURE2D_DESC description{};
        description.Width = faceTintWidth;
        description.Height = faceTintHeight;
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = viewFormat;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_IMMUTABLE;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA initialData{};
        initialData.pSysMem = faceTintPixels.data();
        initialData.SysMemPitch = faceTintRowPitch;
        ID3D11Texture2D* texture = nullptr;
        HRESULT result = device->CreateTexture2D(&description, &initialData, &texture);
        if (SUCCEEDED(result)) {
            result = device->CreateShaderResourceView(texture, nullptr, &faceTintView);
        }
        ReleaseResource(texture);
        if (FAILED(result)) {
            logger::warn(
                "Could not create caller-supplied face tint ({}x{}, format {}): {:08X}",
                faceTintWidth,
                faceTintHeight,
                static_cast<std::uint32_t>(faceTintFormat),
                static_cast<std::uint32_t>(result));
            // Drop the pixels so a bad format isn't retried every frame.
            faceTintPixels.clear();
        }
    }
    return true;
}

void Mesh::ResetGpuResources()
{
    for (MeshPart& part : parts) {
        part.ResetGpuResources();
    }
    ReleaseResource(faceTintView);
    if (mesh) {
        ReleaseResource(mesh->SRV);
        ReleaseResource(mesh->texture);
        mesh->mustUpdate = true;
    }
    ReleaseResource(outputTexture);
    ReleaseResource(presentQuery);
    presentPending = false;
}

namespace {
    // Colour added onto the target (ONE, ONE); the target's alpha is kept.
    // Made once per device; a new device (after a reset) gets a new state.
    ID3D11BlendState* AdditiveBlendState(ID3D11DeviceContext* context)
    {
        static ID3D11Device* stateDevice = nullptr;
        static ID3D11BlendState* state = nullptr;
        ID3D11Device* device = nullptr;
        context->GetDevice(&device);
        if (!device) {
            return nullptr;
        }
        if (device != stateDevice) {
            // The old device may be gone; its state is not released through it.
            state = nullptr;
            stateDevice = device;
            D3D11_BLEND_DESC description{};
            D3D11_RENDER_TARGET_BLEND_DESC& target = description.RenderTarget[0];
            target.BlendEnable = TRUE;
            target.SrcBlend = D3D11_BLEND_ONE;
            target.DestBlend = D3D11_BLEND_ONE;
            target.BlendOp = D3D11_BLEND_OP_ADD;
            target.SrcBlendAlpha = D3D11_BLEND_ZERO;
            target.DestBlendAlpha = D3D11_BLEND_ONE;
            target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            if (FAILED(device->CreateBlendState(&description, &state))) {
                state = nullptr;
            }
        }
        device->Release();
        return state;
    }
}

void Mesh::Draw(
    ID3D11DeviceContext* context,
    ID3D11ShaderResourceView* const* fallbackTextures,
    ID3D11Buffer* materialConstantBuffer,
    bool transparentPass)
{
    if (!context || !fallbackTextures || !materialConstantBuffer) {
        return;
    }

    constexpr UINT stride = sizeof(MeshVertex);
    constexpr UINT offset = 0;

    std::vector<MeshPart*> drawParts;
    drawParts.reserve(parts.size());
    for (MeshPart& part : parts) {
        const bool faded = part.opacity < 0.999f;
        const bool transparent = part.alphaMode == MeshAlphaMode::Blend || faded;
        // A see-through part casts no shadow.
        if (shadowCasterPass && faded) {
            continue;
        }
        // The head and body skin overlap at the neck; either one's edge would
        // shadow the other as a thin dark line, so seam skin casts no shadow.
        // Hair casts none either: long hair's strand cards threw ragged dark
        // patches and lines over the chest and arms that the game doesn't show.
        if (shadowCasterPass && (!part.seamLocked.empty() || part.hairMaterial)) {
            continue;
        }
        if (!part.hidden && transparent == transparentPass) {
            drawParts.push_back(&part);
        }
    }

    if (transparentPass) {
        std::sort(drawParts.begin(), drawParts.end(), [this](const MeshPart* left, const MeshPart* right) {
            const RE::NiPoint3 leftCenter = mesh->rotation * (left->center * mesh->scale) + mesh->position;
            const RE::NiPoint3 rightCenter = mesh->rotation * (right->center * mesh->scale) + mesh->position;
            return leftCenter.y < rightCenter.y;
        });
    }

    auto drawPart = [&](MeshPart& part, const MeshOverlay* overlay) {
        if (!part.vertexBuffer || !part.indexBuffer || part.indices.empty() || part.vertices.empty()) {
            return;
        }

        if (part.vertexBufferDirty) {
            D3D11_MAPPED_SUBRESOURCE mappedVertexBuffer{};
            if (SUCCEEDED(context->Map(
                    part.vertexBuffer,
                    0,
                    D3D11_MAP_WRITE_DISCARD,
                    0,
                    &mappedVertexBuffer))) {
                std::memcpy(
                    mappedVertexBuffer.pData,
                    part.vertices.data(),
                    part.vertices.size() * sizeof(MeshVertex));
                context->Unmap(part.vertexBuffer, 0);
                part.vertexBufferDirty = false;
            }
        }

        MeshMaterialConstants materialConstants{};
        materialConstants.alphaThreshold = part.alphaThreshold;
        materialConstants.materialAlpha = part.materialAlpha;
        if (!overlay && part.opacity < 0.999f) {
            // Blended and cut-out parts keep their texture alpha; an opaque
            // part's texture alpha means something else, so a negative value
            // tells the shader to ignore it.
            const float faded = part.materialAlpha * std::max(part.opacity, 0.0f);
            materialConstants.materialAlpha = part.alphaMode == MeshAlphaMode::Blend || part.alphaThreshold >= 0.0f ? faded : -faded;
        }
        materialConstants.blendEnabled = transparentPass ? 1.0f : 0.0f;
        materialConstants.specularStrength = part.specularStrength;
        std::copy(std::begin(part.specularColor), std::end(part.specularColor), materialConstants.specularColor);
        materialConstants.glossiness = part.glossiness;
        std::copy(std::begin(part.emissiveColor), std::end(part.emissiveColor), materialConstants.emissiveColor);
        materialConstants.emissiveMultiple = part.emissiveMultiple;
        std::copy(std::begin(part.tintColor), std::end(part.tintColor), materialConstants.tintColor);
        if (part.faceOrSkin && !part.hairMaterial) {
            materialConstants.skinSoftness = skinSoftness;
            materialConstants.skinSpecularScale = skinSpecularScale;
        } else if (part.hairMaterial) {
            materialConstants.skinSpecularScale = hairSpecularScale;
        }
        if (part.hairMaterial && part.ownHairTint) {
            std::copy(std::begin(part.ownHairTintColor), std::end(part.ownHairTintColor), materialConstants.tintColor);
            materialConstants.directHairTint = 1.0f;
        } else if (part.hairMaterial && hairTintOverride) {
            std::copy(std::begin(hairTint), std::end(hairTint), materialConstants.tintColor);
            materialConstants.directHairTint = 1.0f;
        }
        materialConstants.environmentScale = part.environmentScale * part.environmentMultiplier;
        std::copy(std::begin(part.uvScale), std::end(part.uvScale), materialConstants.uvScale);
        std::copy(std::begin(part.uvOffset), std::end(part.uvOffset), materialConstants.uvOffset);
        materialConstants.parallaxScale = part.parallaxScale;
        materialConstants.backlightPower = part.backlightPower;
        materialConstants.rimlightPower = part.rimlightPower;
        materialConstants.auxiliaryMapMode = part.auxiliaryMapMode;
        materialConstants.hasNormalMap = part.textureViews[TextureSlotIndex(MeshTextureSlot::Normal)] ? 1.0f : 0.0f;
        materialConstants.hasHeightMap = part.textureViews[TextureSlotIndex(MeshTextureSlot::Height)] ? 1.0f : 0.0f;
        materialConstants.hasEnvironmentMap =
            part.environmentEnabled && part.textureViews[TextureSlotIndex(MeshTextureSlot::Environment)] ? 1.0f : 0.0f;
        materialConstants.hasEnvironmentMask =
            part.textureViews[TextureSlotIndex(MeshTextureSlot::EnvironmentMask)] ? 1.0f : 0.0f;
        materialConstants.hasSubsurfaceMap =
            part.textureViews[TextureSlotIndex(MeshTextureSlot::Subsurface)] ? 1.0f : 0.0f;
        materialConstants.hasBacklightMap =
            part.textureViews[TextureSlotIndex(MeshTextureSlot::Backlight)] ? 1.0f : 0.0f;
        materialConstants.hasSpecularMap =
            part.textureViews[TextureSlotIndex(MeshTextureSlot::Specular)] ? 1.0f : 0.0f;
        materialConstants.modelSpaceNormals = part.modelSpaceNormals ? 1.0f : 0.0f;
        materialConstants.useVertexColors = part.useVertexColors ? 1.0f : 0.0f;
        materialConstants.useVertexAlpha = part.useVertexAlpha ? 1.0f : 0.0f;
        materialConstants.emissiveEnabled = part.emissiveEnabled ? 1.0f : 0.0f;
        materialConstants.specularEnabled = part.specularEnabled ? 1.0f : 0.0f;
        materialConstants.hasAuxiliaryMap =
            part.textureViews[TextureSlotIndex(MeshTextureSlot::Glow)] ? 1.0f : 0.0f;
        // A caller-supplied face tint (live actor) wins over a FaceGen file's.
        const bool useCallerFaceTint = faceTintView && IsFaceTintTarget(part);
        const bool hasFaceTintMap =
            useCallerFaceTint || part.textureViews[TextureSlotIndex(MeshTextureSlot::FaceTint)] != nullptr;
        materialConstants.hasFaceTintMap = hasFaceTintMap ? 1.0f : 0.0f;
        materialConstants.faceOrSkin = part.faceOrSkin ? 1.0f : 0.0f;
        materialConstants.hairMaterial = part.hairMaterial ? 1.0f : 0.0f;
        materialConstants.doubleSided = part.doubleSided || part.hairMaterial ? 1.0f : 0.0f;
        materialConstants.skinTinted = part.skinTinted ? 1.0f : 0.0f;
        materialConstants.useBodyTint =
            mesh->useBodyTint &&
                    (part.skinTinted || (part.faceOrSkin && !hasFaceTintMap))
                ? 1.0f
                : 0.0f;
        std::copy(
            std::begin(mesh->bodyTintColor),
            std::end(mesh->bodyTintColor),
            materialConstants.bodyTintColor);
        // Dyes replace the shape's own tint; real skin keeps the skin tone.
        if (part.dyeMode == 1 && !part.skinTinted) {
            materialConstants.useBodyTint = 1.0f;
            std::copy(std::begin(part.dyeColor), std::end(part.dyeColor), materialConstants.bodyTintColor);
        } else if (part.dyeMode == 2) {
            materialConstants.directHairTint = 1.0f;
            std::copy(std::begin(part.dyeColor), std::end(part.dyeColor), materialConstants.tintColor);
        }
        if (overlay) {
            // An overlay is its texture blended over the lit part: the part's
            // normals and lighting maps, none of its tints or extra maps.
            materialConstants.alphaThreshold = -1.0f;
            materialConstants.materialAlpha = overlay->alpha;
            materialConstants.blendEnabled = 1.0f;
            materialConstants.hasFaceTintMap = 0.0f;
            materialConstants.skinTinted = 0.0f;
            materialConstants.hasHeightMap = 0.0f;
            materialConstants.parallaxScale = 0.0f;
            materialConstants.auxiliaryMapMode = 0.0f;
            materialConstants.hasAuxiliaryMap = 0.0f;
            materialConstants.hasSubsurfaceMap = 0.0f;
            materialConstants.hasBacklightMap = 0.0f;
            materialConstants.emissiveEnabled = 0.0f;
            materialConstants.hasEnvironmentMap = 0.0f;
            materialConstants.useVertexColors = 0.0f;
            materialConstants.directHairTint = 0.0f;
            materialConstants.useBodyTint = 0.0f;
            if ((overlay->flags & MeshOverlayFlagRgbTint) != 0) {
                materialConstants.useBodyTint = 1.0f;
                std::copy(std::begin(overlay->tint), std::end(overlay->tint), materialConstants.bodyTintColor);
            } else if ((overlay->flags & MeshOverlayFlagMultiplyTint) != 0) {
                materialConstants.directHairTint = 1.0f;
                std::copy(std::begin(overlay->tint), std::end(overlay->tint), materialConstants.tintColor);
            }
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(materialConstantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            return;
        }
        std::memcpy(mapped.pData, &materialConstants, sizeof(materialConstants));
        context->Unmap(materialConstantBuffer, 0);

        ID3D11Buffer* vertexBuffer = part.vertexBuffer;
        context->IASetVertexBuffers(0, 1, &vertexBuffer, &stride, &offset);
        context->IASetIndexBuffer(part.indexBuffer, DXGI_FORMAT_R16_UINT, 0);

        std::array<ID3D11ShaderResourceView*, MeshTextureSlotCount> textureViews{};
        for (std::size_t textureIndex = 0; textureIndex < MeshTextureSlotCount; ++textureIndex) {
            textureViews[textureIndex] = part.textureViews[textureIndex]
                ? part.textureViews[textureIndex]
                : fallbackTextures[textureIndex];
        }
        if (useCallerFaceTint) {
            textureViews[TextureSlotIndex(MeshTextureSlot::FaceTint)] = faceTintView;
        }
        if (overlay) {
            textureViews[TextureSlotIndex(MeshTextureSlot::Diffuse)] = overlay->view;
        }
        context->PSSetShaderResources(0, static_cast<UINT>(textureViews.size()), textureViews.data());
        ID3D11BlendState* restoreBlend = nullptr;
        float restoreFactor[4]{};
        UINT restoreMask = 0xFFFFFFFF;
        ID3D11BlendState* additiveState = transparentPass && part.additive && !overlay ? AdditiveBlendState(context) : nullptr;
        if (additiveState) {
            context->OMGetBlendState(&restoreBlend, restoreFactor, &restoreMask);
            context->OMSetBlendState(additiveState, nullptr, 0xFFFFFFFF);
        }
        context->DrawIndexed(static_cast<UINT>(part.indices.size()), 0, 0);
        if (additiveState) {
            context->OMSetBlendState(restoreBlend, restoreFactor, restoreMask);
            if (restoreBlend) {
                restoreBlend->Release();
            }
        }
    };

    // Overlays (makeup, tattoos) go first in the blended pass: on the opaque
    // skin under them, and under blended hair and cloth drawn after.
    if (transparentPass && !shadowCasterPass) {
        for (MeshPart& part : parts) {
            if (part.hidden || part.overlays.empty() || part.alphaMode == MeshAlphaMode::Blend || part.opacity < 0.999f) {
                continue;
            }
            for (const MeshOverlay& overlay : part.overlays) {
                if (overlay.view && overlay.alpha > 0.0f) {
                    drawPart(part, &overlay);
                }
            }
        }
    }
    for (MeshPart* partPointer : drawParts) {
        drawPart(*partPointer, nullptr);
    }
}


// ---- Extension level 14 (Tabletop Figures) ----

bool Mesh::SetMorphAdditive(const char* triPath, const char* morphName, float value)
{
    if (!mesh || !triPath || !triPath[0] || !morphName || !morphName[0] || !std::isfinite(value)) {
        return false;
    }
    TriMorph morph;
    if (!ReadTriMorph(triPath, morphName, morph)) {
        return false;
    }
    MeshPart* matchingPart = nullptr;
    double bestError = std::numeric_limits<double>::max();
    for (MeshPart& part : parts) {
        if (!part.faceGenPart ||
            part.morphSourcePositions.size() != morph.basePositions.size() ||
            part.morphBaseVertices.size() != morph.deltas.size()) {
            continue;
        }
        double error = 0.0;
        for (std::size_t vertexIndex = 0; vertexIndex < morph.basePositions.size(); ++vertexIndex) {
            const RE::NiPoint3 difference = part.morphSourcePositions[vertexIndex] - morph.basePositions[vertexIndex];
            error += static_cast<double>(difference.x) * difference.x + static_cast<double>(difference.y) * difference.y +
                     static_cast<double>(difference.z) * difference.z;
        }
        if (error < bestError) {
            bestError = error;
            matchingPart = &part;
        }
    }
    if (!matchingPart) {
        logger::warn("Could not match TRI morph {} from {} to a FaceGen mesh part", morphName, triPath);
        return false;
    }
    const std::size_t partIndex = static_cast<std::size_t>(matchingPart - parts.data());
    const std::string key = Lowercase(std::string(triPath) + "|" + morphName);
    const float morphValue = std::clamp(value, 0.0f, 1.0f);
    if (morphValue <= 0.0f) {
        if (const auto found = additiveMorphs.find(partIndex); found != additiveMorphs.end()) {
            found->second.erase(key);
        }
    } else {
        for (RE::NiPoint3& delta : morph.deltas) {
            delta *= morphValue;
        }
        additiveMorphs[partIndex][key] = std::move(morph.deltas);
    }
    // Re-apply on top of the part's current base (live face or TRI morphs).
    const auto base = partBaseDeltas.find(partIndex);
    const std::vector<RE::NiPoint3> baseDeltas = base != partBaseDeltas.end() && base->second.size() == matchingPart->morphBaseVertices.size()
        ? base->second
        : std::vector<RE::NiPoint3>(matchingPart->morphBaseVertices.size());
    return ApplyMorphDeltas(*matchingPart, baseDeltas);
}

bool Mesh::FreezeLiveFace()
{
    if (!mesh) {
        return false;
    }
    // The live shape stays in the parts (it's their current base); stop copying.
    faceMorphActor.reset();
    return true;
}

std::uint32_t Mesh::AttachNifToBone(const char* nifPath, const char* boneName, const MeshRenderingFrameworkAPI::BoneTransform* offset)
{
    if (!mesh || !nifPath || !nifPath[0] || !boneName || !boneName[0]) {
        return 0;
    }
    // Load as a worn piece: no inventory rotation, so its vertices are in the
    // NIF's own space (re-centred on its bounds, undone below).
    loadingOutfitComponent = true;
    Mesh component(nifPath, 16, 16);
    loadingOutfitComponent = false;
    if (!component.IsValid() || component.parts.empty()) {
        logger::warn("AttachNifToBone: could not load {}", nifPath);
        return 0;
    }
    MeshRenderingFrameworkAPI::BoneTransform identity{};
    identity.rotation[3] = 1.0f;
    identity.scale[0] = identity.scale[1] = identity.scale[2] = 1.0f;
    const MeshBoneFrame offsetFrame = CreateBoneFrame(offset ? *offset : identity);
    MeshBoneFrame bindFrame;
    bindFrame.axisX = {1.0f, 0.0f, 0.0f};
    bindFrame.axisY = {0.0f, 1.0f, 0.0f};
    bindFrame.axisZ = {0.0f, 0.0f, 1.0f};

    const std::uint32_t id = nextAttachmentId++;
    const std::string key = std::format("attach:{}:{}", id, NormalizeNifPath(nifPath));
    for (MeshPart& part : component.parts) {
        if (part.vertices.empty()) {
            continue;
        }
        // Rigid on the bone: one bone, full weight, bind frame = identity, so
        // posing puts the bone-local vertices at the bone's posed frame.
        for (MeshVertex& vertex : part.vertices) {
            const RE::NiPoint3 local{vertex.position[0] + component.animationCenter.x, vertex.position[1] + component.animationCenter.y,
                                     vertex.position[2] + component.animationCenter.z};
            const RE::NiPoint3 position = ApplyBoneFrame(offsetFrame, local, false);
            vertex.position[0] = position.x;
            vertex.position[1] = position.y;
            vertex.position[2] = position.z;
            const RE::NiPoint3 normal = NormalizeDirection(ApplyBoneFrame(offsetFrame, {vertex.normal[0], vertex.normal[1], vertex.normal[2]}, true));
            vertex.normal[0] = normal.x;
            vertex.normal[1] = normal.y;
            vertex.normal[2] = normal.z;
            const RE::NiPoint3 tangent = NormalizeDirection(ApplyBoneFrame(offsetFrame, {vertex.tangent[0], vertex.tangent[1], vertex.tangent[2]}, true));
            vertex.tangent[0] = tangent.x;
            vertex.tangent[1] = tangent.y;
            vertex.tangent[2] = tangent.z;
        }
        part.sourcePath = key;
        part.faceGenPart = false;
        part.morphBaseVertices.clear();
        part.morphSourcePositions.clear();
        part.morphToBindBoneFrames.clear();
        part.skinWeightOffsets.clear();
        part.boneVertexLists.clear();
        part.skinBoneNames = {boneName};
        part.bindBoneFrames = {bindFrame};
        part.skinWeights.clear();
        part.skinWeights.reserve(part.vertices.size());
        for (std::uint32_t index = 0; index < part.vertices.size(); ++index) {
            part.skinWeights.push_back({index, 0, 1.0f});
        }
        part.bindVertices = part.vertices;
        part.center = {};
        part.ResetGpuResources();
        parts.push_back(std::move(part));
    }
    partSkinDirty.resize(parts.size(), 1);
    lastLiveFacePositions.clear();
    // Into the current pose at once.
    if (lastPose.valid) {
        lastPoseNamePointers.resize(lastPose.names.size());
        for (std::size_t index = 0; index < lastPose.names.size(); ++index) {
            lastPoseNamePointers[index] = lastPose.names[index].c_str();
        }
        const bool previousDirtyOnly = reskinDirtyOnly;
        reskinDirtyOnly = true;
        SetBoneLocalPose(lastPoseNamePointers.data(), lastPose.parents.data(), lastPose.transforms.data(),
                         static_cast<std::uint32_t>(lastPoseNamePointers.size()));
        reskinDirtyOnly = previousDirtyOnly;
    }
    mesh->mustUpdate = true;
    logger::info("Attached {} to bone '{}' (attachment {})", nifPath, boneName, id);
    return id;
}

bool Mesh::DetachNif(std::uint32_t attachmentId)
{
    if (!mesh) {
        return false;
    }
    const std::string prefix = attachmentId ? std::format("attach:{}:", attachmentId) : std::string("attach:");
    // Nothing to detach: leave the parts alone (moving them out first would empty them all).
    if (std::none_of(parts.begin(), parts.end(), [&](const MeshPart& part) { return part.sourcePath.rfind(prefix, 0) == 0; })) {
        return false;
    }
    const std::size_t before = parts.size();
    std::vector<std::uint8_t> keptDirty;
    std::vector<MeshPart> kept;
    kept.reserve(parts.size());
    for (std::size_t index = 0; index < parts.size(); ++index) {
        if (parts[index].sourcePath.rfind(prefix, 0) == 0) {
            continue;
        }
        keptDirty.push_back(index < partSkinDirty.size() ? partSkinDirty[index] : 1);
        kept.push_back(std::move(parts[index]));
    }
    if (kept.size() == before) {
        return false;
    }
    // Attachments sit after every loaded part, so the other parts keep their indices.
    parts = std::move(kept);
    partSkinDirty = std::move(keptDirty);
    lastLiveFacePositions.clear();
    mesh->mustUpdate = true;
    return true;
}

bool Mesh::GetBoneRenderPosition(const char* boneName, RE::NiPoint3* position) const
{
    if (!mesh || !boneName || !boneName[0] || !position) {
        return false;
    }
    if (lastPose.valid) {
        std::vector<MeshBoneFrame> globals(lastPose.transforms.size());
        for (std::size_t index = 0; index < lastPose.transforms.size(); ++index) {
            MeshBoneFrame frame = CreateBoneFrame(lastPose.transforms[index]);
            const std::int16_t parent = index < lastPose.parents.size() ? lastPose.parents[index] : -1;
            if (parent >= 0 && static_cast<std::size_t>(parent) < index) {
                frame = ComposeBoneFrames(globals[parent], frame);
            }
            globals[index] = frame;
            if (index < lastPose.names.size() && lastPose.names[index] == boneName) {
                *position = RotateBoneFrame(animationRotation, frame).origin - animationCenter;
                return true;
            }
        }
    }
    RE::NiPoint3 rest;
    if (!GetBoneRestPosition(boneName, &rest)) {
        return false;
    }
    *position = animationRotation * rest - animationCenter;
    return true;
}
