#include "RenderManager.h"

#include <DirectXMath.h>
#include <DirectXTex.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace
{
    template <class T>
    void ReleaseResource(T*& resource)
    {
        if (resource) {
            resource->Release();
            resource = nullptr;
        }
    }

    bool CreatePrivateDevice(
        ID3D11Device* presentationDevice,
        ID3D11Device** privateDevice,
        ID3D11DeviceContext** privateContext)
    {
        if (!presentationDevice || !privateDevice || !privateContext) {
            return false;
        }

        *privateDevice = nullptr;
        *privateContext = nullptr;

        IDXGIDevice* dxgiDevice = nullptr;
        HRESULT result = presentationDevice->QueryInterface(
            __uuidof(IDXGIDevice),
            reinterpret_cast<void**>(&dxgiDevice));
        if (FAILED(result)) {
            return false;
        }

        IDXGIAdapter* adapter = nullptr;
        result = dxgiDevice->GetAdapter(&adapter);
        ReleaseResource(dxgiDevice);
        if (FAILED(result) || !adapter) {
            ReleaseResource(adapter);
            return false;
        }

        const D3D_FEATURE_LEVEL featureLevel = presentationDevice->GetFeatureLevel();
        result = D3D11CreateDevice(
            adapter,
            D3D_DRIVER_TYPE_UNKNOWN,
            nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            &featureLevel,
            1,
            D3D11_SDK_VERSION,
            privateDevice,
            nullptr,
            privateContext);
        ReleaseResource(adapter);
        if (FAILED(result)) {
            ReleaseResource(*privateContext);
            ReleaseResource(*privateDevice);
            return false;
        }
        return true;
    }

    struct SceneConstants {
        DirectX::XMFLOAT4X4 worldViewProjection;
        DirectX::XMFLOAT4X4 world;
        DirectX::XMFLOAT4 cameraPosition;
        DirectX::XMFLOAT4 lightDirections[MeshLightLimit];
        DirectX::XMFLOAT4 lightColors[MeshLightLimit];
        DirectX::XMFLOAT4 ambientColor;
        DirectX::XMFLOAT4X4 lightViewProjections[MeshLightLimit];
        DirectX::XMFLOAT4 shadowParameters;
        DirectX::XMFLOAT4 renderParameters;
        DirectX::XMFLOAT4 toneParameters;
    };

    static_assert(sizeof(SceneConstants) == 976);

    constexpr UINT shadowMapResolution = 1024;
    constexpr std::size_t shadowLightCount = MeshLightLimit;

    constexpr const char* vertexShaderSource = R"(
        cbuffer SceneConstants : register(b0)
        {
            row_major float4x4 worldViewProjection;
            row_major float4x4 world;
        };

        struct VertexInput
        {
            float3 position : POSITION;
            float3 normal : NORMAL;
            float4 tangent : TANGENT;
            float2 uv : TEXCOORD0;
            float4 color : COLOR0;
            float3 skinAxisX : TEXCOORD2;
            float3 skinAxisY : TEXCOORD3;
        };

        struct PixelInput
        {
            float4 position : SV_POSITION;
            float3 worldPosition : TEXCOORD1;
            float3 normal : NORMAL;
            float4 tangent : TANGENT;
            float2 uv : TEXCOORD0;
            float4 color : COLOR0;
            float3 skinAxisX : TEXCOORD2;
            float3 skinAxisY : TEXCOORD3;
        };

        PixelInput main(VertexInput input)
        {
            PixelInput output;
            output.position = mul(float4(input.position, 1.0f), worldViewProjection);
            output.worldPosition = mul(float4(input.position, 1.0f), world).xyz;
            output.normal = normalize(mul(input.normal, (float3x3)world));
            output.tangent.xyz = normalize(mul(input.tangent.xyz, (float3x3)world));
            output.tangent.w = input.tangent.w;
            output.skinAxisX = input.skinAxisX;
            output.skinAxisY = input.skinAxisY;
            output.uv = input.uv;
            output.color = input.color;
            return output;
        }
    )";

    constexpr const char* pixelShaderSource = R"(
        Texture2D diffuseTexture : register(t0);
        Texture2D normalTexture : register(t1);
        Texture2D auxiliaryTexture : register(t2);
        Texture2D heightTexture : register(t3);
        TextureCube environmentTexture : register(t4);
        Texture2D environmentMaskTexture : register(t5);
        Texture2D subsurfaceTexture : register(t6);
        Texture2D backlightTexture : register(t7);
        Texture2D specularTexture : register(t8);
        Texture2D faceTintTexture : register(t9);
        Texture2DArray<float> shadowTexture : register(t10);
        SamplerState materialSampler : register(s0);
        SamplerComparisonState shadowSampler : register(s1);

        cbuffer SceneConstants : register(b0)
        {
            row_major float4x4 worldViewProjection;
            row_major float4x4 world;
            float4 cameraPosition;
            float4 lightDirections[8];
            float4 lightColors[8];
            float4 ambientColor;
            row_major float4x4 lightViewProjections[8];
            float4 shadowParameters;
            float4 renderParameters;
            float4 toneParameters;
        };

        cbuffer MaterialConstants : register(b1)
        {
            float alphaThreshold;
            float materialAlpha;
            float blendEnabled;
            float specularStrength;
            float3 specularColor;
            float glossiness;
            float3 emissiveColor;
            float emissiveMultiple;
            float3 tintColor;
            float environmentScale;
            float2 uvScale;
            float2 uvOffset;
            float parallaxScale;
            float backlightPower;
            float rimlightPower;
            float auxiliaryMapMode;
            float hasNormalMap;
            float hasHeightMap;
            float hasEnvironmentMap;
            float hasEnvironmentMask;
            float hasSubsurfaceMap;
            float hasBacklightMap;
            float hasSpecularMap;
            float modelSpaceNormals;
            float useVertexColors;
            float useVertexAlpha;
            float emissiveEnabled;
            float specularEnabled;
            float hasAuxiliaryMap;
            float hasFaceTintMap;
            float faceOrSkin;
            float hairMaterial;
            float skinTinted;
            float useBodyTint;
            float directHairTint;
            float skinSoftness;
            float3 bodyTintColor;
            float skinSpecularScale;
            float doubleSided;
            float3 materialPadding;
        };

        static float viewingBackFace = 0.0f;  // set per pixel in main
        // Shadow lookups start a little off the surface along its normal
        // (toneParameters.z = one shadow texel in world units), so skin at a
        // grazing angle to the light doesn't shadow itself in streaks.
        static float3 shadowOffset = float3(0.0f, 0.0f, 0.0f);  // set per pixel in main

        struct PixelInput
        {
            float4 position : SV_POSITION;
            float3 worldPosition : TEXCOORD1;
            float3 normal : NORMAL;
            float4 tangent : TANGENT;
            float2 uv : TEXCOORD0;
            float4 color : COLOR0;
            float3 skinAxisX : TEXCOORD2;
            float3 skinAxisY : TEXCOORD3;
        };

        float3 EvaluateLight(
            float3 normal,
            float3 viewDirection,
            float3 worldPosition,
            float3 albedo,
            float specularMask,
            uint lightIndex)
        {
            float3 lightDirection = normalize(lightDirections[lightIndex].xyz);
            // Skin can wrap light past the terminator, a cheap stand-in for
            // subsurface scattering that softens the hard Lambert shadow edge.
            // Hair cards face every which way; wrap the light around them so
            // strands aren't lit only where a card happens to face the light.
            float wrap = hairMaterial > 0.5f ? 0.6f : skinSoftness;
            float diffuseAmount = wrap > 0.0f
                ? saturate((dot(normal, lightDirection) + wrap) / (1.0f + wrap))
                : saturate(dot(normal, lightDirection));
            float3 halfVector = normalize(lightDirection + viewDirection);
            float normalHalf = saturate(dot(normal, halfVector));
            float specularPower = max(glossiness, 1.0f);
            float specularAmount = pow(normalHalf, specularPower);
            if (faceOrSkin > 0.5f) {
                // Skyrim's skin glossiness does not map directly to a
                // Blinn-Phong exponent. Blend in a broader lobe so the low-valued
                // external skin lighting map still produces a visible highlight.
                float broadSpecular = pow(normalHalf, max(specularPower * 0.25f, 4.0f));
                specularAmount = lerp(specularAmount, broadSpecular, 0.6f);
            }
            float3 diffuseLight = albedo * diffuseAmount;
            float3 specularLight = specularColor * specularStrength * specularMask * specularAmount * skinSpecularScale;

            float4 shadowPosition = mul(float4(worldPosition + shadowOffset, 1.0f), lightViewProjections[lightIndex]);
            float3 shadowProjection = shadowPosition.xyz / shadowPosition.w;
            float2 shadowUv = float2(
                shadowProjection.x * 0.5f + 0.5f,
                -shadowProjection.y * 0.5f + 0.5f);
            float shadowAmount = 1.0f;
            const uint debugFlags = (uint)(toneParameters.w + 0.5f);  // 1 = no shadows, 2 = no normal maps
            if ((debugFlags & 1u) == 0u && shadowProjection.z >= 0.0f && shadowProjection.z <= 1.0f &&
                all(shadowUv >= 0.0f) && all(shadowUv <= 1.0f)) {
                float comparisonDepth = shadowProjection.z -
                    shadowParameters.z -
                    shadowParameters.w * (1.0f - diffuseAmount);
                shadowAmount = 0.0f;
                [unroll]
                for (int shadowY = -1; shadowY <= 1; ++shadowY) {
                    [unroll]
                    for (int shadowX = -1; shadowX <= 1; ++shadowX) {
                        float2 shadowOffset = float2(shadowX, shadowY) *
                            shadowParameters.x * shadowParameters.y;
                        shadowAmount += shadowTexture.SampleCmpLevelZero(
                            shadowSampler,
                            float3(shadowUv + shadowOffset, lightIndex),
                            comparisonDepth);
                    }
                }
                shadowAmount /= 9.0f;
                if (hairMaterial > 0.5f) {
                    // Stacked hair layers would shadow each other almost to
                    // black; the game's hair barely self-shadows.
                    shadowAmount = lerp(1.0f, shadowAmount, 0.25f);
                }
                if (viewingBackFace > 0.5f) {
                    // Inside surfaces (the body's neck tube behind the head's
                    // neck, collar linings) sit in the shadow of whatever is in
                    // front of them and read as dark seams; the game never shows
                    // them at all, so light them like the skin around them.
                    shadowAmount = 1.0f;
                }
            }
            return (diffuseLight + specularLight) *
                lightColors[lightIndex].rgb * lightColors[lightIndex].a * shadowAmount;
        }

        // Colour textures are sampled as sRGB (linear values); Skyrim's tint
        // maths is defined on gamma-space values, so convert around it.
        float3 LinearToGamma(float3 color)
        {
            return pow(max(color, 0.0f), 1.0f / 2.2f);
        }

        float3 GammaToLinear(float3 color)
        {
            return pow(max(color, 0.0f), 2.2f);
        }

        // base^2 + 2*tint*base*(1 - base): leaves base unchanged at tint 0.5.
        float3 FaceGenOverlay(float3 baseColor, float3 tint)
        {
            float3 tinted = tint * baseColor * 2.0f;
            tinted -= tinted * baseColor;
            return baseColor * baseColor + tinted;
        }

)"
    R"(        float4 main(PixelInput input, bool frontFacing : SV_IsFrontFace) : SV_TARGET
        {
            // Single-sided meshes: skip faces seen from behind, as the game
            // culls them (otherwise a collar's inside shows as a black line).
            // Decided from the triangle itself, oriented to agree with the
            // vertex normals, so it doesn't depend on the winding convention.
            float3 faceNormal = cross(ddx(input.worldPosition), ddy(input.worldPosition));
            // Model-space normal maps (bodies) are the real surface direction;
            // the game ignores such meshes' vertex normals, and some bodies
            // ship regions of them flipped. Orient by the map there, or those
            // regions are taken as back faces and lit inverted (ragged light
            // and dark patches that stick to the skin).
            float3 orientNormal = input.normal;
            float3 mapNormalWorld = float3(0.0f, 0.0f, 0.0f);
            const bool useModelSpaceMap = hasNormalMap > 0.5f && modelSpaceNormals > 0.5f &&
                (((uint)(toneParameters.w + 0.5f)) & 2u) == 0u;
            if (useModelSpaceMap) {
                float3 mapped = normalize(normalTexture.Sample(materialSampler, input.uv * uvScale + uvOffset).xzy * 2.0f - 1.0f);
                float3 mapAxisX = normalize(input.skinAxisX);
                float3 mapAxisY = normalize(input.skinAxisY);
                mapped = mapped.x * mapAxisX + mapped.y * mapAxisY + mapped.z * cross(mapAxisX, mapAxisY);
                mapNormalWorld = normalize(mul(mapped, (float3x3)world));
                orientNormal = mapNormalWorld;
            }
            float3 vertexNormal = normalize(input.normal);
            if (useModelSpaceMap && dot(vertexNormal, mapNormalWorld) < 0.0f) {
                vertexNormal = -vertexNormal;
            }
            if (dot(faceNormal, orientNormal) < 0.0f) {
                faceNormal = -faceNormal;
            }
            bool seenFromBehind = dot(faceNormal, cameraPosition.xyz - input.worldPosition) < 0.0f;
            viewingBackFace = seenFromBehind ? 1.0f : 0.0f;
            // Faces whose normals point away from the camera (the inside of a
            // collar, hair cards, cloth with flipped normals) are lit from the
            // side being seen, instead of drawing them black or skipping them.
            float faceSign = seenFromBehind ? -1.0f : 1.0f;
            float3 geometricNormal = vertexNormal * faceSign;
            shadowOffset = geometricNormal * toneParameters.z * 2.0f;
            float3 tangent = normalize(input.tangent.xyz - geometricNormal * dot(input.tangent.xyz, geometricNormal));
            float3 bitangent = normalize(cross(geometricNormal, tangent)) * input.tangent.w;
            float3x3 tangentToWorld = float3x3(tangent, bitangent, geometricNormal);
            float3 viewDirection = normalize(cameraPosition.xyz - input.worldPosition);

            float2 uv = input.uv * uvScale + uvOffset;
            if (hasHeightMap > 0.5f && parallaxScale > 0.0f) {
                float3 tangentView = mul(tangentToWorld, viewDirection);
                float height = heightTexture.Sample(materialSampler, uv).r - 0.5f;
                uv -= tangentView.xy * (height * parallaxScale / max(abs(tangentView.z), 0.2f));
            }

            float4 diffuseSample = diffuseTexture.Sample(materialSampler, uv);
            float3 vertexRgb = lerp(float3(1.0f, 1.0f, 1.0f), input.color.rgb, useVertexColors);
            float vertexAlpha = lerp(1.0f, input.color.a, useVertexAlpha);
            float3 albedo = diffuseSample.rgb * vertexRgb;
            // Negative materialAlpha: an opaque part faded by IMesh_SetShapeOpacity, texture alpha ignored.
            float alpha = (materialAlpha < 0.0f ? 1.0f : diffuseSample.a) * vertexAlpha * abs(materialAlpha);
            // Skyrim's alpha test keeps alpha *greater* than the threshold, so
            // a threshold of 0 still cuts fully transparent texels (eyelash
            // strips, hair card edges). Opaque parts use -1 and never clip.
            clip(alpha - alphaThreshold - (alphaThreshold >= 0.0f ? 0.002f : 0.0f));

            float4 normalSample = normalTexture.Sample(materialSampler, uv);
            float3 normal = geometricNormal;
            if (hasNormalMap > 0.5f && (((uint)(toneParameters.w + 0.5f)) & 2u) == 0u) {
                if (modelSpaceNormals > 0.5f) {
                    // Skyrim model-space normal textures store the mesh Y and Z
                    // components in the blue and green channels respectively.
                    // (Sampled above at the unparallaxed uv; bodies have no
                    // height map.) The map is in bind-pose model space, turned
                    // with the skin pose before the object transform.
                    float3 mappedNormal = normalize(normalSample.xzy * 2.0f - 1.0f);
                    float3 axisX = normalize(input.skinAxisX);
                    float3 axisY = normalize(input.skinAxisY);
                    mappedNormal = mappedNormal.x * axisX + mappedNormal.y * axisY + mappedNormal.z * cross(axisX, axisY);
                    normal = normalize(mul(mappedNormal, (float3x3)world)) * faceSign;
                } else {
                    float2 mappedXY = normalSample.xy * 2.0f - 1.0f;
                    float mappedZ = sqrt(saturate(1.0f - dot(mappedXY, mappedXY)));
                    normal = normalize(mul(float3(mappedXY, mappedZ), tangentToWorld));
                }
            }

            float4 auxiliary = auxiliaryTexture.Sample(materialSampler, uv);
            bool rgbSkinTint = useBodyTint > 0.5f;
            if (directHairTint > 0.5f) {
                // Skyrim's HairTint shader: the vertex colour's green channel
                // blends from white to the actor's hair colour, replacing the
                // vertex colour multiply. tintColor is gamma-space.
                float3 hairTint = lerp(float3(1.0f, 1.0f, 1.0f), tintColor, input.color.g);
                albedo = diffuseSample.rgb * GammaToLinear(hairTint);
            } else if (!rgbSkinTint && auxiliaryMapMode > 1.5f && auxiliaryMapMode < 2.5f) {
                albedo *= lerp(float3(1.0f, 1.0f, 1.0f), tintColor, auxiliary.r);
            } else if (auxiliaryMapMode > 3.5f && hasSubsurfaceMap > 0.5f) {
                float grayscaleMask = subsurfaceTexture.Sample(materialSampler, uv).r;
                albedo *= lerp(float3(1.0f, 1.0f, 1.0f), tintColor, grayscaleMask);
            }
            if (hasFaceTintMap > 0.5f) {
                // Skyrim's FaceGen shader: the tint mask overlays the base skin
                // diffuse (neutral at mid-grey), in gamma space. The FaceGen
                // detail map is not available here and is treated as neutral.
                float3 faceTint = faceTintTexture.Sample(materialSampler, uv).rgb;
                albedo = GammaToLinear(FaceGenOverlay(LinearToGamma(albedo), LinearToGamma(faceTint)));
            }
            if (rgbSkinTint) {
                // Skyrim's FaceGen-RGB-tint shader (body skin): the same overlay
                // with the actor's skin colour, scaled by 1.01 as the game does.
                albedo = GammaToLinear(1.01f * FaceGenOverlay(LinearToGamma(albedo), bodyTintColor));
            }

            float specularMask = hasSpecularMap > 0.5f
                ? specularTexture.Sample(materialSampler, uv).r
                : (hasNormalMap > 0.5f ? normalSample.a : 1.0f);
            if (faceOrSkin > 0.5f && hasSpecularMap > 0.5f) {
                // Skin lighting maps contain low-valued variation over a
                // dielectric base reflectance, rather than the complete F0.
                specularMask = lerp(0.04f, 1.0f, saturate(specularMask));
            }
            specularMask *= specularEnabled;

            float3 color = albedo * ambientColor.rgb;
            [loop]
            for (uint lightIndex = 0; lightIndex < (uint)renderParameters.y; ++lightIndex) {
                color += EvaluateLight(
                    normal,
                    viewDirection,
                    input.worldPosition,
                    albedo,
                    specularMask,
                    lightIndex);
            }

            float backFacingLight = renderParameters.y > 0.5f
                ? saturate(dot(-normal, normalize(lightDirections[0].xyz)))
                : 0.0f;
            if (hasSubsurfaceMap > 0.5f && auxiliaryMapMode < 3.5f) {
                color += subsurfaceTexture.Sample(materialSampler, uv).rgb * albedo * backFacingLight * 0.35f;
            }
            if (hasBacklightMap > 0.5f) {
                color += backlightTexture.Sample(materialSampler, uv).rgb * backFacingLight * max(backlightPower, 0.25f);
            }

            float rim = pow(1.0f - saturate(dot(normal, viewDirection)), max(rimlightPower, 0.01f));
            if (auxiliaryMapMode > 2.5f) {
                color += auxiliary.rgb * albedo * rim * 0.3f;
            }
            if (emissiveEnabled > 0.5f) {
                float useGlowTexture = hasAuxiliaryMap *
                    (((auxiliaryMapMode > 0.5f && auxiliaryMapMode < 1.5f) || auxiliaryMapMode > 3.5f) ? 1.0f : 0.0f);
                if (useGlowTexture > 0.5f) {
                    color += auxiliary.rgb * emissiveColor * emissiveMultiple;
                } else {
                    // Own-emit without a glow map: Skyrim adds the emit colour to
                    // the incoming light, so it scales with the surface colour.
                    // Adding it as flat white washed dark materials (eye irises)
                    // out to grey-blue.
                    color += albedo * emissiveColor * emissiveMultiple;
                }
            }

            if (hasEnvironmentMap > 0.5f) {
                float3 reflectionDirection = reflect(-viewDirection, normal);
                float3 environment = environmentTexture.Sample(materialSampler, reflectionDirection).rgb;
                float environmentMask = hasEnvironmentMask > 0.5f
                    ? environmentMaskTexture.Sample(materialSampler, uv).r
                    : 1.0f;
                float fresnel = pow(1.0f - saturate(dot(normal, viewDirection)), 5.0f);
                color += environment * environmentMask * environmentScale * lerp(0.25f, 1.0f, fresnel);
            }

            float outputAlpha = blendEnabled > 0.5f ? alpha : 1.0f;
            // Lift UI midtones without applying a per-channel tone curve, which
            // would wash out the material colors. A luminance-space Reinhard
            // curve preserves both hue and shading above 1.0 instead of clipping
            // bright skin/tint materials to a single flat value.
            float3 positiveColor = max(color * renderParameters.x, 0.0f);
            float luminance = max(dot(positiveColor, float3(0.2126f, 0.7152f, 0.0722f)), 0.0f);
            float mappedLuminance = luminance / (1.0f + luminance);
            float displayLuminance = pow(mappedLuminance, 1.0f / 2.2f);
            float3 displayColor = luminance > 0.0f
                ? saturate(positiveColor * (displayLuminance / luminance))
                : float3(0.0f, 0.0f, 0.0f);
            float displaySaturation = faceOrSkin > 0.5f ? 0.5f : 0.5f;
            displayColor = lerp(displayLuminance.xxx, displayColor, displaySaturation);
            if (renderParameters.z > 0.0f) {
                // Caller-selected grading: keep the luminance tone curve, but
                // encode each channel to gamma so hue and saturation survive,
                // then apply the requested saturation and contrast.
                float3 mappedColor = luminance > 0.0f
                    ? positiveColor * (mappedLuminance / luminance)
                    : float3(0.0f, 0.0f, 0.0f);
)"
    R"(                // Tone curves: 0 soft, 1 filmic, 2 cinematic, 3 golden hour,
                // 4 nordic, 5 painterly, 6 noir, 7 vivid, 8 faded film.
                int curve = (int)(toneParameters.x + 0.5f);
                if (curve == 1 || curve == 3 || curve == 4 || curve == 6) {
                    // Filmic (ACES fit): a toe that keeps shadows dark and a
                    // per-channel shoulder, so dark and saturated materials
                    // don't flatten to grey the way the luminance curve does.
                    float3 x = positiveColor * 0.6f;
                    mappedColor = (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f);
                } else if (curve == 2 || curve == 5 || curve == 7 || curve == 8) {
                    // Hable's filmic curve: a longer, gentler shoulder that keeps
                    // detail in bright skin and metal.
                    float3 x = positiveColor * 3.0f;
                    float3 hable = ((x * (0.15f * x + 0.05f) + 0.004f) / (x * (0.15f * x + 0.50f) + 0.06f)) - 0.0667f;
                    mappedColor = hable / 0.7250f;
                }
                displayColor = pow(saturate(mappedColor), 1.0f / 2.2f);
                float lookLuma = dot(displayColor, float3(0.2126f, 0.7152f, 0.0722f));
                if (curve == 3) {
                    // Golden hour: warm shadows, honeyed highlights.
                    displayColor *= lerp(float3(1.03f, 0.97f, 0.90f), float3(1.08f, 1.00f, 0.82f), lookLuma);
                } else if (curve == 4) {
                    // Nordic: muted, with cool shadows and pale highlights.
                    displayColor = lerp(lookLuma.xxx, displayColor, 0.78f);
                    displayColor *= lerp(float3(0.88f, 0.96f, 1.08f), float3(0.98f, 1.00f, 1.03f), lookLuma);
                } else if (curve == 5) {
                    // Painterly: soft blacks, richer mid-tones, a warm varnish.
                    displayColor = 0.035f + displayColor * 0.95f;
                    displayColor = lerp(lookLuma.xxx, displayColor, 1.15f);
                    displayColor *= float3(1.03f, 1.00f, 0.94f);
                } else if (curve == 6) {
                    // Noir: black and white with a firm S-curve.
                    displayColor = smoothstep(0.03f, 0.97f, lookLuma).xxx;
                } else if (curve == 7) {
                    // Vivid: boost colour most where it's weakest.
                    float chroma = max(displayColor.r, max(displayColor.g, displayColor.b)) - min(displayColor.r, min(displayColor.g, displayColor.b));
                    displayColor = lerp(lookLuma.xxx, displayColor, 1.0f + 0.45f * (1.0f - chroma));
                    displayColor = lerp(displayColor, smoothstep(0.0f, 1.0f, displayColor), 0.25f);
                } else if (curve == 8) {
                    // Faded film: lifted blacks, softened whites, a little sepia.
                    displayColor = lerp(lookLuma.xxx, displayColor, 0.82f);
                    displayColor = 0.07f + displayColor * 0.86f;
                    displayColor *= float3(1.05f, 1.00f, 0.90f);
                }
                displayColor = saturate(displayColor);
                float displayGrey = dot(displayColor, float3(0.2126f, 0.7152f, 0.0722f));
                displayColor = lerp(displayGrey.xxx, displayColor, renderParameters.z);
                displayColor = saturate((displayColor - 0.45f) * renderParameters.w + 0.45f);
            }
            if (toneParameters.y > 0.0f && abs(toneParameters.y - 1.0f) > 0.001f) {
                displayColor = pow(saturate(displayColor), 1.0f / toneParameters.y);
            }
            return float4(displayColor, outputAlpha);
        }
    )";

    constexpr const char* shadowVertexShaderSource = R"(
        cbuffer SceneConstants : register(b0)
        {
            row_major float4x4 worldViewProjection;
        };

        struct VertexInput
        {
            float3 position : POSITION;
            float3 normal : NORMAL;
            float4 tangent : TANGENT;
            float2 uv : TEXCOORD0;
            float4 color : COLOR0;
        };

        struct PixelInput
        {
            float4 position : SV_POSITION;
            float2 uv : TEXCOORD0;
            float4 color : COLOR0;
        };

        PixelInput main(VertexInput input)
        {
            PixelInput output;
            output.position = mul(float4(input.position, 1.0f), worldViewProjection);
            output.uv = input.uv;
            output.color = input.color;
            return output;
        }
    )";

    constexpr const char* shadowPixelShaderSource = R"(
        Texture2D diffuseTexture : register(t0);
        SamplerState materialSampler : register(s0);

        cbuffer MaterialConstants : register(b1)
        {
            float alphaThreshold;
            float materialAlpha;
            float blendEnabled;
            float specularStrength;
            float3 specularColor;
            float glossiness;
            float3 emissiveColor;
            float emissiveMultiple;
            float3 tintColor;
            float environmentScale;
            float2 uvScale;
            float2 uvOffset;
            float parallaxScale;
            float backlightPower;
            float rimlightPower;
            float auxiliaryMapMode;
            float hasNormalMap;
            float hasHeightMap;
            float hasEnvironmentMap;
            float hasEnvironmentMask;
            float hasSubsurfaceMap;
            float hasBacklightMap;
            float hasSpecularMap;
            float modelSpaceNormals;
            float useVertexColors;
            float useVertexAlpha;
            float emissiveEnabled;
            float specularEnabled;
        };

        struct PixelInput
        {
            float4 position : SV_POSITION;
            float2 uv : TEXCOORD0;
            float4 color : COLOR0;
        };

        void main(PixelInput input)
        {
            float2 uv = input.uv * uvScale + uvOffset;
            float vertexAlpha = lerp(1.0f, input.color.a, useVertexAlpha);
            float alpha = diffuseTexture.Sample(materialSampler, uv).a * vertexAlpha * materialAlpha;
            float shadowAlphaThreshold = alphaThreshold >= 0.0f
                ? alphaThreshold
                : (blendEnabled > 0.5f ? 0.1f : -1.0f);
            clip(alpha - shadowAlphaThreshold - (shadowAlphaThreshold >= 0.0f ? 0.002f : 0.0f));
        }
    )";

    bool CompileShader(const char* source, const char* target, ID3DBlob** byteCode)
    {
        ID3DBlob* errors = nullptr;
        const HRESULT result = D3DCompile(
            source,
            std::strlen(source),
            nullptr,
            nullptr,
            nullptr,
            "main",
            target,
            D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0,
            byteCode,
            &errors);

        if (FAILED(result) && errors) {
            logger::error("Mesh shader compilation failed: {}", static_cast<const char*>(errors->GetBufferPointer()));
        }
        ReleaseResource(errors);
        return SUCCEEDED(result);
    }

    HRESULT CreateSolidTexture(
        ID3D11Device* device,
        std::uint32_t pixel,
        bool cubeTexture,
        ID3D11ShaderResourceView** textureView)
    {
        if (!device || !textureView) {
            return E_INVALIDARG;
        }

        D3D11_TEXTURE2D_DESC description{};
        description.Width = 1;
        description.Height = 1;
        description.MipLevels = 1;
        description.ArraySize = cubeTexture ? 6 : 1;
        description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_IMMUTABLE;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        description.MiscFlags = cubeTexture ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0;

        std::array<D3D11_SUBRESOURCE_DATA, 6> initialData{};
        for (D3D11_SUBRESOURCE_DATA& subresource : initialData) {
            subresource.pSysMem = &pixel;
            subresource.SysMemPitch = sizeof(pixel);
        }

        ID3D11Texture2D* texture = nullptr;
        HRESULT result = device->CreateTexture2D(&description, initialData.data(), &texture);
        if (SUCCEEDED(result)) {
            result = device->CreateShaderResourceView(texture, nullptr, textureView);
        }
        ReleaseResource(texture);
        return result;
    }

    DirectX::XMMATRIX GetWorldMatrix(const MeshRenderingFrameworkAPI::Internal::IMesh& mesh)
    {
        const RE::NiMatrix3& rotation = mesh.rotation;
        const DirectX::XMMATRIX rotationMatrix = DirectX::XMMatrixSet(
            rotation.entry[0][0], rotation.entry[1][0], rotation.entry[2][0], 0.0f,
            rotation.entry[0][1], rotation.entry[1][1], rotation.entry[2][1], 0.0f,
            rotation.entry[0][2], rotation.entry[1][2], rotation.entry[2][2], 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f);

        return DirectX::XMMatrixScaling(mesh.scale, mesh.scale, mesh.scale) *
               rotationMatrix *
               DirectX::XMMatrixTranslation(mesh.position.x, mesh.position.y, mesh.position.z);
    }

    constexpr float CameraY = 320.0f;

    // The portrait camera for a target of this size.
    void GetCameraMatrices(std::uint32_t width, std::uint32_t height, DirectX::XMMATRIX& view, DirectX::XMMATRIX& projection)
    {
        const float aspect = static_cast<float>(width) / static_cast<float>(height);
        constexpr float subjectY = -500.0f;
        constexpr float horizontalHalfSpan = 130.0f;
        constexpr float cameraDistance = CameraY - subjectY;
        const float verticalHalfSpan = horizontalHalfSpan / aspect;
        view = DirectX::XMMatrixLookAtRH(
            DirectX::XMVectorSet(0.0f, CameraY, 0.0f, 1.0f),
            DirectX::XMVectorSet(0.0f, subjectY, 0.0f, 1.0f),
            DirectX::XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f));
        // Near/far hug the subject (820 units away): with near at 1 the 24-bit
        // depth steps were ~0.04 units there, so layered pieces (a stocking under
        // a shoe strap) fought and flickered as the model turned. 300..2500 is
        // ~300x finer and still holds anything that fits the frame.
        projection = DirectX::XMMatrixPerspectiveFovRH(
            2.0f * std::atan(verticalHalfSpan / cameraDistance), aspect, 300.0f, 2500.0f);
    }
}

MeshRenderingFrameworkAPI::Internal::IMesh* RenderManager::AddByNifPAth(
    const char* nifPath, uint32_t width, uint32_t height)
{
    if (!nifPath || !nifPath[0] || width == 0 || height == 0) {
        return nullptr;
    }

    std::unique_lock lock(mutex);
    Mesh* loadedMesh = new Mesh(nifPath, width, height);
    if (!loadedMesh->IsValid()) {
        delete loadedMesh;
        return nullptr;
    }

    meshes[loadedMesh->mesh] = loadedMesh;
    return loadedMesh->mesh;
}

MeshRenderingFrameworkAPI::Internal::IMesh* RenderManager::AddByNifPathSet(
    const char* const* basePaths,
    uint32_t basePathCount,
    const char* const* attachmentPaths,
    uint32_t attachmentPathCount,
    uint32_t width,
    uint32_t height)
{
    if (!basePaths || basePathCount == 0 || width == 0 || height == 0) {
        return nullptr;
    }

    std::unique_lock lock(mutex);
    Mesh* loadedMesh = new Mesh(
        basePaths,
        basePathCount,
        attachmentPaths,
        attachmentPathCount,
        width,
        height);
    if (!loadedMesh->IsValid()) {
        delete loadedMesh;
        return nullptr;
    }

    meshes[loadedMesh->mesh] = loadedMesh;
    return loadedMesh->mesh;
}

Mesh* RenderManager::PrepareByNifPathSet(
    const char* const* basePaths,
    uint32_t basePathCount,
    const char* const* attachmentPaths,
    uint32_t attachmentPathCount,
    uint32_t width,
    uint32_t height,
    float bodyWeight)
{
    if (!basePaths || basePathCount == 0 || width == 0 || height == 0) {
        return nullptr;
    }
    // No lock: the mesh is this thread's alone until it's adopted, and the
    // file and texture caches lock themselves. The body weight is per thread.
    SetLoadBodyWeight(bodyWeight);
    Mesh* prepared = new Mesh(basePaths, basePathCount, attachmentPaths, attachmentPathCount, width, height);
    SetLoadBodyWeight(1.0f);
    if (!prepared->IsValid()) {
        delete prepared;
        return nullptr;
    }
    // Buffers and textures too (the device is free-threaded); the first
    // render then only has to draw.
    if (ID3D11Device* currentDevice = device) {
        prepared->InitializeGpuResources(currentDevice);
    }
    return prepared;
}

MeshRenderingFrameworkAPI::Internal::IMesh* RenderManager::AdoptPrepared(Mesh* prepared)
{
    if (!prepared || !prepared->IsValid()) {
        delete prepared;
        return nullptr;
    }
    std::unique_lock lock(mutex);
    meshes[prepared->mesh] = prepared;
    return prepared->mesh;
}

MeshRenderingFrameworkAPI::Internal::IMesh* RenderManager::AddByNiAVObjectList(
    RE::NiAVObject* const*, uint32_t, uint32_t, uint32_t)
{
    logger::error("NiAVObject rendering is unavailable: nifly requires a source NIF stream");
    return nullptr;
}

bool RenderManager::SetBoneLocalPose(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* const* boneNames,
    const std::int16_t* parentIndices,
    const MeshRenderingFrameworkAPI::BoneTransform* transforms,
    uint32_t transformCount)
{
    if (!mesh || !boneNames || !parentIndices || !transforms || transformCount == 0) {
        return false;
    }

    std::unique_lock lock(mutex);
    const auto meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    return meshEntry->second->SetBoneLocalPose(
        boneNames,
        parentIndices,
        transforms,
        transformCount);
}

bool RenderManager::PlayAnimation(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* animationPath,
    const char* skeletonPath,
    bool loop)
{
    if (!mesh || !animationPath || !animationPath[0] || !skeletonPath || !skeletonPath[0]) {
        return false;
    }

    std::unique_lock lock(mutex);
    const auto meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    return meshEntry->second->PlayAnimation(animationPath, skeletonPath, loop);
}

bool RenderManager::SetFaceMorphSource(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    RE::Actor* actor)
{
    if (!mesh || !actor) {
        return false;
    }

    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    return meshEntry->second->SetFaceMorphSource(actor);
}

bool RenderManager::SetMorph(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* triPath,
    const char* morphName,
    float value)
{
    if (!mesh || !triPath || !morphName) {
        return false;
    }

    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    return meshEntry->second->SetMorph(triPath, morphName, value);
}

bool RenderManager::ClearFaceMorphs(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    if (!mesh) {
        return false;
    }

    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    return meshEntry->second->ClearFaceMorphs();
}

bool RenderManager::SetTextureSet(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* const* texturePaths,
    std::uint32_t texturePathCount,
    bool modelSpaceNormals,
    bool includeBodyShape)
{
    if (!mesh || !nifPath || !nifPath[0] || !texturePaths || texturePathCount == 0) {
        return false;
    }

    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    return meshEntry->second->SetTextureSet(
        nifPath,
        texturePaths,
        texturePathCount,
        modelSpaceNormals,
        includeBodyShape);
}

std::uint32_t RenderManager::GetLightCount(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    if (!mesh) {
        return 0;
    }
    std::shared_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::const_iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second
        ? meshEntry->second->GetLightCount()
        : 0;
}

MeshRenderingFrameworkAPI::Internal::ILight* RenderManager::GetLight(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    std::uint32_t lightIndex)
{
    if (!mesh) {
        return nullptr;
    }
    std::shared_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::const_iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second
        ? meshEntry->second->GetLight(lightIndex)
        : nullptr;
}

MeshRenderingFrameworkAPI::Internal::ILight* RenderManager::AddLight(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    float directionX,
    float directionY,
    float directionZ,
    float red,
    float green,
    float blue,
    float strength)
{
    if (!mesh) {
        return nullptr;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second
        ? meshEntry->second->AddLight(
              directionX,
              directionY,
              directionZ,
              red,
              green,
              blue,
              strength)
        : nullptr;
}

bool RenderManager::ClearLights(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->ClearLights();
}

bool RenderManager::SetExposure(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float exposure)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetExposure(exposure);
}

bool RenderManager::GetExposure(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float* exposure)
{
    if (!mesh || !exposure) {
        return false;
    }
    std::shared_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::const_iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->GetExposure(exposure);
}

bool RenderManager::SetLiveMorphExcluded(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* keyword, bool excluded)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetLiveMorphExcluded(keyword, excluded);
}

bool RenderManager::SetLiveMorphAlias(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* liveShapeName)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetLiveMorphAlias(nifPath, liveShapeName);
}

bool RenderManager::SetHairShading(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float specularScale)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetHairShading(specularScale);
}

bool RenderManager::SetSkinShading(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float softness, float specularScale)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetSkinShading(softness, specularScale);
}

bool RenderManager::SetLiveMorphAllParts(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetLiveMorphAllParts(enabled);
}

bool RenderManager::SetAntialiasing(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t samples)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetAntialiasing(samples);
}

bool RenderManager::SetOutputGamma(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float gamma)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetOutputGamma(gamma);
}

bool RenderManager::SetAsyncPresent(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetAsyncPresent(enabled);
}

bool RenderManager::SetToneMapping(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t mode)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetToneMapping(mode);
}

bool RenderManager::SetRenderOnChange(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetRenderOnChange(enabled);
}

bool RenderManager::SetAnimatedRegions(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* splitBone, bool animateSubtree, bool animateRest)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetAnimatedRegions(splitBone, animateSubtree, animateRest);
}

bool RenderManager::SetFreezeBodyPose(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetFreezeBodyPose(enabled);
}

std::uint32_t RenderManager::HideShapesBelow(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float z)
{
    if (!mesh) {
        return 0;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second ? meshEntry->second->HideShapesBelow(z) : 0;
}

bool RenderManager::SetUpdateInterval(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t milliseconds)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetUpdateInterval(milliseconds);
}

bool RenderManager::SetSkeletonSource(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, RE::Actor* actor)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetSkeletonSource(actor);
}

bool RenderManager::SetShapeAliasByVertexCount(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath,
                                               std::uint32_t vertexCount, const char* alias)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetShapeAliasByVertexCount(nifPath, vertexCount, alias);
}

std::uint32_t RenderManager::SetTexturePixelsByTexture(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath,
                                                       const char* texturePath, std::uint32_t textureSetSlot, std::uint32_t dxgiFormat,
                                                       std::uint32_t width, std::uint32_t height, const void* pixels,
                                                       std::uint32_t rowPitch, std::uint32_t rowCount)
{
    if (!mesh) {
        return 0;
    }
    std::vector<std::string> shapes;
    {
        std::unique_lock lock(mutex);
        std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
        if (meshEntry == meshes.end() || !meshEntry->second) {
            return 0;
        }
        shapes = meshEntry->second->ShapesUsingTexture(nifPath, texturePath);
    }
    std::uint32_t changed = 0;
    for (const std::string& shape : shapes) {
        changed += SetShapeTexturePixels(mesh, nifPath, shape.c_str(), textureSetSlot, dxgiFormat, width, height, pixels, rowPitch, rowCount);
    }
    return changed;
}

std::uint32_t RenderManager::SetShapeDye(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath,
                                         const char* shapeName, int mode, float red, float green, float blue)
{
    if (!mesh) {
        return 0;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second ? meshEntry->second->SetShapeDye(nifPath, shapeName, mode, red, green, blue) : 0;
}

std::uint32_t RenderManager::SetShapeOverlay(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath,
                                             const char* shapeName, std::uint32_t vertexCount, std::uint32_t layer,
                                             const char* diffusePath, std::uint32_t flags, float red, float green, float blue,
                                             float alpha)
{
    if (!mesh) {
        return 0;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second
        ? meshEntry->second->SetShapeOverlay(nifPath, shapeName, vertexCount, layer, diffusePath, flags, red, green, blue, alpha)
        : 0;
}

std::uint32_t RenderManager::SetShapeMaterial(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath,
                                              const char* shapeName, float specularRed, float specularGreen, float specularBlue,
                                              float specularStrength, float glossiness, float environmentScale, std::uint32_t flags)
{
    if (!mesh) {
        return 0;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second
        ? meshEntry->second->SetShapeMaterial(nifPath, shapeName, specularRed, specularGreen, specularBlue, specularStrength,
                                              glossiness, environmentScale, flags)
        : 0;
}

std::uint32_t RenderManager::ClearShapeOverlays(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    if (!mesh) {
        return 0;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second ? meshEntry->second->ClearShapeOverlays() : 0;
}

std::uint32_t RenderManager::SetShapeHairTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath,
                                              const char* shapeName, float red, float green, float blue)
{
    if (!mesh) {
        return 0;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second ? meshEntry->second->SetShapeHairTint(nifPath, shapeName, red, green, blue) : 0;
}

bool RenderManager::SetAnimationPhase(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float phase, float speed)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetAnimationPhase(phase, speed);
}

bool RenderManager::SetLivePoseSubtree(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* subtreeRootBone)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetLivePoseSubtree(subtreeRootBone);
}

std::uint32_t RenderManager::SetEnvironmentMultiplierMatching(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* keyword, float multiplier)
{
    if (!mesh) {
        return 0;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second ? meshEntry->second->SetEnvironmentMultiplierMatching(keyword, multiplier) : 0;
}

bool RenderManager::SetLivePoseSource(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, RE::Actor* actor, const char* anchorBone)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetLivePoseSource(actor, anchorBone);
}

bool RenderManager::SetAmbientColor(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float red, float green, float blue)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetAmbientColor(red, green, blue);
}

bool RenderManager::SetColorGrading(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float saturation, float contrast)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetColorGrading(saturation, contrast);
}

bool RenderManager::SetHairTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float red, float green, float blue)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->SetHairTint(red, green, blue);
}

bool RenderManager::ClearHairTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->ClearHairTint();
}

bool RenderManager::SetFaceTintPixels(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    std::uint32_t dxgiFormat,
    std::uint32_t width,
    std::uint32_t height,
    const void* pixels,
    std::uint32_t rowPitch,
    std::uint32_t rowCount)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second &&
           meshEntry->second->SetFaceTintPixels(
               static_cast<DXGI_FORMAT>(dxgiFormat), width, height, pixels, rowPitch, rowCount);
}

bool RenderManager::ClearFaceTint(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second && meshEntry->second->ClearFaceTint();
}

bool RenderManager::SetShapeTexturePaths(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    const char* const* texturePaths,
    std::uint32_t texturePathCount)
{
    if (!mesh) {
        return false;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second &&
           meshEntry->second->SetShapeTexturePaths(nifPath, shapeName, texturePaths, texturePathCount);
}

std::uint32_t RenderManager::SetShapeVisible(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* nifPath,
    const char* shapeName,
    bool visible)
{
    if (!mesh) {
        return 0;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second ? meshEntry->second->SetShapeVisible(nifPath, shapeName, visible) : 0;
}

std::uint32_t RenderManager::SetShapeTexturePixels(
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
    if (!mesh) {
        return 0;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second
        ? meshEntry->second->SetShapeTexturePixels(nifPath, shapeName, textureSetSlot, static_cast<DXGI_FORMAT>(dxgiFormat), width, height, pixels, rowPitch, rowCount)
        : 0;
}

std::uint32_t RenderManager::SetShapesVisibleMatching(
    MeshRenderingFrameworkAPI::Internal::IMesh* mesh,
    const char* keyword,
    bool visible)
{
    if (!mesh) {
        return 0;
    }
    std::unique_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshEntry = meshes.find(mesh);
    return meshEntry != meshes.end() && meshEntry->second ? meshEntry->second->SetShapesVisibleMatching(keyword, visible) : 0;
}

bool RenderManager::GetFaceBounds(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, float* minimum, float* maximum)
{
    if (!mesh || !minimum || !maximum) {
        return false;
    }
    std::shared_lock lock(mutex);
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::const_iterator meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    RE::NiPoint3 low{};
    RE::NiPoint3 high{};
    if (!meshEntry->second->GetFaceBounds(&low, &high)) {
        return false;
    }
    minimum[0] = low.x;
    minimum[1] = low.y;
    minimum[2] = low.z;
    maximum[0] = high.x;
    maximum[1] = high.y;
    maximum[2] = high.z;
    return true;
}

bool RenderManager::SetLightDirection(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float x,
    float y,
    float z)
{
    if (!light) {
        return false;
    }
    std::unique_lock lock(mutex);
    for (const std::pair<MeshRenderingFrameworkAPI::Internal::IMesh* const, Mesh*>& meshEntry : meshes) {
        if (meshEntry.second && meshEntry.second->SetLightDirection(light, x, y, z)) {
            return true;
        }
    }
    return false;
}

bool RenderManager::GetLightDirection(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* x,
    float* y,
    float* z)
{
    if (!light || !x || !y || !z) {
        return false;
    }
    std::shared_lock lock(mutex);
    for (const std::pair<MeshRenderingFrameworkAPI::Internal::IMesh* const, Mesh*>& meshEntry : meshes) {
        if (meshEntry.second && meshEntry.second->GetLightDirection(light, x, y, z)) {
            return true;
        }
    }
    return false;
}

bool RenderManager::SetLightColor(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float red,
    float green,
    float blue)
{
    if (!light) {
        return false;
    }
    std::unique_lock lock(mutex);
    for (const std::pair<MeshRenderingFrameworkAPI::Internal::IMesh* const, Mesh*>& meshEntry : meshes) {
        if (meshEntry.second && meshEntry.second->SetLightColor(light, red, green, blue)) {
            return true;
        }
    }
    return false;
}

bool RenderManager::GetLightColor(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* red,
    float* green,
    float* blue)
{
    if (!light || !red || !green || !blue) {
        return false;
    }
    std::shared_lock lock(mutex);
    for (const std::pair<MeshRenderingFrameworkAPI::Internal::IMesh* const, Mesh*>& meshEntry : meshes) {
        if (meshEntry.second && meshEntry.second->GetLightColor(light, red, green, blue)) {
            return true;
        }
    }
    return false;
}

bool RenderManager::SetLightStrength(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float strength)
{
    if (!light) {
        return false;
    }
    std::unique_lock lock(mutex);
    for (const std::pair<MeshRenderingFrameworkAPI::Internal::IMesh* const, Mesh*>& meshEntry : meshes) {
        if (meshEntry.second && meshEntry.second->SetLightStrength(light, strength)) {
            return true;
        }
    }
    return false;
}

bool RenderManager::GetLightStrength(
    MeshRenderingFrameworkAPI::Internal::ILight* light,
    float* strength)
{
    if (!light || !strength) {
        return false;
    }
    std::shared_lock lock(mutex);
    for (const std::pair<MeshRenderingFrameworkAPI::Internal::IMesh* const, Mesh*>& meshEntry : meshes) {
        if (meshEntry.second && meshEntry.second->GetLightStrength(light, strength)) {
            return true;
        }
    }
    return false;
}

bool RenderManager::CopyRenderTargetToMesh(Mesh* sourceMesh, RenderTarget* target)
{
    if (!sourceMesh || !sourceMesh->mesh || !target || !target->texture ||
        !presentationDevice || !device || !renderContext) {
        return false;
    }

    MeshRenderingFrameworkAPI::Internal::IMesh* outputMesh = sourceMesh->mesh;
    D3D11_TEXTURE2D_DESC targetDescription{};
    target->texture->GetDesc(&targetDescription);

    bool needsTexture = !sourceMesh->outputTexture || !outputMesh->texture || !outputMesh->SRV;
    if (outputMesh->texture) {
        D3D11_TEXTURE2D_DESC currentDescription{};
        outputMesh->texture->GetDesc(&currentDescription);
        needsTexture = needsTexture || currentDescription.Width != targetDescription.Width ||
                       currentDescription.Height != targetDescription.Height ||
                       currentDescription.Format != targetDescription.Format;
    }

    if (needsTexture) {
        ReleaseResource(outputMesh->SRV);
        ReleaseResource(outputMesh->texture);
        ReleaseResource(sourceMesh->outputTexture);

        D3D11_TEXTURE2D_DESC outputDescription = targetDescription;
        outputDescription.Usage = D3D11_USAGE_DEFAULT;
        outputDescription.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        outputDescription.CPUAccessFlags = 0;
        outputDescription.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

        HRESULT result = device->CreateTexture2D(
            &outputDescription,
            nullptr,
            &sourceMesh->outputTexture);
        if (FAILED(result)) {
            return false;
        }

        IDXGIResource* sharedResource = nullptr;
        result = sourceMesh->outputTexture->QueryInterface(
            __uuidof(IDXGIResource),
            reinterpret_cast<void**>(&sharedResource));
        if (FAILED(result)) {
            ReleaseResource(sourceMesh->outputTexture);
            return false;
        }

        HANDLE sharedHandle = nullptr;
        result = sharedResource->GetSharedHandle(&sharedHandle);
        ReleaseResource(sharedResource);
        if (FAILED(result) || !sharedHandle) {
            ReleaseResource(sourceMesh->outputTexture);
            return false;
        }

        result = presentationDevice->OpenSharedResource(
            sharedHandle,
            __uuidof(ID3D11Texture2D),
            reinterpret_cast<void**>(&outputMesh->texture));
        if (FAILED(result)) {
            ReleaseResource(sourceMesh->outputTexture);
            return false;
        }

        result = presentationDevice->CreateShaderResourceView(
            outputMesh->texture,
            nullptr,
            &outputMesh->SRV);
        if (FAILED(result)) {
            ReleaseResource(outputMesh->texture);
            ReleaseResource(sourceMesh->outputTexture);
            return false;
        }
    }

    renderContext->CopyResource(sourceMesh->outputTexture, target->texture);
    return true;
}

bool RenderManager::InitializePipeline()
{
    const bool hasAllShadowDepthViews = std::all_of(
        shadowDepthViews.begin(),
        shadowDepthViews.end(),
        [](ID3D11DepthStencilView* view) { return view != nullptr; });
    if (vertexShader && pixelShader && shadowVertexShader && shadowPixelShader && inputLayout &&
        constantBuffer && samplerState && shadowSamplerState && materialConstantBuffer &&
        rasterizerState && shadowRasterizerState && opaqueBlendState && alphaBlendState &&
        depthWriteState && depthReadState && fallbackWhiteTexture && fallbackNormalTexture &&
        fallbackBlackTexture && fallbackEnvironmentTexture && shadowTexture && shadowTextureView &&
        hasAllShadowDepthViews) {
        return true;
    }
    if (!device) {
        return false;
    }

    ReleasePipeline();
    ID3DBlob* vertexByteCode = nullptr;
    ID3DBlob* pixelByteCode = nullptr;
    ID3DBlob* shadowVertexByteCode = nullptr;
    ID3DBlob* shadowPixelByteCode = nullptr;
    if (!CompileShader(vertexShaderSource, "vs_5_0", &vertexByteCode) ||
        !CompileShader(pixelShaderSource, "ps_5_0", &pixelByteCode) ||
        !CompileShader(shadowVertexShaderSource, "vs_5_0", &shadowVertexByteCode) ||
        !CompileShader(shadowPixelShaderSource, "ps_5_0", &shadowPixelByteCode)) {
        ReleaseResource(vertexByteCode);
        ReleaseResource(pixelByteCode);
        ReleaseResource(shadowVertexByteCode);
        ReleaseResource(shadowPixelByteCode);
        return false;
    }

    HRESULT result = device->CreateVertexShader(
        vertexByteCode->GetBufferPointer(), vertexByteCode->GetBufferSize(), nullptr, &vertexShader);
    if (SUCCEEDED(result)) {
        result = device->CreatePixelShader(
            pixelByteCode->GetBufferPointer(), pixelByteCode->GetBufferSize(), nullptr, &pixelShader);
    }
    if (SUCCEEDED(result)) {
        result = device->CreateVertexShader(
            shadowVertexByteCode->GetBufferPointer(),
            shadowVertexByteCode->GetBufferSize(),
            nullptr,
            &shadowVertexShader);
    }
    if (SUCCEEDED(result)) {
        result = device->CreatePixelShader(
            shadowPixelByteCode->GetBufferPointer(),
            shadowPixelByteCode->GetBufferSize(),
            nullptr,
            &shadowPixelShader);
    }

    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(MeshVertex, position), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(MeshVertex, normal), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(MeshVertex, tangent), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(MeshVertex, uv), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(MeshVertex, color), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(MeshVertex, skinAxisX), D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 3, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(MeshVertex, skinAxisY), D3D11_INPUT_PER_VERTEX_DATA, 0}
    };
    if (SUCCEEDED(result)) {
        result = device->CreateInputLayout(
            elements,
            static_cast<UINT>(std::size(elements)),
            vertexByteCode->GetBufferPointer(),
            vertexByteCode->GetBufferSize(),
            &inputLayout);
    }
    ReleaseResource(vertexByteCode);
    ReleaseResource(pixelByteCode);
    ReleaseResource(shadowVertexByteCode);
    ReleaseResource(shadowPixelByteCode);

    D3D11_BUFFER_DESC constantDescription{};
    constantDescription.ByteWidth = sizeof(SceneConstants);
    constantDescription.Usage = D3D11_USAGE_DYNAMIC;
    constantDescription.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    constantDescription.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (SUCCEEDED(result)) {
        result = device->CreateBuffer(&constantDescription, nullptr, &constantBuffer);
    }

    D3D11_BUFFER_DESC materialConstantDescription{};
    materialConstantDescription.ByteWidth = sizeof(MeshMaterialConstants);
    materialConstantDescription.Usage = D3D11_USAGE_DYNAMIC;
    materialConstantDescription.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    materialConstantDescription.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (SUCCEEDED(result)) {
        result = device->CreateBuffer(&materialConstantDescription, nullptr, &materialConstantBuffer);
    }

    D3D11_SAMPLER_DESC samplerDescription{};
    samplerDescription.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samplerDescription.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDescription.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDescription.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDescription.MaxLOD = D3D11_FLOAT32_MAX;
    if (SUCCEEDED(result)) {
        result = device->CreateSamplerState(&samplerDescription, &samplerState);
    }

    D3D11_SAMPLER_DESC shadowSamplerDescription{};
    shadowSamplerDescription.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    shadowSamplerDescription.AddressU = D3D11_TEXTURE_ADDRESS_BORDER;
    shadowSamplerDescription.AddressV = D3D11_TEXTURE_ADDRESS_BORDER;
    shadowSamplerDescription.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    shadowSamplerDescription.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    shadowSamplerDescription.BorderColor[0] = 1.0f;
    shadowSamplerDescription.BorderColor[1] = 1.0f;
    shadowSamplerDescription.BorderColor[2] = 1.0f;
    shadowSamplerDescription.BorderColor[3] = 1.0f;
    shadowSamplerDescription.MaxLOD = D3D11_FLOAT32_MAX;
    if (SUCCEEDED(result)) {
        result = device->CreateSamplerState(&shadowSamplerDescription, &shadowSamplerState);
    }

    D3D11_RASTERIZER_DESC rasterizerDescription{};
    rasterizerDescription.FillMode = D3D11_FILL_SOLID;
    rasterizerDescription.CullMode = D3D11_CULL_NONE;
    rasterizerDescription.DepthClipEnable = TRUE;
    rasterizerDescription.ScissorEnable = TRUE;
    if (SUCCEEDED(result)) {
        result = device->CreateRasterizerState(&rasterizerDescription, &rasterizerState);
    }

    D3D11_RASTERIZER_DESC shadowRasterizerDescription = rasterizerDescription;
    shadowRasterizerDescription.ScissorEnable = FALSE;
    shadowRasterizerDescription.DepthBias = 100;
    shadowRasterizerDescription.SlopeScaledDepthBias = 1.0f;
    shadowRasterizerDescription.DepthBiasClamp = 0.01f;
    if (SUCCEEDED(result)) {
        result = device->CreateRasterizerState(&shadowRasterizerDescription, &shadowRasterizerState);
    }

    D3D11_BLEND_DESC opaqueBlendDescription{};
    opaqueBlendDescription.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (SUCCEEDED(result)) {
        result = device->CreateBlendState(&opaqueBlendDescription, &opaqueBlendState);
    }

    D3D11_BLEND_DESC alphaBlendDescription{};
    D3D11_RENDER_TARGET_BLEND_DESC& targetBlend = alphaBlendDescription.RenderTarget[0];
    targetBlend.BlendEnable = TRUE;
    targetBlend.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    targetBlend.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    targetBlend.BlendOp = D3D11_BLEND_OP_ADD;
    targetBlend.SrcBlendAlpha = D3D11_BLEND_ONE;
    targetBlend.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    targetBlend.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    targetBlend.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (SUCCEEDED(result)) {
        result = device->CreateBlendState(&alphaBlendDescription, &alphaBlendState);
    }

    D3D11_DEPTH_STENCIL_DESC depthWriteDescription{};
    depthWriteDescription.DepthEnable = TRUE;
    depthWriteDescription.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    depthWriteDescription.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    if (SUCCEEDED(result)) {
        result = device->CreateDepthStencilState(&depthWriteDescription, &depthWriteState);
    }

    D3D11_DEPTH_STENCIL_DESC depthReadDescription = depthWriteDescription;
    depthReadDescription.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    if (SUCCEEDED(result)) {
        result = device->CreateDepthStencilState(&depthReadDescription, &depthReadState);
    }

    if (SUCCEEDED(result)) {
        result = CreateSolidTexture(device, 0xFFFFFFFF, false, &fallbackWhiteTexture);
    }
    if (SUCCEEDED(result)) {
        result = CreateSolidTexture(device, 0xFFFF8080, false, &fallbackNormalTexture);
    }
    if (SUCCEEDED(result)) {
        result = CreateSolidTexture(device, 0xFF000000, false, &fallbackBlackTexture);
    }
    if (SUCCEEDED(result)) {
        result = CreateSolidTexture(device, 0xFF000000, true, &fallbackEnvironmentTexture);
    }

    D3D11_TEXTURE2D_DESC shadowTextureDescription{};
    shadowTextureDescription.Width = shadowMapResolution;
    shadowTextureDescription.Height = shadowMapResolution;
    shadowTextureDescription.MipLevels = 1;
    shadowTextureDescription.ArraySize = static_cast<UINT>(shadowLightCount);
    shadowTextureDescription.Format = DXGI_FORMAT_R32_TYPELESS;
    shadowTextureDescription.SampleDesc.Count = 1;
    shadowTextureDescription.Usage = D3D11_USAGE_DEFAULT;
    shadowTextureDescription.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(result)) {
        result = device->CreateTexture2D(&shadowTextureDescription, nullptr, &shadowTexture);
    }

    for (std::size_t lightIndex = 0; lightIndex < shadowLightCount && SUCCEEDED(result); ++lightIndex) {
        D3D11_DEPTH_STENCIL_VIEW_DESC depthViewDescription{};
        depthViewDescription.Format = DXGI_FORMAT_D32_FLOAT;
        depthViewDescription.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        depthViewDescription.Texture2DArray.MipSlice = 0;
        depthViewDescription.Texture2DArray.FirstArraySlice = static_cast<UINT>(lightIndex);
        depthViewDescription.Texture2DArray.ArraySize = 1;
        result = device->CreateDepthStencilView(
            shadowTexture,
            &depthViewDescription,
            &shadowDepthViews[lightIndex]);
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC shadowResourceDescription{};
    shadowResourceDescription.Format = DXGI_FORMAT_R32_FLOAT;
    shadowResourceDescription.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    shadowResourceDescription.Texture2DArray.MostDetailedMip = 0;
    shadowResourceDescription.Texture2DArray.MipLevels = 1;
    shadowResourceDescription.Texture2DArray.FirstArraySlice = 0;
    shadowResourceDescription.Texture2DArray.ArraySize = static_cast<UINT>(shadowLightCount);
    if (SUCCEEDED(result)) {
        result = device->CreateShaderResourceView(
            shadowTexture,
            &shadowResourceDescription,
            &shadowTextureView);
    }

    if (FAILED(result)) {
        ReleasePipeline();
        return false;
    }
    return true;
}

void RenderManager::ReleasePipeline()
{
    ReleaseResource(shadowTextureView);
    for (ID3D11DepthStencilView*& shadowDepthView : shadowDepthViews) {
        ReleaseResource(shadowDepthView);
    }
    ReleaseResource(shadowTexture);
    ReleaseResource(fallbackEnvironmentTexture);
    ReleaseResource(fallbackBlackTexture);
    ReleaseResource(fallbackNormalTexture);
    ReleaseResource(fallbackWhiteTexture);
    ReleaseResource(depthReadState);
    ReleaseResource(depthWriteState);
    ReleaseResource(alphaBlendState);
    ReleaseResource(opaqueBlendState);
    ReleaseResource(shadowRasterizerState);
    ReleaseResource(rasterizerState);
    ReleaseResource(shadowSamplerState);
    ReleaseResource(samplerState);
    ReleaseResource(materialConstantBuffer);
    ReleaseResource(constantBuffer);
    ReleaseResource(inputLayout);
    ReleaseResource(pixelShader);
    ReleaseResource(vertexShader);
    ReleaseResource(shadowPixelShader);
    ReleaseResource(shadowVertexShader);
}

bool RenderManager::EnsureMsaa(RenderTarget* target, uint32_t samples)
{
    if (!target || !device || samples < 2) {
        return false;
    }
    if (target->msaaSamples == samples && target->msaaRenderTargetView && target->msaaDepthStencilView) {
        return true;
    }
    target->ReleaseMsaa();
    // Fall back to fewer samples if the device can't do the requested count.
    UINT quality = 0;
    while (samples >= 2 &&
           (FAILED(device->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, samples, &quality)) || quality == 0)) {
        samples /= 2;
    }
    if (samples < 2) {
        return false;
    }

    D3D11_TEXTURE2D_DESC colorDescription{};
    colorDescription.Width = target->width;
    colorDescription.Height = target->height;
    colorDescription.MipLevels = 1;
    colorDescription.ArraySize = 1;
    colorDescription.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    colorDescription.SampleDesc.Count = samples;
    colorDescription.Usage = D3D11_USAGE_DEFAULT;
    colorDescription.BindFlags = D3D11_BIND_RENDER_TARGET;
    D3D11_TEXTURE2D_DESC depthDescription = colorDescription;
    depthDescription.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthDescription.BindFlags = D3D11_BIND_DEPTH_STENCIL;

    HRESULT result = device->CreateTexture2D(&colorDescription, nullptr, &target->msaaTexture);
    if (SUCCEEDED(result)) {
        result = device->CreateRenderTargetView(target->msaaTexture, nullptr, &target->msaaRenderTargetView);
    }
    if (SUCCEEDED(result)) {
        result = device->CreateTexture2D(&depthDescription, nullptr, &target->msaaDepthTexture);
    }
    if (SUCCEEDED(result)) {
        result = device->CreateDepthStencilView(target->msaaDepthTexture, nullptr, &target->msaaDepthStencilView);
    }
    if (FAILED(result)) {
        logger::warn("Could not create {}x MSAA target ({}x{}): {:08X}", samples, target->width, target->height, static_cast<std::uint32_t>(result));
        target->ReleaseMsaa();
        return false;
    }
    target->msaaSamples = samples;
    return true;
}

bool RenderManager::RenderMesh(Mesh* sourceMesh, RenderTarget* target)
{
    if (!sourceMesh || !sourceMesh->IsValid() || !target || !target->initialized ||
        !renderContext || !InitializePipeline() || !sourceMesh->InitializeGpuResources(device)) {
        return false;
    }

    // Draw into the multisampled target when this mesh asks for MSAA; it is
    // resolved into target->texture before the copy to the mesh's output.
    const bool multisampled = sourceMesh->msaaSamples > 1 && EnsureMsaa(target, sourceMesh->msaaSamples);
    ID3D11RenderTargetView* renderTargetView = multisampled ? target->msaaRenderTargetView : target->renderTargetView;
    ID3D11DepthStencilView* depthStencilView = multisampled ? target->msaaDepthStencilView : target->depthStencilView;
    renderContext->OMSetRenderTargets(1, &renderTargetView, depthStencilView);
    renderContext->OMSetBlendState(opaqueBlendState, nullptr, 0xFFFFFFFF);
    renderContext->OMSetDepthStencilState(depthWriteState, 0);
    renderContext->RSSetState(rasterizerState);

    const D3D11_VIEWPORT viewport{
        0.0f,
        0.0f,
        static_cast<float>(target->width),
        static_cast<float>(target->height),
        0.0f,
        1.0f
    };
    const D3D11_RECT scissor{
        0,
        0,
        static_cast<LONG>(target->width),
        static_cast<LONG>(target->height)
    };
    renderContext->RSSetViewports(1, &viewport);
    renderContext->RSSetScissorRects(1, &scissor);

    renderContext->IASetInputLayout(inputLayout);
    renderContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    renderContext->VSSetShader(vertexShader, nullptr, 0);
    renderContext->PSSetShader(pixelShader, nullptr, 0);
    renderContext->GSSetShader(nullptr, nullptr, 0);
    renderContext->HSSetShader(nullptr, nullptr, 0);
    renderContext->DSSetShader(nullptr, nullptr, 0);
    renderContext->VSSetConstantBuffers(0, 1, &constantBuffer);
    renderContext->PSSetConstantBuffers(0, 1, &constantBuffer);
    renderContext->PSSetConstantBuffers(1, 1, &materialConstantBuffer);
    renderContext->PSSetSamplers(0, 1, &samplerState);

    // The host and its guests, drawn together against one depth buffer.
    std::vector<Mesh*> drawMeshes{sourceMesh};
    for (Mesh* guest : GuestMeshesLocked(sourceMesh->mesh)) {
        if (guest->InitializeGpuResources(device)) {
            drawMeshes.push_back(guest);
        }
    }

    const float clearColor[4]{0.0f, 0.0f, 0.0f, 0.0f};
    renderContext->ClearRenderTargetView(renderTargetView, clearColor);
    renderContext->ClearDepthStencilView(depthStencilView, D3D11_CLEAR_DEPTH, 1.0f, 0);

    constexpr float cameraY = CameraY;
    const DirectX::XMMATRIX world = GetWorldMatrix(*sourceMesh->mesh);
    DirectX::XMMATRIX view;
    DirectX::XMMATRIX projection;
    GetCameraMatrices(target->width, target->height, view, projection);

    SceneConstants constants{};
    DirectX::XMStoreFloat4x4(&constants.world, world);
    DirectX::XMStoreFloat4x4(
        &constants.worldViewProjection,
        world * view * projection);
    constants.cameraPosition = DirectX::XMFLOAT4(0.0f, cameraY, 0.0f, 1.0f);
    const std::size_t lightCount = std::min(sourceMesh->lights.size(), shadowLightCount);
    for (std::size_t lightIndex = 0; lightIndex < lightCount; ++lightIndex) {
        const MeshLight& light = sourceMesh->lights[lightIndex];
        constants.lightDirections[lightIndex] = DirectX::XMFLOAT4(
            light.direction.x,
            light.direction.y,
            light.direction.z,
            0.0f);
        constants.lightColors[lightIndex] = DirectX::XMFLOAT4(
            light.color.x,
            light.color.y,
            light.color.z,
            light.strength);
    }
    constants.ambientColor = DirectX::XMFLOAT4(
        sourceMesh->ambientColor[0],
        sourceMesh->ambientColor[1],
        sourceMesh->ambientColor[2],
        1.0f);
    constants.shadowParameters = DirectX::XMFLOAT4(
        1.0f / static_cast<float>(shadowMapResolution),
        1.5f,
        0.0015f,
        0.008f);
    constants.renderParameters = DirectX::XMFLOAT4(
        sourceMesh->exposure,
        static_cast<float>(lightCount),
        sourceMesh->gradingSaturation,
        sourceMesh->gradingContrast);
    constants.toneParameters = DirectX::XMFLOAT4(
        static_cast<float>(sourceMesh->toneMapping), sourceMesh->outputGamma, 0.0f, 0.0f);

    // The shadow volume holds the host and every guest, around the host.
    float shadowRadius = 1.0f;
    for (Mesh* drawn : drawMeshes) {
        float localShadowRadiusSquared = 0.0f;
        for (const MeshPart& part : drawn->parts) {
            for (const MeshVertex& vertex : part.vertices) {
                const float vertexRadiusSquared =
                    vertex.position[0] * vertex.position[0] +
                    vertex.position[1] * vertex.position[1] +
                    vertex.position[2] * vertex.position[2];
                localShadowRadiusSquared = std::max(localShadowRadiusSquared, vertexRadiusSquared);
            }
        }
        const float dx = drawn->mesh->position.x - sourceMesh->mesh->position.x;
        const float dy = drawn->mesh->position.y - sourceMesh->mesh->position.y;
        const float dz = drawn->mesh->position.z - sourceMesh->mesh->position.z;
        shadowRadius = std::max(shadowRadius,
                                std::sqrt(dx * dx + dy * dy + dz * dz) +
                                    std::sqrt(localShadowRadiusSquared) * std::abs(drawn->mesh->scale) * 1.05f);
    }
    constants.toneParameters.z = shadowRadius * 2.0f / static_cast<float>(shadowMapResolution);
    // Debug switches for tracking down shading artefacts, from
    // Data\SKSE\Plugins\MeshRenderingFramework.ini ([Debug] Shadows=0, NormalMaps=0).
    static const float debugFlags = [] {
        constexpr const char* path = R"(.\Data\SKSE\Plugins\MeshRenderingFramework.ini)";
        const int flags = (GetPrivateProfileIntA("Debug", "Shadows", 1, path) == 0 ? 1 : 0) |
                          (GetPrivateProfileIntA("Debug", "NormalMaps", 1, path) == 0 ? 2 : 0);
        if (flags) {
            logger::info("Debug switches from MeshRenderingFramework.ini: shadows {}, normal maps {}",
                         (flags & 1) ? "off" : "on", (flags & 2) ? "off" : "on");
        }
        return static_cast<float>(flags);
    }();
    // Shadows off for this mesh (IMesh_SetShadows): no shadow pass, the shader skips the lookup.
    const bool meshShadows = sourceMesh->shadowsEnabled;
    constants.toneParameters.w = meshShadows ? debugFlags : static_cast<float>(static_cast<int>(debugFlags) | 1);
    const DirectX::XMVECTOR shadowCenter = DirectX::XMVectorSet(
        sourceMesh->mesh->position.x,
        sourceMesh->mesh->position.y,
        sourceMesh->mesh->position.z,
        1.0f);
    DirectX::XMMATRIX lightViewProjections[shadowLightCount]{};
    for (std::size_t lightIndex = 0; lightIndex < lightCount; ++lightIndex) {
        const DirectX::XMVECTOR lightDirection = DirectX::XMVector3Normalize(
            DirectX::XMLoadFloat4(&constants.lightDirections[lightIndex]));
        const float upAlignment = std::abs(DirectX::XMVectorGetX(
            DirectX::XMVector3Dot(lightDirection, DirectX::XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f))));
        const DirectX::XMVECTOR lightUp = upAlignment > 0.95f
            ? DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f)
            : DirectX::XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f);
        const DirectX::XMVECTOR lightPosition = DirectX::XMVectorAdd(
            shadowCenter,
            DirectX::XMVectorScale(lightDirection, shadowRadius * 2.5f));
        const DirectX::XMMATRIX lightView = DirectX::XMMatrixLookAtRH(
            lightPosition,
            shadowCenter,
            lightUp);
        const DirectX::XMMATRIX lightProjection = DirectX::XMMatrixOrthographicRH(
            shadowRadius * 2.0f,
            shadowRadius * 2.0f,
            shadowRadius * 0.1f,
            shadowRadius * 5.0f);
        lightViewProjections[lightIndex] = lightView * lightProjection;
        DirectX::XMStoreFloat4x4(
            &constants.lightViewProjections[lightIndex],
            lightViewProjections[lightIndex]);
    }

    std::array<ID3D11ShaderResourceView*, MeshTextureSlotCount> fallbackTextures{
        fallbackWhiteTexture,
        fallbackNormalTexture,
        fallbackBlackTexture,
        fallbackBlackTexture,
        fallbackEnvironmentTexture,
        fallbackWhiteTexture,
        fallbackBlackTexture,
        fallbackBlackTexture,
        fallbackBlackTexture,
        fallbackWhiteTexture
    };

    ID3D11ShaderResourceView* noShadowTexture = nullptr;
    renderContext->PSSetShaderResources(10, 1, &noShadowTexture);
    renderContext->OMSetBlendState(opaqueBlendState, nullptr, 0xFFFFFFFF);
    renderContext->OMSetDepthStencilState(depthWriteState, 0);
    renderContext->RSSetState(shadowRasterizerState);
    const D3D11_VIEWPORT shadowViewport{
        0.0f,
        0.0f,
        static_cast<float>(shadowMapResolution),
        static_cast<float>(shadowMapResolution),
        0.0f,
        1.0f
    };
    renderContext->RSSetViewports(1, &shadowViewport);
    renderContext->VSSetShader(shadowVertexShader, nullptr, 0);
    renderContext->PSSetShader(shadowPixelShader, nullptr, 0);

    bool shadowsRendered = true;
    for (std::size_t lightIndex = 0; meshShadows && lightIndex < lightCount; ++lightIndex) {
        renderContext->OMSetRenderTargets(0, nullptr, shadowDepthViews[lightIndex]);
        renderContext->ClearDepthStencilView(
            shadowDepthViews[lightIndex],
            D3D11_CLEAR_DEPTH,
            1.0f,
            0);

        for (Mesh* drawn : drawMeshes) {
            SceneConstants shadowConstants{};
            DirectX::XMStoreFloat4x4(
                &shadowConstants.worldViewProjection,
                GetWorldMatrix(*drawn->mesh) * lightViewProjections[lightIndex]);
            D3D11_MAPPED_SUBRESOURCE shadowMapped{};
            if (FAILED(renderContext->Map(
                    constantBuffer,
                    0,
                    D3D11_MAP_WRITE_DISCARD,
                    0,
                    &shadowMapped))) {
                shadowsRendered = false;
                break;
            }
            std::memcpy(shadowMapped.pData, &shadowConstants, sizeof(shadowConstants));
            renderContext->Unmap(constantBuffer, 0);
            drawn->shadowCasterPass = true;
            drawn->Draw(renderContext, fallbackTextures.data(), materialConstantBuffer, false);
            drawn->Draw(renderContext, fallbackTextures.data(), materialConstantBuffer, true);
            drawn->shadowCasterPass = false;
        }
        if (!shadowsRendered) {
            break;
        }
    }
    renderContext->OMSetRenderTargets(0, nullptr, nullptr);
    if (!shadowsRendered) {
        renderContext->ClearState();
        return false;
    }

    renderContext->OMSetRenderTargets(1, &renderTargetView, depthStencilView);
    renderContext->OMSetBlendState(opaqueBlendState, nullptr, 0xFFFFFFFF);
    renderContext->OMSetDepthStencilState(depthWriteState, 0);
    renderContext->RSSetState(rasterizerState);
    renderContext->RSSetViewports(1, &viewport);
    renderContext->RSSetScissorRects(1, &scissor);
    renderContext->VSSetShader(vertexShader, nullptr, 0);
    renderContext->PSSetShader(pixelShader, nullptr, 0);
    renderContext->PSSetShaderResources(10, 1, &shadowTextureView);
    renderContext->PSSetSamplers(1, 1, &shadowSamplerState);

    // Each mesh with its own world transform (the host's camera, lights and grading).
    auto uploadFor = [&](Mesh* drawn) {
        SceneConstants meshConstants = constants;
        const DirectX::XMMATRIX meshWorld = GetWorldMatrix(*drawn->mesh);
        DirectX::XMStoreFloat4x4(&meshConstants.world, meshWorld);
        DirectX::XMStoreFloat4x4(&meshConstants.worldViewProjection, meshWorld * view * projection);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(renderContext->Map(constantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            return false;
        }
        std::memcpy(mapped.pData, &meshConstants, sizeof(meshConstants));
        renderContext->Unmap(constantBuffer, 0);
        return true;
    };
    bool rendered = true;
    for (Mesh* drawn : drawMeshes) {
        if (!uploadFor(drawn)) {
            rendered = false;
            break;
        }
        drawn->Draw(renderContext, fallbackTextures.data(), materialConstantBuffer, false);
    }
    if (rendered) {
        renderContext->OMSetBlendState(alphaBlendState, nullptr, 0xFFFFFFFF);
        renderContext->OMSetDepthStencilState(depthReadState, 0);
        for (Mesh* drawn : drawMeshes) {
            if (!uploadFor(drawn)) {
                rendered = false;
                break;
            }
            drawn->Draw(renderContext, fallbackTextures.data(), materialConstantBuffer, true);
        }
    }
    if (rendered) {
        renderContext->OMSetRenderTargets(0, nullptr, nullptr);
        if (multisampled) {
            renderContext->ResolveSubresource(target->texture, 0, target->msaaTexture, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
        }
        rendered = CopyRenderTargetToMesh(sourceMesh, target);
    }

    std::array<ID3D11ShaderResourceView*, MeshTextureSlotCount + 1> noTextures{};
    renderContext->PSSetShaderResources(0, static_cast<UINT>(noTextures.size()), noTextures.data());
    if (!rendered) {
        renderContext->ClearState();
        return false;
    }
    if (sourceMesh->asyncPresent) {
        // Hand the frame to the GPU and return; the shared output texture is
        // written in submission order, before the game's next use of it.
        if (!sourceMesh->presentQuery) {
            D3D11_QUERY_DESC queryDescription{};
            queryDescription.Query = D3D11_QUERY_EVENT;
            device->CreateQuery(&queryDescription, &sourceMesh->presentQuery);
        }
        if (sourceMesh->presentQuery) {
            renderContext->End(sourceMesh->presentQuery);
            renderContext->Flush();
            sourceMesh->presentPending = true;
            return true;
        }
    }
    return ExecuteCommands();
}

bool RenderManager::ExecuteCommands()
{
    if (!renderContext || !completionQuery) {
        return false;
    }

    renderContext->End(completionQuery);
    renderContext->Flush();
    HRESULT completionResult = S_FALSE;
    while (completionResult == S_FALSE) {
        completionResult = renderContext->GetData(completionQuery, nullptr, 0, 0);
        if (completionResult == S_FALSE) {
            SwitchToThread();
        }
    }
    return SUCCEEDED(completionResult);
}

bool RenderManager::RenderLocked(MeshRenderingFrameworkAPI::Internal::IMesh* outputMesh)
{
    if (!outputMesh || !presentationDevice || !device || !renderContext) {
        return false;
    }

    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshIterator = meshes.find(outputMesh);
    if (meshIterator == meshes.end() || !meshIterator->second) {
        return false;
    }
    // Called directly (an API render): capture and apply at once.
    const bool captured = meshIterator->second->UpdateAnimation();
    bool changed = meshIterator->second->ApplyPending() || captured;
    bool guestMust = false;
    const std::vector<Mesh*> guests = GuestMeshesLocked(outputMesh);
    for (Mesh* guest : guests) {
        const bool guestCaptured = guest->UpdateAnimation();
        changed = guest->ApplyPending() || guestCaptured || changed;
        guestMust = guestMust || guest->mesh->mustUpdate;
    }
    if (!outputMesh->mustUpdate && !guestMust &&
        (!outputMesh->alwaysUpdate || (meshIterator->second->renderOnChange && !changed))) {
        return outputMesh->SRV != nullptr;
    }
    ++meshIterator->second->timingRenders;

    const std::string targetKey = RenderTarget::GetKey(outputMesh->width, outputMesh->height);
    std::map<std::string, RenderTarget*>::iterator targetIterator = renderTarget.find(targetKey);
    if (targetIterator == renderTarget.end() || !targetIterator->second) {
        return false;
    }

    RenderTarget* target = targetIterator->second;
    if (!target->initialized) {
        InitRenderTarget(target);
    }
    if (!target->initialized || !RenderMesh(meshIterator->second, target)) {
        return false;
    }

    outputMesh->mustUpdate = false;
    for (Mesh* guest : guests) {
        guest->mesh->mustUpdate = false;
    }
    return true;
}

bool RenderManager::Render(MeshRenderingFrameworkAPI::Internal::IMesh* outputMesh)
{
    std::unique_lock lock(mutex);
    return RenderLocked(outputMesh);
}

void RenderManager::RenderPending()
{
    // The game's main thread: only read the live actors (UpdateAnimation
    // records the skinning and morph work) and hand the meshes to the worker.
    // Never wait for the lock: if the worker holds it, try again next tick.
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        return;
    }
    StartWorker();
    bool queued = false;
    for (const auto& [outputMesh, sourceMesh] : meshes) {
        if (!outputMesh || !sourceMesh) {
            continue;
        }
        if (!sourceMesh->workQueued) {
            if (outputMesh->saveNextFrame && outputMesh->savePath && SaveLocked(outputMesh, outputMesh->savePath)) {
                outputMesh->savePath = nullptr;
                outputMesh->saveNextFrame = false;
            }
            if (outputMesh->deleteAfterSave && !outputMesh->saveNextFrame) {
                DeleteLocked(outputMesh);
                break;  // the map changed; the rest wait for the next tick
            }
        }
        if (sourceMesh->workQueued || hostOf.contains(outputMesh)) {
            continue;  // a guest is drawn (and its changes queued) with its host
        }

        // Guests: their changes re-render the host.
        const std::vector<Mesh*> guests = GuestMeshesLocked(outputMesh);
        bool guestMust = false;
        bool guestAlways = false;
        for (Mesh* guest : guests) {
            guestMust = guestMust || guest->mesh->mustUpdate;
            guestAlways = guestAlways || guest->mesh->alwaysUpdate;
        }
        bool due = outputMesh->mustUpdate || outputMesh->alwaysUpdate || guestMust || guestAlways;
        if (due && sourceMesh->presentPending && sourceMesh->presentQuery) {
            // Don't queue a new frame while the GPU is still on the last one.
            if (renderContext->GetData(sourceMesh->presentQuery, nullptr, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_FALSE) {
                due = false;
            } else {
                sourceMesh->presentPending = false;
            }
        }
        if (due && sourceMesh->updateIntervalMs > 0) {
            // Throttle automatic re-renders to the mesh's requested rate, on a
            // fixed grid: measuring from the last render instead drifts by up to
            // a game frame each time, so the idle advances unevenly (jitter).
            // A few ms of slack lets a frame that lands just early still count.
            const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
            const std::chrono::milliseconds interval(sourceMesh->updateIntervalMs);
            const bool onGrid = now + std::chrono::milliseconds(4) >= sourceMesh->nextRenderTime;
            if (!outputMesh->mustUpdate && !guestMust) {
                due = onGrid;
            }
            if (due) {
                sourceMesh->nextRenderTime = now - sourceMesh->nextRenderTime > interval
                    ? now + interval  // fell behind (paused, hitch): restart the grid
                    : sourceMesh->nextRenderTime + interval;
            }
        }
        if (!due) {
            continue;
        }

        const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        bool changed = sourceMesh->UpdateAnimation();
        bool guestWork = false;
        for (Mesh* guest : guests) {
            changed = guest->UpdateAnimation() || changed;
            guestWork = guestWork || guest->pendingPose.valid || !guest->pendingMorphs.empty();
        }
        const std::chrono::steady_clock::time_point finished = std::chrono::steady_clock::now();
        sourceMesh->timingTotalMs += std::chrono::duration<double, std::milli>(finished - started).count();
        sourceMesh->timingMaxMs = std::max(sourceMesh->timingMaxMs, std::chrono::duration<double, std::milli>(finished - started).count());
        ++sourceMesh->timingCalls;
        sourceMesh->lastRenderTime = finished;

        const bool wanted = outputMesh->mustUpdate || guestMust || guestWork || changed || sourceMesh->pendingPose.valid ||
                            !sourceMesh->pendingMorphs.empty() || (outputMesh->alwaysUpdate && !sourceMesh->renderOnChange);
        if (!wanted) {
            continue;
        }
        sourceMesh->workQueued = true;
        {
            std::scoped_lock queueLock(workMutex);
            workQueue.push_back(outputMesh);
        }
        queued = true;

        if (sourceMesh->timingWindowStart.time_since_epoch().count() == 0) {
            sourceMesh->timingWindowStart = finished;
        } else if (finished - sourceMesh->timingWindowStart >= std::chrono::seconds(10)) {
            const double seconds = std::chrono::duration<double>(finished - sourceMesh->timingWindowStart).count();
            const double calls = std::max<std::uint32_t>(sourceMesh->timingCalls, 1);
            const double renders = std::max<std::uint32_t>(sourceMesh->timingRenders, 1);
            logger::info(
                "Timing ({}x{} mesh, {} parts): {:.1f} updates/s, {:.1f} renders/s; game thread avg {:.2f} ms, max {:.2f} ms, "
                "{:.1f} ms/s; worker avg {:.2f} ms (posing {:.2f})",
                outputMesh->width, outputMesh->height, sourceMesh->parts.size(), sourceMesh->timingCalls / seconds,
                sourceMesh->timingRenders / seconds, sourceMesh->timingTotalMs / calls, sourceMesh->timingMaxMs,
                sourceMesh->timingTotalMs / seconds, sourceMesh->timingWorkerMs / renders, sourceMesh->timingAnimationMs / renders);
            sourceMesh->timingWindowStart = finished;
            sourceMesh->timingTotalMs = 0.0;
            sourceMesh->timingMaxMs = 0.0;
            sourceMesh->timingAnimationMs = 0.0;
            sourceMesh->timingWorkerMs = 0.0;
            sourceMesh->timingCalls = 0;
            sourceMesh->timingRenders = 0;
        }
    }
    if (queued) {
        workReady.notify_one();
    }
}

void RenderManager::StartWorker()
{
    // Created once and never destroyed: joining a thread while the game
    // unloads DLLs can hang, and the process ending stops it anyway.
    static std::jthread* worker = nullptr;
    if (!worker) {
        worker = new std::jthread(WorkerLoop);
    }
}

void RenderManager::WorkerLoop(std::stop_token stopToken)
{
    std::vector<MeshRenderingFrameworkAPI::Internal::IMesh*> work;
    while (!stopToken.stop_requested()) {
        {
            std::unique_lock queueLock(workMutex);
            workReady.wait(queueLock, stopToken, [] { return !workQueue.empty(); });
            work.swap(workQueue);
        }
        for (MeshRenderingFrameworkAPI::Internal::IMesh* outputMesh : work) {
            // One mesh per lock, so the game thread's tick gets in between.
            std::unique_lock lock(mutex);
            RenderCapturedLocked(outputMesh);
        }
        work.clear();
    }
}

bool RenderManager::RenderCapturedLocked(MeshRenderingFrameworkAPI::Internal::IMesh* outputMesh)
{
    const std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshIterator = meshes.find(outputMesh);
    if (meshIterator == meshes.end() || !meshIterator->second) {
        return false;  // deleted since it was queued
    }
    Mesh* sourceMesh = meshIterator->second;
    sourceMesh->workQueued = false;
    if (!presentationDevice || !device || !renderContext) {
        return false;
    }

    const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    bool changed = sourceMesh->ApplyPending();
    bool guestMust = false;
    const std::vector<Mesh*> guests = GuestMeshesLocked(outputMesh);
    for (Mesh* guest : guests) {
        changed = guest->ApplyPending() || changed;
        guestMust = guestMust || guest->mesh->mustUpdate;
    }
    const std::chrono::steady_clock::time_point posed = std::chrono::steady_clock::now();
    bool rendered = false;
    if (outputMesh->mustUpdate || guestMust ||
        ((outputMesh->alwaysUpdate || !guests.empty()) && (!sourceMesh->renderOnChange || changed))) {
        ++sourceMesh->timingRenders;
        const std::string targetKey = RenderTarget::GetKey(outputMesh->width, outputMesh->height);
        const std::map<std::string, RenderTarget*>::iterator targetIterator = renderTarget.find(targetKey);
        if (targetIterator != renderTarget.end() && targetIterator->second) {
            RenderTarget* target = targetIterator->second;
            if (!target->initialized) {
                InitRenderTarget(target);
            }
            if (target->initialized && RenderMesh(sourceMesh, target)) {
                outputMesh->mustUpdate = false;
                for (Mesh* guest : guests) {
                    guest->mesh->mustUpdate = false;
                }
                rendered = true;
            }
        }
    }
    const std::chrono::steady_clock::time_point finished = std::chrono::steady_clock::now();
    sourceMesh->timingAnimationMs += std::chrono::duration<double, std::milli>(posed - started).count();
    sourceMesh->timingWorkerMs += std::chrono::duration<double, std::milli>(finished - started).count();
    return rendered;
}

void RenderManager::DeleteLocked(MeshRenderingFrameworkAPI::Internal::IMesh* outputMesh)
{
    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshIterator = meshes.find(outputMesh);
    if (meshIterator == meshes.end()) {
        return;
    }

    std::map<std::string, RenderTarget*>::iterator targetIterator;
    targetIterator = renderTarget.find(RenderTarget::GetKey(outputMesh->width, outputMesh->height));
    if (targetIterator != renderTarget.end()) {
        targetIterator->second->numReferences--;
        if (targetIterator->second->numReferences == 0) {
            delete targetIterator->second;
            renderTarget.erase(targetIterator);
        }
    }

    // Unlink it as a host (its guests draw themselves again) or as a guest.
    if (const auto hosted = guestsOf.find(outputMesh); hosted != guestsOf.end()) {
        for (MeshRenderingFrameworkAPI::Internal::IMesh* guest : hosted->second) {
            hostOf.erase(guest);
            guest->mustUpdate = true;
        }
        guestsOf.erase(hosted);
    }
    if (const auto host = hostOf.find(outputMesh); host != hostOf.end()) {
        std::vector<MeshRenderingFrameworkAPI::Internal::IMesh*>& list = guestsOf[host->second];
        list.erase(std::remove(list.begin(), list.end(), outputMesh), list.end());
        host->second->mustUpdate = true;
        if (list.empty()) {
            guestsOf.erase(host->second);
        }
        hostOf.erase(host);
    }

    Mesh* sourceMesh = meshIterator->second;
    meshes.erase(meshIterator);
    delete sourceMesh;
}

std::uint32_t RenderManager::AttachNifToBone(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* boneName, const MeshRenderingFrameworkAPI::BoneTransform* offset)
{
    std::unique_lock lock(mutex);
    const auto meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return 0;
    }
    return meshEntry->second->AttachNifToBone(nifPath, boneName, offset);
}

bool RenderManager::DetachNif(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, std::uint32_t attachmentId)
{
    std::unique_lock lock(mutex);
    const auto meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    return meshEntry->second->DetachNif(attachmentId);
}

bool RenderManager::SetMorphAdditive(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* triPath, const char* morphName, float value)
{
    std::unique_lock lock(mutex);
    const auto meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    return meshEntry->second->SetMorphAdditive(triPath, morphName, value);
}

bool RenderManager::FreezeLiveFace(MeshRenderingFrameworkAPI::Internal::IMesh* mesh)
{
    std::unique_lock lock(mutex);
    const auto meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    return meshEntry->second->FreezeLiveFace();
}

// ---- Extension level 15 (Tabletop Figures) ----

bool RenderManager::SetShapeOpacity(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* nifPath, const char* shapeName, float opacity)
{
    std::unique_lock lock(mutex);
    const auto meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    return meshEntry->second->SetShapeOpacity(nifPath, shapeName, opacity) != 0;
}

bool RenderManager::SetShadows(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, bool enabled)
{
    std::unique_lock lock(mutex);
    const auto meshEntry = meshes.find(mesh);
    if (meshEntry == meshes.end() || !meshEntry->second) {
        return false;
    }
    if (meshEntry->second->shadowsEnabled != enabled) {
        meshEntry->second->shadowsEnabled = enabled;
        mesh->mustUpdate = true;
    }
    return true;
}

bool RenderManager::GetBoneScreenPosition(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* boneName, float* xyz)
{
    if (!mesh || !boneName || !xyz) {
        return false;
    }
    std::unique_lock lock(mutex);
    const auto meshEntry = meshes.find(mesh);
    RE::NiPoint3 position;
    if (meshEntry == meshes.end() || !meshEntry->second || !meshEntry->second->GetBoneRenderPosition(boneName, &position) ||
        mesh->width == 0 || mesh->height == 0) {
        return false;
    }
    DirectX::XMMATRIX view;
    DirectX::XMMATRIX projection;
    GetCameraMatrices(mesh->width, mesh->height, view, projection);
    const DirectX::XMMATRIX worldView = GetWorldMatrix(*mesh) * view;
    const DirectX::XMVECTOR point = DirectX::XMVectorSet(position.x, position.y, position.z, 1.0f);
    const DirectX::XMVECTOR inView = DirectX::XMVector3TransformCoord(point, worldView);
    const DirectX::XMVECTOR clip = DirectX::XMVector3TransformCoord(point, worldView * projection);
    xyz[0] = (DirectX::XMVectorGetX(clip) * 0.5f + 0.5f) * static_cast<float>(mesh->width);
    xyz[1] = (0.5f - DirectX::XMVectorGetY(clip) * 0.5f) * static_cast<float>(mesh->height);
    xyz[2] = -DirectX::XMVectorGetZ(inView);
    return true;
}

std::vector<Mesh*> RenderManager::GuestMeshesLocked(MeshRenderingFrameworkAPI::Internal::IMesh* host)
{
    std::vector<Mesh*> result;
    const auto hosted = guestsOf.find(host);
    if (hosted == guestsOf.end()) {
        return result;
    }
    for (MeshRenderingFrameworkAPI::Internal::IMesh* guest : hosted->second) {
        const auto found = meshes.find(guest);
        if (found != meshes.end() && found->second && found->second->IsValid()) {
            result.push_back(found->second);
        }
    }
    return result;
}

bool RenderManager::AddGuest(MeshRenderingFrameworkAPI::Internal::IMesh* host, MeshRenderingFrameworkAPI::Internal::IMesh* guest)
{
    std::unique_lock lock(mutex);
    if (!host || !guest || host == guest || !meshes.contains(host) || !meshes.contains(guest) ||
        hostOf.contains(host) || guestsOf.contains(guest)) {
        return false;  // unknown, itself, or nesting (a guest can't host, a host can't be a guest)
    }
    if (const auto previous = hostOf.find(guest); previous != hostOf.end()) {
        if (previous->second == host) {
            return true;
        }
        std::vector<MeshRenderingFrameworkAPI::Internal::IMesh*>& list = guestsOf[previous->second];
        list.erase(std::remove(list.begin(), list.end(), guest), list.end());
        previous->second->mustUpdate = true;
        if (list.empty()) {
            guestsOf.erase(previous->second);
        }
    }
    hostOf[guest] = host;
    guestsOf[host].push_back(guest);
    host->mustUpdate = true;
    return true;
}

bool RenderManager::RemoveGuest(MeshRenderingFrameworkAPI::Internal::IMesh* host, MeshRenderingFrameworkAPI::Internal::IMesh* guest)
{
    std::unique_lock lock(mutex);
    const auto hosted = guestsOf.find(host);
    if (!host || !meshes.contains(host)) {
        return false;
    }
    if (hosted == guestsOf.end()) {
        return guest == nullptr;
    }
    std::vector<MeshRenderingFrameworkAPI::Internal::IMesh*>& list = hosted->second;
    bool removed = false;
    for (auto it = list.begin(); it != list.end();) {
        if (!guest || *it == guest) {
            hostOf.erase(*it);
            (*it)->mustUpdate = true;  // draws itself again
            it = list.erase(it);
            removed = true;
        } else {
            ++it;
        }
    }
    if (list.empty()) {
        guestsOf.erase(hosted);
    }
    host->mustUpdate = true;
    return removed || guest == nullptr;
}

void RenderManager::Delete(MeshRenderingFrameworkAPI::Internal::IMesh* outputMesh)
{
    if (!outputMesh) {
        return;
    }

    std::unique_lock lock(mutex);
    DeleteLocked(outputMesh);
}

void RenderManager::InitRenderTarget(RenderTarget* target)
{
    if (!target || !device || target->width == 0 || target->height == 0) {
        return;
    }

    target->initialized = false;
    ReleaseResource(target->depthStencilView);
    ReleaseResource(target->depthTexture);
    ReleaseResource(target->renderTargetView);
    ReleaseResource(target->texture);

    D3D11_TEXTURE2D_DESC colorDescription{};
    colorDescription.Width = target->width;
    colorDescription.Height = target->height;
    colorDescription.MipLevels = 1;
    colorDescription.ArraySize = 1;
    colorDescription.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    colorDescription.SampleDesc.Count = 1;
    colorDescription.Usage = D3D11_USAGE_DEFAULT;
    colorDescription.BindFlags = D3D11_BIND_RENDER_TARGET;

    HRESULT result = device->CreateTexture2D(&colorDescription, nullptr, &target->texture);
    if (SUCCEEDED(result)) {
        result = device->CreateRenderTargetView(target->texture, nullptr, &target->renderTargetView);
    }

    D3D11_TEXTURE2D_DESC depthDescription = colorDescription;
    depthDescription.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthDescription.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (SUCCEEDED(result)) {
        result = device->CreateTexture2D(&depthDescription, nullptr, &target->depthTexture);
    }
    if (SUCCEEDED(result)) {
        result = device->CreateDepthStencilView(target->depthTexture, nullptr, &target->depthStencilView);
    }

    if (FAILED(result)) {
        ReleaseResource(target->depthStencilView);
        ReleaseResource(target->depthTexture);
        ReleaseResource(target->renderTargetView);
        ReleaseResource(target->texture);
        return;
    }
    target->initialized = true;
}

bool RenderManager::Init(ID3D11Device* newDevice, ID3D11DeviceContext*)
{
    std::unique_lock lock(mutex);

    if (presentationDevice == newDevice && device && renderContext && completionQuery) {
        return InitializePipeline();
    }

    for (const std::pair<const std::string, RenderTarget*>& entry : renderTarget) {
        RenderTarget* target = entry.second;
        target->initialized = false;
        ReleaseResource(target->depthStencilView);
        ReleaseResource(target->depthTexture);
        ReleaseResource(target->renderTargetView);
        ReleaseResource(target->texture);
    }
    for (const std::pair<MeshRenderingFrameworkAPI::Internal::IMesh* const, Mesh*>& entry : meshes) {
        entry.second->ResetGpuResources();
    }

    ReleasePipeline();
    ReleaseResource(completionQuery);
    ReleaseResource(renderContext);
    ReleaseResource(device);
    presentationDevice = newDevice;

    if (!presentationDevice || !CreatePrivateDevice(presentationDevice, &device, &renderContext)) {
        logger::error("Could not create the private mesh-rendering device");
        return false;
    }

    D3D11_QUERY_DESC queryDescription{};
    queryDescription.Query = D3D11_QUERY_EVENT;
    HRESULT result = device->CreateQuery(&queryDescription, &completionQuery);
    if (FAILED(result) || !InitializePipeline()) {
        logger::error(
            "Could not initialize the private mesh-rendering pipeline: {:08X}",
            static_cast<std::uint32_t>(result));
        ReleasePipeline();
        ReleaseResource(completionQuery);
        ReleaseResource(renderContext);
        ReleaseResource(device);
        return false;
    }
    return true;
}

bool RenderManager::SaveLocked(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* filename)
{
    if (!mesh || !filename || !filename[0]) {
        return false;
    }

    if (!RenderLocked(mesh) || !mesh->SRV || !device || !renderContext) {
        return false;
    }

    std::map<MeshRenderingFrameworkAPI::Internal::IMesh*, Mesh*>::iterator meshIterator = meshes.find(mesh);
    if (meshIterator == meshes.end() || !meshIterator->second || !meshIterator->second->outputTexture) {
        return false;
    }

    std::filesystem::path path(filename);
    DirectX::ScratchImage image;
    const HRESULT captureResult = DirectX::CaptureTexture(
        device,
        renderContext,
        meshIterator->second->outputTexture,
        image);
    if (FAILED(captureResult)) {
        return false;
    }

    const std::wstring wideName = path.wstring();
    HRESULT saveResult = E_FAIL;
    if (_wcsicmp(path.extension().c_str(), L".dds") == 0) {
        saveResult = DirectX::SaveToDDSFile(
            image.GetImages(), image.GetImageCount(), image.GetMetadata(), DirectX::DDS_FLAGS_NONE, wideName.c_str());
    } else {
        saveResult = DirectX::SaveToWICFile(
            *image.GetImage(0, 0, 0), DirectX::WIC_FLAGS_FORCE_SRGB, GUID_ContainerFormatPng, wideName.c_str());
    }
    return SUCCEEDED(saveResult);
}

bool RenderManager::Save(MeshRenderingFrameworkAPI::Internal::IMesh* mesh, const char* filename)
{
    std::unique_lock lock(mutex);
    return SaveLocked(mesh, filename);
}

std::string RenderTarget::GetKey(uint32_t width, uint32_t height)
{
    return std::format("{}x{}", width, height);
}
