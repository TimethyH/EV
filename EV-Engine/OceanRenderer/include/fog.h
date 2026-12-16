#pragma once

/**
 *  @file fog.h
 *
 *  @brief FOG-r: volumetric fog on the raster image. A froxel volume in front of the camera (240 x 135 x 64) holds
 *  the fog's light and transmittance; three passes fill it, integrate it and put it on the image.
 *  Plan and boards: plan.md "FOG-r rounds" + the FOG course hub on Patroni.
 *
 *  OceanApp owns one VolumetricFog: Initialize() in LoadContent, AddPasses(rg) every frame, DrawPanel() as the Fog
 *  panel (its own AddPanel since refactor step 10), Release() in UnloadContent.
 */

#include <cstdint>
#include <memory>

namespace EV
{
	class RenderGraph;
	class Texture;
}

class VolumetricFog
{
public:
	void Initialize();
	void AddPasses(EV::RenderGraph& rg);
	void DrawPanel();
	void Release();

private:
	// Settings (DrawPanel). Read by the passes once they exist (P2-P4).
	bool  m_enabled = false;                 // off until the passes exist
	float m_density = 0.02f;                 // sigma_t in 1/m: 0.02 = 2 % of the light lost per metre
	float m_range = 100.0f;                  // metres covered by the 64 slices; past it there is no fog
	float m_albedo[3] = { 1.0f, 1.0f, 1.0f }; // sigma_s / sigma_t per color: 1 = white fog that only scatters

	// The froxel volumes, 240 x 135 x 64 RGBA16F (Initialize). Scattered: rgb = in-scattering S, a = sigma_t.
	// Integrated: rgb = fog light L, a = transmittance T, from the camera to the far side of each slice.

	std::shared_ptr<EV::Texture> m_scatteredFog;
	std::shared_ptr<EV::Texture> m_integratedFog;

};
