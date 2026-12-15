#pragma once

/**
 *  @file path_tracer.h
 *
 *  @brief The path tracer (M2 + M3): the "PT Debug" view (pt_debug.hlsl) and the path tracer (path_tracer.hlsl), one
 *  root signature for both, the per-instance tables (vertices, indices, InstanceData, material textures), the emissive
 *  light list, the point lights (path tracer only) and the running average (PT Accumulation) with its reset snapshot.
 *  Moved out of the ocean app in refactor step 7 (docs/tasks/ocean-scene-refactor.md), names and bodies as they were.
 *
 *  The app owns one PathTracer: Initialize() once, Resize() with the Scene panel, then every frame AddPasses() after
 *  the raster passes (it reads the raster depth). Its inputs come in a PathTracerInputs per frame; it keeps no pointer
 *  to the camera, the sun or the other systems between frames.
 */

#include <cstdint>
#include <memory>
#include <vector>

#include <d3d12.h>
#include <DirectXMath.h>

#include "DX12/render_graph.h"
#include "systems/environment.h"
#include "systems/physical_sky.h"
#include "systems/sun.h"

namespace EV
{
	class Camera;
	class CommandList;
	class ComputePSO;
	class RaytracingScene;
	class ShaderResourceView;
	class Texture;

	// Per instance (index = InstanceID), for fetching a hit's vertices: a fixed-size SRV table until the bindless heap
	// (M8a). Must match MaxRtInstances in pt_common.hlsli. 256 (was 128, 2026-12-11): the atrium showcase is 213
	// meshes. Every slot is copied every frame, so its cost follows this number, not the scene.
	inline constexpr uint32_t g_maxRtInstances = 256;

	// What the path tracer reads this frame (the app fills it; refactor step 9's FrameContext can take over the camera,
	// sun, depth and viewport part). Copied into the passes' lambdas, which run in rg.Execute later this frame.
	struct PathTracerInputs
	{
		const RaytracingScene& scene;       // instance list + table + TLAS (Gather ran this frame)
		RGBuffer               tlas;        // RaytracingScene::AddBuildPasses; invalid = no TLAS, no passes
		const Environment&     environment; // the skybox cube view (t3) + importance map (t5) the passes bind
		EnvironmentFrame       env;         // their graph handles
		const PhysicalSky&     physicalSky; // the transmittance LUT (t7), IsEnabled for the sun's CameraAltitude
		SkyFrame               sky;
		RGTexture              depth;       // the raster depth (t1), written by the raster passes before
		const Camera&          camera;      // the same camera as the raster passes, so the images line up
		SunState               sun;
		uint32_t               viewportWidth = 1;
		uint32_t               viewportHeight = 1;
	};

	// The path tracer's outputs this frame (invalid when not added: no TLAS, or "Enable Path Tracing" off).
	struct PathTracerFrame
	{
		RGTexture ptDebug;        // "PT Debug": one camera ray per pixel, the view chosen in the panel
		RGTexture ptAccumulation; // "PT Accumulation": the running average (an HDR image)
	};

	class PathTracer
	{
	public:
		// The shared root signature, both PSOs, the null views, the accumulation (width × height, Resize follows).
		void Initialize(uint32_t width, uint32_t height);
		void Release();
		// The Scene panel's size: the accumulation follows it and starts over.
		void Resize(uint32_t width, uint32_t height);

		// "PT Debug" (always when there is a TLAS) and "Path Tracer" (while enabled), after the raster passes.
		PathTracerFrame AddPasses(RenderGraph& rg, const PathTracerInputs& inputs);

		// Path Tracing panel, top: the device lines + "Enable Path Tracing". True when it was ticked or unticked (the
		// app switches its Scene panel view then).
		bool DrawEnablePanel();
		// Path Tracing panel: the "PT Debug" view + the "Path tracer" counts.
		void DrawPanel(const RaytracingScene& scene);
		// Path Tracing panel: "Reset accumulation".
		void DrawResetButton();
		// Light Parameters panel: "Point Lights (path tracer only)".
		void DrawPointLightsPanel();

		// "Enable Path Tracing" ticked (false when RenderCaps::SupportsPathTracing() is false).
		bool IsEnabled() const { return m_pathTracingEnabled; }

	private:
		// ── Settings (Path Tracing + Light Parameters panels) ──
		// Must stay false when RenderCaps::SupportsPathTracing() is false.
		bool m_pathTracingEnabled = false;
		int  m_ptDebugView = 1;                        // pt_debug.hlsl ViewMode (Path Tracing panel)

		// M3 5d-3: the path tracer's point lights (Light Parameters panel; the raster's point lights are separate). Delta
		// lights: zero size, so only NEE finds them; a bounce ray or the camera never hits one.
		struct PtPointLightSettings
		{
			bool              enabled = true;
			DirectX::XMFLOAT3 position = { -0.15f, 5.0f, -12.9f }; // the middle of cornellBox.evscene's box
			DirectX::XMFLOAT3 color = { 1.0f, 1.0f, 1.0f };
			float             intensity = 1.0f; // I in W/sr per unit of color (≈ the ceiling lamp's power at 0.76)
		};
		std::vector<PtPointLightSettings> m_ptPointLights;
		// StructuredBuffer<PointLight> in pt_common.hlsli, one per ENABLED light (32 bytes).
		struct PtPointLight
		{
			DirectX::XMFLOAT3 position;  // world space
			float             padding0;
			DirectX::XMFLOAT3 intensity; // I = color × intensity (W/sr): irradiance at distance d facing it = I / d²
			float             padding1;
		};
		std::vector<PtPointLight> GetPtPointLights() const;

		// ── Pipelines ──
		std::shared_ptr<ComputePSO>   m_ptDebugPSO;    // M2: engine pt_debug.hlsl, compiled at runtime (no .cso)
		// M3 path tracer (path_tracer.hlsl): same root signature as PT Debug, its own output.
		std::shared_ptr<ComputePSO>   m_pathTracerPSO;
		std::shared_ptr<ShaderResourceView> m_ptNullBufferSrv; // fills unused instance slots in PT Debug's SRV tables
		std::shared_ptr<ShaderResourceView> m_ptNullTextureSrv; // S0 1b: fills MaterialTextures slots without a texture

		// ── Accumulation ──
		std::shared_ptr<Texture>  m_ptAccumulation;   // RGBA32F running average, Scene panel size, lives across frames
		uint32_t m_ptSampleCount = 0;                     // samples in m_ptAccumulation; 0 = start over
		uint32_t m_ptFrameIndex = 0;                      // +1 every frame (random seeds)
		uint32_t m_ptEmissiveLightCount = 0;              // M3 4a: instances in the emissive light list (panel)
		uint32_t m_ptEmissiveTriangleCount = 0;           // M3 4a: their triangles together (panel)
		bool     m_ptResetRequested = true;               // set by resize / the Reset button; read once per frame

		// M3 5d: the 8 floats of the shader's Sun* constants (direction, cos θ_max, radiance from the SunState,
		// SKY-4b camera altitude).
		void GetPtSunConstants(const PathTracerInputs& inputs, float sun[8]) const;

		// Everything the path tracer's image depends on, as of the last frame (M3 step 2b). A difference = start over.
		// S0 1a: the material values the path tracer reads, per instance, so an edit in the Material panel resets the
		// accumulation. Every byte is a named field (no hidden padding), so memcmp is safe; step 6 adds its fields here.
		struct PtMaterialKey
		{
			DirectX::XMFLOAT4 baseColor = {};
			DirectX::XMFLOAT4 emissive = {};
			float emissiveStrength = 0.0f;
			uint32_t doubleSided = 0;
			uint32_t hasEmissiveTexture = 0;
			float metallic = 0.0f;  // M3 6a
			float roughness = 0.0f; // M3 6a
			uint32_t hasDiffuseTexture = 0;           // M3 6c
			uint32_t hasMetallicRoughnessTexture = 0; // M3 6c
			uint32_t hasNormalTexture = 0;            // M3 6c
			float transmission = 0.0f;                // M3 6d
			float indexOfRefraction = 0.0f;           // M3 6d
			DirectX::XMFLOAT3 attenuationColor = {};  // M3 6e
			float attenuationDistance = 0.0f;         // M3 6e
		};
		static_assert(sizeof(PtMaterialKey) == 88, "PtMaterialKey must have no hidden padding (memcmp)");

		struct PtSceneSnapshot
		{
			DirectX::XMMATRIX view = DirectX::XMMatrixIdentity();
			DirectX::XMMATRIX projection = DirectX::XMMatrixIdentity();
			std::vector<D3D12_RAYTRACING_INSTANCE_DESC> instances; // transforms + BLAS addresses of every instance
			const void* environment = nullptr;                    // the skybox SRV object (SetEnvironment replaces it)
			uint64_t shaderReloadCount = 0;                       // ShaderLibrary: +1 per recompile (path_tracer, pt_common)
			float sun[8] = {};                                    // M3 5d: GetPtSunConstants
			std::vector<PtPointLight> pointLights;                // M3 5d-3: GetPtPointLights
			std::vector<PtMaterialKey> materials;                 // S0 1a: per instance table entry
		};
		PtSceneSnapshot m_ptLastSnapshot;

		// True when something the path tracer sees changed since the last call (and remembers the new state).
		bool PathTracerSceneChanged(const PathTracerInputs& inputs);

		// Binds everything "PT Debug" and "Path Tracer" share (one root signature); output = the pass's u0.
		void BindPathTracingResources(CommandList& commandList, const PathTracerInputs& inputs,
			const std::shared_ptr<Texture>& output, const std::shared_ptr<Texture>& depth, uint32_t sampleCount);
	};
}
