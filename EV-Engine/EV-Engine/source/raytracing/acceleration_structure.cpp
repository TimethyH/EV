#include <DX12/dx12_includes.h>

#include <raytracing/acceleration_structure.h>

#include <core/application.h>
#include <DX12/command_list.h>
#include <resources/buffer.h>
#include <resources/index_buffer.h>
#include <resources/mesh.h>
#include <resources/vertex_buffer.h>

using namespace EV;

// M1 task 2a. The mesh's vertex buffer (slot 0) is interleaved: 60 B per vertex, position = the first 12 B
// (VertexPositionNormalTangentBitangentTexture). DXR only reads positions: it starts at StartAddress and jumps
// StrideInBytes per vertex, so the normals/tangents/UVs in between are simply skipped.
D3D12_RAYTRACING_GEOMETRY_DESC EV::DescribeTriangles(Mesh& mesh)
{
	D3D12_RAYTRACING_GEOMETRY_DESC geometry = {};

	const auto& vertexBuffer = mesh.GetVertexBuffer(0);
	const auto& indexBuffer = mesh.GetIndexBuffer();

	geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
	geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
	geometry.Triangles.Transform3x4 = 0; // 0 = no transform; non-zero = the address of a 3x4 matrix DXR applies
	geometry.Triangles.IndexFormat = indexBuffer->GetIndexFormat();
	geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
	geometry.Triangles.IndexCount = indexBuffer->GetNumIndices();
	geometry.Triangles.VertexCount = vertexBuffer->GetNumVertices();
	geometry.Triangles.IndexBuffer = indexBuffer->GetD3D12Resource()->GetGPUVirtualAddress();
	geometry.Triangles.VertexBuffer.StartAddress = vertexBuffer->GetD3D12Resource()->GetGPUVirtualAddress();
	geometry.Triangles.VertexBuffer.StrideInBytes = vertexBuffer->GetVertexStride();

	return geometry;
}

// M1 task 2. Records one BLAS build on a DIRECT or COMPUTE command list; the caller executes the list.
//   (1) describe the mesh + ask the driver for the sizes (prebuild)
//   (2) allocate the result (AS buffer) and the scratch (the builder's working memory)
//   (3) record the build + a UAV barrier
Blas EV::BuildBlas(CommandList& commandList, Mesh& mesh)
{
	Blas blas;

	// (1) `inputs.pGeometryDescs` points at `geometry`, so both stay locals until the build is recorded.
	const D3D12_RAYTRACING_GEOMETRY_DESC geometry = DescribeTriangles(mesh);
	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};

	inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
	inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
	inputs.NumDescs = 1;
	inputs.pGeometryDescs = &geometry;
	inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo = {};
	Application::Get().GetDevice()->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuildInfo);

	// (2) Scratch = the builder's working memory (normal tracked UAV), result = the finished tree (AS state, untracked).
	CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Buffer(prebuildInfo.ScratchDataSizeInBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);

	auto scratch = Application::Get().CreateBuffer(desc);
	scratch->SetName(L"BLAS Scratch Buffer");
	blas.result = Application::Get().CreateAccelerationStructureBuffer(prebuildInfo.ResultDataMaxSizeInBytes, L"BLAS Result Buffer");

	// (3) DXR state rules: scratch is written as a UAV, VB/IB are read like SRVs. A raw D3D12 call doesn't flush
	//     EV's queued barriers, so flush them by hand.
	auto vb = mesh.GetVertexBuffer(0);
	auto ib = mesh.GetIndexBuffer();
	commandList.TransitionBarrier(scratch, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	commandList.TransitionBarrier(vb, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	commandList.TransitionBarrier(ib, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	commandList.FlushResourceBarriers();

	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC rtDesc = {};
	rtDesc.Inputs = inputs;
	rtDesc.DestAccelerationStructureData = blas.result->GetD3D12Resource()->GetGPUVirtualAddress();
	rtDesc.ScratchAccelerationStructureData = scratch->GetD3D12Resource()->GetGPUVirtualAddress();
	rtDesc.SourceAccelerationStructureData = 0; // no update

	commandList.GetCommandList()->BuildRaytracingAccelerationStructure(&rtDesc, 0, nullptr);
	commandList.UAVBarrier(blas.result, true); // AS buffers never transition: a UAV barrier orders "built" before "read"
	commandList.TrackResource(scratch->GetD3D12Resource()); // keeps the local scratch alive until the list has run

	return blas;
}

// M1 task 3a.
Blas BlasCache::GetOrBuild(CommandList& commandList, const std::shared_ptr<Mesh>& mesh)
{
	// Hit = key found AND the stored weak_ptr is alive. A dead entry under this key means the address was reused by a
	// new mesh: its BLAS holds the OLD triangles, so retire it and build again.
	Mesh* key = mesh.get();

	if (auto it = m_entries.find(key); it != m_entries.end())
	{
		if (!it->second.mesh.expired())
		{
			m_hits++;
			return it->second.blas;
		}
		else {
			Retire(it->second.blas);
			Blas newBlas = BuildBlas(commandList, *mesh);
			m_entries[key] = { std::weak_ptr<Mesh>(mesh), newBlas };
			m_builds++;
			return newBlas;
		}
	}
	else {
		Blas newBlas = BuildBlas(commandList, *mesh);
		m_entries[key] = { mesh, newBlas };
		m_builds++;
		return newBlas;
	}
}

// The retired list owns the BLAS from now on; CollectGarbage frees it kFramesInFlight frames later.
void BlasCache::Retire(Blas blas)
{
	m_retired.emplace_back(blas, Application::GetFrameCount());
}

// Ocean calls this at the start of every frame, before anything asks the cache for a BLAS.
void BlasCache::CollectGarbage()
{
	// Dead mesh → hand its BLAS to the retired list and drop the entry (map items are key/value pairs).
	std::erase_if(m_entries, [this](const auto& e)
		{
			if (e.second.mesh.expired())
			{
				Retire(e.second.blas);
				return true;

			}
			else
			{
				return false;
			}
		});

	// Erasing a retired item drops the last shared_ptr to its buffer = the free.
	m_freed += std::erase_if(m_retired, [](const Retired& entry)
		{
			return Application::GetFrameCount() >= entry.retiredFrame + kFramesInFlight;
		});
}

BlasCache::Stats BlasCache::GetStats() const
{
	Stats stats;
	stats.entries = m_entries.size();
	stats.retired = m_retired.size();
	stats.builds = m_builds;
	stats.hits = m_hits;
	stats.freed = m_freed;
	return stats;
}
