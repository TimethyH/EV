#include "ocean_scene.h"


#include <iostream>
#include <Shlwapi.h>

#include "core/EV.h"

#include <DirectXColors.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>

#include "nlohmann/json.hpp"

#include "compute_pso.h"
#include "convolution_pso.h"
#include "ocean_pso.h"
#include "rc_toy.h"
#include "fog.h"
#include "DX12/skybox_pso.h"
#include "DX12/root_signature.h"
#include "DX12/sdr_pso.h"
#include "DX12/skybox_pso.h"

#define PI 3.14159265359f

namespace
{
    // Image based lighting: resolution of the BRDF lookup table and the specular irradiance cubemap.
    constexpr uint32_t g_brdfTextureSize = 512;
    constexpr uint32_t g_specularMipLevels = 5;
    constexpr uint32_t g_skyboxCubemapSize = 1024;
    // Specular prefilter samples for mips 1-4 (mip 0 is a mirror and takes 1). Fix B phase 3, measured against 4096:
    // max display-space difference 0.018 (photo HDR with sun), 0.005 (physical sky); 16x less GPU work. Karis 2013
    // p. 6 uses 1024 as well, without the mip filtering.
    constexpr uint32_t g_specularSampleCount = 1024;
}


using namespace DirectX;
using namespace EV;
using json = nlohmann::json;

namespace
{
    // M2 "PT Debug" pass (pt_debug.hlsl).
    namespace PtDebugRoot
    {
        enum { OutputUAV, Constants, Tlas, RasterDepth, InstanceVertices, InstanceIndices, InstanceData, Environment,
            EmissiveLights, EnvImportance, PointLights, TransmittanceLut, MaterialTextures, Count };
    }

    // S0 1b: texture slots per instance in the MaterialTextures table (t0 space3): slot s of instance i sits at index
    // i * g_ptTextureSlots + s. The root signature has no DWORD left for another table, so M3 6c added its slots here
    // instead of new tables. 256 instances × 4 slots = 1024 views, copied whole every dispatch. Must match pt_common.hlsli.
    constexpr uint32_t g_ptTextureSlots = 4;
    constexpr uint32_t g_ptTextureSlotEmissive = 0;
    constexpr uint32_t g_ptTextureSlotBaseColor = 1;         // M3 6c: sRGB view, reads as linear
    constexpr uint32_t g_ptTextureSlotMetallicRoughness = 2; // M3 6c: linear; glTF G = roughness, B = metallic
    constexpr uint32_t g_ptTextureSlotNormal = 3;            // M3 6c: linear; tangent-space normal, xyz in 0…1

    // The "Env Importance" pass (env_importance.hlsl + env_importance_mips.hlsl share it).
    namespace EnvImportanceRoot
    {
        enum { Destination, Source, Environment, Count }; // u0 = mip being written, u1 = mip above it, t3 = sky cube
    }
    // ≈ the sun's size (0.5°) per texel in θ. Must match EnvImportanceSize in pt_common.hlsli.
    constexpr uint32_t g_envImportanceSize = 512;
    constexpr uint32_t g_envImportanceMips = 10;

    // SKY milestone: the sky LUT passes (u0 = the LUT being written). Sizes must match sky_common.hlsli.
    namespace SkyLutRoot
    {
        enum { Output, Count };
    }
    constexpr uint32_t g_skyTransmittanceLutWidth = 256; // view zenith cos
    constexpr uint32_t g_skyTransmittanceLutHeight = 64; // height above the ground
    // SKY-2: the multiple scattering LUT reads the transmittance LUT (t0 + linear clamp s0) and writes u0.
    namespace SkyMultiScatRoot
    {
        enum { Output, TransmittanceLut, Count };
    }
    constexpr uint32_t g_skyMultiScatLutSize = 32; // x = cos sun zenith, y = height ([H] §5.5: 32 × 32)
    constexpr uint32_t g_skyMultiScatDirections = 64; // threads per texel = sphere directions; numthreads(1, 1, 64)
    // SKY-3: the sky view LUT reads both LUTs (t0, t1 + linear clamp s0) and writes u0, every frame (camera + sun).
    namespace SkyViewRoot
    {
        enum { Output, TransmittanceLut, MultiScatLut, Constants, Count };
    }
    constexpr uint32_t g_skyViewLutWidth = 192;  // x = view azimuth measured from the sun's ([H] §5.3: 192 × 108)
    constexpr uint32_t g_skyViewLutHeight = 108; // y = view zenith angle, the horizon in the middle
    // b0 of sky_view.hlsl: must match its SkyViewConstants (8 floats = 8 root constants).
    struct SkyViewConstants
    {
        float cameraAltitude;    // km above the ground (EV's world is metres with y up; the ocean sits at y = 0)
        float sunDirection[3];   // unit vector TOWARDS the sun, world space
        float sunIlluminance[3]; // the sun's irradiance facing it, per color (Light Parameters color × PT "irradiance")
        float padding;
    };
    // SKY-3c: the raster sky (a full-screen triangle) reads the sky view LUT (t0) + transmittance (t1) in its pixel
    // shader; b0 goes to the vertex shader, b1 to the pixel shader.
    namespace SkyRasterRoot
    {
        enum { VsConstants, PsConstants, SkyViewLut, TransmittanceLut, Count };
    }
    // b0 of sky_raster_vs.hlsl (16 root constants).
    struct SkyRasterVsConstants
    {
        XMMATRIX inverseViewProjection; // inverse(view without translation × projection): screen to world directions
    };
    // b1 of sky_raster.hlsl: must match its SkyRasterConstants (8 root constants).
    struct SkyRasterConstants
    {
        float cameraAltitude;     // km above the ground
        float sunDirection[3];    // unit vector TOWARDS the sun, world space
        float sunCosRadius;       // cos of the disk's angular radius (GetPtSunConstants [3])
        float sunDiskRadiance[3]; // E / Ω per color above the atmosphere, 0 when "Sun disk" is off (GetPtSunConstants [4..6])
    };
    // SKY-4: the physical sky baked into an equirectangular panorama (sky_panorama.hlsl), which then goes through
    // BuildEnvironment like an HDR file: skybox cube, image based lighting, the path tracer's importance map.
    // u0 = the panorama, t0 = the sky view LUT, b0 = SkyPanoramaConstants, s0 = linear clamp.
    namespace SkyPanoramaRoot
    {
        enum { Output, SkyViewLut, Constants, Count };
    }
    constexpr uint32_t g_skyPanoramaWidth = 2048; // 2:1 like an HDR panorama; 0.18° per row, finer than the cube's 1024
    constexpr uint32_t g_skyPanoramaHeight = 1024;
    constexpr uint32_t g_skyPanoramaStableFrames = 8; // bake only once the sun / height stopped changing (no stutter while dragging)
    // b0 of sky_panorama.hlsl: must match its SkyPanoramaConstants (4 root constants).
    struct SkyPanoramaConstants
    {
        float cameraAltitude;  // km above the ground
        float sunDirection[3]; // unit vector TOWARDS the sun, world space
    };
    // SKY-5: the aerial perspective volume (sky_aerial_perspective.hlsl), every frame while "Physical sky" is on.
    // u0 = the volume, t0 = transmittance, t1 = multiple scattering, b0 = constants, s0 = linear clamp (as SkyViewRoot).
    namespace SkyAerialPerspectiveRoot
    {
        enum { Output, TransmittanceLut, MultiScatLut, Constants, Count };
    }
    constexpr uint32_t g_skyAerialPerspectiveSize = 32; // x, y = screen froxels, z = distance slices; = sky_common.hlsli
    // b0 of sky_aerial_perspective.hlsl: must match its AerialPerspectiveConstants (24 root constants).
    struct SkyAerialPerspectiveConstants
    {
        XMMATRIX inverseViewProjection; // inverse(view without translation × projection): NDC to world directions
        float cameraAltitude;           // km above the ground, × the distance scale
        float sunDirection[3];          // unit vector TOWARDS the sun, world space
        float sunIlluminance[3];        // as SkyViewConstants
        float padding;
    };
    // SKY-5: the volume put on top of the raster image (sky_raster_vs.hlsl + sky_aerial_apply.hlsl, a full-screen
    // triangle blended into "HDR Color"). b0 (vertex) = SkyRasterVsConstants, b1 (pixel) = SkyAerialApplyConstants,
    // t0 = the volume, t1 = the depth buffer, s0 = linear clamp.
    namespace SkyAerialApplyRoot
    {
        enum { VsConstants, PsConstants, AerialPerspective, SceneDepth, Count };
    }
    // b1 of sky_aerial_apply.hlsl: must match its AerialApplyConstants (20 root constants).
    struct SkyAerialApplyConstants
    {
        XMMATRIX inverseProjection; // clip to view space
        float viewportSize[2];      // pixels
        float distanceScale;        // Path Tracing panel "Distance scale"
        float padding;
    };

    // Per instance (index = InstanceID), for fetching a hit's vertices: a fixed-size SRV table until the bindless heap
    // (M8a). Must match MaxRtInstances in pt_common.hlsli. 256 (was 128, 2026-12-11): the atrium showcase is 213
    // meshes. Every slot is copied every frame, so its cost follows this number, not the scene.
    constexpr uint32_t g_maxRtInstances = 256;

    // StructuredBuffer<InstanceData> in pt_common.hlsli, one per instance.
    struct PtInstanceData
    {
        uint32_t indexSize;    // 2 (R16_UINT) or 4 (R32_UINT)
        uint32_t vertexStride; // bytes per vertex (60 for EV's VertexPositionNormalTangentBitangentTexture)
        uint32_t emissiveTriangleCount; // M3 4d: its triangles when it is in the light list, else 0 (MIS: light pdf of a hit)
        uint32_t doubleSided;  // S0 1a: 1 = its emission leaves both sides (glTF doubleSided), 0 = only the front
        XMFLOAT4 baseColor;    // M3 3d: Lambert albedo (rgb; a unused)
        XMFLOAT4 emission;     // M3 3d: light the surface gives off itself (rgb; a unused), 0 for most surfaces
        float objectToWorld[3][4]; // M3 4b: the instance's transform (= its instance desc's rows), for points on lights
        uint32_t hasEmissiveTexture; // S0 1b: 1 = slot g_ptTextureSlotEmissive holds its emissive texture, 0 = a null view
        float metallic;        // M3 6a: glTF metallicFactor (0 = dielectric, 1 = metal)
        float roughness;       // M3 6a: glTF roughnessFactor (the slider; the shader squares it into GGX's alpha)
        uint32_t hasBaseColorTexture;         // M3 6c: 1 = slot g_ptTextureSlotBaseColor holds a texture
        uint32_t hasMetallicRoughnessTexture; // M3 6c: 1 = slot g_ptTextureSlotMetallicRoughness holds a texture
        uint32_t hasNormalTexture;            // M3 6c: 1 = slot g_ptTextureSlotNormal holds a texture
        float transmission;    // M3 6d: glTF transmission factor (0 = opaque, 1 = glass)
        float ior;             // M3 6d: glTF IOR of the material (glass 1.5); the outside is air, 1.0
        XMFLOAT3 attenuationColor; // M3 6e: glTF volume: white light becomes this color after attenuationDistance
        float attenuationDistance; // M3 6e: scene units inside the glass; 0 = no absorption (glTF's infinity)
    };
    static_assert(sizeof(PtInstanceData) == 144, "must match pt_common.hlsli's InstanceInfo");

    // M3 4a: StructuredBuffer<EmissiveLight> in pt_common.hlsli: one entry per instance that gives off light, so NEE
    // can pick a light without searching every instance.
    struct PtEmissiveLight
    {
        uint32_t instanceID;    // index into InstanceData / the vertex + index tables
        uint32_t triangleCount; // its triangles (NEE picks one uniformly)
        uint32_t padding[2];
    };
    static_assert(sizeof(PtEmissiveLight) == 16, "must match pt_common.hlsli's EmissiveLight");

    // A raw (ByteAddressBuffer) view of a whole buffer; nullptr gives a null view (reads return 0).
    D3D12_SHADER_RESOURCE_VIEW_DESC RawBufferSrvDesc(uint64_t sizeInBytes)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
        desc.Format = DXGI_FORMAT_R32_TYPELESS;
        desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        desc.Buffer.NumElements = static_cast<UINT>(std::max<uint64_t>(sizeInBytes / 4, 1));
        desc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
        return desc;
    }

    // Same layout as pt_debug.hlsl's cbuffer. The matrices go in untransposed, like EV's other shaders: HLSL's
    // column-major packing + mul(matrix, vector) then equals DirectXMath's vector * matrix.
    struct PtDebugConstants
    {
        XMMATRIX inverseView;       // from view to world
        XMMATRIX inverseProjection; // from clip to view
        uint32_t outputSize[2];
        uint32_t viewMode;
        uint32_t frameIndex;  // +1 every frame: seeds the random numbers (M3)
        uint32_t sampleCount; // path tracer: samples already in the accumulation, 0 = reset (M3)
        uint32_t emissiveLightCount; // entries in EmissiveLights (M3 4a); the buffer itself always has >= 1
        uint32_t pointLightCount;    // entries in PointLights (M3 5d-3); the buffer itself always has >= 1
        uint32_t padding;
        float sun[8]; // M3 5d: SunDirection, SunCosThetaMax, SunRadiance, CameraAltitude (Ocean::GetPtSunConstants)
    };
    // 48 DWORDs of root constants; with the other root parameters the signature uses all 64 of its 64 DWORDs (S0 1b's
    // MaterialTextures table took the last one: new data goes into existing buffers / tables from now on).
    static_assert(sizeof(PtDebugConstants) == 192, "must match pt_common.hlsli's Constants");

    // What the Scene panel shows (Path Tracing panel).
    enum SceneView { SceneViewRaster, SceneViewPtDebug, SceneViewPathTracer };
    constexpr const char* g_sceneViews[] = { "Raster", "PT Debug", "Path tracer (M3)" };

    // ViewMode values, in pt_debug.hlsl's order.
    constexpr const char* g_ptDebugViews[] = { "UV", "Ray direction", "Hit / miss", "Depth", "Instance", "Barycentrics",
        "Depth difference", "Normal", "Sky (M3 step 1)", "Env warp", "Env pdf check", "Env pdf round trip",
        "Sun cone check" };
}

namespace
{
    constexpr const char* g_defaultSkybox = "assets/sky4k.hdr";

    /*
     * Ocean preset file (JSON), relative to the working directory. Only the user's presets are saved in it, the
     * built-in ones are made in code (BuiltInOceanPresets):
     *
     *  {
     *    "format": "EV Ocean Presets", "version": 1,
     *    "presets": [ { "name": "My Sea", "windSpeed": 12.0, ..., "oceanColor": [r, g, b, a], ...,
     *                   "skybox": "assets/bay2k.hdr" } ]
     *  }
     *
     * A missing key keeps the value of the Default preset, so older files still load.
     */
    constexpr const char* g_oceanPresetFile = "presets/ocean_presets.json";
    constexpr const char* g_oceanPresetFormat = "EV Ocean Presets";
    constexpr int         g_oceanPresetVersion = 1;

    // The preset values as they are named in the file.
    constexpr std::pair<const char*, float OceanPreset::*> g_oceanPresetFloats[] = {
        { "windSpeed", &OceanPreset::windSpeed },
        { "windDirection", &OceanPreset::windDirection },
        { "fetch", &OceanPreset::fetch },
        { "scale", &OceanPreset::scale },
        { "gamma", &OceanPreset::gamma },
        { "swell", &OceanPreset::swell },
        { "spreadBlend", &OceanPreset::spreadBlend },
        { "shortWavesFade", &OceanPreset::shortWavesFade },
        { "heightMod", &OceanPreset::heightMod },
        { "peakScatterIntensity", &OceanPreset::peakScatterIntensity },
        { "IBLIntensity", &OceanPreset::IBLIntensity },
        { "foamDecay", &OceanPreset::foamDecay },
        { "foamBias", &OceanPreset::foamBias },
        { "foamTrailingIntensity", &OceanPreset::foamTrailingIntensity },
        { "foamSoftness", &OceanPreset::foamSoftness },
        { "foamTextureSize", &OceanPreset::foamTextureSize },
        { "foamSharpness", &OceanPreset::foamSharpness },
        { "foamAlbedo", &OceanPreset::foamAlbedo },
    };
    constexpr std::pair<const char*, XMFLOAT4 OceanPreset::*> g_oceanPresetFloat4s[] = {
        { "oceanColor", &OceanPreset::oceanColor },
        { "scatterColor", &OceanPreset::scatterColor },
        { "foamCascadeWeights", &OceanPreset::foamCascadeWeights },
        { "sunColor", &OceanPreset::sunColor },
    };

    json WriteOceanPreset(const OceanPreset& preset)
    {
        json object = { { "name", preset.name } };
        for (const auto& [key, member] : g_oceanPresetFloats)
        {
            object[key] = preset.*member;
        }
        for (const auto& [key, member] : g_oceanPresetFloat4s)
        {
            const XMFLOAT4& value = preset.*member;
            object[key] = json::array({ value.x, value.y, value.z, value.w });
        }
        object["skybox"] = preset.skybox;
        object["sunPosition"] = json::array({ preset.sunPosition.x, preset.sunPosition.y, preset.sunPosition.z });
        return object;
    }

    // Values missing from the object keep the ones of 'fallback'.
    OceanPreset ReadOceanPreset(const json& object, const OceanPreset& fallback)
    {
        OceanPreset preset = fallback;
        preset.builtIn = false;
        preset.name = object.value("name", "");
        for (const auto& [key, member] : g_oceanPresetFloats)
        {
            preset.*member = object.value(key, preset.*member);
        }
        for (const auto& [key, member] : g_oceanPresetFloat4s)
        {
            const auto it = object.find(key);
            if (it != object.end() && it->is_array() && it->size() == 4)
            {
                preset.*member = XMFLOAT4((*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>(), (*it)[3].get<float>());
            }
        }
        preset.skybox = object.value("skybox", preset.skybox);
        if (const auto it = object.find("sunPosition"); it != object.end() && it->is_array() && it->size() == 3)
        {
            preset.sunPosition = XMFLOAT3((*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>());
        }
        return preset;
    }

    XMFLOAT4 ColorFromHex(uint32_t rgb)
    {
        return XMFLOAT4(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, 1.0f);
    }

    // The built-in presets, each a different sea. 'defaults' is the look the application starts with. Wind speed in
    // m/s and fetch in m go into JONSWAP: stronger wind over a longer fetch gives higher and longer waves. Swell
    // narrows the spreading around the wind direction, a low spread blend widens it into a confused, two-way sea.
    // The scatter color (lighter than the ocean color) glows through crests lit from behind, so most suns sit low in
    // front of the default view; heightMod is larger for smaller waves, it scales the wave height into that glow.
    std::vector<OceanPreset> BuiltInOceanPresets(const OceanPreset& defaults)
    {
        std::vector<OceanPreset> presets;
        auto add = [&](const char* name) -> OceanPreset&
        {
            OceanPreset& preset = presets.emplace_back(defaults);
            preset.name = name;
            preset.builtIn = true;
            return preset;
        };

        add("Default");

        // Almost no wind under a clear dawn sky: tiny ripples on a long, low undulation, a mirror for the sky.
        {
            OceanPreset& p = add("Glassy Calm");
            p.windSpeed = 0.2f;
            p.fetch = 1000000.0f;
            p.scale = 0.6f;
            p.gamma = 1.5f;
            p.swell = 1.0f;
            p.spreadBlend = 1.0f;
            p.shortWavesFade = 0.3f;
            p.oceanColor = ColorFromHex(0x0A2A3C);
            p.scatterColor = ColorFromHex(0x2E8C8A);
            p.heightMod = 5.0f;
            p.peakScatterIntensity = 0.6f;
            p.IBLIntensity = 0.7f;
            p.foamDecay = 2.0f;
            p.foamBias = -0.5f;
            p.foamTrailingIntensity = 0.5f;
            p.skybox = "assets/qwantani_dawn_puresky_2k.hdr";
            p.sunPosition = XMFLOAT3(264.0f, 59.0f, 360.0f);
            p.sunColor = XMFLOAT4(1.0f, 0.85f, 0.7f, 1.0f);
        }

        // Light breeze over a short fetch under a high sun: small choppy waves, bright turquoise water lit through
        // the crests, a little foam.
        {
            OceanPreset& p = add("Tropical Lagoon");
            p.windSpeed = 1.3f;
            p.fetch = 20000.0f;
            p.scale = 1.0f;
            p.gamma = 3.3f;
            p.swell = 0.1f;
            p.spreadBlend = 0.8f;
            p.shortWavesFade = 0.05f;
            p.oceanColor = ColorFromHex(0x0A5C78);
            p.scatterColor = ColorFromHex(0x3FE0C8);
            p.heightMod = 5.0f;
            p.peakScatterIntensity = 1.0f;
            p.IBLIntensity = 0.45f;
            p.foamDecay = 1.2f;
            p.foamBias = -0.1f;
            p.foamTrailingIntensity = 2.0f;
            p.skybox = "assets/sunflowers_puresky_2k.hdr";
            p.sunPosition = XMFLOAT3(240.0f, 190.0f, 330.0f); // Lower than the sky's sun (out of view) so the crests are back-lit.
            p.sunColor = XMFLOAT4(1.0f, 0.97f, 0.9f, 1.0f);
        }

        // Moderate open-ocean sea under fair-weather clouds: mid-blue, regular whitecaps.
        {
            OceanPreset& p = add("Trade Winds");
            p.windSpeed = 2.2f;
            p.fetch = 300000.0f;
            p.scale = 1.0f;
            p.gamma = 3.3f;
            p.swell = 0.3f;
            p.spreadBlend = 0.9f;
            p.shortWavesFade = 0.01f;
            p.oceanColor = ColorFromHex(0x0A3270);
            p.scatterColor = ColorFromHex(0x1E9A8A);
            p.heightMod = 4.0f;
            p.peakScatterIntensity = 1.0f;
            p.IBLIntensity = 0.4f;
            p.foamDecay = 0.5f;
            p.foamBias = 0.55f;
            p.foamTrailingIntensity = 4.0f;
            p.skybox = "assets/kloofendal_48d_partly_cloudy_puresky_2k.hdr";
            p.sunPosition = XMFLOAT3(240.0f, 190.0f, 330.0f); // Lower than the sky's sun (out of view) so the crests are back-lit.
            p.sunColor = XMFLOAT4(1.0f, 1.0f, 0.97f, 1.0f);
        }

        // Long-period swell from far away at sunset: big rolling hills of water from one direction, little local chop.
        {
            OceanPreset& p = add("Long Swell");
            p.windSpeed = 3.5f;
            p.windDirection = 250.0f; // Rolling towards the camera.
            p.fetch = 1000000.0f;
            p.scale = 1.0f;
            p.gamma = 7.0f;
            p.swell = 1.0f;
            p.spreadBlend = 1.0f;
            p.shortWavesFade = 0.013f;
            p.oceanColor = ColorFromHex(0x0A3358);
            p.scatterColor = ColorFromHex(0x2A8C8C);
            p.heightMod = 2.0f;
            p.peakScatterIntensity = 0.8f;
            p.IBLIntensity = 0.5f;
            p.foamDecay = 0.43f;
            p.foamBias = 0.675f;
            p.foamTrailingIntensity = 1.0f;
            p.foamSoftness = 0.081f;
            p.foamTextureSize = 30.0f;
            p.foamSharpness = 1.507f;
            p.skybox = "assets/sky4k.hdr";
        }

        // Rough, high wind under a cold, broken sky: blue-green to grey water, lots of choppy whitecaps.
        {
            OceanPreset& p = add("North Atlantic");
            p.windSpeed = 4.0f;
            p.fetch = 500000.0f;
            p.scale = 1.2f;
            p.gamma = 3.3f;
            p.swell = 0.2f;
            p.spreadBlend = 0.7f;
            p.shortWavesFade = 0.01f;
            p.oceanColor = ColorFromHex(0x0A1E26);
            p.scatterColor = ColorFromHex(0x1F8A6A);
            p.heightMod = 2.5f;
            p.peakScatterIntensity = 1.0f;
            p.IBLIntensity = 0.35f;
            p.foamDecay = 0.35f;
            p.foamBias = 0.4f;
            p.foamTrailingIntensity = 5.0f;
            p.skybox = "assets/snow_field_puresky_2k.hdr";
            p.sunPosition = XMFLOAT3(259.0f, 94.0f, 356.0f); // Low behind the clouds, in front of the camera: back-lit crests.
            p.sunColor = XMFLOAT4(0.7f, 0.7f, 0.7f, 1.0f);
        }

        // Very high wind from changing directions under heavy cloud: a confused sea, dark slate water, deep green
        // light through the crests, heavy foam that trails far behind the breakers.
        {
            OceanPreset& p = add("Storm");
            p.windSpeed = 6.0f;
            p.fetch = 800000.0f;
            p.scale = 1.5f;
            p.gamma = 3.3f;
            p.swell = 0.0f;
            p.spreadBlend = 0.2f;
            p.shortWavesFade = 0.01f;
            p.oceanColor = ColorFromHex(0x08121C);
            p.scatterColor = ColorFromHex(0x1A7A5E);
            p.heightMod = 1.0f;
            p.peakScatterIntensity = 1.0f;
            p.IBLIntensity = 0.3f;
            p.foamDecay = 0.3f;
            p.foamBias = 0.15f;
            p.foamTrailingIntensity = 4.0f;
            p.foamTextureSize = 10.0f;
            p.skybox = "assets/overcast_soil_puresky_2k.hdr";
            p.sunPosition = XMFLOAT3(259.0f, 94.0f, 356.0f); // Low behind the clouds, in front of the camera: back-lit crests.
            p.sunColor = XMFLOAT4(0.6f, 0.62f, 0.65f, 1.0f);
        }

        // A moonlit night: a gentle sea, near-black navy water, a cold glitter path under the moon.
        {
            OceanPreset& p = add("Midnight");
            p.windSpeed = 1.5f;
            p.fetch = 200000.0f;
            p.scale = 1.0f;
            p.gamma = 3.3f;
            p.swell = 0.4f;
            p.spreadBlend = 0.9f;
            p.shortWavesFade = 0.02f;
            p.oceanColor = ColorFromHex(0x020812);
            p.scatterColor = ColorFromHex(0x0E3A44);
            p.heightMod = 3.0f;
            p.peakScatterIntensity = 1.0f;
            p.IBLIntensity = 0.4f;
            p.foamDecay = 0.8f;
            p.foamBias = 0.2f;
            p.foamTrailingIntensity = 2.0f;
            p.foamAlbedo = 0.6f;
            p.skybox = "assets/kloppenheim_02_puresky_2k.hdr";
            p.sunPosition = XMFLOAT3(251.0f, 132.0f, 350.0f);
            p.sunColor = XMFLOAT4(0.3f, 0.33f, 0.42f, 1.0f);
        }

        // Harbour water at night: short, steep chop from a short fetch, dark green water, the waterfront's lights
        // smeared across the ripples.
        {
            OceanPreset& p = add("Harbour Lights");
            p.windSpeed = 1.2f;
            p.fetch = 5000.0f;
            p.scale = 1.0f;
            p.gamma = 2.0f;
            p.swell = 0.0f;
            p.spreadBlend = 0.6f;
            p.shortWavesFade = 0.02f;
            p.oceanColor = ColorFromHex(0x061A16);
            p.scatterColor = ColorFromHex(0x1A5040);
            p.heightMod = 4.0f;
            p.peakScatterIntensity = 1.0f;
            p.IBLIntensity = 0.6f;
            p.foamDecay = 1.5f;
            p.foamBias = 0.0f;
            p.foamTrailingIntensity = 1.0f;
            p.skybox = "assets/bay2k.hdr";
            p.sunPosition = XMFLOAT3(255.0f, 137.0f, 344.0f);
            p.sunColor = XMFLOAT4(0.6f, 0.35f, 0.15f, 1.0f);
        }

        return presets;
    }
}

Camera Ocean::m_camera; // Staticly defined in .h to get its position for the effectsPSO -> to shader

XMMATRIX XM_CALLCONV LookAtMatrix(FXMVECTOR position, FXMVECTOR direction, FXMVECTOR up)
{
    assert(!XMVector3Equal(direction, XMVectorZero()));
    assert(!XMVector3IsInfinite(direction));
    assert(!XMVector3Equal(up, XMVectorZero()));
    assert(!XMVector3IsInfinite(up));


    XMVECTOR zAxis = XMVector3Normalize(direction);
    XMVECTOR xAxis = XMVector3Cross(up, zAxis);
    xAxis = XMVector3Normalize(xAxis);

    XMVECTOR yAxis = XMVector3Cross(zAxis, xAxis);
    yAxis = XMVector3Normalize(yAxis);

    XMMATRIX matrix(xAxis, yAxis, zAxis, position);
    return matrix;
}

// 32bit to 16bit precision helper
static uint16_t FloatToHalf(float f) {
    uint32_t x;
    memcpy(&x, &f, sizeof(float));
    uint16_t sign = (x >> 31) << 15;
    uint16_t exponent = ((x >> 23) & 0xFF);
    uint32_t mantissa = x & 0x7FFFFF;
    if (exponent == 0)       return sign;               // zero/denormal -> zero
    if (exponent == 255)     return sign | 0x7C00 | (mantissa ? 0x200 : 0); // inf/nan
    int16_t e = (int16_t)exponent - 127 + 15;
    if (e >= 31)             return sign | 0x7C00;      // overflow -> inf
    if (e <= 0)              return sign;               // underflow -> zero
    return sign | (e << 10) | (uint16_t)(mantissa >> 13);
}


Ocean::Ocean(const std::wstring& name, uint32_t width, uint32_t height, bool bVSync)
    : super(name, width, height, bVSync)
    , m_forward(0)
    , m_backward(0)
    , m_left(0)
    , m_right(0)
    , m_up(0)
    , m_down(0)
    , m_pitch(0)
    , m_yaw(0)
    , m_width(width)
    , m_height(height)
    , m_vSync(bVSync)
    , m_contentLoaded(false)
{
    m_pWindow = Application::Get().CreateRenderWindow(name, width, height);

    m_pWindow->Update += UpdateEvent::slot(&Ocean::OnUpdate, this);

    // Hookup Window callbacks.
    m_pWindow->Update += UpdateEvent::slot(&Ocean::OnUpdate, this);
    m_pWindow->Resize += ResizeEvent::slot(&Ocean::OnResize, this);
    m_pWindow->DPIScaleChanged += DPIScaleEvent::slot(&Ocean::OnDPIScaleChanged, this);
    m_pWindow->KeyPressed += KeyboardEvent::slot(&Ocean::OnKeyPress, this);
    m_pWindow->KeyReleased += KeyboardEvent::slot(&Ocean::OnKeyRelease, this);
    m_pWindow->MouseMoved += MouseMotionEvent::slot(&Ocean::OnMouseMove, this);

    XMVECTOR cameraPos = XMVectorSet(0, 5, -20, 1);
    XMVECTOR cameraTarget = XMVectorSet(0, 5, 0, 1);
    XMVECTOR cameraUp = XMVectorSet(0, 1, 0, 0);

    m_camera.SetLookAt(cameraPos, cameraTarget, cameraUp);

    m_pAlignedCameraData = (CameraData*)_aligned_malloc(sizeof(CameraData), 16);
    m_pAlignedCameraData->m_initialPosition = m_camera.GetTranslation();
    m_pAlignedCameraData->m_initialRotation = m_camera.GetRotation();

    // Init();     
}

Ocean::~Ocean()
{
    _aligned_free(m_pAlignedCameraData);
}

void Ocean::OnDPIScaleChanged(DPIScaleEventArgs& e)
{
    m_GUI->SetScaling(e.DPIScale);
}

void Ocean::OnResize(ResizeEventArgs& e)
{
    m_width = std::max(1, e.width);
    m_height = std::max(1, e.height);

    // The scene itself is rendered at the size of the editor's Scene panel, see ResizeViewport.
    m_swapChain->Resize(m_width, m_height);
}

void Ocean::ResizeViewport(uint32_t width, uint32_t height)
{
    m_viewportWidth = std::max(1u, width);
    m_viewportHeight = std::max(1u, height);

    float aspectRatio = m_viewportWidth / (float)m_viewportHeight;
    m_camera.SetProjection(45.0f, aspectRatio, CAMERA_NEAR_PLANE, CAMERA_FAR_PLANE);

    // The HDR color and depth buffers are render graph textures, created at the size RecordRenderGraph asks for.
    if (m_viewportTexture)
    {
        m_viewportTexture->Resize(m_viewportWidth, m_viewportHeight);
    }
    if (m_ptAccumulation)
    {
        m_ptAccumulation->Resize(m_viewportWidth, m_viewportHeight);
        m_ptResetRequested = true; // new pixels: the old average doesn't belong to them
    }
}

void Ocean::CreateBRDFLUT()
{
    auto& app = Application::Get();
    auto& computeQueue = app.GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);
    auto commandList = computeQueue.GetCommandList();

    DXGI_FORMAT brdfLutFormat = DXGI_FORMAT_R16G16_FLOAT; // TODO: less precision might also be fine
    auto BRDFDesc = CD3DX12_RESOURCE_DESC::Tex2D(brdfLutFormat, g_brdfTextureSize, g_brdfTextureSize);
    BRDFDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    auto brdfLUT = app.CreateTexture(BRDFDesc);
    brdfLUT->SetName(L"BRDF LUT ");

    D3D12_SHADER_RESOURCE_VIEW_DESC brdfSRVDesc = {};
    brdfSRVDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
    brdfSRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    brdfSRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    brdfSRVDesc.Texture2D.MostDetailedMip = 0;
    brdfSRVDesc.Texture2D.MipLevels = 1;

    auto brdfLUTSRV = app.CreateShaderResourceView(brdfLUT, &brdfSRVDesc);

    m_brdfLutPSO->DispatchBRDFLUT(commandList, brdfLUT, g_brdfTextureSize);
    computeQueue.WaitForFenceValue(computeQueue.ExecuteCommandList(commandList));

    // A new texture instead of overwriting the old one, which frames still in flight may be reading.
    // SetEnvironment hands it to the PSOs.
    m_brdfLUT = brdfLUT;
    m_brdfLUTSRV = brdfLUTSRV;
}

void Ocean::UpdateImageBasedLighting()
{
    const uint32_t shaderVersion = m_convolutionPSO->GetShaderVersion() + m_specularConvolutionPSO->GetShaderVersion() +
        m_brdfLutPSO->GetShaderVersion();
    if (shaderVersion == m_iblShaderVersion || !m_skyboxTexture)
    {
        return;
    }
    m_iblShaderVersion = shaderVersion;

    CreateBRDFLUT();
    BuildEnvironment(m_skyboxTexture, false); // the physical panorama already has its mips
}

void Ocean::SetEnvironment(const std::shared_ptr<Texture>& panorama)
{
    // An HDR file (start-up or dropped into the editor). While the physical sky is the environment, only remember it:
    // unticking "Physical sky" brings it back (UpdatePhysicalSkyEnvironment).
    m_hdrPanorama = panorama;
    if (!m_physicalSkyEnvironmentActive)
    {
        BuildEnvironment(panorama, false);
    }
}

// SKY-4: called before OnRender. Fix B: no CPU waits. The bake pass of the frame before wrote m_skyPanorama on the
// direct queue: the compute queue waits for that on the GPU, builds the environment, and a later frame swaps it in
// once its fence completed. Until then the old environment stays and no new bake starts (it would overwrite the
// panorama the build is reading).
void Ocean::UpdatePhysicalSkyEnvironment()
{
    auto& directQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_DIRECT);
    auto& computeQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);
    if (!m_physicalSky)
    {
        m_skyPanoramaBakePending = false; // unticked between the bake and now: that panorama isn't wanted any more
    }

    // A finished build: swap it in, unless "Physical sky" was unticked meanwhile (then it's dropped).
    if (m_pendingEnvironmentFence != 0 && computeQueue.IsFenceComplete(m_pendingEnvironmentFence))
    {
        if (m_physicalSky)
        {
            ApplyEnvironment(m_pendingEnvironment);
            m_physicalSkyEnvironmentActive = true;
            ++m_skyPanoramaBakes;
        }
        m_pendingEnvironment = {};
        m_pendingEnvironmentFence = 0;
    }

    if (m_physicalSky && m_skyPanoramaBakePending)
    {
        // Phase 2: rewrite the set that isn't the environment. Frames already submitted may still read it, and its
        // state (PIXEL_SHADER_RESOURCE) is one a compute list can't transition from, so a direct list moves it to
        // COMMON after those frames. The Wait below then covers both: the panorama's bake and that list.
        EnvironmentMaps& target = m_physicalSkyMaps[m_physicalSkyMaps[0].cubemap == m_skyboxCubemap ? 1 : 0];
        if (target.cubemap)
        {
            auto releaseList = directQueue.GetCommandList();
            releaseList->TransitionBarrier(target.cubemap, D3D12_RESOURCE_STATE_COMMON);
            releaseList->TransitionBarrier(target.diffuseIrradiance, D3D12_RESOURCE_STATE_COMMON);
            releaseList->TransitionBarrier(target.specularIrradiance, D3D12_RESOURCE_STATE_COMMON);
            directQueue.ExecuteCommandList(releaseList);
        }
        computeQueue.Wait(directQueue); // GPU-side: the build starts after the frame that baked the panorama
        m_pendingEnvironmentFence = StartEnvironmentBuild(m_skyPanorama, true, target);
        m_pendingEnvironment = target;
        m_skyPanoramaBakePending = false;
    }
    else if (!m_physicalSky && m_physicalSkyEnvironmentActive && m_hdrPanorama)
    {
        directQueue.Flush(); // frames in flight may still read the physical cube's views
        m_physicalSkyEnvironmentActive = false;
        BuildEnvironment(m_hdrPanorama, false); // rare and user-triggered, so it may wait
    }
}

void Ocean::BuildEnvironment(const std::shared_ptr<Texture>& panorama, bool generateMips)
{
    auto& computeQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);
    EnvironmentMaps maps;
    computeQueue.WaitForFenceValue(StartEnvironmentBuild(panorama, generateMips, maps));
    // The compute queue runs in order, so a pending build finished too; this newer one replaces it.
    m_pendingEnvironment = {};
    m_pendingEnvironmentFence = 0;
    ApplyEnvironment(maps);
}

uint64_t Ocean::StartEnvironmentBuild(const std::shared_ptr<Texture>& panorama, bool generateMips, EnvironmentMaps& maps)
{
    auto& app = Application::Get();
    auto& computeQueue = app.GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);
    auto commandList = computeQueue.GetCommandList();

    // PanoToCubemap reads the panorama's mips (an HDR file is loaded with them; the baked sky gets them here).
    if (generateMips)
    {
        commandList->GenerateMips(panorama);
    }

    // The textures + views, once per set (phase 2: the physical sky's sets are reused, HDR files get new ones).
    if (!maps.cubemap)
    {
        auto cubemapDesc = panorama->GetD3D12ResourceDesc();
        cubemapDesc.Width = cubemapDesc.Height = g_skyboxCubemapSize;
        cubemapDesc.DepthOrArraySize = 6;
        cubemapDesc.MipLevels = 0;
        maps.cubemap = app.CreateTexture(cubemapDesc);
        maps.cubemap->SetName(L"Skybox Cubemap");

        D3D12_SHADER_RESOURCE_VIEW_DESC cubemapSRVDesc = {};
        cubemapSRVDesc.Format = cubemapDesc.Format;
        cubemapSRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        cubemapSRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
        cubemapSRVDesc.TextureCube.MipLevels = (UINT)-1;  // Use all mips.
        maps.cubemapSRV = app.CreateShaderResourceView(maps.cubemap, &cubemapSRVDesc);

        // Diffuse and specular irradiance cubemaps.
        DXGI_FORMAT irradianceFormat = DXGI_FORMAT_R16G16B16A16_FLOAT; // TODO: less precision might also be fine
        auto irradianceDesc = CD3DX12_RESOURCE_DESC::Tex2D(irradianceFormat, m_convolutionPlaneSize, m_convolutionPlaneSize, 6);
        irradianceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        auto specularDesc = CD3DX12_RESOURCE_DESC::Tex2D(irradianceFormat, g_brdfTextureSize, g_brdfTextureSize, 6, g_specularMipLevels);
        specularDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        maps.diffuseIrradiance = app.CreateTexture(irradianceDesc);
        maps.diffuseIrradiance->SetName(L"Diffuse Irradiance Texture");
        maps.specularIrradiance = app.CreateTexture(specularDesc);
        maps.specularIrradiance->SetName(L"Specular Irradiance Texture");

        D3D12_SHADER_RESOURCE_VIEW_DESC irradianceSRVDesc = {};
        irradianceSRVDesc.Format = irradianceFormat;
        irradianceSRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        irradianceSRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
        irradianceSRVDesc.TextureCube.MipLevels = 1;
        maps.diffuseSRV = app.CreateShaderResourceView(maps.diffuseIrradiance, &irradianceSRVDesc);
        irradianceSRVDesc.TextureCube.MipLevels = g_specularMipLevels;
        maps.specularSRV = app.CreateShaderResourceView(maps.specularIrradiance, &irradianceSRVDesc);
    }
    maps.panorama = panorama;

    // Convert the 2D panorama to a cubemap, then the two convolutions.
    commandList->PanoToCubemap(maps.cubemap, panorama, 0); // tweak mip quality to blur HDR
    m_convolutionPSO->Dispatch(commandList, maps.cubemapSRV, maps.diffuseIrradiance, m_convolutionPlaneSize, m_convolutionSampleCount);
    m_specularConvolutionPSO->DispatchSpecular(commandList, maps.cubemapSRV, maps.specularIrradiance, g_brdfTextureSize, g_specularSampleCount, g_specularMipLevels);

    // Touched only by the compute queue until ApplyEnvironment; the direct queue's first use after the swap
    // transitions them to PIXEL_SHADER_RESOURCE (a compute queue can't).
    return computeQueue.ExecuteCommandList(commandList);
}

void Ocean::ApplyEnvironment(const EnvironmentMaps& maps)
{
    // Frames still in flight keep the previous textures alive (command lists track them).
    m_skyboxTexture = maps.panorama;
    m_skyboxCubemap = maps.cubemap;
    m_skyboxCubemapSRV = maps.cubemapSRV;
    m_diffuseIrradianceMap = maps.diffuseIrradiance;
    m_specularIrradianceMap = maps.specularIrradiance;
    m_diffuseCubemapSRV = maps.diffuseSRV;
    m_specularCubemapSRV = maps.specularSRV;
    m_envImportanceDirty = true;

    m_unlitPSO->SetIBLTextures(m_diffuseCubemapSRV, m_specularCubemapSRV, m_brdfLUTSRV);
    m_displacementPSO->SetIBLTextures(m_diffuseCubemapSRV, m_specularCubemapSRV, m_brdfLUTSRV);
}

std::wstring Ocean::GetModulePath()
{
    WCHAR buffer[MAX_PATH];
    GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    PathRemoveFileSpecW(buffer);
    return std::wstring(buffer);
}

bool Ocean::LoadingProgress(float loadingProgress)
{
    m_loadingProgress = loadingProgress;

    // This function should return false to cancel the loading process.
    return !m_cancelLoading;
}

bool Ocean::LoadScene(const std::wstring& sceneFile)
{
    using namespace std::placeholders;  // For _1 used to denote a placeholder argument for std::bind.

    m_isLoading = true;
    m_cancelLoading = false;

    auto& commandQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COPY);
    auto  commandList = commandQueue.GetCommandList();

    // Load a scene, passing an optional function object for receiving loading progress events.
    m_loadingText = std::string("Loading ") + ConvertString(sceneFile) + "...";
    auto scene = commandList->LoadSceneFromFile(sceneFile, std::bind(&Ocean::LoadingProgress, this, _1));

    if (scene)
    {
        // Scale the scene so it fits in the camera frustum.
        DirectX::BoundingSphere s;
        BoundingSphere::CreateFromBoundingBox(s, scene->GetAABB());
        auto scale = 50.0f / (s.Radius * 2.0f);
        s.Radius *= scale;

        scene->GetRootNode()->SetLocalTransform(XMMatrixScaling(scale, scale, scale));

        // Position the camera so that it is looking at the loaded scene.
        auto cameraRotation = m_camera.GetRotation();
        auto cameraFoV = m_camera.GetFov();
        auto distanceToObject = s.Radius / std::tanf(XMConvertToRadians(cameraFoV) / 2.0f);

        auto cameraPosition = XMVectorSet(0, 0, -distanceToObject, 1);
        //        cameraPosition      = XMVector3Rotate( cameraPosition, cameraRotation );
        auto focusPoint = XMVectorSet(s.Center.x * scale, s.Center.y * scale, s.Center.z * scale, 1.0f);
        cameraPosition = cameraPosition + focusPoint;

        // TODO: Make cam look a .
        // m_camera.SetTranslation(cameraPosition);
        // m_camera.SetLookAt(focusPoint);

        m_scene = scene;
    }

    commandQueue.ExecuteCommandList(commandList);

    // Ensure that the scene is completely loaded before rendering.
    commandQueue.Flush();

    // Loading is finished.
    m_isLoading = false;

    return scene != nullptr;
}

bool Ocean::LoadContent()
{
    auto& app = Application::Get();
    auto device = app.GetDevice();

    // Create Swapchain
    m_swapChain = app.CreateSwapchain(m_pWindow->GetWindowHandle(), DXGI_FORMAT_R8G8B8A8_UNORM);
    m_swapChain->SetVSync(m_vSync);

    m_GUI = app.CreateGUI(m_pWindow->GetWindowHandle(), m_swapChain->GetRenderTarget());

    // This magic here allows ImGui to process window messages.(TODO: not sure how this works yet)
    app.wndProcHandler += WndProcEvent::slot(&GUI::WndProcHandler, m_GUI);

    // Editor UI: the scene is shown in a dockable viewport, the parameter windows become docked panels.
    m_editor = std::make_unique<Editor>(m_GUI);
    m_editor->SetCamera(&m_camera);
    m_editor->SetCameraClipPlanes(CAMERA_NEAR_PLANE, CAMERA_FAR_PLANE);
    // OnUpdate rebuilds the camera rotation from pitch and yaw, so follow the editor when it moves the camera
    // (a scene file was opened or play mode stopped).
    m_editor->SetCameraChangedCallback([this]()
    {
        XMFLOAT3 forward;
        XMStoreFloat3(&forward, XMVector3Rotate(XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f), m_camera.GetRotation()));
        m_pitch = XMConvertToDegrees(std::asin(std::clamp(-forward.y, -1.0f, 1.0f)));
        m_yaw = XMConvertToDegrees(std::atan2(forward.x, forward.z));
    });
    m_editor->AddMenuCallback([this]() { DrawMenu(); });
    m_editor->AddPanel("Ocean Parameters", [this]() { DrawOceanParameters(); }, Editor::DockSlot::Right, m_showOceanParams);
    m_editor->AddPanel("Light Parameters", [this]() { DrawLightParameters(); }, Editor::DockSlot::Right, m_showLightParams);
    m_editor->AddPanel("Path Tracing", [this]() { DrawPathTracingPanel(); }, Editor::DockSlot::Right, m_showPathTracingPanel);

    // RC-0 (2D radiance cascades toy): its canvas is a tab next to the Scene view.
    m_rcToy = std::make_shared<RcToy>();
    m_rcToy->Initialize();
    m_editor->AddPanel("RC-0", [this]() { m_rcToy->DrawPanel(*m_editor); }, Editor::DockSlot::Center, m_showRcToyPanel);

    // Volumetric Fog
    m_volumetricFog = std::make_shared<VolumetricFog>();
    m_volumetricFog->Initialize();

    // Start the loading task to perform async loading of the scene file.
    // m_loadingTask = std::async(std::launch::async, std::bind(&Ocean::LoadScene, this,
    //     L"assets/sponza/sponza_nobanner.obj"));    
	
	// m_loadingTask = std::async(std::launch::async, std::bind(&Ocean::LoadScene, this,
	//        L"assets/dragon/DragonAttenuation.gltf"));

    // Loading helmet to not load big ass sponza.
    // m_loadingTask = std::async(std::launch::async, std::bind(&Ocean::LoadScene, this,
    //     L"assets/damaged_helmet/DamagedHelmet.gltf"));


    auto& commandQueue = app.GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COPY);
    auto commandList = commandQueue.GetCommandList();

    m_oceanPlane = commandList->CreatePlane(OCEAN_PLANE_SIZE, OCEAN_PLANE_SIZE, OCEAN_SUBRES, OCEAN_SUBRES, false);

    m_skybox = commandList->CreateCube(1.0f, true);
    // Turned into the skybox cubemap and image based lighting by SetEnvironment, once the PSOs exist.
    auto skyPanorama = commandList->LoadTextureFromFile(std::filesystem::path(g_defaultSkybox).wstring(), true);
    // Linear data, not color.
    m_foamDetailTexture = commandList->LoadTextureFromFile(L"assets/ocean/foam.png", false);

    // m_cubeMesh = commandList->CreateCube();
    m_chessboard = commandList->LoadSceneFromFile(L"assets/chess/ABeautifulGame.gltf");
    m_boat = commandList->LoadSceneFromFile(L"assets/kenny/ship-large.obj");


    // The ocean is a built-in object: placed like a model (Assets panel, then "Ocean"), saved in scene files by type,
    // at most one (there is one wave simulation). m_oceanPlane only holds the plane's mesh; every placed ocean is a
    // new Scene sharing that mesh, so placing one costs no GPU work. The default scene starts with one.
    m_editor->RegisterBuiltInObject("Ocean", [this]()
    {
        auto root = std::make_shared<SceneNode>();
        root->SetName("Ocean");
        for (const auto& mesh : m_oceanPlane->GetRootNode()->GetMeshes())
        {
            root->AddMesh(mesh);
        }
        auto scene = std::make_shared<Scene>();
        scene->SetRootNode(root);
        return scene;
    }, 1);
    m_editor->PlaceBuiltInObject("Ocean");

    // m_defaultTexture = commandList->LoadTextureFromFile(L"assets/Mona_Lisa.jpg", true);
    // Set the patch sizes for the cascades.
    m_oceanPatchSizes.resize(m_oceanCascadesNumber);
    m_oceanPatchSizes[0] = 1500.0f;
    m_oceanPatchSizes[1] = 250.0f;
    m_oceanPatchSizes[2] = 17.0f;
    m_oceanPatchSizes[3] = 5.0f;
    UpdateSpectrumParameters();
    for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
    {
    	GenerateH0(commandList, i);
    }

    auto fence = commandQueue.ExecuteCommandList(commandList);

    // RootParams to update H0 each frame
    CD3DX12_DESCRIPTOR_RANGE1 h0DescriptorRangeSRV(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0,
        D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);
    CD3DX12_DESCRIPTOR_RANGE1 h0DescriptorRangeUAV(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 2, 0, 0,
        D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE); // Volatile was needed because fft shader would have varying shaders. Sometimes SRV sometimes not, which causes UAV to be bound to SRV.

    CD3DX12_ROOT_PARAMETER1 H0RootParameters[OceanCompute::RootParameters::NumRootParameters];
    H0RootParameters[OceanCompute::RootParameters::ReadTextures].InitAsDescriptorTable(1, &h0DescriptorRangeSRV); // SRV t0
    H0RootParameters[OceanCompute::RootParameters::WriteTextures].InitAsDescriptorTable(1, &h0DescriptorRangeUAV); // UAV u0
    H0RootParameters[OceanCompute::RootParameters::Constants].InitAsConstants(2, 0); // CBV b0

    // FFT 
    CD3DX12_DESCRIPTOR_RANGE1 FFTDescriptorRangeUAV(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0,
        D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);

    CD3DX12_ROOT_PARAMETER1 FFTRootParameters[2];
    FFTRootParameters[0].InitAsDescriptorTable(1, &FFTDescriptorRangeUAV); // UAV u0
    FFTRootParameters[1].InitAsConstants(1, 0); // CBV b0

    // Permute
    CD3DX12_DESCRIPTOR_RANGE1 permuteDescriptorRangeUAV(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 3, 0);
    CD3DX12_ROOT_PARAMETER1 permuteRootParameters[2];
    permuteRootParameters[0].InitAsDescriptorTable(1, &permuteDescriptorRangeUAV); // UAV
    permuteRootParameters[1].InitAsConstants(5, 0); // foam parameters + delta time, b0

    // Mip chains (ocean_mips.hlsl)
    CD3DX12_DESCRIPTOR_RANGE1 mipChainRangeUAV(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 2 * OceanCompute::MipChainLevels, 0, 0,
        D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);
    CD3DX12_ROOT_PARAMETER1 mipChainRootParameters[2];
    mipChainRootParameters[0].InitAsDescriptorTable(1, &mipChainRangeUAV); // u0-u19: slope, foam mips
    mipChainRootParameters[1].InitAsUnorderedAccessView(2 * OceanCompute::MipChainLevels); // u20: counter

    // Convolution
    CD3DX12_DESCRIPTOR_RANGE1 convolutionSRVRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0);
    CD3DX12_DESCRIPTOR_RANGE1 convolutionUAVRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0);

    CD3DX12_ROOT_PARAMETER1 convolutionRootParameters[3];
    convolutionRootParameters[0].InitAsConstants(4, 0);                    
    convolutionRootParameters[1].InitAsDescriptorTable(1, &convolutionSRVRange);   
    convolutionRootParameters[2].InitAsDescriptorTable(1, &convolutionUAVRange);   

    // brdf 
    CD3DX12_DESCRIPTOR_RANGE1 brdfUAVRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0);
    CD3DX12_ROOT_PARAMETER1 brdfLutRootParameters[1];
    brdfLutRootParameters[0].InitAsDescriptorTable(1, &brdfUAVRange);

    m_unlitPSO = std::make_shared<EffectPSO>(m_camera, L"/vertex.cso", L"/pixel.cso");
    m_displacementPSO = std::make_shared<OceanPSO>(m_camera, L"/ocean_vertex.cso", L"/ocean_pixel.cso", m_oceanCascadesNumber, m_oceanPatchSizes);
    m_displacementPSO->SetFoamDetailTexture(m_foamDetailTexture);
    m_oceanPSO = std::make_shared<OceanCompute>(L"/animate_waves.cso", H0RootParameters, _countof(H0RootParameters));
    m_fftPSO = std::make_shared<OceanCompute>(L"/fft.cso", FFTRootParameters, _countof(FFTRootParameters));
    m_permutePSO = std::make_shared<OceanCompute>(L"/permute.cso", permuteRootParameters, _countof(permuteRootParameters));
    m_mipChainPSO = std::make_shared<OceanCompute>(L"/ocean_mips.cso", mipChainRootParameters, _countof(mipChainRootParameters));

    // M2 path tracer debug view: u0 = "PT Debug" texture, b0 = PtDebugConstants, t0 = TLAS. No .cso.
    CD3DX12_DESCRIPTOR_RANGE1 ptDebugOutputRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0); // u0
    CD3DX12_ROOT_PARAMETER1 ptDebugRootParameters[PtDebugRoot::Count];
    ptDebugRootParameters[PtDebugRoot::OutputUAV].InitAsDescriptorTable(1, &ptDebugOutputRange);
    ptDebugRootParameters[PtDebugRoot::Constants].InitAsConstants(sizeof(PtDebugConstants) / sizeof(uint32_t), 0);
    ptDebugRootParameters[PtDebugRoot::Tlas].InitAsShaderResourceView(0); // t0, root SRV = the TLAS's GPU address
    CD3DX12_DESCRIPTOR_RANGE1 ptDebugDepthRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1); // t1: raster depth (R32_FLOAT)
    ptDebugRootParameters[PtDebugRoot::RasterDepth].InitAsDescriptorTable(1, &ptDebugDepthRange);
    // t0 space1 / space2: per instance its vertex / index buffer (raw). Volatile: unused slots hold null views.
    CD3DX12_DESCRIPTOR_RANGE1 ptVertexRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, g_maxRtInstances, 0, 1,
        D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);
    CD3DX12_DESCRIPTOR_RANGE1 ptIndexRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, g_maxRtInstances, 0, 2,
        D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);
    ptDebugRootParameters[PtDebugRoot::InstanceVertices].InitAsDescriptorTable(1, &ptVertexRange);
    ptDebugRootParameters[PtDebugRoot::InstanceIndices].InitAsDescriptorTable(1, &ptIndexRange);
    ptDebugRootParameters[PtDebugRoot::InstanceData].InitAsShaderResourceView(2); // t2: StructuredBuffer<InstanceData>
    const auto nullBufferDesc = RawBufferSrvDesc(4);
    m_ptNullBufferSrv = app.CreateShaderResourceView(nullptr, &nullBufferDesc);
    // t3: the environment cubemap (the skybox's), s0: linear clamp like skybox_PS.hlsl. M3 step 1: miss = sky.
    CD3DX12_DESCRIPTOR_RANGE1 ptEnvironmentRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 3);
    ptDebugRootParameters[PtDebugRoot::Environment].InitAsDescriptorTable(1, &ptEnvironmentRange);
    ptDebugRootParameters[PtDebugRoot::EmissiveLights].InitAsShaderResourceView(4); // t4: StructuredBuffer<EmissiveLight>
    CD3DX12_DESCRIPTOR_RANGE1 ptEnvImportanceRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 5); // t5: importance map, all mips
    ptDebugRootParameters[PtDebugRoot::EnvImportance].InitAsDescriptorTable(1, &ptEnvImportanceRange);
    ptDebugRootParameters[PtDebugRoot::PointLights].InitAsShaderResourceView(6); // t6: StructuredBuffer<PointLight> (5d-3)
    // t7: SKY-1's transmittance LUT (SKY-4b: the sun's light through the air), read with the same linear clamp s0.
    CD3DX12_DESCRIPTOR_RANGE1 ptTransmittanceRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 7);
    ptDebugRootParameters[PtDebugRoot::TransmittanceLut].InitAsDescriptorTable(1, &ptTransmittanceRange);
    // S0 1b: t0 space3 = per instance g_ptTextureSlots material textures (emissive, M3 6c: base color, metal-rough,
    // normal). Volatile: slots without a texture hold a null Texture2D view (reads return 0; InstanceInfo's has*Texture
    // flags say whether to read).
    CD3DX12_DESCRIPTOR_RANGE1 ptMaterialTextureRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, g_maxRtInstances * g_ptTextureSlots,
        0, 3, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);
    ptDebugRootParameters[PtDebugRoot::MaterialTextures].InitAsDescriptorTable(1, &ptMaterialTextureRange);
    D3D12_SHADER_RESOURCE_VIEW_DESC nullTextureDesc = {};
    nullTextureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    nullTextureDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    nullTextureDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    nullTextureDesc.Texture2D.MipLevels = 1;
    m_ptNullTextureSrv = app.CreateShaderResourceView(nullptr, &nullTextureDesc);

    // s0: linear clamp (sky, LUTs). s1 (S0 1b): linear WRAP for material textures, glTF's default sampler repeats uvs
    // outside 0…1 (glTF 2.0 spec, "Samplers": wrapS/wrapT default 10497 = REPEAT).
    const CD3DX12_STATIC_SAMPLER_DESC ptLinearClamp(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR,
        D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
    const CD3DX12_STATIC_SAMPLER_DESC ptSamplers[2] = { ptLinearClamp,
        CD3DX12_STATIC_SAMPLER_DESC(1, D3D12_FILTER_MIN_MAG_MIP_LINEAR,
            D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_WRAP) };
    m_ptDebugPSO = std::make_shared<OceanCompute>(app.GetShaderLibrary().LoadSource("pt_debug", L"cs_6_6"),
        ptDebugRootParameters, _countof(ptDebugRootParameters), ptSamplers, 2);
    // M3: the path tracer uses the same bindings (u0 = its accumulation instead of the debug texture).
    m_pathTracerPSO = std::make_shared<OceanCompute>(app.GetShaderLibrary().LoadSource("path_tracer", L"cs_6_6"),
        ptDebugRootParameters, _countof(ptDebugRootParameters), ptSamplers, 2);

    // The importance map's two shaders share one root signature (u0, u1, t3 + the same sampler at s0).
    CD3DX12_DESCRIPTOR_RANGE1 envDestinationRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0); // u0
    CD3DX12_DESCRIPTOR_RANGE1 envSourceRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 1);      // u1
    CD3DX12_DESCRIPTOR_RANGE1 envCubeRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 3);        // t3, as in pt_common.hlsli
    CD3DX12_ROOT_PARAMETER1 envImportanceRootParameters[EnvImportanceRoot::Count];
    envImportanceRootParameters[EnvImportanceRoot::Destination].InitAsDescriptorTable(1, &envDestinationRange);
    envImportanceRootParameters[EnvImportanceRoot::Source].InitAsDescriptorTable(1, &envSourceRange);
    envImportanceRootParameters[EnvImportanceRoot::Environment].InitAsDescriptorTable(1, &envCubeRange);
    m_envImportanceShader = app.GetShaderLibrary().LoadSource("env_importance", L"cs_6_6");
    m_envImportancePSO = std::make_shared<OceanCompute>(m_envImportanceShader, envImportanceRootParameters,
        _countof(envImportanceRootParameters), &ptLinearClamp, 1);
    m_envImportanceMipsPSO = std::make_shared<OceanCompute>(
        app.GetShaderLibrary().LoadSource("env_importance_mips", L"cs_6_6"), envImportanceRootParameters,
        _countof(envImportanceRootParameters), &ptLinearClamp, 1);
    // SKY-1: the transmittance LUT. Only u0: the atmosphere's values are constants in sky_common.hlsli for now.
    CD3DX12_DESCRIPTOR_RANGE1 skyLutOutputRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0); // u0
    CD3DX12_ROOT_PARAMETER1 skyLutRootParameters[SkyLutRoot::Count];
    skyLutRootParameters[SkyLutRoot::Output].InitAsDescriptorTable(1, &skyLutOutputRange);
    m_skyTransmittanceShader = app.GetShaderLibrary().LoadSource("sky_transmittance", L"cs_6_6");
    m_skyTransmittancePSO = std::make_shared<OceanCompute>(m_skyTransmittanceShader, skyLutRootParameters,
        _countof(skyLutRootParameters));
    // SKY-2: u0 = the multiple scattering LUT, t0 = the transmittance LUT, s0 = linear clamp (the LUT is filtered).
    CD3DX12_DESCRIPTOR_RANGE1 skyMultiScatTransmittanceRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0); // t0
    CD3DX12_ROOT_PARAMETER1 skyMultiScatRootParameters[SkyMultiScatRoot::Count];
    skyMultiScatRootParameters[SkyMultiScatRoot::Output].InitAsDescriptorTable(1, &skyLutOutputRange);
    skyMultiScatRootParameters[SkyMultiScatRoot::TransmittanceLut].InitAsDescriptorTable(1, &skyMultiScatTransmittanceRange);
    m_skyMultiScatShader = app.GetShaderLibrary().LoadSource("sky_multiscattering", L"cs_6_6");
    m_skyMultiScatPSO = std::make_shared<OceanCompute>(m_skyMultiScatShader, skyMultiScatRootParameters,
        _countof(skyMultiScatRootParameters), &ptLinearClamp, 1);
    // SKY-3: u0 = the sky view LUT, t0 = transmittance, t1 = multiple scattering, b0 = SkyViewConstants, s0 = linear clamp.
    CD3DX12_DESCRIPTOR_RANGE1 skyViewMultiScatRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1); // t1
    CD3DX12_ROOT_PARAMETER1 skyViewRootParameters[SkyViewRoot::Count];
    skyViewRootParameters[SkyViewRoot::Output].InitAsDescriptorTable(1, &skyLutOutputRange);
    skyViewRootParameters[SkyViewRoot::TransmittanceLut].InitAsDescriptorTable(1, &skyMultiScatTransmittanceRange);
    skyViewRootParameters[SkyViewRoot::MultiScatLut].InitAsDescriptorTable(1, &skyViewMultiScatRange);
    skyViewRootParameters[SkyViewRoot::Constants].InitAsConstants(sizeof(SkyViewConstants) / sizeof(uint32_t), 0);
    m_skyViewShader = app.GetShaderLibrary().LoadSource("sky_view", L"cs_6_6");
    m_skyViewPSO = std::make_shared<OceanCompute>(m_skyViewShader, skyViewRootParameters,
        _countof(skyViewRootParameters), &ptLinearClamp, 1);
    // SKY-4: u0 = the panorama, t0 = the sky view LUT, b0 = SkyPanoramaConstants, s0 = linear clamp.
    CD3DX12_ROOT_PARAMETER1 skyPanoramaRootParameters[SkyPanoramaRoot::Count];
    skyPanoramaRootParameters[SkyPanoramaRoot::Output].InitAsDescriptorTable(1, &skyLutOutputRange);
    skyPanoramaRootParameters[SkyPanoramaRoot::SkyViewLut].InitAsDescriptorTable(1, &skyMultiScatTransmittanceRange); // t0
    skyPanoramaRootParameters[SkyPanoramaRoot::Constants].InitAsConstants(sizeof(SkyPanoramaConstants) / sizeof(uint32_t), 0);
    m_skyPanoramaShader = app.GetShaderLibrary().LoadSource("sky_panorama", L"cs_6_6");
    m_skyPanoramaPSO = std::make_shared<OceanCompute>(m_skyPanoramaShader, skyPanoramaRootParameters,
        _countof(skyPanoramaRootParameters), &ptLinearClamp, 1);
    // SKY-3c: the raster sky. b0 (vertex) = SkyRasterVsConstants, b1 (pixel) = SkyRasterConstants, t0 = the sky view
    // LUT, t1 = transmittance, s0 = linear clamp. Both shaders are source-only (hot reload, like the LUT passes).
    m_skyRasterVS = app.GetShaderLibrary().LoadSource("sky_raster_vs", L"vs_6_6");
    m_skyRasterPS = app.GetShaderLibrary().LoadSource("sky_raster", L"ps_6_6");
    m_skyRasterShaders = std::make_shared<PipelineShaders>(
        std::initializer_list<std::shared_ptr<Shader>>{ m_skyRasterVS, m_skyRasterPS });
    CD3DX12_DESCRIPTOR_RANGE1 skyRasterViewRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0);          // t0
    CD3DX12_DESCRIPTOR_RANGE1 skyRasterTransmittanceRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1); // t1
    CD3DX12_ROOT_PARAMETER1 skyRasterRootParameters[SkyRasterRoot::Count];
    skyRasterRootParameters[SkyRasterRoot::VsConstants].InitAsConstants(sizeof(SkyRasterVsConstants) / sizeof(uint32_t),
        0, 0, D3D12_SHADER_VISIBILITY_VERTEX);
    skyRasterRootParameters[SkyRasterRoot::PsConstants].InitAsConstants(sizeof(SkyRasterConstants) / sizeof(uint32_t),
        1, 0, D3D12_SHADER_VISIBILITY_PIXEL);
    skyRasterRootParameters[SkyRasterRoot::SkyViewLut].InitAsDescriptorTable(1, &skyRasterViewRange,
        D3D12_SHADER_VISIBILITY_PIXEL);
    skyRasterRootParameters[SkyRasterRoot::TransmittanceLut].InitAsDescriptorTable(1, &skyRasterTransmittanceRange,
        D3D12_SHADER_VISIBILITY_PIXEL);
    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC skyRasterRootSignatureDesc;
    skyRasterRootSignatureDesc.Init_1_1(SkyRasterRoot::Count, skyRasterRootParameters, 1, &ptLinearClamp,
        D3D12_ROOT_SIGNATURE_FLAG_NONE); // no input layout: the vertex shader makes its corners from SV_VertexID
    m_skyRasterRootSignature = app.CreateRootSignature(skyRasterRootSignatureDesc.Desc_1_1);
    CreateSkyRasterPipelineState();
    // SKY-5: the aerial perspective volume, bound like the sky view LUT (u0, t0, t1, b0, s0) with bigger constants.
    CD3DX12_ROOT_PARAMETER1 skyAerialRootParameters[SkyAerialPerspectiveRoot::Count];
    skyAerialRootParameters[SkyAerialPerspectiveRoot::Output].InitAsDescriptorTable(1, &skyLutOutputRange);
    skyAerialRootParameters[SkyAerialPerspectiveRoot::TransmittanceLut].InitAsDescriptorTable(1, &skyMultiScatTransmittanceRange);
    skyAerialRootParameters[SkyAerialPerspectiveRoot::MultiScatLut].InitAsDescriptorTable(1, &skyViewMultiScatRange);
    skyAerialRootParameters[SkyAerialPerspectiveRoot::Constants].InitAsConstants(
        sizeof(SkyAerialPerspectiveConstants) / sizeof(uint32_t), 0);
    m_skyAerialPerspectiveShader = app.GetShaderLibrary().LoadSource("sky_aerial_perspective", L"cs_6_6");
    m_skyAerialPerspectivePSO = std::make_shared<OceanCompute>(m_skyAerialPerspectiveShader, skyAerialRootParameters,
        _countof(skyAerialRootParameters), &ptLinearClamp, 1);
    // SKY-5: applying it. The vertex shader is the raster sky's full-screen triangle (same b0).
    m_skyAerialApplyPS = app.GetShaderLibrary().LoadSource("sky_aerial_apply", L"ps_6_6");
    m_skyAerialApplyShaders = std::make_shared<PipelineShaders>(
        std::initializer_list<std::shared_ptr<Shader>>{ m_skyRasterVS, m_skyAerialApplyPS });
    CD3DX12_DESCRIPTOR_RANGE1 skyAerialVolumeRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0); // t0
    CD3DX12_DESCRIPTOR_RANGE1 skyAerialDepthRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1);  // t1
    CD3DX12_ROOT_PARAMETER1 skyAerialApplyRootParameters[SkyAerialApplyRoot::Count];
    skyAerialApplyRootParameters[SkyAerialApplyRoot::VsConstants].InitAsConstants(
        sizeof(SkyRasterVsConstants) / sizeof(uint32_t), 0, 0, D3D12_SHADER_VISIBILITY_VERTEX);
    skyAerialApplyRootParameters[SkyAerialApplyRoot::PsConstants].InitAsConstants(
        sizeof(SkyAerialApplyConstants) / sizeof(uint32_t), 1, 0, D3D12_SHADER_VISIBILITY_PIXEL);
    skyAerialApplyRootParameters[SkyAerialApplyRoot::AerialPerspective].InitAsDescriptorTable(1, &skyAerialVolumeRange,
        D3D12_SHADER_VISIBILITY_PIXEL);
    skyAerialApplyRootParameters[SkyAerialApplyRoot::SceneDepth].InitAsDescriptorTable(1, &skyAerialDepthRange,
        D3D12_SHADER_VISIBILITY_PIXEL);
    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC skyAerialApplyRootSignatureDesc;
    skyAerialApplyRootSignatureDesc.Init_1_1(SkyAerialApplyRoot::Count, skyAerialApplyRootParameters, 1, &ptLinearClamp,
        D3D12_ROOT_SIGNATURE_FLAG_NONE);
    m_skyAerialApplyRootSignature = app.CreateRootSignature(skyAerialApplyRootSignatureDesc.Desc_1_1);
    CreateSkyAerialApplyPipelineState();
    // Committed resources start zeroed, as the shader expects.
    m_mipChainCounters = Application::Get().CreateBuffer(
        CD3DX12_RESOURCE_DESC::Buffer(m_oceanCascadesNumber * sizeof(uint32_t), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS));
    m_mipChainCounters->SetName(L"Ocean Mip Chain Counters");
    m_convolutionPSO = std::make_shared<ConvolutionCompute>(L"/ibl_convolution.cso", convolutionRootParameters, _countof(convolutionRootParameters));
    m_specularConvolutionPSO = std::make_shared<ConvolutionCompute>(L"/ibl_specular.cso", convolutionRootParameters, _countof(convolutionRootParameters));
    m_brdfLutPSO = std::make_shared<ConvolutionCompute>(L"/brdf_lut.cso", brdfLutRootParameters, _countof(brdfLutRootParameters));
    m_skyboxPSO = std::make_shared<SkyboxPSO>(L"/skybox_VS.cso", L"/skybox_PS.cso");
    m_sdrPSO = std::make_shared<SDRPSO>(L"/HDR_to_SDR_VS.cso", L"/HDR_to_SDR_PS.cso");
    // m_permuteSlopePSO = std::make_shared<OceanCompute>(L"/permute_slopemap.cso", FFTRootParameters, _countof(FFTRootParameters));


    commandQueue.WaitForFenceValue(fence);

    auto& computeQueue = app.GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);
    auto computeCommandList = computeQueue.GetCommandList();

    // The BRDF lookup table does not depend on the environment.
    CreateBRDFLUT();

    // Update Render params for the ocean.
    m_displacementPSO->m_oceanRenderParams.scatterColor = XMFLOAT4(20.0f / 255.0f, 11.0f / 255.0f, 1.0f / 255.0f, 1.0f); // #140B01
    m_displacementPSO->m_oceanRenderParams.oceanrColor = XMFLOAT4(0.0f, 0.15f, 0.3f, 1.0f);
    m_displacementPSO->m_oceanRenderParams.IBLIntensity = 0.9f;
    m_displacementPSO->m_oceanRenderParams.heightMod = 2.0f;
    m_displacementPSO->m_oceanRenderParams.peakScatterIntensity = 0.6f;
    // Trailing foam per cascade (1500 m, 250 m, 17 m, 5 m): the small ones only hold ripples and tile visibly.
    m_displacementPSO->m_oceanRenderParams.foamCascadeWeights = XMFLOAT4(1.0f, 1.0f, 0.5f, 0.25f);
    m_displacementPSO->m_oceanRenderParams.foamTextureSize = 6.0f;
    m_displacementPSO->m_oceanRenderParams.foamSharpness = 4.0f;
    m_displacementPSO->m_oceanRenderParams.foamAlbedo = 0.9f;
    m_displacementPSO->m_oceanRenderParams.foamDebugView = 0.0f;

    // permute.hlsl b0. Per second, so frame-rate independent.
    struct Constants
    {
        float foamDecay; // per second
        float foamBias;  // foam forms below this Jacobian
        float foamAdd;   // per second at full strength
        float foamRange; // ramp width below foamBias
        float deltaTime; // set in OnUpdate
    } cbv;
    cbv.foamDecay = 0.4f;
    cbv.foamBias = 0.3f;
    cbv.foamAdd = 5.0f;
    cbv.foamRange = 0.3f;
    cbv.deltaTime = 0.0f;

    m_foamParameters = { cbv.foamDecay, cbv.foamBias, cbv.foamAdd, cbv.foamRange, cbv.deltaTime };
    
    // Tonemapped output shown in the editor's Scene panel (same format as the swapchain for the SDR pass).
    auto viewportDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R8G8B8A8_UNORM, m_width, m_height, 1, 1, 1, 0,
        D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    m_viewportTexture = Application::Get().CreateTexture(viewportDesc);
    m_viewportTexture->SetName(L"Scene Viewport (LDR)");
    // M3: the path tracer's running average, also Scene panel sized (ResizeViewport resizes both).
    auto accumulationDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32G32B32A32_FLOAT, m_width, m_height, 1, 1, 1, 0,
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    m_ptAccumulation = Application::Get().CreateTexture(accumulationDesc);
    m_ptAccumulation->SetName(L"PT Accumulation");
    auto envImportanceDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32_FLOAT, g_envImportanceSize,
        g_envImportanceSize, 1, g_envImportanceMips, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    m_envImportance = Application::Get().CreateTexture(envImportanceDesc);
    m_envImportance->SetName(L"Env Importance");
    // SKY-1: 32-bit floats like Hillaire's high-quality setting (transmittance along the horizon gets very small).
    auto skyTransmittanceDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32G32B32A32_FLOAT, g_skyTransmittanceLutWidth,
        g_skyTransmittanceLutHeight, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    m_skyTransmittanceLut = Application::Get().CreateTexture(skyTransmittanceDesc);
    m_skyTransmittanceLut->SetName(L"Sky Transmittance LUT");
    auto skyMultiScatDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32G32B32A32_FLOAT, g_skyMultiScatLutSize,
        g_skyMultiScatLutSize, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    m_skyMultiScatLut = Application::Get().CreateTexture(skyMultiScatDesc);
    m_skyMultiScatLut->SetName(L"Sky Multiple Scattering LUT");
    auto skyViewDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32G32B32A32_FLOAT, g_skyViewLutWidth,
        g_skyViewLutHeight, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    m_skyViewLut = Application::Get().CreateTexture(skyViewDesc);
    m_skyViewLut->SetName(L"Sky View LUT");
    // SKY-4: fp16 like the HDR files' cube (sky radiance stays far below fp16's 65504); mip levels 0 = the full chain,
    // which PanoToCubemap reads (GenerateMips fills it in UpdatePhysicalSkyEnvironment).
    auto skyPanoramaDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R16G16B16A16_FLOAT, g_skyPanoramaWidth,
        g_skyPanoramaHeight, 1, 0, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    m_skyPanorama = Application::Get().CreateTexture(skyPanoramaDesc);
    m_skyPanorama->SetName(L"Physical Sky Panorama");
    // SKY-5: fp16 is enough (haze radiance like the sky's; a = 0 … 1). 32 × 32 × 32 × 8 bytes = 256 KB.
    auto skyAerialDesc = CD3DX12_RESOURCE_DESC::Tex3D(DXGI_FORMAT_R16G16B16A16_FLOAT, g_skyAerialPerspectiveSize,
        g_skyAerialPerspectiveSize, g_skyAerialPerspectiveSize, 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    m_skyAerialPerspective = Application::Get().CreateTexture(skyAerialDesc);
    m_skyAerialPerspective->SetName(L"Sky Aerial Perspective");
    ResizeViewport(m_editor->GetViewportWidth(), m_editor->GetViewportHeight());

    auto convolutionFence = computeQueue.ExecuteCommandList(computeCommandList);
    computeQueue.WaitForFenceValue(convolutionFence);

    // Skybox cubemap and image based lighting (also when an HDR file is dropped into the editor).
    SetEnvironment(skyPanorama);
    m_editor->SetEnvironmentPath(g_defaultSkybox);
    m_editor->SetDefaultEnvironmentPath(g_defaultSkybox); // File > New Scene starts with this sky
    m_editor->SetEnvironmentCallback([this](const std::shared_ptr<Texture>& panorama) { SetEnvironment(panorama); });
    m_editor->SetRenderGraph(&m_renderGraph);

    // The sun is part of the presets; OnUpdate fills in the directions every frame.
    m_directionalLights.resize(3);

    // SKY-6a: the sun starts where it stands right now (PC clock + time zone; latitude/longitude from TimeOfDay's
    // defaults). A "--preset" below turns this off again, so its own sun wins.
    ReadPcClock(m_timeOfDay);

    // The values above are the Default preset. "--preset <name>" on the command line starts with another one.
    LoadOceanPresets();
    int argumentCount = 0;
    if (LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount))
    {
        for (int i = 1; i + 1 < argumentCount; ++i)
        {
            if (std::wstring(arguments[i]) == L"--preset")
            {
                const std::string name = ConvertString(arguments[++i]);
                for (size_t preset = 0; preset < m_oceanPresets.size(); ++preset)
                {
                    if (m_oceanPresets[preset].name == name)
                    {
                        m_selectedOceanPreset = static_cast<int>(preset);
                        ApplyOceanPreset(m_oceanPresets[preset]);
                    }
                }
            }
        }
        LocalFree(arguments);
    }

    m_pWindow->RegisterCallbacks(shared_from_this());
    m_pWindow->Show();

    return true;
}

void Ocean::OnUpdate(UpdateEventArgs& e)
{
    static uint64_t frameCount = 0;
    static double totalTime = 0.0;
    static double oceanTime = 0.0;

    // super::OnUpdate(e);

    totalTime += e.deltaTime;
    oceanTime += e.deltaTime;
    frameCount++;

    if (totalTime > 1.0)
    {
        m_FPS = frameCount / totalTime;

        // char buffer[512];
        // sprintf_s(buffer, "FPS: %f\n", m_FPS);
        // OutputDebugStringA(buffer);

        frameCount = 0;
        totalTime = 0.0;
    }

    m_swapChain->WaitForSwapChain();

    UpdateSunFromTimeOfDay(static_cast<float>(e.deltaTime)); // SKY-6a: before the sky reads the sun this frame
    UpdateImageBasedLighting();
    UpdatePhysicalSkyEnvironment();

    // Update Camera
    float speedMultiplier = m_cameraSpeed * (m_shift ? 4.0f : 1.0f);
    XMVECTOR cameraTranslate = XMVectorSet(m_right - m_left, 0.0f, m_forward - m_backward, 1.0f) * speedMultiplier * static_cast<float>(e.deltaTime);
    XMVECTOR cameraPan = XMVectorSet(0.0f, m_up - m_down, 0.0f, 1.0f) * speedMultiplier * static_cast<float>(e.deltaTime);
    m_camera.Translate(cameraTranslate, Space::LOCAL);
    m_camera.Translate(cameraPan, Space::LOCAL);
    XMVECTOR cameraRotation = XMQuaternionRotationRollPitchYaw(XMConvertToRadians(m_pitch), XMConvertToRadians(m_yaw), 0.0f);
    m_camera.SetRotation(cameraRotation);

    XMMATRIX viewMatrix = m_camera.GetViewMatrix();

    const int numDirectionalLights = 3;

    static const XMVECTORF32 LightColors[] = { DirectX::Colors::White, Colors::OrangeRed, Colors::Blue };

    static float lightAnimTime = 0.0f;
    // if (m_AnimateLights)
    // {
    //     lightAnimTime += static_cast<float>(e.DeltaTime) * 0.5f * XM_PI;
    // }

    const float radius = 1.0f;
    float       directionalLightOffset = numDirectionalLights > 0 ? 2.0f * XM_PI / numDirectionalLights : 0;

    m_directionalLights.resize(numDirectionalLights);
    m_directionalLights[1].position = XMFLOAT3(0.0f, 30.0f, 0.0f);
    for (int i = 0; i < numDirectionalLights; ++i)
    {
        DirectionalLight& l = m_directionalLights[i];

        float angle = lightAnimTime + directionalLightOffset * i;

        XMVECTOR positionWS = XMLoadFloat3(&l.position);

        XMVECTOR directionWS = XMVector3Normalize(XMVectorNegate(positionWS));
        XMVECTOR directionVS = XMVector3TransformNormal(directionWS, viewMatrix);

        XMStoreFloat4(&l.directionWS, directionWS);
        XMStoreFloat4(&l.directionVS, directionVS);

        // l.color = XMFLOAT4(LightColors[i]);
    }

    // skybox 

    // auto viewMatrix = XMMatrixTranspose(XMMatrixRotationQuaternion(m_camera.GetRotation()));
    auto projMatrix = m_camera.GetProjectionMatrix();
    auto viewProjMatrix = viewMatrix * projMatrix;

    m_skyboxPSO->SetSkyboxSRV(m_skyboxCubemapSRV);
    m_skyboxPSO->SetViewMatrix(viewMatrix);
    m_skyboxPSO->SetProjectionMatrix(projMatrix);

    // The ocean simulation runs in the render graph (RecordRenderGraph).
    m_oceanTime = oceanTime;
    // Clamped: a hitch (breakpoint, window drag) would add or remove all foam at once.
    m_foamParameters[4] = static_cast<float>(std::min(e.deltaTime, 0.1));
    // Crest foam in the pixel shader uses the same thresholds.
    m_displacementPSO->m_oceanRenderParams.foamBias = m_foamParameters[1];
    m_displacementPSO->m_oceanRenderParams.foamRange = m_foamParameters[3];

    m_unlitPSO->SetDirectionalLights(m_directionalLights);
    m_displacementPSO->SetDirectionalLights(m_directionalLights);
    // m_lightingPSO->SetDirectionalLights(m_DirectionalLights);
    // m_decalPSO->SetDirectionalLights(m_DirectionalLights);


    // Initialize point lights BEFORE the scene visitor
    m_pointLights.resize(1);

    // Populate the point light with valid data
    PointLight& light = m_pointLights[0];
    light.positionWS = XMFLOAT4(0.0f, 1.0f, 0.0f, 1.0f);
    light.color = XMFLOAT4(0.0f, 0.4f, 0.8f, 1.0f);   // White light for testing
    light.ambient = 0.1f;
    light.constantAttenuation = 1.0f;
    light.linearAttenuation = 0.0f;
    light.quadraticAttenuation = 0.0f;

    // Transform to view space
    XMVECTOR posWS = XMLoadFloat4(&light.positionWS);
    XMVECTOR posVS = XMVector3TransformCoord(posWS, viewMatrix);
    XMStoreFloat4(&light.positionVS, posVS);

    // Set lights ONCE before rendering
    m_unlitPSO->SetPointLights(m_pointLights);
    m_displacementPSO->SetPointLights(m_pointLights);

    // Update heightmap
    // UpdateSpectrum(time);

    OnRender();

}

void Ocean::OnRender()
{
    // Full screen toggles requested by the menu or F11 are applied here, before the frame is recorded:
    // switching resizes the swap chain. (The window itself also enters full screen when it is maximized.)
    if (m_toggleFullscreen)
    {
        m_pWindow->ToggleFullScreen();
        m_toggleFullscreen = false;
    }

    // Follow the size of the editor's Scene panel (known from the previous frame).
    if (m_editor->ConsumeViewportResize())
    {
        ResizeViewport(m_editor->GetViewportWidth(), m_editor->GetViewportHeight());
    }

    auto& commandQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_DIRECT);
    auto commandList = commandQueue.GetCommandList();

    if (m_isLoading)
    {
        FLOAT clearColor[] = { 0.9f, 0.2f, 0.4f, 1.0f };
        commandList->ClearTexture(m_swapChain->GetRenderTarget().GetTexture(AttachmentPoint::Color0), clearColor);
    }
    else
    {
        // Ray tracing scene (M1): instances = everything the Objects pass draws. New meshes get a BLAS prepared here;
        // the graph passes "Build BLASes" and "Build TLAS" record the builds.
        m_blasCache.CollectGarbage();
        m_rtInstances.clear();
        m_rtInstanceTable.clear();
        RaytracingSceneVisitor rtVisitor(m_blasCache, m_rtInstances, m_rtInstanceTable);
        for (const auto& scene : m_editor->GetSpawnedScenes())
        {
            scene->Accept(rtVisitor);
        }
        // The PT's per-instance tables hold g_maxRtInstances slots; an InstanceID past them would read outside the
        // tables. Meshes over the limit are left out of the TLAS (the Path Tracing panel shows the count in red).
        m_rtInstancesFound = static_cast<uint32_t>(m_rtInstances.size());
        if (m_rtInstances.size() > g_maxRtInstances)
        {
            m_rtInstances.resize(g_maxRtInstances);
            m_rtInstanceTable.resize(g_maxRtInstances);
        }

        m_blasBuilds = m_blasCache.TakePendingBuilds();
        m_tlas = PrepareTlas(*commandList, m_rtInstances, m_tlasBuild); // last frame's TLAS is kept alive by its list

        RecordRenderGraph(commandList);
    }

    // The scene is shown inside the editor, so the back buffer only holds the GUI.
    {
        FLOAT clearColor[] = { 0.078f, 0.078f, 0.078f, 1.0f };
        commandList->ClearTexture(m_swapChain->GetRenderTarget().GetTexture(AttachmentPoint::Color0), clearColor);
    }

	    // Render the GUI on the render target
	    OnGUI(commandList, m_swapChain->GetRenderTarget());
	    commandQueue.ExecuteCommandList(commandList);

    m_swapChain->Present();
}

bool Ocean::PathTracerSceneChanged()
{
    // This frame's state, the same fields as m_ptLastSnapshot.
    PtSceneSnapshot current;
    current.view = m_camera.GetViewMatrix();
    current.projection = m_camera.GetProjectionMatrix();
    current.instances = m_rtInstances; // filled by OnRender before RecordRenderGraph
    current.environment = m_skyboxCubemapSRV.get();
    current.shaderReloadCount = Application::Get().GetShaderLibrary().GetReloadCount();
    GetPtSunConstants(current.sun);
    current.pointLights = GetPtPointLights();
    // S0 1a: the material values the path tracer reads (an instance without a material keeps the zero key).
    current.materials.resize(m_rtInstanceTable.size());
    for (size_t i = 0; i < m_rtInstanceTable.size(); ++i)
    {
        if (const auto& material = m_rtInstanceTable[i].material)
        {
            const EV::MaterialProperties& properties = material->GetMaterialProperties();
            current.materials[i].baseColor = properties.diffuse;
            current.materials[i].emissive = properties.emissive;
            current.materials[i].emissiveStrength = properties.emissiveStrength;
            current.materials[i].doubleSided = properties.doubleSided;
            current.materials[i].hasEmissiveTexture = properties.hasEmissiveTexture;
            current.materials[i].metallic = properties.metallic;
            current.materials[i].roughness = properties.roughness;
            // M3 6c: a texture added or removed in the Material panel resets the accumulation too.
            current.materials[i].hasDiffuseTexture = properties.hasDiffuseTexture;
            current.materials[i].hasMetallicRoughnessTexture = properties.hasMetallicRoughnessTexture;
            current.materials[i].hasNormalTexture = properties.hasNormalTexture;
            current.materials[i].transmission = properties.transmission;           // M3 6d
            current.materials[i].indexOfRefraction = properties.indexOfRefraction; // M3 6d
            current.materials[i].attenuationColor = properties.attenuationColor;       // M3 6e
            current.materials[i].attenuationDistance = properties.attenuationDistance; // M3 6e
        }
    }

    // Any byte different = changed. Matrices / instance descs have no ==, so memcmp; the instance bytes only when the
    // counts match (else memcmp would read past the shorter vector). Always store the new state, also when changed.
	bool changed = false;
    changed |= memcmp(&current.view, &m_ptLastSnapshot.view, sizeof(current.view)) != 0;
	changed |= memcmp(&current.projection, &m_ptLastSnapshot.projection, sizeof(current.projection)) != 0;
	changed |= current.instances.size() != m_ptLastSnapshot.instances.size();
    changed |= (changed == false) ? memcmp(current.instances.data(), m_ptLastSnapshot.instances.data(), current.instances.size() * sizeof(current.instances[0])) != 0 : changed;
    changed |= current.environment != m_ptLastSnapshot.environment;
    changed |= current.shaderReloadCount != m_ptLastSnapshot.shaderReloadCount;
    changed |= memcmp(current.sun, m_ptLastSnapshot.sun, sizeof(current.sun)) != 0; // M3 5d: sun moved / resized
    // M3 5d-3: a point light added, removed, moved or recolored (same count first, as for the instances).
    changed |= current.pointLights.size() != m_ptLastSnapshot.pointLights.size() ||
        memcmp(current.pointLights.data(), m_ptLastSnapshot.pointLights.data(),
            current.pointLights.size() * sizeof(PtPointLight)) != 0;
    // S0 1a: a material edited in the Material panel (same count first, as above).
    changed |= current.materials.size() != m_ptLastSnapshot.materials.size() ||
        memcmp(current.materials.data(), m_ptLastSnapshot.materials.data(),
            current.materials.size() * sizeof(PtMaterialKey)) != 0;
    m_ptLastSnapshot = std::move(current);

    return changed;
}

void Ocean::BindPathTracingResources(CommandList& commandList, const std::shared_ptr<Texture>& output,
    const std::shared_ptr<Texture>& depth, uint32_t sampleCount)
{
    // Everything "PT Debug" and "Path Tracer" share (PtDebugRoot, pt_common.hlsli). The caller set the PSO before.
    commandList.SetUnorderedAccessView(PtDebugRoot::OutputUAV, 0, output, 0);
    commandList.SetAccelerationStructure(PtDebugRoot::Tlas, m_tlas.result);
    // The depth buffer is R32_TYPELESS (Texture makes depth buffers readable), its SRV reads R32_FLOAT.
    commandList.SetShaderResourceView(PtDebugRoot::RasterDepth, 0, depth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    // The skybox's own cube view (TextureCube, all mips), the same one the raster Skybox pass samples.
    commandList.SetShaderResourceView(PtDebugRoot::Environment, 0, m_skyboxCubemapSRV,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    // The importance map, all mips.
    commandList.SetShaderResourceView(PtDebugRoot::EnvImportance, 0, m_envImportance,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    // SKY-4b: T from the camera's height towards the sun (used only while "Physical sky" is on, see CameraAltitude).
    commandList.SetShaderResourceView(PtDebugRoot::TransmittanceLut, 0, m_skyTransmittanceLut,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

    // Slot i of both tables = the vertex / index buffer of InstanceID i (m_rtInstanceTable order). The table is copied
    // whole, so every unused slot gets the null view. Views are made per frame: cheap for a handful of instances, and
    // they never outlive a deleted mesh.
    std::vector<PtInstanceData> instanceData;
    std::vector<PtEmissiveLight> emissiveLights; // M3 4a
    uint32_t emissiveTriangles = 0;
    for (uint32_t i = 0; i < g_maxRtInstances; ++i)
    {
        // S0 1b: every texture slot starts as the null view (the table is copied whole); the material code below
        // replaces the slots that have a texture.
        for (uint32_t slot = 0; slot < g_ptTextureSlots; ++slot)
        {
            commandList.SetShaderResourceView(PtDebugRoot::MaterialTextures, i * g_ptTextureSlots + slot, m_ptNullTextureSrv);
        }
        const Mesh* mesh = i < m_rtInstanceTable.size() ? m_rtInstanceTable[i].mesh : nullptr;
        if (!mesh)
        {
            commandList.SetShaderResourceView(PtDebugRoot::InstanceVertices, i, m_ptNullBufferSrv);
            commandList.SetShaderResourceView(PtDebugRoot::InstanceIndices, i, m_ptNullBufferSrv);
            continue;
        }
        const auto vertexBuffer = mesh->GetVertexBuffer(0);
        const auto indexBuffer = mesh->GetIndexBuffer();
        const auto vertexDesc = RawBufferSrvDesc(vertexBuffer->GetD3D12ResourceDesc().Width);
        const auto indexDesc = RawBufferSrvDesc(indexBuffer->GetD3D12ResourceDesc().Width);
        commandList.SetShaderResourceView(PtDebugRoot::InstanceVertices, i,
            Application::Get().CreateShaderResourceView(vertexBuffer, &vertexDesc),
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        commandList.SetShaderResourceView(PtDebugRoot::InstanceIndices, i,
            Application::Get().CreateShaderResourceView(indexBuffer, &indexDesc),
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        PtInstanceData data = {};
        data.indexSize = indexBuffer->GetIndexFormat() == DXGI_FORMAT_R16_UINT ? 2u : 4u;
        data.vertexStride = static_cast<uint32_t>(vertexBuffer->GetVertexStride());

        // The instance's material (no material means mid grey). S0 1b: its emissive texture goes into its slot of
        // MaterialTextures (else the null view stays); the shader multiplies it in (glTF: factor × texture × strength).
		const auto& material = m_rtInstanceTable[i].material;
        if (material && material->GetTexture(Material::TextureType::Emissive))
        {
			commandList.SetShaderResourceView(PtDebugRoot::MaterialTextures, i * g_ptTextureSlots + g_ptTextureSlotEmissive, material->GetTexture(Material::TextureType::Emissive), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            data.hasEmissiveTexture = 1u;
        }
        // M3 6c: the same for base color, metal-rough and normal map (each slot keeps the null view without one).
        const auto bindMaterialTexture = [&](Material::TextureType type, uint32_t slot) -> uint32_t
        {
            const auto texture = material ? material->GetTexture(type) : nullptr;
            if (!texture)
            {
                return 0u;
            }
            commandList.SetShaderResourceView(PtDebugRoot::MaterialTextures, i * g_ptTextureSlots + slot, texture,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            return 1u;
        };
        data.hasBaseColorTexture = bindMaterialTexture(Material::TextureType::Diffuse, g_ptTextureSlotBaseColor);
        data.hasMetallicRoughnessTexture = bindMaterialTexture(Material::TextureType::MetallicRoughness,
            g_ptTextureSlotMetallicRoughness);
        data.hasNormalTexture = bindMaterialTexture(Material::TextureType::Normal, g_ptTextureSlotNormal);
		data.baseColor = material ? material->GetDiffuseColor() : XMFLOAT4(0.7f, 0.7f, 0.7f, 1.0f);
		XMFLOAT4 emission = material ? material->GetEmissiveColor() : XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
		const float emissionStrength = (material ? material->GetEmissiveStrength() : 1.0f);
		data.emission =  XMFLOAT4(emission.x * emissionStrength, emission.y * emissionStrength,emission.z * emissionStrength, 1.0f);
		data.doubleSided = (material ? (material->IsDoubleSided() ? 1u : 0u) : 0u);
        // M3 6a: the GGX factors (6c: the shader multiplies the metal-rough texture in). No material = rough dielectric.
        data.metallic = material ? material->GetMetallic() : 0.0f;
        data.roughness = material ? material->GetRoughness() : 1.0f;
        // M3 6d: glass. glTF's IOR default is 1.5 (KHR_materials_ior); 0 = not set (OBJ, no extension, or a .evscene
        // saved before the loader fix), and anything outside 1 … 3 is treated the same way.
        data.transmission = material ? material->GetTransmission() : 0.0f;
        const float ior = material ? material->GetIndexOfRefraction() : 0.0f;
        data.ior = (ior >= 1.0f && ior <= 3.0f) ? ior : 1.5f;
        // M3 6e: the tint inside the glass (0 = no absorption, also without a material).
        data.attenuationColor = material ? material->GetAttenuationColor() : XMFLOAT3(1.0f, 1.0f, 1.0f);
        data.attenuationDistance = material ? material->GetAttenuationDistance() : 0.0f;
        // S0 1a: glTF's emitted radiance = emissive color × strength (× the texture in the shader, S0 1b);
        // doubleSided = the emitter shines from both sides.
        // NEE samples points on lights without a ray hit, so the shader needs the transform itself (a hit gets it from
        // RayQuery). m_rtInstances[i] is the same instance as m_rtInstanceTable[i] (RaytracingSceneVisitor).
        if (i < m_rtInstances.size())
        {
            std::memcpy(data.objectToWorld, m_rtInstances[i].Transform, sizeof(data.objectToWorld));
        }

        // Any channel above 0 makes the instance a light: NEE (step 4) picks from this list.
		if (data.emission.x > 0.0f || data.emission.y > 0.0f || data.emission.z > 0.0f)
		{
			PtEmissiveLight light = {};
			light.instanceID = i;
			light.triangleCount = mesh->GetIndexCount() / 3;
			emissiveLights.push_back(light);
			emissiveTriangles += light.triangleCount;
			data.emissiveTriangleCount = light.triangleCount;
		}
        instanceData.push_back(data);
    }
    if (instanceData.empty())
    {
        instanceData.push_back({}); // a root SRV must point at something
    }
    commandList.SetComputeDynamicStructuredBuffer(PtDebugRoot::InstanceData, instanceData);

    // The real count goes to the shader + panel BEFORE the placeholder entry is added.
    m_ptEmissiveLightCount = static_cast<uint32_t>(emissiveLights.size());
    m_ptEmissiveTriangleCount = emissiveTriangles;
    if (emissiveLights.empty())
    {
        emissiveLights.push_back({}); // a root SRV must point at something; EmissiveLightCount = 0 keeps NEE off
    }
    commandList.SetComputeDynamicStructuredBuffer(PtDebugRoot::EmissiveLights, emissiveLights);

    // M3 5d-3: the enabled point lights; the count goes to the shader before the placeholder is added (as above).
    std::vector<PtPointLight> pointLights = GetPtPointLights();
    const uint32_t pointLightCount = static_cast<uint32_t>(pointLights.size());
    if (pointLights.empty())
    {
        pointLights.push_back({}); // a root SRV must point at something; PointLightCount = 0 skips the loop
    }
    commandList.SetComputeDynamicStructuredBuffer(PtDebugRoot::PointLights, pointLights);

    // The same camera as the raster passes this frame, so traced and raster images line up.
    PtDebugConstants constants = {};
    constants.inverseView = m_camera.GetInverseViewMatrix();
    constants.inverseProjection = m_camera.GetInverseProjectionMatrix();
    constants.outputSize[0] = m_viewportWidth;
    constants.outputSize[1] = m_viewportHeight;
    constants.viewMode = static_cast<uint32_t>(m_ptDebugView);
    constants.frameIndex = m_ptFrameIndex;
    constants.sampleCount = sampleCount;
    constants.emissiveLightCount = m_ptEmissiveLightCount;
    constants.pointLightCount = pointLightCount;
    GetPtSunConstants(constants.sun);
    commandList.SetCompute32BitConstants(PtDebugRoot::Constants, constants);
}

std::vector<Ocean::PtPointLight> Ocean::GetPtPointLights() const
{
    // Color × intensity = I per channel; disabled lights are left out (the shader only loops over what it gets).
    std::vector<PtPointLight> lights;
    for (const PtPointLightSettings& settings : m_ptPointLights)
    {
        if (!settings.enabled)
        {
            continue;
        }
        PtPointLight light = {};
        light.position = settings.position;
        light.intensity = XMFLOAT3(settings.color.x * settings.intensity, settings.color.y * settings.intensity,
            settings.color.z * settings.intensity);
        lights.push_back(light);
    }
    return lights;
}

void Ocean::GetPtSunConstants(float sun[8]) const
{
    // The raster passes light FROM "Position" towards the origin, so the sun itself sits in direction +Position.
    XMFLOAT3 toSun;
    XMStoreFloat3(&toSun, XMVector3Normalize(XMLoadFloat3(&m_directionalLights[0].position)));
    const float cosThetaMax = cosf(XMConvertToRadians(m_ptSunRadiusDegrees));
    // Ω from the same float cos the shader tests against (1 − cosThetaMax is exact in float: Sterbenz).
    const float solidAngle = 2.0f * XM_PI * (1.0f - cosThetaMax);
    // L = E / Ω: the irradiance E facing the sun, spread over the disk.
    const float scale = (m_ptSunEnabled && solidAngle > 0.0f) ? m_ptSunIrradiance / solidAngle : 0.0f;
    const XMFLOAT4& color = m_directionalLights[0].color;
    // SKY-4b: [7] = the camera's height in km while "Physical sky" is on (the path tracer then dims the sun by the
    // air's T from there, like the raster sun disk), −1 with the HDR sky (no atmosphere: T = 1). In the snapshot too,
    // so ticking "Physical sky" or changing height restarts the average.
    XMFLOAT3 cameraPosition;
    XMStoreFloat3(&cameraPosition, m_camera.GetTranslation());
    const float cameraAltitude = m_physicalSky ? std::max(cameraPosition.y, 0.0f) * 0.001f : -1.0f; // metres to km
    const float values[8] = { toSun.x, toSun.y, toSun.z, cosThetaMax,
        color.x * scale, color.y * scale, color.z * scale, cameraAltitude };
    std::copy(values, values + 8, sun);
}

// SKY-6a: while "Sun from time of day" is on, the directional light's Position follows the clock (the PC's, the
// panel's, or a running one with Play). The direction comes from SunDirectionFromTimeOfDay (sun_position.cpp), then
// "North" turns the compass around +y. Position only changes once the sun moved more than 0.1° (the real sun moves
// that in ~24 s): every change restarts the path tracer's average and, once the sun stays put for 8 frames, rebakes
// the physical sky's environment, so a sun that creeps every frame would never get its bake.
void Ocean::UpdateSunFromTimeOfDay(float deltaSeconds)
{
    if (!m_sunFromTimeOfDay)
    {
        return;
    }
    if (m_timeOfDayPlaying)
    {
        // Wrap at midnight into the next day (and the next year after day 364), so a long Play keeps going.
        m_timeOfDay.clockHours += deltaSeconds * m_timeOfDaySpeed / 3600.0f;
        while (m_timeOfDay.clockHours >= 24.0f)
        {
            m_timeOfDay.clockHours -= 24.0f;
            m_timeOfDay.dayOfYear = (m_timeOfDay.dayOfYear + 1) % 365;
        }
    }
    else if (m_timeOfDayFollowPcClock)
    {
        ReadPcClock(m_timeOfDay);
    }

    const XMFLOAT3 local = SunDirectionFromTimeOfDay(m_timeOfDay); // +x east, +y up, +z north
    const float north = XMConvertToRadians(m_northDegrees);
    // North turned from +z towards +x by "North" degrees (east follows, 90° clockwise seen from above).
    const XMVECTOR toSun = XMVector3Normalize(XMVectorSet(
        local.x * cosf(north) + local.z * sinf(north),
        local.y,
        -local.x * sinf(north) + local.z * cosf(north), 0.0f));

    XMFLOAT3& position = m_directionalLights[0].position;
    const XMVECTOR current = XMLoadFloat3(&position);
    const float distance = XMVectorGetX(XMVector3Length(current));
    const float cosMoved = distance > 0.0f ? XMVectorGetX(XMVector3Dot(current / distance, toSun)) : -1.0f;
    const float cosStep = cosf(XMConvertToRadians(0.1f));
    if (cosMoved < cosStep)
    {
        // Keep the old distance: the raster lights from Position towards the origin, only the direction matters.
        XMStoreFloat3(&position, toSun * (distance > 1.0f ? distance : 500.0f));
    }
}

// SKY-3c: the raster sky's pipeline state, from the current bytecode (again after a hot reload of either shader).
// Draws into "HDR Color" behind everything: depth test LESS_EQUAL against the cleared 1.0, no depth writes.
void Ocean::CreateSkyRasterPipelineState()
{
    struct SkyRasterPipelineStateStream
    {
        CD3DX12_PIPELINE_STATE_STREAM_ROOT_SIGNATURE        rootSignature;
        CD3DX12_PIPELINE_STATE_STREAM_PRIMITIVE_TOPOLOGY    primitiveTopologyType;
        CD3DX12_PIPELINE_STATE_STREAM_VS                    vs;
        CD3DX12_PIPELINE_STATE_STREAM_PS                    ps;
        CD3DX12_PIPELINE_STATE_STREAM_RASTERIZER            rasterizer;
        CD3DX12_PIPELINE_STATE_STREAM_RENDER_TARGET_FORMATS rtvFormats;
        CD3DX12_PIPELINE_STATE_STREAM_DEPTH_STENCIL_FORMAT  dsvFormat;
        CD3DX12_PIPELINE_STATE_STREAM_DEPTH_STENCIL         depthStencil;
    } stream;

    CD3DX12_RASTERIZER_DESC rasterizer(D3D12_DEFAULT);
    rasterizer.CullMode = D3D12_CULL_MODE_NONE; // one triangle: no need to care which way it winds
    D3D12_RT_FORMAT_ARRAY rtvFormats = {};
    rtvFormats.NumRenderTargets = 1;
    rtvFormats.RTFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT; // "HDR Color"
    CD3DX12_DEPTH_STENCIL_DESC depthStencil(D3D12_DEFAULT);
    depthStencil.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    depthStencil.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL; // depth 1 passes against the cleared 1

    stream.rootSignature = m_skyRasterRootSignature->GetRootSignature().Get();
    stream.primitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    stream.vs = m_skyRasterVS->GetBytecode();
    stream.ps = m_skyRasterPS->GetBytecode();
    stream.rasterizer = rasterizer;
    stream.rtvFormats = rtvFormats;
    stream.dsvFormat = DXGI_FORMAT_D32_FLOAT; // "Depth Render Target"
    stream.depthStencil = depthStencil;
    m_skyRasterPSO = Application::Get().CreatePipelineStateObject(stream);
}

// SKY-5: the aerial perspective apply pass's pipeline state (again after a hot reload). No depth buffer bound (the
// pixel shader reads it as a texture instead); blended into "HDR Color": color = src + dst × (1 − src.a), so a pixel
// that returns (haze, 1 − T) leaves surface × T + haze. The target's alpha stays as it was.
void Ocean::CreateSkyAerialApplyPipelineState()
{
    struct SkyAerialApplyPipelineStateStream
    {
        CD3DX12_PIPELINE_STATE_STREAM_ROOT_SIGNATURE        rootSignature;
        CD3DX12_PIPELINE_STATE_STREAM_PRIMITIVE_TOPOLOGY    primitiveTopologyType;
        CD3DX12_PIPELINE_STATE_STREAM_VS                    vs;
        CD3DX12_PIPELINE_STATE_STREAM_PS                    ps;
        CD3DX12_PIPELINE_STATE_STREAM_RASTERIZER            rasterizer;
        CD3DX12_PIPELINE_STATE_STREAM_BLEND_DESC            blend;
        CD3DX12_PIPELINE_STATE_STREAM_RENDER_TARGET_FORMATS rtvFormats;
        CD3DX12_PIPELINE_STATE_STREAM_DEPTH_STENCIL         depthStencil;
    } stream;

    CD3DX12_RASTERIZER_DESC rasterizer(D3D12_DEFAULT);
    rasterizer.CullMode = D3D12_CULL_MODE_NONE;
    CD3DX12_BLEND_DESC blend(D3D12_DEFAULT);
    D3D12_RENDER_TARGET_BLEND_DESC& target = blend.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = D3D12_BLEND_ONE;            // + the haze
    target.DestBlend = D3D12_BLEND_INV_SRC_ALPHA; // the surface × (1 − a) = × T
    target.BlendOp = D3D12_BLEND_OP_ADD;
    target.SrcBlendAlpha = D3D12_BLEND_ZERO;      // alpha: keep the target's
    target.DestBlendAlpha = D3D12_BLEND_ONE;
    target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    D3D12_RT_FORMAT_ARRAY rtvFormats = {};
    rtvFormats.NumRenderTargets = 1;
    rtvFormats.RTFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT; // "HDR Color"
    CD3DX12_DEPTH_STENCIL_DESC depthStencil(D3D12_DEFAULT);
    depthStencil.DepthEnable = FALSE; // no depth buffer bound
    depthStencil.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    stream.rootSignature = m_skyAerialApplyRootSignature->GetRootSignature().Get();
    stream.primitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    stream.vs = m_skyRasterVS->GetBytecode();
    stream.ps = m_skyAerialApplyPS->GetBytecode();
    stream.rasterizer = rasterizer;
    stream.blend = blend;
    stream.rtvFormats = rtvFormats;
    stream.depthStencil = depthStencil;
    m_skyAerialApplyPSO = Application::Get().CreatePipelineStateObject(stream);
}

void Ocean::RecordRenderGraph(const std::shared_ptr<CommandList>& commandList)
{
    RenderGraph& rg = m_renderGraph;
    ++m_ptFrameIndex; // new random numbers every frame (M3)

    // This frame's new BLASes (first frame, Assets drops). Own scratch each, so no barriers between the builds.
    std::vector<RGBuffer> builtBlases; // read by "Build TLAS"
    if (!m_blasBuilds.empty())
    {
        auto blasPass = rg.AddPass("Build BLASes");
        std::vector<RGBuffer> scratches; // scratches[i] belongs to m_blasBuilds[i]
        for (size_t i = 0; i < m_blasBuilds.size(); ++i)
        {
            const BlasBuild& build = m_blasBuilds[i];
            const std::string name = "BLAS " + std::to_string(i);

            const RGBuffer result = rg.Import("BLAS " + std::to_string(i), m_blasBuilds[i].blas.result);
			const RGBuffer scratch = rg.Create(name + " Scratch", RGBufferDesc::Raw(build.scratchSize));
			const RGBuffer vb = rg.Import("VertexBuffer " + std::to_string(i), build.mesh->GetVertexBuffer(0));
			const RGBuffer ib = rg.Import("IndexBuffer " + std::to_string(i), build.mesh->GetIndexBuffer());
            blasPass.Write(result, RGAccess::AccelerationStructureWrite).Write(scratch).Read(vb, RGAccess::NonPixelShaderRead).Read(ib, RGAccess::NonPixelShaderRead);
			builtBlases.push_back(result);
            scratches.push_back(scratch);
        }
        blasPass.Execute([this, scratches](RGPassContext& context)
        {
            for (size_t i = 0; i < m_blasBuilds.size(); ++i)
            {
                RecordBlasBuild(context.GetCommandList(), m_blasBuilds[i], context.GetBuffer(scratches[i]));
            }
        });
    }

    // The TLAS build, every frame (OnRender ran PrepareTlas). The handle is read by "PT Debug" further down.
    RGBuffer tlas;
    if (m_tlas.result)
    {
        tlas = rg.Import("TLAS", m_tlas.result);
		const RGBuffer scratch = rg.Create("TLAS Scratch", RGBufferDesc::Raw(m_tlasBuild.scratchSize));

        auto tlasPass = rg.AddPass("Build TLAS");

        // Reading this frame's new BLASes puts the UAV barrier after "Build BLASes"; cached ones need none.
        for(auto& handle : builtBlases)
        {
            tlasPass.Read(handle, RGAccess::AccelerationStructureRead);
        }

        tlasPass.Write(tlas, RGAccess::AccelerationStructureWrite)
            .Write(scratch)
            .Execute([this, scratch](RGPassContext& context)
        {
                    RecordTlasBuild(context.GetCommandList(), this->m_tlas, this->m_tlasBuild, context.GetBuffer(scratch));
        });

    }

    // No ocean placed (File > New Scene, or deleted): none of its passes are added, so the simulation costs nothing
    // and doesn't show up in the Render Graph timings of other systems.
    const bool oceanPlaced = !m_editor->GetBuiltInObjects("Ocean").empty();
    if (oceanPlaced && m_spectrumDirty)
    {
        RegenerateSpectrum(); // a slider/preset changed the spectrum while there was no ocean
    }

    // Ocean simulation, per cascade: animate the spectrum, inverse FFT (horizontal, then vertical) the displacement
    // and slope, then permute and accumulate foam. The cascade textures are simulation state that lives across
    // frames, so they are imported. The graph adds the UAV barriers between the passes.
    struct CascadeTextures
    {
        RGTexture h0, slope, displacement, foam;
    } cascades[m_oceanCascadesNumber];

    const uint32_t phaseGroups = OCEAN_SUBRES / 16;
    const UINT simulatedCascades = oceanPlaced ? m_oceanCascadesNumber : 0;
    for (UINT i = 0; i < simulatedCascades; ++i)
    {
        const std::string cascade = " " + std::to_string(i);
        CascadeTextures& c = cascades[i];
        c.h0 = rg.Import("H0" + cascade, m_oceanCascades[i].H0Texture);
        c.slope = rg.Import("Slope" + cascade, m_oceanCascades[i].slopeTexture);
        c.displacement = rg.Import("Displacement" + cascade, m_oceanCascades[i].displacementTexture);
        c.foam = rg.Import("Foam" + cascade, m_oceanCascades[i].foamTexture);

        rg.AddPass("Ocean Spectrum" + cascade)
            .Read(c.h0, RGAccess::NonPixelShaderRead)
            .Write(c.slope)
            .Write(c.displacement)
            .Execute([this, i, c, phaseGroups](RGPassContext& context)
            {
                m_oceanPSO->Dispatch(context.GetCommandListPtr(), context.GetTexture(c.h0), context.GetTexture(c.slope),
                    context.GetTexture(c.displacement), static_cast<float>(m_oceanTime), m_oceanPatchSizes[i],
                    XMUINT3(phaseGroups, phaseGroups, 1));
            });

        const std::pair<const char*, RGTexture> ffts[] = { { "Displacement", c.displacement }, { "Slope", c.slope } };
        for (const auto& fft : ffts)
        {
            const RGTexture texture = fft.second;
            for (uint32_t direction = 0; direction < 2; ++direction)
            {
                rg.AddPass(std::string("FFT ") + fft.first + (direction == 0 ? " Horizontal" : " Vertical") + cascade)
                    .Write(texture)
                    .Execute([this, texture, direction](RGPassContext& context)
                    {
                        m_fftPSO->Dispatch(context.GetCommandListPtr(), context.GetTexture(texture), XMUINT3(OCEAN_SUBRES, 1, 1), direction);
                    });
            }
        }

        rg.AddPass("Ocean Permute" + cascade)
            .Write(c.slope)
            .Write(c.displacement)
            .Write(c.foam)
            .Execute([this, c, phaseGroups](RGPassContext& context)
            {
                m_permutePSO->Dispatch(context.GetCommandListPtr(), context.GetTexture(c.slope), context.GetTexture(c.displacement),
                    context.GetTexture(c.foam), m_foamParameters, XMUINT3(phaseGroups, phaseGroups, 1));
            });

        // The pixel shader samples slope and foam with mips; the passes above only write mip 0.
        rg.AddPass("Ocean Mips" + cascade)
            .Write(c.slope)
            .Write(c.foam)
            .Execute([this, c, i](RGPassContext& context)
            {
                m_mipChainPSO->DispatchMipChain(context.GetCommandList(), context.GetTexture(c.slope),
                    context.GetTexture(c.foam), m_mipChainCounters, i);
            });
    }

    // The skybox and image based lighting come from SetEnvironment. Imported so the graph shows who reads them.
    const RGTexture skyboxCubemap = rg.Import("Skybox Cubemap", m_skyboxCubemap);
    const RGTexture diffuseIrradiance = rg.Import("Diffuse Irradiance", m_diffuseIrradianceMap);
    const RGTexture specularIrradiance = rg.Import("Specular Irradiance", m_specularIrradianceMap);
    const RGTexture brdfLUT = rg.Import("BRDF LUT", m_brdfLUT);

    // The sky's importance map: rebuilt only when the sky changed or env_importance.hlsl was saved. Mip 0 from the
    // cubemap, then each mip from the one above it (UAV barrier in between).
    const RGTexture envImportance = rg.Import("Env Importance", m_envImportance);
    const uint64_t envShaderSerial = m_envImportanceShader->GetReloadSerial();
    if (m_envImportanceDirty || envShaderSerial != m_envImportanceShaderSerial)
    {
        rg.AddPass("Env Importance")
            .Read(skyboxCubemap, RGAccess::NonPixelShaderRead)
            .Write(envImportance)
            .Execute([this, envImportance, envShaderSerial](RGPassContext& context)
            {
                CommandList& commandList = context.GetCommandList();
                const auto& texture = context.GetTexture(envImportance);

                m_envImportancePSO->SetPipelineState(commandList);
                commandList.SetUnorderedAccessView(EnvImportanceRoot::Destination, 0, texture, 0);
                commandList.SetUnorderedAccessView(EnvImportanceRoot::Source, 0, texture, 0); // unused by mip 0
                commandList.SetShaderResourceView(EnvImportanceRoot::Environment, 0, m_skyboxCubemapSRV,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                commandList.Dispatch((g_envImportanceSize + 7) / 8, (g_envImportanceSize + 7) / 8, 1);

                m_envImportanceMipsPSO->SetPipelineState(commandList);
                for (uint32_t mip = 1; mip < g_envImportanceMips; ++mip)
                {
                    commandList.UAVBarrier(texture);
                    const uint32_t size = g_envImportanceSize >> mip;
                    commandList.SetUnorderedAccessView(EnvImportanceRoot::Destination, 0, texture, mip);
                    commandList.SetUnorderedAccessView(EnvImportanceRoot::Source, 0, texture, mip - 1);
                    commandList.SetShaderResourceView(EnvImportanceRoot::Environment, 0, m_skyboxCubemapSRV,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); // unused here, but the table must be set
                    commandList.Dispatch((size + 7) / 8, (size + 7) / 8, 1);
                }

                m_envImportanceDirty = false;
                m_envImportanceShaderSerial = envShaderSerial;
                ++m_envImportanceBuilds;
            });
    }

    // SKY-1: the transmittance LUT, rebuilt only when sky_transmittance.hlsl or sky_common.hlsli was saved (the
    // atmosphere itself doesn't change yet). SKY-2's pass reads it.
    const RGTexture skyTransmittance = rg.Import("Sky Transmittance LUT", m_skyTransmittanceLut);
    const uint64_t skyTransmittanceSerial = m_skyTransmittanceShader->GetReloadSerial();
    if (m_skyTransmittanceDirty || skyTransmittanceSerial != m_skyTransmittanceShaderSerial)
    {
        m_skyMultiScatDirty = true; // the multiple scattering LUT reads this one
        rg.AddPass("Sky Transmittance LUT")
            .Write(skyTransmittance)
            .Execute([this, skyTransmittance, skyTransmittanceSerial](RGPassContext& context)
            {
                CommandList& commandList = context.GetCommandList();
                m_skyTransmittancePSO->SetPipelineState(commandList);
                commandList.SetUnorderedAccessView(SkyLutRoot::Output, 0, context.GetTexture(skyTransmittance), 0);
                commandList.Dispatch((g_skyTransmittanceLutWidth + 7) / 8, (g_skyTransmittanceLutHeight + 7) / 8, 1);
                m_skyTransmittanceDirty = false;
                m_skyTransmittanceShaderSerial = skyTransmittanceSerial;
            });
    }

    // SKY-2: the multiple scattering LUT, one thread group (64 sphere directions) per texel. Rebuilt when its shader
    // was saved or the transmittance LUT was rebuilt (the graph orders the two passes by the read).
    const RGTexture skyMultiScat = rg.Import("Sky Multiple Scattering LUT", m_skyMultiScatLut);
    const uint64_t skyMultiScatSerial = m_skyMultiScatShader->GetReloadSerial();
    if (m_skyMultiScatDirty || skyMultiScatSerial != m_skyMultiScatShaderSerial)
    {
        rg.AddPass("Sky Multiple Scattering LUT")
            .Read(skyTransmittance, RGAccess::NonPixelShaderRead)
            .Write(skyMultiScat)
            .Execute([this, skyTransmittance, skyMultiScat, skyMultiScatSerial](RGPassContext& context)
            {
                CommandList& commandList = context.GetCommandList();
                m_skyMultiScatPSO->SetPipelineState(commandList);
                commandList.SetUnorderedAccessView(SkyMultiScatRoot::Output, 0, context.GetTexture(skyMultiScat), 0);
                commandList.SetShaderResourceView(SkyMultiScatRoot::TransmittanceLut, 0,
                    context.GetTexture(skyTransmittance), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                commandList.Dispatch(g_skyMultiScatLutSize, g_skyMultiScatLutSize, 1);
                m_skyMultiScatDirty = false;
                m_skyMultiScatShaderSerial = skyMultiScatSerial;
            });
    }

    // SKY-3: the sky view LUT, every frame: it depends on the camera's height and the sun, which can change any frame
    // (192 × 108 texels, cheap). Reads both LUTs above, so the graph puts it after them.
    const RGTexture skyView = rg.Import("Sky View LUT", m_skyViewLut);
    // SKY-5: screen to world DIRECTIONS (the view without its translation, as the raster sky's vertex shader gets).
    XMMATRIX skyRotationOnlyView = m_camera.GetViewMatrix();
    skyRotationOnlyView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    const XMMATRIX skyInverseViewProjection = XMMatrixInverse(nullptr, skyRotationOnlyView * m_camera.GetProjectionMatrix());
    RGTexture skyAerialPerspective; // SKY-5: stays invalid while the physical sky or its aerial perspective is off
    {
        SkyViewConstants skyViewConstants = {};
        XMFLOAT3 cameraPosition;
        XMStoreFloat3(&cameraPosition, m_camera.GetTranslation());
        skyViewConstants.cameraAltitude = std::max(cameraPosition.y, 0.0f) * 0.001f; // metres to km
        float sun[8];
        GetPtSunConstants(sun); // [0..2] = the direction towards the sun (the same sun as the path tracer's)
        const XMFLOAT4& sunColor = m_directionalLights[0].color;
        for (int i = 0; i < 3; ++i)
        {
            skyViewConstants.sunDirection[i] = sun[i];
            // Not switched off with the PT sun disk: the sky glow is there even when the disk itself isn't drawn.
            skyViewConstants.sunIlluminance[i] = (&sunColor.x)[i] * m_ptSunIrradiance;
        }
        rg.AddPass("Sky View LUT")
            .Read(skyTransmittance, RGAccess::NonPixelShaderRead)
            .Read(skyMultiScat, RGAccess::NonPixelShaderRead)
            .Write(skyView)
            .Execute([this, skyTransmittance, skyMultiScat, skyView, skyViewConstants](RGPassContext& context)
            {
                CommandList& commandList = context.GetCommandList();
                m_skyViewPSO->SetPipelineState(commandList);
                commandList.SetUnorderedAccessView(SkyViewRoot::Output, 0, context.GetTexture(skyView), 0);
                commandList.SetShaderResourceView(SkyViewRoot::TransmittanceLut, 0,
                    context.GetTexture(skyTransmittance), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                commandList.SetShaderResourceView(SkyViewRoot::MultiScatLut, 0,
                    context.GetTexture(skyMultiScat), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                commandList.SetCompute32BitConstants(SkyViewRoot::Constants, skyViewConstants);
                commandList.Dispatch((g_skyViewLutWidth + 7) / 8, (g_skyViewLutHeight + 7) / 8, 1);
            });

        // SKY-4: bake the sky view LUT into the panorama, but only once its inputs (sun direction + illuminance, the
        // camera's height in 500 m steps) stayed the same for g_skyPanoramaStableFrames frames, or sky_panorama.hlsl was
        // saved. 500 m, not 50: every bake costs a full environment build (4096-sample convolution), and below ~1 km
        // the sky barely changes with height; the live raster sky (Sky View LUT) still follows the exact height. The
        // next frame's UpdatePhysicalSkyEnvironment starts its environment build (cube, IBL, importance), which swaps
        // in when done; no new bake while that build still reads the panorama.
        if (m_physicalSky)
        {
            SkyPanoramaKey key = {};
            for (int i = 0; i < 3; ++i)
            {
                key.values[i] = skyViewConstants.sunDirection[i];
                key.values[3 + i] = skyViewConstants.sunIlluminance[i];
            }
            key.values[6] = std::round(skyViewConstants.cameraAltitude * 2.0f); // km × 2 = steps of 500 m
            if (memcmp(&key, &m_skyPanoramaSeenKey, sizeof(key)) != 0)
            {
                m_skyPanoramaSeenKey = key;
                m_skyPanoramaStableCount = 0;
            }
            else if (m_skyPanoramaStableCount < g_skyPanoramaStableFrames)
            {
                ++m_skyPanoramaStableCount;
            }

            const uint64_t panoramaSerial = m_skyPanoramaShader->GetReloadSerial();
            const bool outdated = !m_physicalSkyEnvironmentActive || panoramaSerial != m_skyPanoramaShaderSerial ||
                memcmp(&key, &m_skyPanoramaBakedKey, sizeof(key)) != 0;
            // SKY-6a: a playing time of day never stands still for 8 frames, so it bakes whenever the last build is
            // done (Fix B: builds run on the compute queue, so that's "as often as the GPU keeps up").
            const bool sunPlaying = m_sunFromTimeOfDay && m_timeOfDayPlaying;
            if (outdated && !m_skyPanoramaBakePending && m_pendingEnvironmentFence == 0 &&
                (m_skyPanoramaStableCount >= g_skyPanoramaStableFrames || sunPlaying))
            {
                SkyPanoramaConstants panoramaConstants = {};
                panoramaConstants.cameraAltitude = skyViewConstants.cameraAltitude;
                std::copy(skyViewConstants.sunDirection, skyViewConstants.sunDirection + 3, panoramaConstants.sunDirection);
                const RGTexture skyPanorama = rg.Import("Physical Sky Panorama", m_skyPanorama);
                rg.AddPass("Physical Sky Panorama")
                    .Read(skyView, RGAccess::NonPixelShaderRead)
                    .Write(skyPanorama)
                    .Execute([this, skyView, skyPanorama, panoramaConstants](RGPassContext& context)
                    {
                        CommandList& commandList = context.GetCommandList();
                        m_skyPanoramaPSO->SetPipelineState(commandList);
                        commandList.SetUnorderedAccessView(SkyPanoramaRoot::Output, 0, context.GetTexture(skyPanorama), 0);
                        commandList.SetShaderResourceView(SkyPanoramaRoot::SkyViewLut, 0, context.GetTexture(skyView),
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                        commandList.SetCompute32BitConstants(SkyPanoramaRoot::Constants, panoramaConstants);
                        commandList.Dispatch(g_skyPanoramaWidth / 8, g_skyPanoramaHeight / 8, 1);
                    });
                m_skyPanoramaBakedKey = key;
                m_skyPanoramaShaderSerial = panoramaSerial;
                m_skyPanoramaBakePending = true;
            }
        }

        // SKY-5: the aerial perspective volume, every frame: it hangs in front of the camera, so it changes when the
        // camera turns, not only when the sun or the height does (32³ froxels, cheap). The whole scene is read as
        // m_skyAerialDistanceScale times bigger, so the camera's height is scaled too.
        if (m_physicalSky && m_skyAerialPerspectiveEnabled)
        {
            SkyAerialPerspectiveConstants aerialConstants = {};
            aerialConstants.inverseViewProjection = skyInverseViewProjection;
            aerialConstants.cameraAltitude = skyViewConstants.cameraAltitude * m_skyAerialDistanceScale;
            std::copy(skyViewConstants.sunDirection, skyViewConstants.sunDirection + 3, aerialConstants.sunDirection);
            std::copy(skyViewConstants.sunIlluminance, skyViewConstants.sunIlluminance + 3, aerialConstants.sunIlluminance);
            skyAerialPerspective = rg.Import("Sky Aerial Perspective", m_skyAerialPerspective);
            rg.AddPass("Sky Aerial Perspective")
                .Read(skyTransmittance, RGAccess::NonPixelShaderRead)
                .Read(skyMultiScat, RGAccess::NonPixelShaderRead)
                .Write(skyAerialPerspective)
                .Execute([this, skyTransmittance, skyMultiScat, skyAerialPerspective, aerialConstants](RGPassContext& context)
                {
                    CommandList& commandList = context.GetCommandList();
                    m_skyAerialPerspectivePSO->SetPipelineState(commandList);
                    commandList.SetUnorderedAccessView(SkyAerialPerspectiveRoot::Output, 0,
                        context.GetTexture(skyAerialPerspective), 0);
                    commandList.SetShaderResourceView(SkyAerialPerspectiveRoot::TransmittanceLut, 0,
                        context.GetTexture(skyTransmittance), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    commandList.SetShaderResourceView(SkyAerialPerspectiveRoot::MultiScatLut, 0,
                        context.GetTexture(skyMultiScat), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    commandList.SetCompute32BitConstants(SkyAerialPerspectiveRoot::Constants, aerialConstants);
                    // numthreads(8, 8, 1): 4 × 4 groups cover a 32 × 32 slice, one group row per slice.
                    commandList.Dispatch(g_skyAerialPerspectiveSize / 8, g_skyAerialPerspectiveSize / 8,
                        g_skyAerialPerspectiveSize);
                });
        }
    }

    // The scene is rendered at the size of the editor's Scene panel. These only live during the frame: the graph
    // creates them (again when the panel is resized) and reuses them in the next frames.
    const RGTexture hdrColor = rg.Create("HDR Color", RGTextureDesc::Tex2D(DXGI_FORMAT_R16G16B16A16_FLOAT, m_viewportWidth, m_viewportHeight));
    const RGTexture depth = rg.Create("Depth Render Target", RGTextureDesc::Tex2D(DXGI_FORMAT_D32_FLOAT, m_viewportWidth, m_viewportHeight));

    if (m_physicalSky)
    {
        // SKY-3c: the background from the sky view LUT + the sun disk, one full-screen triangle at the far plane.
        // The view matrix without its translation: only directions matter (the sky is infinitely far away).
        SkyRasterVsConstants vsConstants;
        XMMATRIX rotationOnlyView = m_camera.GetViewMatrix();
        rotationOnlyView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
        vsConstants.inverseViewProjection = XMMatrixInverse(nullptr, rotationOnlyView * m_camera.GetProjectionMatrix());

        SkyRasterConstants psConstants = {};
        XMFLOAT3 cameraPosition;
        XMStoreFloat3(&cameraPosition, m_camera.GetTranslation());
        psConstants.cameraAltitude = std::max(cameraPosition.y, 0.0f) * 0.001f; // metres to km, as the Sky View LUT pass
        float sun[8];
        GetPtSunConstants(sun); // the path tracer's sun: direction, cos of its radius, E / Ω (0 with "Sun disk" off)
        for (int i = 0; i < 3; ++i)
        {
            psConstants.sunDirection[i] = sun[i];
            psConstants.sunDiskRadiance[i] = sun[4 + i];
        }
        psConstants.sunCosRadius = sun[3];

        rg.AddPass("Physical Sky")
            .Read(skyView, RGAccess::PixelShaderRead)
            .Read(skyTransmittance, RGAccess::PixelShaderRead)
            .RenderTarget(hdrColor, RGClear::Color(0.4f, 0.6f, 0.9f, 1.0f))
            .DepthStencil(depth, RGClear::Depth(1.0f))
            .Execute([this, skyView, skyTransmittance, vsConstants, psConstants](RGPassContext& context)
            {
                CommandList& commandList = context.GetCommandList();
                // Create the pipeline state again if either shader was recompiled since the last frame.
                m_skyRasterShaders->Update([this]() { CreateSkyRasterPipelineState(); });
                commandList.SetPipelineState(m_skyRasterPSO);
                commandList.SetGraphicsRootSignature(m_skyRasterRootSignature);
                commandList.SetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                commandList.SetGraphics32BitConstants(SkyRasterRoot::VsConstants, vsConstants);
                commandList.SetGraphics32BitConstants(SkyRasterRoot::PsConstants, psConstants);
                commandList.SetShaderResourceView(SkyRasterRoot::SkyViewLut, 0, context.GetTexture(skyView),
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                commandList.SetShaderResourceView(SkyRasterRoot::TransmittanceLut, 0,
                    context.GetTexture(skyTransmittance), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                commandList.Draw(3); // no vertex buffer: sky_raster_vs makes the corners from SV_VertexID
            });
    }
    else
    {
        rg.AddPass("Skybox")
            .Read(skyboxCubemap, RGAccess::PixelShaderRead)
            .RenderTarget(hdrColor, RGClear::Color(0.4f, 0.6f, 0.9f, 1.0f))
            .DepthStencil(depth, RGClear::Depth(1.0f))
            .Execute([this](RGPassContext& context)
            {
                SceneVisitor skyboxVisitor(context.GetCommandList(), m_camera, *m_skyboxPSO, false);
                m_skybox->Accept(skyboxVisitor);
            });
    }

    // The ocean's vertex shader displaces the plane, its pixel shader shades it: both read the cascades.
    if (oceanPlaced)
    {
        auto oceanPass = rg.AddPass("Ocean Surface");
        for (const auto& c : cascades)
        {
            oceanPass.Read(c.displacement).Read(c.slope).Read(c.foam);
        }
        // The plane's geometry, so its vertices and indices can be inspected in the editor (Render Graph > Buffer).
        for (const auto& mesh : m_oceanPlane->GetRootNode()->GetMeshes())
        {
            for (const auto& [slot, vertexBuffer] : mesh->GetVertexBuffers())
            {
                // Captures find resources by name, so every slot gets its own.
                const std::string name = slot == 0 ? "Ocean Plane Vertices" : "Ocean Plane Vertices " + std::to_string(slot);
                oceanPass.Read(rg.Import(name, vertexBuffer, static_cast<uint32_t>(vertexBuffer->GetVertexStride())), RGAccess::VertexBuffer);
            }
            if (const auto indexBuffer = mesh->GetIndexBuffer())
            {
                const uint32_t indexSize = indexBuffer->GetIndexFormat() == DXGI_FORMAT_R16_UINT ? 2 : 4;
                oceanPass.Read(rg.Import("Ocean Plane Indices", indexBuffer, indexSize), RGAccess::IndexBuffer);
            }
        }
        oceanPass
            .Read(diffuseIrradiance)
            .Read(specularIrradiance)
            .Read(brdfLUT)
            .RenderTarget(hdrColor)
            .DepthStencil(depth)
            .Execute([this](RGPassContext& context)
            {
                for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
                {
                    m_displacementPSO->SetOceanTextures(m_oceanCascades[i].displacementTexture, m_oceanCascades[i].slopeTexture,
                        m_oceanCascades[i].foamTexture, i);
                }
                SceneVisitor oceanVisitor(context.GetCommandList(), m_camera, *m_displacementPSO, false);
                for (const auto& ocean : m_editor->GetBuiltInObjects("Ocean"))
                {
                    ocean->Accept(oceanVisitor);
                }
            });
    }

    rg.AddPass("Objects")
        .Read(diffuseIrradiance, RGAccess::PixelShaderRead)
        .Read(specularIrradiance, RGAccess::PixelShaderRead)
        .Read(brdfLUT, RGAccess::PixelShaderRead)
        .RenderTarget(hdrColor)
        .DepthStencil(depth)
        .Execute([this](RGPassContext& context)
        {
            SceneVisitor visitor(context.GetCommandList(), m_camera, *m_unlitPSO, false);

            // Models dropped into the scene from the editor's Assets panel.
            for (const auto& scene : m_editor->GetSpawnedScenes())
            {
                scene->Accept(visitor);
            }

        });

    // SKY-5: the air between the camera and every surface drawn above (ocean + models), from the volume: one
    // full-screen triangle that reads the depth buffer and blends into "HDR Color" (sky pixels are skipped).
    if (skyAerialPerspective.IsValid())
    {
        SkyRasterVsConstants aerialVsConstants;
        aerialVsConstants.inverseViewProjection = skyInverseViewProjection;
        SkyAerialApplyConstants aerialPsConstants = {};
        aerialPsConstants.inverseProjection = m_camera.GetInverseProjectionMatrix();
        aerialPsConstants.viewportSize[0] = static_cast<float>(m_viewportWidth);
        aerialPsConstants.viewportSize[1] = static_cast<float>(m_viewportHeight);
        aerialPsConstants.distanceScale = m_skyAerialDistanceScale;
        rg.AddPass("Aerial Perspective")
            .Read(skyAerialPerspective, RGAccess::PixelShaderRead)
            .Read(depth, RGAccess::PixelShaderRead)
            .RenderTarget(hdrColor)
            .Execute([this, skyAerialPerspective, depth, aerialVsConstants, aerialPsConstants](RGPassContext& context)
            {
                CommandList& commandList = context.GetCommandList();
                // Create the pipeline state again if either shader was recompiled since the last frame.
                m_skyAerialApplyShaders->Update([this]() { CreateSkyAerialApplyPipelineState(); });
                commandList.SetPipelineState(m_skyAerialApplyPSO);
                commandList.SetGraphicsRootSignature(m_skyAerialApplyRootSignature);
                commandList.SetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                commandList.SetGraphics32BitConstants(SkyAerialApplyRoot::VsConstants, aerialVsConstants);
                commandList.SetGraphics32BitConstants(SkyAerialApplyRoot::PsConstants, aerialPsConstants);
                commandList.SetShaderResourceView(SkyAerialApplyRoot::AerialPerspective, 0,
                    context.GetTexture(skyAerialPerspective), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                // The depth buffer is R32_TYPELESS (Texture makes depth buffers readable), its SRV reads R32_FLOAT.
                commandList.SetShaderResourceView(SkyAerialApplyRoot::SceneDepth, 0, context.GetTexture(depth),
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                commandList.Draw(3); // sky_raster_vs makes the corners from SV_VertexID
            });
    }

    // FOG-1a: the volumetric fog on top of everything drawn (needs HDR Color + depth), before the tonemap.
    m_volumetricFog->AddPasses(rg);

    // M2 path tracer debug view: one camera ray per Scene panel pixel, traced against the TLAS with RayQuery.
    // SideEffects keeps it when the viewport doesn't show it; otherwise look at it in Render Graph, then Texture Viewer.
    RGTexture ptDebug;
    if (tlas.IsValid())
    {
        ptDebug = rg.Create("PT Debug",
            RGTextureDesc::Tex2D(DXGI_FORMAT_R16G16B16A16_FLOAT, m_viewportWidth, m_viewportHeight));
        // Reading the raster depth (for "Depth difference") puts the pass after "Objects" and keeps the raster passes
        // alive even when the Scene panel shows "PT Debug" instead of HDR Color.
        rg.AddPass("PT Debug")
            .Read(tlas, RGAccess::AccelerationStructureRead) // UAV barrier after "Build TLAS"
            .Read(depth, RGAccess::NonPixelShaderRead)
            .Read(skyboxCubemap, RGAccess::NonPixelShaderRead) // miss = sky (M3 step 1)
            .Read(envImportance, RGAccess::NonPixelShaderRead) // shared root signature has t5
            .Read(skyTransmittance, RGAccess::NonPixelShaderRead) // and t7 (SKY-4b)
            .Write(ptDebug)
            .SideEffects()
            .Execute([this, ptDebug, depth](RGPassContext& context)
            {
                CommandList& commandList = context.GetCommandList();
                m_ptDebugPSO->SetPipelineState(commandList);
                BindPathTracingResources(commandList, context.GetTexture(ptDebug), context.GetTexture(depth), 0);
                commandList.Dispatch((m_viewportWidth + 7) / 8, (m_viewportHeight + 7) / 8, 1); // 8×8 threads per group
            });
    }

    // M3 path tracer: one sample per pixel per frame, added to the running average in m_ptAccumulation (imported:
    // it lives across frames). Runs while "Enable Path Tracing" is on.
    RGTexture ptAccumulation;
    if (tlas.IsValid() && m_pathTracingEnabled)
    {
        if (PathTracerSceneChanged())
        {
            m_ptResetRequested = true;
        }
        if (m_ptResetRequested)
        {
            m_ptSampleCount = 0;
            m_ptResetRequested = false;
        }
        const uint32_t sampleCount = m_ptSampleCount++; // samples already in the average before this frame's

        ptAccumulation = rg.Import("PT Accumulation", m_ptAccumulation);
        rg.AddPass("Path Tracer")
            .Read(tlas, RGAccess::AccelerationStructureRead)
            .Read(depth, RGAccess::NonPixelShaderRead) // only because the shared root signature has t1
            .Read(skyboxCubemap, RGAccess::NonPixelShaderRead)
            .Read(envImportance, RGAccess::NonPixelShaderRead)
            .Read(skyTransmittance, RGAccess::NonPixelShaderRead) // SKY-4b: the sun through the air
            .Write(ptAccumulation) // read-modify-write: UAV
            .SideEffects()
            .Execute([this, ptAccumulation, depth, sampleCount](RGPassContext& context)
            {
                CommandList& commandList = context.GetCommandList();
                m_pathTracerPSO->SetPipelineState(commandList);
                BindPathTracingResources(commandList, context.GetTexture(ptAccumulation), context.GetTexture(depth),
                    sampleCount);
                commandList.Dispatch((m_viewportWidth + 7) / 8, (m_viewportHeight + 7) / 8, 1);
            });
    }

    // HDR -> SDR into the image the editor's Scene panel shows (Path Tracing panel: raster / PT Debug / path tracer).
    const RGTexture viewport = rg.Import("Scene Viewport", m_viewportTexture);
    RGTexture shown = hdrColor;
    if (m_sceneView == SceneViewPtDebug && ptDebug.IsValid())
    {
        shown = ptDebug;
    }
    else if (m_sceneView == SceneViewPathTracer && ptAccumulation.IsValid())
    {
        shown = ptAccumulation; // the running average is already an HDR image
    }
    rg.AddPass("Tonemap")
        .Read(shown, RGAccess::PixelShaderRead)
        .RenderTarget(viewport)
        .Execute([this, shown](RGPassContext& context)
        {
            m_sdrPSO->SetHDRTexture(context.GetTexture(shown));
            m_sdrPSO->Apply(context.GetCommandList());
        });

    // RC-0's passes (nothing while its panel's Enable box is off).
    m_rcToy->AddPasses(rg);

    rg.Execute(commandList);
}

void Ocean::OnGUI(const std::shared_ptr<CommandList>& commandList, const RenderTarget& renderTarget)
{
    m_editor->BeginFrame();
    m_editor->SetSceneTexture(m_isLoading ? nullptr : m_viewportTexture);

    // "Path Tracing" and "RC-0" share a dock tab bar; ImGui selects the last tab added (RC-0) when it rebuilds the bar
    // at startup. Focusing the window once selects its tab. Frame 1, not 0: the window only exists after its first Begin.
    if (m_guiFrameCount < 2 && ++m_guiFrameCount == 2) // counts to 2, then stops
    {
        ImGui::SetWindowFocus("Path Tracing");
    }

    // Shows the new camera speed next to the mouse for 1.5 s after a Ctrl + scroll.
    if (ImGui::GetTime() - m_cameraSpeedChangedTime < 1.5)
    {
        ImGui::SetTooltip("Camera speed: %.1f m/s", m_cameraSpeed);
    }

    if (m_isLoading)
    {
        ImGui::SetNextWindowPos(ImVec2(m_width / 2.0f, m_height / 2.0f), 0, ImVec2(0.5, 0.5));
        ImGui::SetNextWindowSize(ImVec2(m_width / 2.0f, 0));
        ImGui::Begin("Loading", nullptr,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar);
        ImGui::ProgressBar(m_loadingProgress);
        ImGui::Text(m_loadingText.c_str());
        if (!m_cancelLoading) { if (ImGui::Button("Cancel")) m_cancelLoading = true; }
        else ImGui::Text("Cancelling...");
        ImGui::End();
    }

    m_editor->EndFrame(commandList, renderTarget);
}

void Ocean::DrawMenu()
{
    if (ImGui::BeginMenu("File"))
    {
        if (ImGui::MenuItem("Exit", "Esc"))
            Application::Get().Stop();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Options"))
    {
        bool vSync = m_swapChain->GetVSync();
        if (ImGui::MenuItem("V-Sync", "V", &vSync))
            m_swapChain->SetVSync(vSync);
        if (ImGui::MenuItem("Full screen", "F11", m_pWindow->IsFullScreen()))
            m_toggleFullscreen = true;
        ImGui::EndMenu();
    }
}

// ── Ocean Parameters ─────────────────────────────────────────────────────
void Ocean::DrawOceanParameters()
{
    bool paramsChanged = false;

    auto Slider = [&](const char* label, float* v, float vmin, float vmax, const char* tooltip = nullptr,
                      const char* format = "%.3f", ImGuiSliderFlags flags = 0) -> bool
        {
            bool changed = ImGui::SliderFloat(label, v, vmin, vmax, format, flags);
            if (tooltip && ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", tooltip);
            return ImGui::IsItemDeactivatedAfterEdit();
        };

    auto SectionHeader = [](const char* label, ImVec4 color)
        {
            ImGui::Spacing();
            ImGui::TextColored(color, label);
            ImGui::Separator();
        };

    // Every setting here can be changed without a placed ocean; the simulation (and a spectrum rebuild) only runs
    // once one is placed (RecordRenderGraph).
    if (m_editor->GetBuiltInObjects("Ocean").empty())
    {
        ImGui::TextDisabled("No ocean in the scene: add one from the Assets panel (\"Ocean\").");
        ImGui::TextDisabled("These settings apply to it once it's placed.");
    }

    DrawOceanPresets();

    // ── Wind ──
    if (ImGui::CollapsingHeader("  Wind", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Indent();
        // Logarithmic: every factor 10 gets a third of the slider, so calm values are fine-grained but storms still reachable.
        paramsChanged |= Slider("Speed (m/s)", &m_jonswapParams.windSpeed, 0.1f, 100.0f, "Wind speed in metres per second",
                                "%.2f", ImGuiSliderFlags_Logarithmic);
        paramsChanged |= Slider("Direction (deg)", &m_jonswapParams.windDirection, 0.0f, 360.0f, "Wind direction in degrees");
        paramsChanged |= Slider("Fetch (m)", &m_jonswapParams.fetch, 1000.0f, 1000000.0f, "Distance over which wind acts on the surface",
                                "%.0f", ImGuiSliderFlags_Logarithmic);
        ImGui::Unindent();
    }

    // ── Spectrum ──
    if (ImGui::CollapsingHeader("  Spectrum", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Indent();
        paramsChanged |= Slider("Scale", &m_jonswapParams.scale, 0.0f, 5.0f, "Overall wave amplitude scale");
        paramsChanged |= Slider("Gamma", &m_jonswapParams.gamma, 0.0f, 7.0f, "Peak sharpness of the JONSWAP spectrum");
        paramsChanged |= Slider("Swell", &m_jonswapParams.swell, 0.0f, 1.0f, "Swell influence on wave choppiness");
        paramsChanged |= Slider("Spread Blend", &m_jonswapParams.spreadBlend, 0.0f, 1.0f, "Blend between directional and isotropic spreading");
        paramsChanged |= Slider("Short Wave Fade", &m_jonswapParams.shortWavesFade, 0.0f, 1.0f, "Fade out short high-frequency waves");

        ImGui::Spacing();
        ImGui::TextDisabled("Alpha:      %.6f", m_jonswapParams.alpha);
        ImGui::TextDisabled("Peak Omega: %.4f", m_jonswapParams.peakOmega);
        ImGui::Unindent();
    }

    // ── Lighting ──
    if (ImGui::CollapsingHeader("  Lighting", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Indent();
        ImGui::ColorEdit4("Ocean Color", &m_displacementPSO->m_oceanRenderParams.oceanrColor.x,
            ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);
        ImGui::ColorEdit4("Scatter Color", &m_displacementPSO->m_oceanRenderParams.scatterColor.x,
            ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);

        ImGui::Spacing();
        Slider("Height Modifier", &m_displacementPSO->m_oceanRenderParams.heightMod, 0.0f, 5.0f, "Vertical scale of SSS wave height proxy");
        Slider("Peak Scatter", &m_displacementPSO->m_oceanRenderParams.peakScatterIntensity, 0.0f, 1.0f, "Subsurface scatter intensity at wave crests");
        Slider("IBL Intensity", &m_displacementPSO->m_oceanRenderParams.IBLIntensity, 0.0f, 1.0f, "Image-based lighting contribution");

        float objectIBL = m_unlitPSO->GetIBLIntensity();
        if (ImGui::SliderFloat("Object IBL", &objectIBL, 0.0f, 2.0f))
        {
            m_unlitPSO->SetIBLIntensity(objectIBL);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Image-based lighting strength of the objects (models), 1 = physically based");
        }
        ImGui::Unindent();
    }

    // ── Foam ──
    if (ImGui::CollapsingHeader("  Foam", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Indent();
        ImGui::SliderFloat("Decay", &m_foamParameters[0], 0.0f, 2.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("How quickly foam fades, per second (lower = longer lasting)");
        ImGui::SliderFloat("Bias", &m_foamParameters[1], -1.0f, 1.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Foam forms where the Jacobian drops below this, for both crest and trailing foam (higher = more foam)");
        ImGui::SliderFloat("Trailing Intensity", &m_foamParameters[2], 0.0f, 10.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Trailing foam added per second where a wave breaks (crest foam ignores this)");
        ImGui::SliderFloat("Softness", &m_foamParameters[3], 0.01f, 1.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Jacobian range below Bias over which foam forming ramps up (lower = harder onset)");

        auto& params = m_displacementPSO->m_oceanRenderParams;
        ImGui::Spacing();
        ImGui::SliderFloat4("Cascade Weights", &params.foamCascadeWeights.x, 0.0f, 2.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Foam contribution of each cascade (1500 m, 250 m, 17 m, 5 m)");
        ImGui::SliderFloat("Texture Size (m)", &params.foamTextureSize, 0.5f, 30.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Metres covered by one repeat of the foam texture (assets/ocean/foam.png)");
        ImGui::SliderFloat("Sharpness", &params.foamSharpness, 1.0f, 20.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("How hard the edge between foam and water is");
        ImGui::SliderFloat("Albedo", &params.foamAlbedo, 0.0f, 1.0f);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Foam reflectance (real foam is about 0.8-0.9)");
        int debugView = static_cast<int>(params.foamDebugView);
        if (ImGui::Combo("Debug View", &debugView, "Off\0Foam amount\0Foam coverage\0Crest foam only\0"))
        {
            params.foamDebugView = static_cast<float>(debugView);
        }
        ImGui::Unindent();
    }

    if (paramsChanged)
    {
        RegenerateSpectrum();
    }
}

void Ocean::DrawOceanPresets()
{
    if (!ImGui::CollapsingHeader("  Presets", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }
    ImGui::Indent();

    // Picking a preset applies it; Apply goes back to it after the sliders were moved.
    const OceanPreset& selected = m_oceanPresets[m_selectedOceanPreset];
    if (ImGui::BeginCombo("Preset", selected.name.c_str()))
    {
        for (int i = 0; i < static_cast<int>(m_oceanPresets.size()); ++i)
        {
            const OceanPreset& preset = m_oceanPresets[i];
            if (i > 0 && preset.builtIn != m_oceanPresets[i - 1].builtIn)
            {
                ImGui::Separator(); // Built-in presets above, the user's below.
            }
            ImGui::PushID(i);
            if (ImGui::Selectable(preset.name.c_str(), i == m_selectedOceanPreset))
            {
                m_selectedOceanPreset = i;
                ApplyOceanPreset(preset);
                if (!preset.builtIn)
                {
                    strncpy_s(m_oceanPresetName, preset.name.c_str(), _TRUNCATE);
                }
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::Button("Apply"))
    {
        ApplyOceanPreset(m_oceanPresets[m_selectedOceanPreset]);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_oceanPresets[m_selectedOceanPreset].builtIn);
    if (ImGui::Button("Delete"))
    {
        m_oceanPresetStatus = "Deleted " + m_oceanPresets[m_selectedOceanPreset].name;
        m_oceanPresets.erase(m_oceanPresets.begin() + m_selectedOceanPreset);
        m_selectedOceanPreset = std::min(m_selectedOceanPreset, static_cast<int>(m_oceanPresets.size()) - 1);
        SaveOceanPresets();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("Skybox: %s", ConvertString(std::filesystem::path(m_oceanPresets[m_selectedOceanPreset].skybox).filename().wstring()).c_str());

    // Saves the current settings (and skybox) under the name, replacing a saved preset of the same name.
    ImGui::Spacing();
    ImGui::InputText("Name", m_oceanPresetName, sizeof(m_oceanPresetName));
    const std::string name = m_oceanPresetName;
    const auto existing = std::find_if(m_oceanPresets.begin(), m_oceanPresets.end(),
        [&](const OceanPreset& preset) { return preset.name == name; });
    const bool builtInName = existing != m_oceanPresets.end() && existing->builtIn;
    ImGui::BeginDisabled(name.empty() || builtInName);
    if (ImGui::Button(existing != m_oceanPresets.end() && !builtInName ? "Overwrite" : "Save Current As"))
    {
        OceanPreset preset = CaptureOceanPreset(name);
        if (existing != m_oceanPresets.end())
        {
            *existing = preset;
            m_selectedOceanPreset = static_cast<int>(existing - m_oceanPresets.begin());
        }
        else
        {
            m_oceanPresets.push_back(preset);
            m_selectedOceanPreset = static_cast<int>(m_oceanPresets.size()) - 1;
        }
        m_oceanPresetStatus = "Saved " + name;
        SaveOceanPresets();
    }
    ImGui::EndDisabled();
    if (builtInName)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("Built-in presets can't be overwritten");
    }
    if (!m_oceanPresetStatus.empty())
    {
        ImGui::TextDisabled("%s", m_oceanPresetStatus.c_str());
    }
    ImGui::Unindent();
}

void Ocean::RegenerateSpectrum()
{
    m_jonswapParams.angle = m_jonswapParams.windDirection / 180.0f * PI;
    m_jonswapParams.alpha = JonswapAlpha(m_jonswapParams.fetch, m_jonswapParams.windSpeed);
    m_jonswapParams.peakOmega = JonswapPeakFequency(m_jonswapParams.fetch, m_jonswapParams.windSpeed);

    // Rebuilding H0 is the hitch you feel after a slider/preset change. Without an ocean it waits until one is
    // placed (RecordRenderGraph checks m_spectrumDirty).
    if (m_editor->GetBuiltInObjects("Ocean").empty())
    {
        m_spectrumDirty = true;
        return;
    }
    m_spectrumDirty = false;

    auto& cq = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COPY);
    auto cl = cq.GetCommandList();
    for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
        GenerateH0(cl, i);
    cq.ExecuteCommandList(cl);
}

OceanPreset Ocean::CaptureOceanPreset(const std::string& name) const
{
    const auto& params = m_displacementPSO->m_oceanRenderParams;
    OceanPreset preset;
    preset.name = name;

    preset.windSpeed = m_jonswapParams.windSpeed;
    preset.windDirection = m_jonswapParams.windDirection;
    preset.fetch = m_jonswapParams.fetch;
    preset.scale = m_jonswapParams.scale;
    preset.gamma = m_jonswapParams.gamma;
    preset.swell = m_jonswapParams.swell;
    preset.spreadBlend = m_jonswapParams.spreadBlend;
    preset.shortWavesFade = m_jonswapParams.shortWavesFade;

    preset.oceanColor = params.oceanrColor;
    preset.scatterColor = params.scatterColor;
    preset.heightMod = params.heightMod;
    preset.peakScatterIntensity = params.peakScatterIntensity;
    preset.IBLIntensity = params.IBLIntensity;

    preset.foamDecay = m_foamParameters[0];
    preset.foamBias = m_foamParameters[1];
    preset.foamTrailingIntensity = m_foamParameters[2];
    preset.foamSoftness = m_foamParameters[3];
    preset.foamCascadeWeights = params.foamCascadeWeights;
    preset.foamTextureSize = params.foamTextureSize;
    preset.foamSharpness = params.foamSharpness;
    preset.foamAlbedo = params.foamAlbedo;

    preset.skybox = ConvertString(m_editor->GetEnvironmentPath().generic_wstring());
    preset.sunPosition = m_directionalLights[0].position;
    preset.sunColor = m_directionalLights[0].color;
    return preset;
}

void Ocean::ApplyOceanPreset(const OceanPreset& preset)
{
    auto& params = m_displacementPSO->m_oceanRenderParams;

    m_jonswapParams.windSpeed = preset.windSpeed;
    m_jonswapParams.windDirection = preset.windDirection;
    m_jonswapParams.fetch = preset.fetch;
    m_jonswapParams.scale = preset.scale;
    m_jonswapParams.gamma = preset.gamma;
    m_jonswapParams.swell = preset.swell;
    m_jonswapParams.spreadBlend = preset.spreadBlend;
    m_jonswapParams.shortWavesFade = preset.shortWavesFade;

    params.oceanrColor = preset.oceanColor;
    params.scatterColor = preset.scatterColor;
    params.heightMod = preset.heightMod;
    params.peakScatterIntensity = preset.peakScatterIntensity;
    params.IBLIntensity = preset.IBLIntensity;

    m_foamParameters[0] = preset.foamDecay;
    m_foamParameters[1] = preset.foamBias;
    m_foamParameters[2] = preset.foamTrailingIntensity;
    m_foamParameters[3] = preset.foamSoftness;
    params.foamCascadeWeights = preset.foamCascadeWeights;
    params.foamTextureSize = preset.foamTextureSize;
    params.foamSharpness = preset.foamSharpness;
    params.foamAlbedo = preset.foamAlbedo;

    m_directionalLights[0].position = preset.sunPosition;
    m_directionalLights[0].color = preset.sunColor;
    m_sunFromTimeOfDay = false; // SKY-6a: the preset's sun, not the clock's (tick "Sun from time of day" to go back)

    // The wind and spectrum parameters only take effect in a new H0, like when their sliders are released.
    RegenerateSpectrum();

    // Loaded in the background like a skybox dropped into the Scene, which also bakes the image based lighting again.
    if (!preset.skybox.empty() && std::filesystem::path(preset.skybox) != m_editor->GetEnvironmentPath())
    {
        m_editor->LoadEnvironment(preset.skybox);
    }
}

void Ocean::LoadOceanPresets()
{
    // The Default preset is what LoadContent set up.
    m_oceanPresets = BuiltInOceanPresets(CaptureOceanPreset("Default"));

    std::ifstream file(g_oceanPresetFile);
    if (!file)
    {
        return; // No presets saved yet.
    }
    try
    {
        const json root = json::parse(file);
        if (root.value("format", "") != g_oceanPresetFormat || root.value("version", 0) > g_oceanPresetVersion)
        {
            m_oceanPresetStatus = std::string("Not an ocean preset file: ") + g_oceanPresetFile;
            return;
        }
        for (const auto& object : root.value("presets", json::array()))
        {
            OceanPreset preset = ReadOceanPreset(object, m_oceanPresets[0]);
            const bool taken = std::any_of(m_oceanPresets.begin(), m_oceanPresets.end(),
                [&](const OceanPreset& other) { return other.name == preset.name; });
            if (!preset.name.empty() && !taken)
            {
                m_oceanPresets.push_back(preset);
            }
        }
    }
    catch (const std::exception& e)
    {
        m_oceanPresetStatus = std::string("Could not read ") + g_oceanPresetFile + ": " + e.what();
    }
}

void Ocean::SaveOceanPresets()
{
    json presets = json::array();
    for (const auto& preset : m_oceanPresets)
    {
        if (!preset.builtIn)
        {
            presets.push_back(WriteOceanPreset(preset));
        }
    }
    const json root = { { "format", g_oceanPresetFormat }, { "version", g_oceanPresetVersion }, { "presets", presets } };

    const std::filesystem::path path = g_oceanPresetFile;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream file(path);
    if (!file || !(file << root.dump(2) << '\n'))
    {
        m_oceanPresetStatus = std::string("Could not write ") + g_oceanPresetFile;
    }
}

// ── Light Parameters ─────────────────────────────────────────────────────
void Ocean::DrawLightParameters()
{
    bool paramsChanged = false;

    if (ImGui::CollapsingHeader("  Directional Light", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Indent();
        ImGui::BeginDisabled(m_sunFromTimeOfDay); // SKY-6a: the clock sets it then
        paramsChanged |= ImGui::DragFloat3("Position", &m_directionalLights[0].position.x, 0.1f);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("World-space position (used to derive light direction). Set by the clock while \"Sun from time of day\" is on.");
        ImGui::EndDisabled();
        ImGui::Text("Color");
        paramsChanged |= ImGui::ColorEdit4("##dirColor", &m_directionalLights[0].color.x,
            ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);
        ImGui::Unindent();
    }

    // SKY-6a: the sun from a place + a clock time (sun_position.cpp). Any change moves Position next frame
    // (UpdateSunFromTimeOfDay), which restarts the path tracer's average and rebakes the physical sky.
    if (ImGui::CollapsingHeader("  Time of day", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Indent();
        ImGui::Checkbox("Sun from time of day", &m_sunFromTimeOfDay);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The sun's direction from latitude, date and clock time. Loading a preset turns it off.");
        ImGui::BeginDisabled(!m_sunFromTimeOfDay);
        ImGui::DragFloat("Latitude", &m_timeOfDay.latitudeDegrees, 0.1f, -90.0f, 90.0f, "%.2f deg");
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("North positive. 52 = the middle of the Netherlands, 0 = equator, 66.6 = Arctic circle.");
        ImGui::DragFloat("Longitude", &m_timeOfDay.longitudeDegrees, 0.1f, -180.0f, 180.0f, "%.2f deg");
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("East positive. Shifts solar noon: 15 degrees = 1 hour.");
        ImGui::Checkbox("Follow PC clock", &m_timeOfDayFollowPcClock);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Date, time and UTC offset from Windows, every frame. Untick to set them yourself.");
        ImGui::BeginDisabled(m_timeOfDayFollowPcClock && !m_timeOfDayPlaying);
        // Day of year as a date (a normal year, no Feb 29), so the slider reads like a calendar.
        static const char* const monthNames[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
        static const int monthDays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        int month = 0;
        int dayInMonth = m_timeOfDay.dayOfYear;
        while (month < 11 && dayInMonth >= monthDays[month])
        {
            dayInMonth -= monthDays[month];
            ++month;
        }
        char dateText[32];
        sprintf_s(dateText, "%%d  (%d %s)", dayInMonth + 1, monthNames[month]);
        ImGui::SliderInt("Day of year", &m_timeOfDay.dayOfYear, 0, 364, dateText);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("N: 0 = January 1. Solstices ~171 (Jun 21) and ~354 (Dec 21), equinoxes ~80 (Mar 21) and ~265 (Sep 22).");
        const int clockMinutes = static_cast<int>(m_timeOfDay.clockHours * 60.0f);
        char clockText[32];
        sprintf_s(clockText, "%02d:%02d", clockMinutes / 60, clockMinutes % 60);
        ImGui::SliderFloat("Clock time", &m_timeOfDay.clockHours, 0.0f, 23.99f, clockText);
        ImGui::DragFloat("UTC offset", &m_timeOfDay.utcOffsetHours, 0.25f, -12.0f, 14.0f, "%+.2f h");
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("The clock's offset from UTC, summer time included (Netherlands: +1 winter, +2 summer).");
        ImGui::EndDisabled();
        if (ImGui::Button(m_timeOfDayPlaying ? "Pause" : "Play"))
        {
            m_timeOfDayPlaying = !m_timeOfDayPlaying;
            if (m_timeOfDayPlaying)
            {
                m_timeOfDayFollowPcClock = false; // Play runs its own clock from the time shown
            }
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120.0f);
        ImGui::DragFloat("Speed", &m_timeOfDaySpeed, 10.0f, 1.0f, 86400.0f, "%.0f x");
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Simulated seconds per real second: 600 = 10 minutes per second, 3600 = 1 hour per second.");
        ImGui::DragFloat("North", &m_northDegrees, 0.5f, -180.0f, 180.0f, "%.1f deg");
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Turns the compass around the up axis: 0 = north is +z (east +x), 90 = north is +x.");
        // The function's own answer, before "North": elevation above the horizon, azimuth clockwise from north.
        const XMFLOAT3 local = SunDirectionFromTimeOfDay(m_timeOfDay);
        const float elevation = XMConvertToDegrees(asinf(std::clamp(local.y, -1.0f, 1.0f)));
        float azimuth = XMConvertToDegrees(atan2f(local.x, local.z));
        if (azimuth < 0.0f)
        {
            azimuth += 360.0f;
        }
        ImGui::Text("Declination %.2f deg, hour angle %.2f deg", SunDeclinationDegrees(m_timeOfDay.dayOfYear),
            SolarHourAngleDegrees(m_timeOfDay));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Declination: the sun's height above the sky's equator (date). Hour angle: 0 at solar noon, 15 deg per hour.");
        ImGui::Text("Sun: elevation %.1f deg, azimuth %.1f deg%s", elevation, azimuth, elevation < 0.0f ? " (night)" : "");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Azimuth from north, clockwise: 90 = east, 180 = south, 270 = west.");
        ImGui::EndDisabled();
        ImGui::Unindent();
    }

    // M3 5d-3: the path tracer's point lights (the raster doesn't use these). Any change restarts the accumulation
    // (PathTracerSceneChanged).
    if (ImGui::CollapsingHeader("  Point Lights (path tracer only)", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Indent();
        if (ImGui::Button("Add point light"))
        {
            m_ptPointLights.push_back({});
        }
        for (size_t i = 0; i < m_ptPointLights.size(); ++i)
        {
            PtPointLightSettings& light = m_ptPointLights[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::Checkbox("##on", &light.enabled);
            ImGui::SameLine();
            ImGui::Text("Point light %zu", i);
            ImGui::SameLine();
            const bool remove = ImGui::SmallButton("Remove");
            ImGui::DragFloat3("Position", &light.position.x, 0.01f);
            ImGui::ColorEdit3("Colour", &light.color.x);
            ImGui::DragFloat("Intensity", &light.intensity, 0.01f, 0.0f, 1000.0f);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("I in W/sr per unit of colour: a surface at distance d facing the light gets E = I / d^2.");
            ImGui::PopID();
            if (remove)
            {
                m_ptPointLights.erase(m_ptPointLights.begin() + static_cast<std::ptrdiff_t>(i));
                break; // the list changed under the loop; the rest is drawn next frame
            }
        }
        ImGui::Unindent();
    }
}

// ── Path Tracing ─────────────────────────────────────────────────────────
void Ocean::DrawPathTracingPanel()
{
	const RenderCaps& caps = Application::Get().GetRenderCaps();
	bool pathTracingSupported = caps.SupportsPathTracing();
    ImGui::BeginDisabled(!pathTracingSupported);
    // Ticking it also switches the Scene panel to the path tracer, unticking back to raster (one click instead of two).
    if (ImGui::Checkbox("Enable Path Tracing", &m_pathTracingEnabled))
    {
        m_sceneView = m_pathTracingEnabled ? SceneViewPathTracer : SceneViewRaster;
    }
    ImGui::EndDisabled();
    if (!pathTracingSupported)
    {
		ImGui::TextWrapped("Path tracing is not supported on this device. Reason: %s", caps.GetPathTracingUnsupportedReason());
    }
	ImGui::Text("Adapter: %ls", caps.adapterName.c_str());
	ImGui::Text("Raytracing Tier: %d.%d", caps.raytracingTier / 10, caps.raytracingTier % 10);
	ImGui::Text("Shader Model: %d.%d", caps.highestShaderModel >> 4, caps.highestShaderModel & 0xF);

    // M2: what pt_debug.hlsl writes, and whether the Scene panel shows it instead of the raster image.
    // What the Scene panel shows: the raster image, the PT Debug view or the path tracer's running average.
    ImGui::Combo("Scene panel shows", &m_sceneView, g_sceneViews, IM_ARRAYSIZE(g_sceneViews));

    ImGui::SeparatorText("PT Debug");
    ImGui::Combo("View", &m_ptDebugView, g_ptDebugViews, IM_ARRAYSIZE(g_ptDebugViews));

    // M3: samples in the running average, and starting it over by hand.
    ImGui::SeparatorText("Path tracer");
    if (!m_pathTracingEnabled)
    {
        ImGui::TextDisabled("Off: tick \"Enable Path Tracing\" above");
    }
    ImGui::Text("Samples per pixel: %u", m_ptSampleCount);
    if (m_rtInstancesFound > g_maxRtInstances)
    {
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "Instances: %u / %u (%u left out of the TLAS)",
            m_rtInstancesFound, g_maxRtInstances, m_rtInstancesFound - g_maxRtInstances);
    }
    else
    {
        ImGui::Text("Instances: %u / %u", m_rtInstancesFound, g_maxRtInstances);
    }
    ImGui::Text("Emissive lights: %u (%u triangles)", m_ptEmissiveLightCount, m_ptEmissiveTriangleCount);
    ImGui::Text("Env importance map: %u x %u, built %u x", g_envImportanceSize, g_envImportanceSize,
        m_envImportanceBuilds);
    // SKY-3c + 4: the sky from the LUTs (SKY-1 to 3) instead of the HDR file: the raster background + sun disk, and
    // (SKY-4) the environment = the baked panorama: skybox cube, image based lighting, path tracer + importance map.
    ImGui::Checkbox("Physical sky", &m_physicalSky);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off = the HDR file. On = Hillaire's sky for the background, the ocean's reflections and the path tracer.");
    ImGui::Text("Physical sky bakes: %u%s", m_skyPanoramaBakes, m_pendingEnvironmentFence != 0 ? " (building)" : "");
    // SKY-5: the air between the camera and the ocean / models (raster only; the path tracer has none yet).
    ImGui::BeginDisabled(!m_physicalSky);
    ImGui::Checkbox("Aerial perspective", &m_skyAerialPerspectiveEnabled);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Haze + dimming by the air between the camera and every raster surface (needs Physical sky). Raster only.");
    ImGui::SliderFloat("Distance scale", &m_skyAerialDistanceScale, 1.0f, 32.0f, "%.1f x");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("1 = real air (EV's ocean ends at ~1 km, so barely visible). 20 = the scene is read as 20 times bigger: distant water hazes blue.");
    ImGui::EndDisabled();
    // FOG-1a: local fog in front of the camera (raster only), the VolumetricFog's own lines.
    m_volumetricFog->DrawPanel();
    // M3 5d: the sun disk. Direction + color come from the Directional Light panel. Turn it off for a sky HDR that
    // already contains a sun (sky4k has none), or that sun is counted twice.
    ImGui::Checkbox("Sun disk", &m_ptSunEnabled);
    ImGui::DragFloat("Sun radius (deg)", &m_ptSunRadiusDegrees, 0.01f, 0.05f, 20.0f, "%.4f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Angular RADIUS. Real sun: 0.2666. A big disk (5-10) makes BSDF-only converge fast for A/B tests.");
    ImGui::DragFloat("Sun irradiance", &m_ptSunIrradiance, 0.1f, 0.0f, 1000.0f);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("E facing the sun, x the light's colour. Radiance on the disk = E / solid angle.");
    if (ImGui::Button("Reset accumulation"))
    {
        m_ptResetRequested = true;
    }

    // M1 task 3: what the BLAS cache holds (stays useful when the visitor fills it in task 4).
    const auto stats = m_blasCache.GetStats();
    ImGui::SeparatorText("BLAS cache");
    ImGui::Text("Entries %zu | retired %zu", stats.entries, stats.retired);
    ImGui::Text("Builds %llu | hits %llu | freed %llu", stats.builds, stats.hits, stats.freed);
    ImGui::Text("BLAS memory %.2f MB", stats.bytes / (1024.0 * 1024.0));

    ImGui::SeparatorText("Instances");
    ImGui::Text("Instances this frame: %zu", m_rtInstances.size());
    ImGui::SeparatorText("TLAS");
    if (m_tlas.result)
    {
        const auto address = m_tlas.result->GetD3D12Resource()->GetGPUVirtualAddress();
        ImGui::Text("%u instances | result %llu B | VA %% 256 = %llu", m_tlas.numInstances,
            m_tlas.result->GetD3D12ResourceDesc().Width, address % 256);
    }
    else
    {
        ImGui::Text("none this frame");
    }
}

void Ocean::UnloadContent()
{
    m_cubeMesh.reset();
    m_scene.reset();
    m_chessboard.reset();
    m_boat.reset();
    m_oceanPlane.reset();
    m_skybox.reset();

    m_defaultTexture.reset();
    m_rootSignature.reset();
    m_pipelineState.reset();
    m_unlitPSO.reset();
    m_displacementPSO.reset();
    m_skyboxPSO.reset();
    m_sdrPSO.reset();
    m_oceanPSO.reset();
    m_fftPSO.reset();
    m_permutePSO.reset();
    m_mipChainPSO.reset();
    m_mipChainCounters.reset();
    if (m_rcToy)
    {
        m_rcToy->Release();
        m_rcToy.reset();
    }
    for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
    {
    	m_oceanCascades[i].H0Texture.reset();
        m_oceanCascades[i].slopeTexture.reset();
        m_oceanCascades[i].displacementTexture.reset();
        m_oceanCascades[i].foamTexture.reset();
    }
    m_foamDetailTexture.reset();
    m_skyboxTexture.reset();
    m_skyboxCubemap.reset();
    m_skyboxCubemapSRV.reset();
    m_pendingEnvironment = {}; // Application::Run flushed every queue before UnloadContent, so the build is done
    m_pendingEnvironmentFence = 0;
    m_physicalSkyMaps[0] = {};
    m_physicalSkyMaps[1] = {};
    m_skyboxSignature.reset();
    m_HDRRootSignature.reset();
    m_SDRRootSignature.reset();
    m_HDRPSO.reset();
	m_SDRPipelineState.reset();

    m_editor.reset();
    m_viewportTexture.reset();

    if (m_volumetricFog)
    {
        m_volumetricFog->Release();
        m_volumetricFog.reset();
    }
    // m_GUI.reset();
    // m_swapChain.reset();

}

float Ocean::InitPhillipsSpectrum(XMFLOAT2 k, XMFLOAT2 windDir, float windSpeed, float A)
{
    // A * exp(-1/(magnitudeK * L)^2)/k^4 * dot(k,w)^2 * exp(-k^2 * L^2)
    
    const float l = 128 * 0.00001; // Patch size hardcoded because i dont want to remove this function yet.

    float g = 9.81f;
    float magnitudeK = sqrtf(k.x * k.x + k.y * k.y);
    if (magnitudeK < 0.0001f) return 0.0f;
    float V2 = windSpeed * windSpeed;
    float L = V2 / g;   
    float L2 = L * L;
    float k2 = magnitudeK * magnitudeK;
    float k4 = k2 * k2;

    float kDotW = k.x * windDir.x + k.y * windDir.y;
    float kDotW2 = kDotW * kDotW;

    return 0.02f * (exp(-1.0f / (k2 * L2)) / k4) * kDotW2 * exp(-k2 * l*l);

}

float DispersionRelation(float kMag)
{
    return sqrt(9.81f * kMag * tanh(std::min(kMag * OCEAN_DEPTH, 20.0f)));
}

float DispersionDerivative(float kMag)
{
    float th = tanh(std::min(kMag * OCEAN_DEPTH, 20.0f));
    float ch = cosh(kMag * 20.0f);
    return 9.81f * (OCEAN_DEPTH * kMag / ch / ch + th) / DispersionRelation(kMag) / 2.0f;
}

float NormalizationFactor(float s)
{
    float s2 = s * s;
    float s3 = s2 * s;
    float s4 = s3 * s;
    if (s < 5) return -0.000564f * s4 + 0.00776f * s3 - 0.044f * s2 + 0.192f * s + 0.163f;
    else return -4.80e-08f * s4 + 1.07e-05f * s3 - 9.53e-04f * s2 + 5.90e-02f * s + 3.93e-01f;
}

float Cosine2s(float theta, float s)
{
    return NormalizationFactor(s) * pow(abs(cos(0.5f * theta)), 2.0f * s);
}

float SpreadPower(float omega, float peakOmega)
{
    if (omega > peakOmega)
        return 9.77f * pow(abs(omega / peakOmega), -2.5f);
    else
        return 6.97f * pow(abs(omega / peakOmega), 5.0f);
}

float Ocean::DirectionSpectrum(float theta, float omega)
{
    float s = SpreadPower(omega, m_jonswapParams.peakOmega) + 16 * tanh(std::min(omega / m_jonswapParams.peakOmega, 20.0f)) * m_jonswapParams.swell * m_jonswapParams.swell;

    return std::lerp(2.0f / 3.1415f * cos(theta - m_jonswapParams.angle) * cos(theta - m_jonswapParams.angle),
                     Cosine2s(theta - m_jonswapParams.angle, s), m_jonswapParams.spreadBlend);
}

float Ocean::ShortWavesFade(float kLength)
{
    return exp(-m_jonswapParams.shortWavesFade * m_jonswapParams.shortWavesFade * kLength * kLength);
}


void Ocean::GenerateH0(std::shared_ptr<CommandList> commandList, const UINT cascade) {

    float patchSize = m_oceanPatchSizes[cascade];
    float deltaK = 2.0f * PI / patchSize;
    float highestK = (OCEAN_SUBRES / 2.0f) * deltaK; // nyquist limit

    // moved to heap to avoid stack overflow
    std::vector<std::complex<float>> H0(OCEAN_SUBRES * OCEAN_SUBRES, { 0,0 });
    std::vector<std::complex<float>> H0Conj(OCEAN_SUBRES * OCEAN_SUBRES, { 0,0 });

    // Boundary between cascades i and i+1 at 6 wavelengths per patch of i+1: every wave is >= ~6 texels long in its
    // cascade (gasgiant's FFT-Ocean split). At the Nyquist limit the shortest waves were 2 texels long and their
    // derivatives (normals, Jacobian, foam) aliased.
    const float boundaryFactor = 6.0f;
    auto boundaryK = [&](UINT i) { return boundaryFactor * 2.0f * PI / m_oceanPatchSizes[i + 1]; };
    const float lowCutoff = cascade == 0 ? 0.001f : boundaryK(cascade - 1);
    const float highCutoff = cascade + 1 < m_oceanCascadesNumber ? boundaryK(cascade) : highestK;
    for (int m = 0; m < OCEAN_SUBRES; m++) {
        for (int n = 0; n < OCEAN_SUBRES; n++) {
            // Get wave vector for this frequency
            float kx = (n - OCEAN_SUBRES / 2.0f) * deltaK;
            float ky = (m - OCEAN_SUBRES / 2.0f) * deltaK;
            float k(sqrtf(kx * kx + ky * ky));

            if (k >= lowCutoff && k <= highCutoff)
            {
	            
            float kAngle = atan2(ky, kx);
            float omega = DispersionRelation(k);
            float dOmegadk = DispersionDerivative(k);

            float spectrum = JONSWAP(omega) * DirectionSpectrum(kAngle, omega) * ShortWavesFade(k);
            
            // Generate two independent gaussian random numbers
            float xiR = GaussianRandom();
            float xiI = GaussianRandom();
            //
            // XMFLOAT2 windDir(0.7f, 0.7f); // diagonal wind
            // float windSpeed = 30.0f;

            // float Ph = InitPhillipsSpectrum(k, windDir,windSpeed);

            // Equation 42: h0(k) = (1/√2) * (gausRandom + i*gausRandomI) * sqrt(Ph(k))
            // H0[m][n] = (1.0f / sqrtf(2.0f)) * std::complex<float>(xiR, xiI) * sqrtf(Ph);
            float amplitude = sqrtf(2.0f * spectrum * fabsf(dOmegadk) / k * deltaK * deltaK);
            H0[m * OCEAN_SUBRES + n] = std::complex<float>(xiR * amplitude, xiI * amplitude);
            }
        }
    }

    // Needs its own loop since the conjugate needs all data of H0 to be valid
    for (int m = 0; m < OCEAN_SUBRES; m++) {
        for (int n = 0; n < OCEAN_SUBRES; n++) {
            int m_minus = (OCEAN_SUBRES - m) % OCEAN_SUBRES;
            int n_minus = (OCEAN_SUBRES - n) % OCEAN_SUBRES;
            H0Conj[m * OCEAN_SUBRES + n] = std::conj(H0[m_minus * OCEAN_SUBRES + n_minus]);
        }
    }
	
    // TODO: the tex formats can probably be 16bit rather than 32
    // Input texture SRV
    DXGI_FORMAT H0Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    auto H0Desc = CD3DX12_RESOURCE_DESC::Tex2D(H0Format, OCEAN_SUBRES, OCEAN_SUBRES);
    
    // output phase texture UAV
    DXGI_FORMAT phaseFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    auto phaseDesc = CD3DX12_RESOURCE_DESC::Tex2D(phaseFormat, OCEAN_SUBRES, OCEAN_SUBRES);
    phaseDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    // r = foam, g = lambda * Dxz. Needs typed UAV loads of R32G32_FLOAT (TypedUAVLoadAdditionalFormats).
    DXGI_FORMAT foamFormat = DXGI_FORMAT_R32G32_FLOAT;
    auto foamDesc = CD3DX12_RESOURCE_DESC::Tex2D(foamFormat, OCEAN_SUBRES, OCEAN_SUBRES);
    foamDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;


	// Copy H0 texture data
    m_oceanCascades[cascade].H0Texture = Application::Get().CreateTexture(H0Desc);
    m_oceanCascades[cascade].H0Texture->SetName(L"H0 Texture" + std::to_wstring(cascade));

    std::vector<uint16_t> combinedData(OCEAN_SUBRES * OCEAN_SUBRES * 4);

    for (int m = 0; m < OCEAN_SUBRES; m++) {
        for (int n = 0; n < OCEAN_SUBRES; n++) {
            int index = (m * OCEAN_SUBRES + n) * 4;
            combinedData[index + 0] = FloatToHalf(H0[m * OCEAN_SUBRES + n].real());       // R: H0 real
            combinedData[index + 1] = FloatToHalf(H0[m * OCEAN_SUBRES + n].imag());       // G: H0 imaginary
            combinedData[index + 2] = FloatToHalf(H0Conj[m * OCEAN_SUBRES + n].real());   // B: H0_conj real
            combinedData[index + 3] = FloatToHalf(H0Conj[m * OCEAN_SUBRES + n].imag());   // A: H0_conj imaginary
        }
    }

    D3D12_SUBRESOURCE_DATA subData = {};
    subData.pData = combinedData.data();
    subData.RowPitch = OCEAN_SUBRES * 4 * sizeof(uint16_t); // 4 channels * 2 bytes
    subData.SlicePitch = subData.RowPitch * OCEAN_SUBRES;


    // TODO clean this up... separate the jobs properly
    // TODO also use one application get rather than keep calling it

    // Create slope output texture
    m_oceanCascades[cascade].slopeTexture = Application::Get().CreateTexture(phaseDesc);
    m_oceanCascades[cascade].slopeTexture->SetName(L"Slope Output Texture" + std::to_wstring(cascade));

    // Create phase output texture
    m_oceanCascades[cascade].displacementTexture = Application::Get().CreateTexture(phaseDesc);
    m_oceanCascades[cascade].displacementTexture->SetName(L"Displacement Output Texture" + std::to_wstring(cascade));

    // foam texture
    m_oceanCascades[cascade].foamTexture = Application::Get().CreateTexture(foamDesc);
    m_oceanCascades[cascade].foamTexture->SetName(L"Jacobian foam Texture" + std::to_wstring(cascade));



    commandList->CopyTextureSubresource(m_oceanCascades[cascade].H0Texture, 0, 1, &subData);
}

float Ocean::GaussianRandom() {
    static std::random_device rd;
    static std::mt19937 gen(rd());
    static std::normal_distribution<float> dist(0.0f, 1.0f); // mean=0, std=1

    return dist(gen);
}

float TMACorrection(float omega)
{
    // Acerola uses 20 for depth
    float omegaH = omega * sqrt(OCEAN_DEPTH / 9.81f);
    if (omegaH <= 1.0f)
        return 0.5f * omegaH * omegaH;
    if (omegaH < 2.0f)
        return 1.0f - 0.5f * (2.0f - omegaH) * (2.0f - omegaH);

    return 1.0f;
}

float Ocean::JONSWAP(float omega)
{
    float sigma = (omega <= m_jonswapParams.peakOmega) ? 0.07f : 0.09f;
    float r = exp(-(omega - m_jonswapParams.peakOmega) * (omega - m_jonswapParams.peakOmega) / 2.0f / sigma / sigma / m_jonswapParams.peakOmega / m_jonswapParams.peakOmega);
    float g = 9.81f;

    float oneOverOmega = 1.0f / (omega + 1e-6f);
    float peakOmegaOverOmega = m_jonswapParams.peakOmega / omega;

    return m_jonswapParams.scale * TMACorrection(omega) * m_jonswapParams.alpha * g * g * oneOverOmega * oneOverOmega * oneOverOmega * oneOverOmega * oneOverOmega 
			* exp(-1.25f * peakOmegaOverOmega * peakOmegaOverOmega * peakOmegaOverOmega * peakOmegaOverOmega) * pow(abs(m_jonswapParams.gamma), r);
}
float Ocean::JonswapAlpha(float fetch, float windSpeed)
{
    return 0.076f * pow(9.81f * fetch / windSpeed / windSpeed, - 0.22f);
}

float Ocean::JonswapPeakFequency(float fetch, float windSpeed)
{
    return 22.0f * pow(windSpeed * fetch / 9.81f / 9.81f, -0.33f);
}

void Ocean::UpdateSpectrumParameters()
{
    // Parameter vvalues taken from: https://github.com/gasgiant/FFT-Ocean/tree/main
    m_jonswapParams.scale = 1.0f; // Used to scale the Spectrum [1.0f, 5.0f] --> Value Range
    m_jonswapParams.spreadBlend = 1.0f; // Used to blend between agitated water motion, and windDirection [0.0f, 1.0f]
    m_jonswapParams.swell = 0.198f; // Influences wave choppines, the bigger the swell, the longer the wave length [0.0f, 1.0f]
    m_jonswapParams.gamma = 3.3f; // Defines the Spectrum Peak [0.0f, 7.0f]
    m_jonswapParams.shortWavesFade = 0.01f; // [0.0f, 1.0f]
    
    m_jonswapParams.windDirection = 0.0f; // [0.0f, 360.0f]
    m_jonswapParams.fetch = 100000.0f; // Distance over which Wind impacts Wave Formation [0.0f, 10000.0f]
    m_jonswapParams.windSpeed = 0.5f; // [0.0f, 100.0f]

    m_jonswapParams.angle = m_jonswapParams.windDirection / 180.0f * PI;
    m_jonswapParams.alpha = JonswapAlpha(m_jonswapParams.fetch, m_jonswapParams.windSpeed);
    m_jonswapParams.peakOmega = JonswapPeakFequency(m_jonswapParams.fetch, m_jonswapParams.windSpeed);
}

void Ocean::OnKeyPress(KeyEventArgs& e)
{
    super::OnKeyPress(e);

    // Only react to keys when the scene viewport has focus (not while typing in a panel).
    if (m_editor && !m_editor->IsViewportKeyboardActive())
    {
        return;
    }

    switch (e.key)
    {
    case KeyCode::Escape:
        // While playing, Esc goes back to the editor (or quits a game started with --play); the editor handles it.
        if (!m_editor || !m_editor->IsPlaying())
        {
            Application::Get().Stop();
        }
        break;
    case KeyCode::Enter:
        if (e.alt)
        {
    case KeyCode::F11:
        m_toggleFullscreen = true;
        break;
        }
    case KeyCode::V:
        m_pWindow->ToggleVSync();
        break;
    case KeyCode::R:
        // Reset camera transform
        m_camera.SetTranslation(m_pAlignedCameraData->m_initialPosition);
        m_camera.SetRotation(m_pAlignedCameraData->m_initialRotation);
        m_pitch = 0.0f;
        m_yaw = 0.0f;
        break;
    case KeyCode::Up:
    case KeyCode::W:
        // m_camera // TODO: switch to camera class movement.
        m_forward = 1.0f;
        break;
    case KeyCode::Left:
    case KeyCode::A:
        m_left = 1.0f;
        break;
    case KeyCode::Down:
    case KeyCode::S:
        m_backward = 1.0f;
        break;
    case KeyCode::Right:
    case KeyCode::D:
        m_right = 1.0f;
        break;
    case KeyCode::Q:
        m_down = 1.0f;
        break;
    case KeyCode::E:
        m_up = 1.0f;
        break;
    case KeyCode::Space:
        // m_animateLights = !m_AnimateLights;
        break;
    case KeyCode::ShiftKey:
        m_shift = true;
        break;
    }
}

void Ocean::OnKeyRelease(KeyEventArgs& e)
{
    super::OnKeyRelease(e);

    switch (e.key)
    {
    case KeyCode::Up:
    case KeyCode::W:
        m_forward = 0.0f;
        break;
    case KeyCode::Left:
    case KeyCode::A:
        m_left = 0.0f;
        break;
    case KeyCode::Down:
    case KeyCode::S:
        m_backward = 0.0f;
        break;
    case KeyCode::Right:
    case KeyCode::D:
        m_right = 0.0f;
        break;
    case KeyCode::Q:
        m_down = 0.0f;
        break;
    case KeyCode::E:
        m_up = 0.0f;
        break;
    case KeyCode::ShiftKey:
        m_shift = false;
        break;
    }
}

void Ocean::OnMouseMove(MouseMotionEventArgs& e)
{
    Game::OnMouseMove(e);

    const float mouseSpeed = 0.1f;

    if (m_editor && m_editor->IsViewportMouseActive())
    {
        if (e.rightButton)
        {
            m_pitch += e.deltaY * mouseSpeed;

            m_pitch = std::clamp(m_pitch, -90.0f, 90.0f);

            m_yaw += e.deltaX * mouseSpeed;
        }
    }
}

void Ocean::OnMouseWheel(MouseWheelEventArgs& e)
{
    if (m_editor && m_editor->IsViewportMouseActive() && e.controlButton)
    {
        // Ctrl + scroll: camera speed, ×1.25 per notch (multiplying keeps each step the same feel at any speed).
        m_cameraSpeed = std::clamp(m_cameraSpeed * std::pow(1.25f, e.wheelDelta), 0.1f, 1000.0f);
        m_cameraSpeedChangedTime = ImGui::GetTime();
    }
    else if (m_editor && m_editor->IsViewportMouseActive())
    {
        auto fov = m_camera.GetFov();

        fov -= e.wheelDelta;
        fov = std::clamp(fov, 12.0f, 90.0f);

        m_camera.SetFov(fov);

        char buffer[256];
        sprintf_s(buffer, "FoV: %f\n", fov);
        OutputDebugStringA(buffer);
    }
}



