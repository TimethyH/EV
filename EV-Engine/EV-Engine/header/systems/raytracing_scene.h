#pragma once

/**
 *  @file raytracing_scene.h
 *
 *  @brief The ray tracing scene (M1): one BLAS per mesh (BlasCache) and the TLAS over every instance, rebuilt every
 *  frame from the scenes the app draws. Moved out of the ocean app in refactor step 7
 *  (docs/tasks/ocean-scene-refactor.md), names and bodies as they were.
 *
 *  The app owns one RaytracingScene: Gather() every frame before it records the render graph (with the scenes it
 *  draws, not the editor), then AddBuildPasses() first in the graph. The path tracer reads the instance list, the
 *  instance table and the TLAS through the getters.
 */

#include <d3d12.h>

#include <cstdint>
#include <memory>
#include <vector>

#include "DX12/render_graph.h"
#include "raytracing/acceleration_structure.h"
#include "raytracing/raytracing_scene_visitor.h"

namespace EV
{
	class CommandList;
	class Scene;

	class RaytracingScene
	{
	public:
		// Fills this frame's instance list from the scenes (new meshes get a BLAS prepared) and prepares the TLAS.
		// At most maxInstances instances go into the TLAS (the path tracer's per-instance tables hold that many).
		void Gather(CommandList& commandList, const std::vector<std::shared_ptr<Scene>>& scenes, uint32_t maxInstances);

		// "Build BLASes" (this frame's new BLASes) + "Build TLAS". The TLAS handle is invalid when there is no TLAS.
		RGBuffer AddBuildPasses(RenderGraph& rg);

		// Path Tracing panel: the BLAS cache, the instance count, the TLAS.
		void DrawPanel();

		// Per frame, the input of the TLAS (capped at maxInstances).
		const std::vector<D3D12_RAYTRACING_INSTANCE_DESC>& GetInstances() const { return m_rtInstances; }
		// InstanceID gives the mesh + material; same order as GetInstances().
		const std::vector<RaytracingInstanceInfo>& GetInstanceTable() const { return m_rtInstanceTable; }
		// Meshes in the scene this frame, before the cap.
		uint32_t GetInstancesFound() const { return m_rtInstancesFound; }
		const Tlas& GetTlas() const { return m_tlas; }

	private:
		BlasCache m_blasCache;              // M1 task 3: one BLAS per mesh
		std::vector<D3D12_RAYTRACING_INSTANCE_DESC> m_rtInstances;     // per frame, input of the TLAS
		std::vector<RaytracingInstanceInfo>         m_rtInstanceTable; // InstanceID gives the mesh + material
		uint32_t m_rtInstancesFound = 0; // meshes in the scene this frame, before the cap at g_maxRtInstances
		Tlas m_tlas;                                                   // rebuilt every frame
		TlasBuild m_tlasBuild;                                         // recorded by the "Build TLAS" pass
		std::vector<BlasBuild> m_blasBuilds;                           // this frame's new BLASes, "Build BLASes" pass
	};
}
