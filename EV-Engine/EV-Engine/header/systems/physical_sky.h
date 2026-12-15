#pragma once

/**
 *  @file physical_sky.h
 *
 *  @brief The physical sky (SKY milestone, Hillaire 2020): the transmittance, multiple scattering and sky view lookup
 *  tables, the raster sky (background + sun disk), the aerial perspective (haze between the camera and every raster
 *  surface), and the panorama bake that hands the sky to the Environment as its skybox cube + image based lighting.
 *  Moved out of the ocean app in refactor step 6 (docs/tasks/ocean-scene-refactor.md), names and bodies as they were.
 *
 *  The app owns one PhysicalSky: Initialize() once, UpdatePhysicalSkyEnvironment(environment) every frame before it
 *  renders, then AddLutPasses() (always: the path tracer reads the transmittance LUT too), AddBackgroundPass() while
 *  it's on (else the Environment's skybox draws the background) and AddAerialApplyPass() after the opaque surfaces.
 *  It reads the camera, the sun and the environment's build state as parameters; it keeps no pointer to them.
 */

#include <cstdint>
#include <memory>

#include "DX12/render_graph.h"
#include "systems/environment.h"

namespace EV
{
	class Camera;
	class ComputePSO;
	class PipelineShaders;
	class PipelineStateObject;
	class RootSignature;
	class Shader;
	class Texture;
	struct SunState;

	// The sky in this frame's render graph. aerialPerspective stays invalid while the physical sky or its aerial
	// perspective is off; the three LUTs are there every frame.
	struct SkyFrame
	{
		RGTexture transmittance;
		RGTexture multiScattering;
		RGTexture skyView;
		RGTexture aerialPerspective;
	};

	class PhysicalSky
	{
	public:
		// The LUT, panorama and aerial perspective pipelines + textures, the raster sky and aerial apply pipelines.
		void Initialize();
		void Release();

		// SKY-4: starts a build from last frame's bake, swaps it in once its fence completes (fix B: no CPU waits);
		// unticking "Physical sky" brings the HDR file back. The builds themselves: Environment.
		void UpdatePhysicalSkyEnvironment(Environment& environment);

		// Transmittance + multiple scattering (when dirty), the sky view LUT (every frame), the panorama bake (when its
		// inputs settled) and the aerial perspective volume (while on).
		SkyFrame AddLutPasses(RenderGraph& rg, const Camera& camera, const SunState& sun, const Environment& environment);
		// SKY-3c: the background from the sky view LUT + the sun disk: clears hdrColor + depth. Only while IsEnabled().
		void AddBackgroundPass(RenderGraph& rg, const SkyFrame& sky, RGTexture hdrColor, RGTexture depth,
			const Camera& camera, const SunState& sun);
		// SKY-5: the haze on top of everything drawn so far (nothing while sky.aerialPerspective is invalid).
		void AddAerialApplyPass(RenderGraph& rg, const SkyFrame& sky, RGTexture hdrColor, RGTexture depth,
			const Camera& camera, uint32_t viewportWidth, uint32_t viewportHeight);

		// Path Tracing panel: "Physical sky", its bake counter, "Aerial perspective", "Distance scale".
		void DrawPanel(const Environment& environment);

		// "Physical sky" ticked: the raster background, the environment and the path tracer's sun use the atmosphere.
		bool IsEnabled() const { return m_physicalSky; }
		// SKY-1: 256 × 64 RGBA32F, x = view zenith cos, y = height (the path tracer's t7, SKY-4b).
		const std::shared_ptr<Texture>& GetTransmittanceLut() const { return m_skyTransmittanceLut; }

	private:
		void CreateSkyRasterPipelineState();
		void CreateSkyAerialApplyPipelineState();

		// ── Settings (Path Tracing panel) ──
		bool  m_physicalSky = true;                  // "Physical sky" (on at startup since SKY-6a: it fits the clock's sun)
		bool  m_skyAerialPerspectiveEnabled = true;  // "Aerial perspective" (only with "Physical sky")
		float m_skyAerialDistanceScale = 23.0f;      // the scene read as this many times bigger: 1 = real air

		// ── Lookup tables ──
		// SKY milestone (Hillaire 2020): the sky's lookup tables. Shaders in EV-Engine/shaders/sky, compiled at runtime.
		std::shared_ptr<ComputePSO>   m_skyTransmittancePSO;    // sky_transmittance.hlsl
		std::shared_ptr<Shader>       m_skyTransmittanceShader; // its reload serial triggers a rebuild
		std::shared_ptr<Texture>      m_skyTransmittanceLut;    // SKY-1: 256 × 64 RGBA32F, x = view zenith cos, y = height
		bool     m_skyTransmittanceDirty = true;                // first frame
		uint64_t m_skyTransmittanceShaderSerial = 0;            // reload serial at the last build
		std::shared_ptr<ComputePSO>   m_skyMultiScatPSO;        // sky_multiscattering.hlsl
		std::shared_ptr<Shader>       m_skyMultiScatShader;
		std::shared_ptr<Texture>      m_skyMultiScatLut;        // SKY-2: 32 × 32 RGBA32F, x = cos sun zenith, y = height
		bool     m_skyMultiScatDirty = true;                    // first frame, or the transmittance LUT was rebuilt
		uint64_t m_skyMultiScatShaderSerial = 0;
		std::shared_ptr<ComputePSO>   m_skyViewPSO;             // sky_view.hlsl (SKY-3), run every frame
		std::shared_ptr<Shader>       m_skyViewShader;
		std::shared_ptr<Texture>      m_skyViewLut;             // SKY-3: 192 × 108 RGBA32F, x = azimuth from the sun, y = view zenith

		// ── Panorama bake ──
		// SKY-4: the physical sky baked into a panorama (sky_panorama.hlsl), then BuildEnvironment like an HDR file.
		std::shared_ptr<ComputePSO>   m_skyPanoramaPSO;
		std::shared_ptr<Shader>       m_skyPanoramaShader;
		std::shared_ptr<Texture>      m_skyPanorama;            // 2048 × 1024 RGBA16F, full mip chain, equirectangular
		struct SkyPanoramaKey { float values[7]; };             // sun direction, sun illuminance, camera height step
		SkyPanoramaKey m_skyPanoramaSeenKey = {};               // last frame's inputs
		SkyPanoramaKey m_skyPanoramaBakedKey = {};              // the inputs of the panorama that was baked last
		uint32_t m_skyPanoramaStableCount = 0;                  // frames the inputs stayed the same
		uint64_t m_skyPanoramaShaderSerial = 0;                 // reload serial at the last bake
		bool     m_skyPanoramaBakePending = false;              // baked this frame, its environment build starts next frame
		uint32_t m_skyPanoramaBakes = 0;                        // panel counter
		// Fix B phase 2: two persistent sets for the physical sky (no allocations per bake); a build rewrites the one that
		// isn't the environment, so frames in flight keep reading the other.
		EnvironmentMaps m_physicalSkyMaps[2];

		// ── Raster sky ──
		// SKY-3c: the raster sky from the sky view LUT (sky_raster_vs.hlsl + sky_raster.hlsl, hot reload), drawn instead of
		// the skybox cube while m_physicalSky is on (SKY-4: the environment cube is the physical sky's then too).
		std::shared_ptr<Shader>              m_skyRasterVS;
		std::shared_ptr<Shader>              m_skyRasterPS;
		std::shared_ptr<PipelineShaders>     m_skyRasterShaders; // creates the pipeline state again after a reload
		std::shared_ptr<RootSignature>       m_skyRasterRootSignature;
		std::shared_ptr<PipelineStateObject> m_skyRasterPSO;

		// ── Aerial perspective ──
		// SKY-5: aerial perspective. A 32³ froxel volume in front of the camera (sky_aerial_perspective.hlsl, every frame),
		// put on top of the raster image by a full-screen pass (sky_raster_vs.hlsl + sky_aerial_apply.hlsl, hot reload).
		std::shared_ptr<ComputePSO>          m_skyAerialPerspectivePSO;
		std::shared_ptr<Shader>              m_skyAerialPerspectiveShader;
		std::shared_ptr<Texture>             m_skyAerialPerspective;     // 32 × 32 × 32 RGBA16F: rgb = haze, a = 1 − mean T
		std::shared_ptr<Shader>              m_skyAerialApplyPS;
		std::shared_ptr<PipelineShaders>     m_skyAerialApplyShaders;    // creates the pipeline state again after a reload
		std::shared_ptr<RootSignature>       m_skyAerialApplyRootSignature;
		std::shared_ptr<PipelineStateObject> m_skyAerialApplyPSO;
	};
}
