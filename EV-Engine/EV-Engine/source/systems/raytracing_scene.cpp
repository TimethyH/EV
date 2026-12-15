/**
 *  @file raytracing_scene.cpp
 *
 *  @brief The ray tracing scene (see raytracing_scene.h). Moved from ocean_scene.cpp in refactor step 7: the gather in
 *  OnRender, the "Build BLASes" + "Build TLAS" passes of RecordRenderGraph and the BLAS cache / instances / TLAS lines
 *  of the Path Tracing panel. Bodies as they were.
 */

#include "DX12/dx12_includes.h"

#include "systems/raytracing_scene.h"

#include <string>

#include "DX12/command_list.h"
#include "DX12/scene.h"
#include "resources/buffer.h"
#include "resources/index_buffer.h"
#include "resources/mesh.h"
#include "resources/vertex_buffer.h"
#include "imgui.h"

namespace EV
{

// ── Update ───────────────────────────────────────────────────────────────────────────────────────────────────────────

void RaytracingScene::Gather(CommandList& commandList, const std::vector<std::shared_ptr<Scene>>& scenes,
	uint32_t maxInstances)
{
	// Ray tracing scene (M1): instances = everything the Objects pass draws. New meshes get a BLAS prepared here;
	// the graph passes "Build BLASes" and "Build TLAS" record the builds.
	m_blasCache.CollectGarbage();
	m_rtInstances.clear();
	m_rtInstanceTable.clear();
	RaytracingSceneVisitor rtVisitor(m_blasCache, m_rtInstances, m_rtInstanceTable);
	for (const auto& scene : scenes)
	{
		scene->Accept(rtVisitor);
	}
	// The PT's per-instance tables hold g_maxRtInstances slots; an InstanceID past them would read outside the
	// tables. Meshes over the limit are left out of the TLAS (the Path Tracing panel shows the count in red).
	m_rtInstancesFound = static_cast<uint32_t>(m_rtInstances.size());
	if (m_rtInstances.size() > maxInstances)
	{
		m_rtInstances.resize(maxInstances);
		m_rtInstanceTable.resize(maxInstances);
	}

	m_blasBuilds = m_blasCache.TakePendingBuilds();
	m_tlas = PrepareTlas(commandList, m_rtInstances, m_tlasBuild); // last frame's TLAS is kept alive by its list
}

// ── Passes ───────────────────────────────────────────────────────────────────────────────────────────────────────────

RGBuffer RaytracingScene::AddBuildPasses(RenderGraph& rg)
{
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

	// The TLAS build, every frame (Gather ran PrepareTlas). The handle is read by "PT Debug" further down.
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
	return tlas;
}

// ── Panel ────────────────────────────────────────────────────────────────────────────────────────────────────────────

void RaytracingScene::DrawPanel()
{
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

}
