#pragma once

/**
 *  @file ocean_simulation.h
 *
 *  @brief The ocean: the FFT wave simulation (4 cascades: H0 from a JONSWAP spectrum on the CPU, then per frame the
 *  spectrum animation, inverse FFTs, permute + foam and mips on the GPU), the plane mesh drawn as the built-in "Ocean"
 *  object, its surface shading (OceanPSO) and the Wind / Spectrum / Lighting / Foam part of the Ocean Parameters
 *  panel. Moved out of ocean_scene.* in refactor step 8 (docs/tasks/ocean-scene-refactor.md), names and bodies as they
 *  were; the spectrum maths is in ocean_spectrum.cpp.
 *
 *  App code (OceanRenderer), not a reusable system: it registers its built-in object with the editor and asks the
 *  editor whether one is placed. Ocean owns one OceanSimulation: Initialize() in LoadContent, Update() every frame,
 *  AddSimulationPasses() early in the frame, AddSurfacePass() after the background.
 */

#include <complex>
#include <functional>
#include <memory>
#include <vector>

#include "DX12/render_graph.h"
#include "systems/environment.h"
#include "ocean_presets.h"

#define OCEAN_SUBRES 512
#define OCEAN_PLANE_SIZE 1024.0f
#define OCEAN_DEPTH 20.0f

class OceanCompute;

namespace EV
{
	class Buffer;
	class Camera;
	class CommandList;
	class Editor;
	class OceanPSO;
	class Scene;
	class Texture;

	class OceanSimulation
	{
	public:
		static const UINT m_oceanCascadesNumber = 4;

		// This frame's cascade textures in the render graph, read by the surface pass. placed = false: no ocean in the
		// scene, so no passes were added and the handles are invalid.
		struct CascadeTextures
		{
			RGTexture h0, slope, displacement, foam;
		};
		struct SimulationFrame
		{
			CascadeTextures cascades[m_oceanCascadesNumber];
			bool placed = false;
		};

		// The plane mesh, the foam texture and H0 for every cascade go on the copy list; registers + places the
		// built-in "Ocean" object; the ocean's compute pipelines, the surface PSO (it keeps a reference to camera)
		// and the Default look (render + foam parameters).
		void Initialize(const std::shared_ptr<CommandList>& copyCommandList, Editor& editor, const Camera& camera);
		void Release();

		// The simulation's clock + the foam's time step (clamped: a hitch would add or remove all foam at once).
		void Update(double deltaTime);

		// Spectrum, 4 FFTs, permute and mips per cascade (nothing while no ocean is placed; a spectrum change made
		// meanwhile is rebuilt first).
		SimulationFrame AddSimulationPasses(RenderGraph& rg);
		// "Ocean Surface": the displaced plane, shaded with the environment's image based lighting.
		void AddSurfacePass(RenderGraph& rg, const SimulationFrame& simulation, const EnvironmentFrame& env,
			RGTexture hdrColor, RGTexture depth, const Camera& camera);

		// Ocean Parameters panel: Wind, Spectrum, Lighting (drawObjectLighting adds the app's lines to that section),
		// Foam. A released wind / spectrum slider rebuilds H0.
		void DrawPanel(const std::function<void()>& drawObjectLighting);

		// Presets: the ocean's part of a preset (wind, spectrum, lighting, foam), to and from the current values.
		void CapturePreset(OceanPreset& preset) const;
		void ApplyPreset(const OceanPreset& preset); // also rebuilds H0

		// An "Ocean" is in the scene (at most one: there is one wave simulation).
		bool IsPlaced() const;
		// The surface's pipeline: the app hands it the lights and the image based lighting.
		const std::shared_ptr<OceanPSO>& GetDisplacementPSO() const { return m_displacementPSO; }

		// ── Spectrum (ocean_spectrum.cpp) ──
		float DirectionSpectrum(float theta, float omega);
		float ShortWavesFade(float kLength);
		void GenerateH0(std::shared_ptr<CommandList> commandList, UINT cascade);
		float GaussianRandom();
		float JONSWAP(float omega);

		float JonswapAlpha(float fetch, float windSpeed);
		float JonswapPeakFequency(float fetch, float windSpeed);
		void UpdateSpectrumParameters();
		// Derive alpha, peak omega and the angle from the wind parameters and build H0 again for every cascade.
		void RegenerateSpectrum();

	private:
		Editor* m_editor = nullptr; // the built-in "Ocean" objects (placed or not); set by Initialize

		std::shared_ptr<Scene> m_oceanPlane;
		bool m_spectrumDirty = false; // the spectrum changed while no ocean was placed: rebuild H0 when one is
		double m_oceanTime = 0.0;

		// ── Pipelines ──
		std::shared_ptr<OceanPSO> m_displacementPSO;
		std::shared_ptr<OceanCompute> m_oceanPSO;
		std::shared_ptr<OceanCompute> m_fftPSO;
		std::shared_ptr<OceanCompute> m_permutePSO;
		std::shared_ptr<OceanCompute> m_mipChainPSO;   // ocean_mips.hlsl
		std::shared_ptr<Buffer> m_mipChainCounters;    // one uint per cascade

		// ── Spectrum + cascades ──
		// FFT and JONSWAP Implementation largely referenced from https://github.com/gasgiant/FFT-Ocean/
		struct JonswapParameters
		{
			float scale = 0.0f; // Used to scale the Spectrum [1.0f, 5.0f] --> Value Range
			float spreadBlend = 0.0f; // Used to blend between agitated water motion, and windDirection [0.0f, 1.0f]
			float swell = 0.0f; // Influences wave choppines, the bigger the swell, the longer the wave length [0.0f, 1.0f]
			float gamma = 0.0f; // Defines the Spectrum Peak [0.0f, 7.0f]
			float shortWavesFade = 0.0f; // [0.0f, 1.0f]

			float windDirection = 0.0f; // [0.0f, 360.0f]
			float fetch = 0.0f; // Distance over which Wind impacts Wave Formation [0.0f, 10000.0f]
			float windSpeed = 0.0f; // [0.0f, 100.0f]

			float angle = 0.0f;
			float alpha = 0.0f;
			float peakOmega = 0.0f;
		}m_jonswapParams;

		std::shared_ptr<Texture> m_foamDetailTexture; // assets/ocean/foam.png

		struct OceanData
		{
			std::shared_ptr<Texture> H0Texture;
			std::shared_ptr<Texture> slopeTexture;
			std::shared_ptr<Texture> displacementTexture;
			std::shared_ptr<Texture> foamTexture;
		};

		OceanData m_oceanCascades[m_oceanCascadesNumber];
		std::vector<float> m_oceanPatchSizes;
		std::vector<float> m_foamParameters;
	};
}
