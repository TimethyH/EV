#pragma once

/**
 *  @file environment.h
 *
 *  @brief The environment: an HDR panorama turned into the skybox cubemap + image based lighting (diffuse + specular
 *  irradiance, BRDF LUT) and the path tracer's importance map, plus the Skybox pass that draws the cube. Builds run on
 *  the compute queue (fix B): an HDR file waits for its build, a baked sky (the physical sky's panorama) is swapped in
 *  once its fence completes. Moved out of the ocean app in refactor step 5 (docs/tasks/ocean-scene-refactor.md),
 *  names and bodies as they were.
 *
 *  The app owns one Environment: Initialize() while it records its start-up copy list, SetChangedCallback() (the new
 *  IBL views for its raster PSOs), CreateBRDFLUT() + SetEnvironment(panorama) once that list finished, then every
 *  frame UpdateImageBasedLighting(), Update(camera), AddPasses() and (when no other sky draws the background)
 *  AddSkyboxPass(). The environment never knows which PSOs light with it: the callback tells the app.
 */

#include <cstdint>
#include <functional>
#include <memory>

#include "DX12/render_graph.h"

namespace EV
{
	class Camera;
	class CommandList;
	class ComputePSO;
	class ConvolutionCompute;
	class Scene;
	class Shader;
	class ShaderResourceView;
	class SkyboxPSO;
	class Texture;

	// What one environment build makes from a panorama: the skybox cube + the image based lighting maps.
	struct EnvironmentMaps
	{
		std::shared_ptr<Texture> panorama;
		std::shared_ptr<Texture> cubemap;
		std::shared_ptr<Texture> diffuseIrradiance;
		std::shared_ptr<Texture> specularIrradiance;
		std::shared_ptr<ShaderResourceView> cubemapSRV;
		std::shared_ptr<ShaderResourceView> diffuseSRV;
		std::shared_ptr<ShaderResourceView> specularSRV;
	};

	// The environment in this frame's render graph (imported, so the graph shows who reads them).
	struct EnvironmentFrame
	{
		RGTexture cubemap;
		RGTexture diffuseIrradiance;
		RGTexture specularIrradiance;
		RGTexture brdfLut;
		RGTexture importance;
	};

	class Environment
	{
	public:
		// The new image based lighting views, after every environment change.
		using ChangedCallback = std::function<void(const std::shared_ptr<ShaderResourceView>& diffuse,
			const std::shared_ptr<ShaderResourceView>& specular, const std::shared_ptr<ShaderResourceView>& brdfLut)>;

		// The skybox cube (recorded on copyCommandList, which the app executes), the IBL + importance pipelines and the
		// importance map's texture.
		void Initialize(CommandList& copyCommandList);
		void SetChangedCallback(ChangedCallback callback) { m_changedCallback = std::move(callback); }
		void Release();

		// Compute the BRDF lookup table of the image based lighting.
		void CreateBRDFLUT();
		// The image based lighting is computed once per environment. Compute it again when one of its shaders was hot reloaded.
		void UpdateImageBasedLighting();
		// An HDR panorama (start-up, or dropped into the editor) becomes the environment, unless the physical sky is it.
		void SetEnvironment(const std::shared_ptr<Texture>& panorama);
		// Build the skybox cubemap, image based lighting and (next frame) the importance map from a panorama, waiting for
		// the GPU (HDR files, unticking "Physical sky", IBL shader reload). generateMips: fill its mip chain first.
		void BuildEnvironment(const std::shared_ptr<Texture>& panorama, bool generateMips);
		// Fix B: record + submit a build on the compute queue without waiting; returns its compute fence value.
		// maps: empty = new textures (HDR files), filled = rewrite them (phase 2: the physical sky's persistent sets).
		uint64_t StartEnvironmentBuild(const std::shared_ptr<Texture>& panorama, bool generateMips, EnvironmentMaps& maps);
		// Make finished maps the environment (skybox, IBL PSOs, importance map rebuilt by the next "Env Importance" pass).
		void ApplyEnvironment(const EnvironmentMaps& maps);

		// ── The physical sky's builds (fix B) ──
		// Start a build of panorama into maps after the direct queue's work so far (the bake that wrote it); it becomes
		// the environment once UpdatePendingBuild sees it finished.
		void StartPendingBuild(const std::shared_ptr<Texture>& panorama, bool generateMips, EnvironmentMaps& maps);
		// A finished pending build: swapped in when keep, else dropped. True when it was swapped in.
		bool UpdatePendingBuild(bool keep);
		// "Physical sky" was unticked: the last HDR file is the environment again.
		void RestoreHdrEnvironment();
		bool IsBuildPending() const { return m_pendingEnvironmentFence != 0; }
		bool IsPhysicalSkyEnvironmentActive() const { return m_physicalSkyEnvironmentActive; }

		// The Skybox pass's cube view + camera for this frame.
		void Update(const Camera& camera);
		// Imports the maps and adds "Env Importance" when the sky changed or its shader was saved.
		EnvironmentFrame AddPasses(RenderGraph& rg);
		// The background from the skybox cube (when no other sky draws it): clears hdrColor + depth.
		void AddSkyboxPass(RenderGraph& rg, const EnvironmentFrame& env, RGTexture hdrColor, RGTexture depth,
			const Camera& camera);
		// Path Tracing panel: the importance map's line.
		void DrawPanel();

		const std::shared_ptr<Texture>& GetCubemap() const { return m_skyboxCubemap; }
		// The skybox's own cube view (TextureCube, all mips): the path tracer's sky.
		const std::shared_ptr<ShaderResourceView>& GetCubemapSRV() const { return m_skyboxCubemapSRV; }
		// The importance map (512 × 512 R32_FLOAT, 10 mips): the path tracer's sky sampling.
		const std::shared_ptr<Texture>& GetImportance() const { return m_envImportance; }

	private:
		ChangedCallback m_changedCallback;

		// ── Skybox ──
		std::shared_ptr<Scene> m_skybox;
		std::shared_ptr<SkyboxPSO> m_skyboxPSO;

		std::shared_ptr<Texture> m_skyboxTexture;
		std::shared_ptr<Texture> m_skyboxCubemap;
		std::shared_ptr<Texture> m_diffuseIrradianceMap;
		std::shared_ptr<Texture> m_specularIrradianceMap;
		std::shared_ptr<Texture> m_brdfLUT;

		std::shared_ptr<ShaderResourceView> m_skyboxCubemapSRV;
		std::shared_ptr<ShaderResourceView> m_diffuseCubemapSRV;
		std::shared_ptr<ShaderResourceView> m_specularCubemapSRV;
		std::shared_ptr<ShaderResourceView> m_brdfLUTSRV;
		uint32_t m_iblShaderVersion = 0; // Sum of the IBL shaders' versions the maps were computed with.

		// ── IBL convolution ──
		std::shared_ptr<ConvolutionCompute> m_convolutionPSO;
		std::shared_ptr<ConvolutionCompute> m_specularConvolutionPSO;
		std::shared_ptr<ConvolutionCompute> m_brdfLutPSO;
		uint32_t m_convolutionPlaneSize = 32;
		uint32_t m_convolutionSampleCount = 64;

		// ── Importance map ──
		// The sky's importance map (t5 EnvImportance), built by the "Env Importance" pass from the skybox cubemap.
		std::shared_ptr<ComputePSO>   m_envImportancePSO;      // env_importance.hlsl: mip 0
		std::shared_ptr<ComputePSO>   m_envImportanceMipsPSO;  // env_importance_mips.hlsl: the other mips
		std::shared_ptr<Shader>       m_envImportanceShader;   // its reload serial triggers a rebuild
		std::shared_ptr<Texture>      m_envImportance;         // 512 × 512 R32_FLOAT, 10 mips
		bool     m_envImportanceDirty = true;                  // set by SetEnvironment
		uint64_t m_envImportanceShaderSerial = 0;              // reload serial at the last build
		uint32_t m_envImportanceBuilds = 0;                    // panel counter

		// ── Builds ──
		std::shared_ptr<Texture> m_hdrPanorama;                 // the last HDR file, back when "Physical sky" is unticked
		bool            m_physicalSkyEnvironmentActive = false; // the cube / IBL / importance map are the physical sky's
		// Fix B: the build running on the compute queue (it reads the baked panorama, so no new bake until it's swapped in).
		EnvironmentMaps m_pendingEnvironment;
		uint64_t        m_pendingEnvironmentFence = 0;          // compute queue fence value; 0 = nothing pending
	};
}
