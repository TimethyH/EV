#pragma once

/**
 *  @file ocean_presets.h
 *
 *  @brief The ocean presets: the built-in looks, the user's saved ones (presets/ocean_presets.json) and the "Presets"
 *  block of the Ocean Parameters panel. Moved out of ocean_scene.* in refactor step 2
 *  (docs/tasks/ocean-scene-refactor.md).
 *
 *  OceanApp owns one OceanPresets: Initialize() in LoadContent, DrawOceanPresets() inside the Ocean Parameters panel.
 *  Capturing and applying a preset touch the ocean, the environment and the sun, so they stay in the app
 *  (OceanApp::CaptureOceanPreset / ApplyOceanPreset) and come in as two callbacks.
 */

#include <DirectXMath.h>
#include <functional>
#include <string>
#include <vector>

namespace EV
{

// ── OceanPreset ──────────────────────────────────────────────────────────────────────────────────────────────────────

// Everything the Ocean Parameters panel tunes, plus the skybox and the sun: applying a preset reproduces the whole look.
// Built-in presets are made in code; the user's are saved to presets/ocean_presets.json (see ocean_presets.cpp).
struct OceanPreset
{
	std::string name;
	bool builtIn = false;

	// Wind and spectrum (OceanSimulation::JonswapParameters).
	float windSpeed = 0.0f;     // m/s
	float windDirection = 0.0f; // degrees
	float fetch = 0.0f;         // m
	float scale = 0.0f;
	float gamma = 0.0f;
	float swell = 0.0f;
	float spreadBlend = 0.0f;
	float shortWavesFade = 0.0f;

	// Lighting (OceanPSO::OceanRenderParams).
	DirectX::XMFLOAT4 oceanColor = {};
	DirectX::XMFLOAT4 scatterColor = {};
	float heightMod = 0.0f;
	float peakScatterIntensity = 0.0f;
	float IBLIntensity = 0.0f;

	// Foam (OceanSimulation::m_foamParameters and OceanPSO::OceanRenderParams).
	float foamDecay = 0.0f;
	float foamBias = 0.0f;
	float foamTrailingIntensity = 0.0f;
	float foamSoftness = 0.0f;
	DirectX::XMFLOAT4 foamCascadeWeights = {};
	float foamTextureSize = 0.0f;
	float foamSharpness = 0.0f;
	float foamAlbedo = 0.0f;

	// HDR panorama for the skybox and image based lighting, relative to the working directory.
	std::string skybox;
	// The sun (directional light 0, Light Parameters panel), placed where the skybox has its sun. It shines from
	// sunPosition towards the origin.
	DirectX::XMFLOAT3 sunPosition = {};
	DirectX::XMFLOAT4 sunColor = {};
};

// ── OceanPresets ─────────────────────────────────────────────────────────────────────────────────────────────────────

class OceanPresets
{
public:
	// The app's side: the current look as a preset with that name / make a preset the current look.
	using CaptureFunction = std::function<OceanPreset(const std::string& name)>;
	using ApplyFunction = std::function<void(const OceanPreset& preset)>;

	// Makes the built-ins (Default = what the app set up so far, captured now) and loads the user's presets.
	void Initialize(CaptureFunction captureOceanPreset, ApplyFunction applyOceanPreset);

	// Selects and applies the preset with this name ("--preset <name>" on the command line); none = nothing happens.
	void SelectOceanPreset(const std::string& name);

	// The "Presets" block inside the Ocean Parameters panel.
	void DrawOceanPresets();

private:
	void LoadOceanPresets();
	void SaveOceanPresets();

	// ── The app's callbacks ──
	CaptureFunction m_captureOceanPreset;
	ApplyFunction m_applyOceanPreset;

	// ── Presets + panel state ──
	// Built-in presets first, then the user's.
	std::vector<OceanPreset> m_oceanPresets;
	int m_selectedOceanPreset = 0;
	char m_oceanPresetName[64] = {};
	std::string m_oceanPresetStatus;
};

}
