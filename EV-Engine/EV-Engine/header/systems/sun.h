#pragma once

/**
 *  @file sun.h
 *
 *  @brief The sun: one directional light, its direction from a place + a clock time (SKY-6a, sun_position.h) or set
 *  by hand / a preset, and the sun disk the path tracer and the physical sky draw (M3 5d, D17). Moved out of the ocean
 *  app in refactor step 4 (docs/tasks/ocean-scene-refactor.md), names and bodies as they were.
 *
 *  The app owns one Sun: Initialize() once, Update() every frame after the camera moved, then reads GetState() (sky,
 *  path tracer) and GetDirectionalLights() (the raster PSOs). The sun never asks about the camera's height or the
 *  physical sky: those stay with the system that needs them.
 */

#include <vector>

#include <DirectXMath.h>

#include "DX12/light.h"
#include "systems/sun_position.h"

namespace EV
{
	class Camera;

	// The sun as every system reads it this frame (filled by Sun::GetState from the panel's values).
	struct SunState
	{
		DirectX::XMFLOAT3 direction = { 0.0f, 1.0f, 0.0f };    // unit vector towards the sun (+Position)
		float             cosThetaMax = 1.0f;                  // cos of the disk's angular radius
		DirectX::XMFLOAT3 diskRadiance = { 0.0f, 0.0f, 0.0f }; // L = E / Ω per color, 0 when "Sun disk" is off
		DirectX::XMFLOAT3 illuminance = { 0.0f, 0.0f, 0.0f };  // E facing the sun per color, also with the disk off
		bool              playing = false;                     // time of day runs: the sun moves every frame
	};

	class Sun
	{
	public:
		// One directional light, the sun starting where it stands right now (PC clock + time zone).
		void Initialize();

		// Time of day moves the sun (when on), then the light's world + view space directions for the raster.
		void Update(double deltaTime, const Camera& camera);

		// Direction, disk and illuminance from the current values.
		SunState GetState() const;
		// [0] = the sun: the raster shaders (pixel.hlsl, ocean_pixel.hlsl) read DirectionalLights[0].
		const std::vector<DirectionalLight>& GetDirectionalLights() const { return m_directionalLights; }

		// For presets: the sun's Position (only its direction matters) and color.
		const DirectX::XMFLOAT3& GetPosition() const { return m_directionalLights[0].position; }
		const DirectX::XMFLOAT4& GetColor() const { return m_directionalLights[0].color; }
		// A preset's sun: its Position + color, and time of day off (the preset's sun wins).
		void ApplyPreset(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT4& color);

		// Light Parameters panel: the "Directional Light" and "Time of day" sections.
		void DrawPanel();
		// Light Parameters panel (since refactor step 10): "Sun disk", "Sun radius", "Sun irradiance".
		void DrawSunDiskPanel();

	private:
		void UpdateSunFromTimeOfDay(float deltaSeconds);

		// ── The light ──
		std::vector<DirectionalLight> m_directionalLights; // [0] = the sun

		// ── Sun disk (M3 5d, D17) ──
		// Direction + color: m_directionalLights[0].
		bool  m_ptSunEnabled = true;
		float m_ptSunRadiusDegrees = 0.2666f; // angular RADIUS (the real sun is ≈ 0.53° wide)
		float m_ptSunIrradiance = 5.0f;       // E facing the sun, per unit of the light's color

		// ── Time of day (SKY-6a) ──
		// The sun from a place + a clock time (Light Parameters panel, "Time of day"). While on, it overwrites the
		// directional light's Position every frame; loading a preset turns it off (the preset's sun wins).
		bool      m_sunFromTimeOfDay = true;
		bool      m_timeOfDayFollowPcClock = true; // re-read the PC's clock every frame (off: the panel's time, or Play)
		bool      m_timeOfDayPlaying = false;      // the clock runs at m_timeOfDaySpeed
		float     m_timeOfDaySpeed = 600.0f;       // simulated seconds per real second (600 = 10 minutes per second)
		float     m_northDegrees = 0.0f;           // turns the compass around +y: 0 = north is +z, 90 = north is +x
		TimeOfDay m_timeOfDay;
	};
}
