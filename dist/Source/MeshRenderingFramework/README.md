## Environment variables

[How to set up envioriment variables](https://gist.github.com/Thiago099/b45ec7832fb754325b29a61006bcd10c)

COMMONLIB_SSE_FOLDER

Clone this Repository, to somewhere safe and adds its path to this environment variable on Windows.

```bash
git clone --recursive https://github.com/alandtse/CommonLibVR
cd CommonLibVR
git checkout ng
```

If it does not compile, you could try cloning this repository. If I make any changes to commonlib, they will be here first.

https://github.com/Thiago099/CommonLibVR
  
## Optional ouput folder optional variables

- SKYRIM_FOLDER
- WILDLANDER_OWRT_FOLDER
- SKYRIM_OWRT_FOLDER
- SKYRIM_MODS_FOLDER2
- SKYRIM_MODS_FOLDER


## Description of the new features

https://github.com/QTR-Modding/SKSE-Menu-Framework-3/blob/master/README.md

## Mesh backend

NIF resources are parsed with [ousnius/nifly](https://github.com/ousnius/nifly) and rendered by this plugin's own Direct3D 11 pipeline. The renderer no longer clones objects into Skyrim's `UI3DSceneManager` or asks the Creation Engine to draw menu meshes.

The mesh pipeline uses its own deferred context and off-screen color/depth resources on Skyrim's D3D11 device. Meshes start with three directional lights matching the original renderer defaults and may contain up to eight lights. Every light casts rasterized, alpha-tested shadows through a filtered shadow-map array. The renderer does not hook Skyrim's render loop or bind mesh state directly to Skyrim's immediate context. Initial creation waits for GPU completion, and save calls return after the output file has been written. A 10 ms task loop renders meshes whose existing `mustUpdate` or `alwaysUpdate` fields request an update.

The path-based and form-based APIs load loose or archived game resources. NIF paths may be passed either as full resource paths (`meshes\weapons\iron\Longsword.nif`) or as model paths returned by game forms (`weapons\iron\Longsword.nif`); the renderer normalizes the latter under `meshes\`. The legacy `NiAVObject` list overloads remain in the public header for ABI compatibility, but return `nullptr`: nifly consumes serialized NIF streams and cannot reconstruct one from arbitrary live scene objects.

The public API and its original create, save, and delete exports remain unchanged, so existing copied API headers continue to work.

NPC meshes created from a unique loaded actor automatically follow that actor's live FaceGen expression, modifier, and phoneme morphs. For non-unique actors, call `Mesh::SetFaceMorphSource(actor)` after creating the mesh to select the actor instance whose live face should be mirrored.

`Mesh::SetExpression(expression, value)` applies an NPC expression directly from the default TRI files of its head parts. This path does not require a loaded actor and works independently of Skyrim's paused FaceGen update. `Mesh::SetMorph(triPath, morphName, value)` and `Mesh::ClearFaceMorphs()` expose the lower-level direct morph controls.

Skyrim HKX clips animate the skeleton. Use direct TRI expressions for independent rendered faces, or `SetFaceMorphSource` when live expression, modifier, and phoneme mirroring is desired.

## Per-mesh lights and exposure

Each mesh owns its light handles. `Mesh::GetLightCount()` and `Mesh::GetLight(index)` inspect the current lights, `Mesh::ClearLights()` removes them, and `Mesh::AddLight(...)` adds a configured directional light. A returned `Internal::ILight*` remains valid until its parent mesh clears its lights or is deleted. Do not delete a light handle directly.

```cpp
MeshRenderingFrameworkAPI::Mesh mesh("meshes\\example.nif", 512, 512);
mesh.ClearLights();

MeshRenderingFrameworkAPI::Internal::ILight* light = mesh.AddLight(
    -0.4f, 0.6f, 0.7f,
    1.0f, 0.9f, 0.8f,
    1.5f);

if (light) {
    MeshRenderingFrameworkAPI::Internal::ILight_SetDirection(light, -0.2f, 0.8f, 0.5f);
    MeshRenderingFrameworkAPI::Internal::ILight_SetColor(light, 1.0f, 0.75f, 0.6f);
    MeshRenderingFrameworkAPI::Internal::ILight_SetStrength(light, 2.0f);
}

mesh.SetExposure(1.25f);
```

Directions must be finite and nonzero. Color components, strength, and exposure must be finite and nonnegative. Adding a ninth light fails and returns `nullptr`. Light and exposure changes automatically request a new render. Exposure is applied before tone mapping.

## Live-actor tints and face bounds

Meshes built from a live actor use the stock head-part NIFs, which carry neither the actor's hair colour nor their FaceGen tint, so hair renders grey and faces untinted. These calls let a caller supply both, and locate the face for framing. They are new exports; existing exports and headers are unchanged, and the header wrappers return `false` on a framework build without them.

```cpp
// Hair colour (e.g. TESNPC::headRelatedData->hairColor->color / 255). Multiplies
// HairTint-shader parts directly, as the game does, ignoring the NIF's default.
mesh.SetHairTint(0.10f, 0.08f, 0.07f);
mesh.ClearHairTint();

// Face tint mask: mip 0 of a texture in any DXGI format the device can sample
// (RGBA8 for the player's runtime tint, BCn for NPC FaceTint DDS files).
// rowCount is the number of rows of rowPitch bytes (block rows for BCn).
// The pixels are copied; the texture is created on the private device at the
// next render and applied to face-tinted (FaceGen) parts in place of any
// FaceGen-file tint.
mesh.SetFaceTintPixels(DXGI_FORMAT_R8G8B8A8_UNORM, 512, 512, pixels, 2048, 512);
mesh.ClearFaceTint();

// Rest-pose bounds of the face head part, in the same NIF space as
// IMesh::boundMin/boundMax: frame on the face regardless of helmets or hair.
RE::NiPoint3 faceMin, faceMax;
mesh.GetFaceBounds(faceMin, faceMax);
```

```cpp
// Swap texture paths on the shapes loaded from one NIF (optionally one named
// shape), in Bethesda texture-set order; empty entries keep the NIF's texture.
// No material flags change, so this works for armour as well as skin. Useful
// for mirroring the live textures of a displayed outfit.
const char* paths[8] = {"textures\armor\x\x_d.dds", "textures\armor\x\x_n.dds"};
mesh.SetShapeTexturePaths("meshes\armor\x\x_1.nif", "Body", paths, 8);
```

```cpp
// Hide shapes the game doesn't draw: one shape, every shape from a NIF, or any
// shape whose name/path contains a keyword (e.g. SMP collision proxies).
mesh.SetShapeVisible("meshes\armor\x\x_1.nif", "HiddenStrap", false);
mesh.SetShapesVisibleMatching("virtual", false);
```

```cpp
// Per-mesh ambient (linear RGB; default 0.30, 0.32, 0.36) and an opt-in,
// colour-accurate output stage: per-channel gamma with saturation and contrast
// (1 = neutral). Saturation 0 keeps the original output (luminance tone map
// with a 50% desaturation), so existing callers look unchanged.
mesh.SetAmbientColor(0.12f, 0.10f, 0.09f);
mesh.SetColorGrading(1.0f, 1.08f);
```

```cpp
// Re-render automatically at most every 33 ms (about 30 fps) instead of every
// 10 ms tick. Explicit changes still render on the next tick.
mesh.SetUpdateInterval(33);

// Mirror an actor's live skeleton every update (head turns, gestures, physics
// bones), replacing any HKX clip while the actor's 3D exists. The anchor bone
// stays at its rest position so the subject stays framed.
mesh.SetLivePoseSource(actor, "NPC Head [Head]");
```

Tinted materials follow Skyrim's lighting shader: FaceGen faces overlay the tint mask on the base diffuse (`base^2 + 2*tint*base*(1-base)`, neutral at mid-grey), skin-tinted bodies use the same overlay with the skin colour (x1.01), and hair blends from white to the hair colour by the vertex colour's green channel. The maths runs on gamma-space values, converting around the renderer's sRGB sampling.

Because the framework renders on its own device, a live game texture can't be bound directly. Callers read it back on the game's render thread (e.g. copy `BSLightingShaderMaterialFacegen::tintTexture` to a staging texture) and pass the pixels.
