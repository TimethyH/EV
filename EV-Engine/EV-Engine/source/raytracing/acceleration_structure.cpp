#include <DX12/dx12_includes.h>

#include <raytracing/acceleration_structure.h>

#include <core/application.h>
#include <DX12/command_list.h>
#include <resources/buffer.h>
#include <resources/index_buffer.h>
#include <resources/mesh.h>
#include <resources/vertex_buffer.h>

#include <utility>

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

namespace
{
	// Shared by prebuild and build: the sizes are only valid for exactly these inputs.
	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS BlasInputs(const D3D12_RAYTRACING_GEOMETRY_DESC& geometry)
	{
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
		inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
		inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
		inputs.NumDescs = 1;
		inputs.pGeometryDescs = &geometry;
		inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		return inputs;
	}
}

// The scratch is a transient buffer of the graph (scratchSize).
BlasBuild EV::PrepareBlas(const std::shared_ptr<Mesh>& mesh)
{
	BlasBuild build;
	build.mesh = mesh;
	build.geometry = DescribeTriangles(*mesh);

	const auto inputs = BlasInputs(build.geometry);
	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo = {};
	Application::Get().GetDevice()->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuildInfo);

	build.scratchSize = prebuildInfo.ScratchDataSizeInBytes;
	build.blas.result = Application::Get().CreateAccelerationStructureBuffer(prebuildInfo.ResultDataMaxSizeInBytes, L"BLAS Result Buffer");
	return build;
}

void EV::RecordBlasBuild(CommandList& commandList, const BlasBuild& build, const std::shared_ptr<Buffer>& scratch)
{
	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC rtDesc = {};
	rtDesc.Inputs = BlasInputs(build.geometry);
	rtDesc.DestAccelerationStructureData = build.blas.result->GetD3D12Resource()->GetGPUVirtualAddress();
	rtDesc.ScratchAccelerationStructureData = scratch->GetD3D12Resource()->GetGPUVirtualAddress();
	rtDesc.SourceAccelerationStructureData = 0; // no update

	commandList.GetCommandList()->BuildRaytracingAccelerationStructure(&rtDesc, 0, nullptr);
	commandList.TrackResource(build.blas.result->GetD3D12Resource()); // the cache may retire it while this list runs
}

// Same shape as PrepareBlas, one level up: the instance descs are the TLAS's "geometry".
Tlas EV::PrepareTlas(CommandList& commandList, const std::vector<D3D12_RAYTRACING_INSTANCE_DESC>& instances, TlasBuild& build)
{
    Tlas tlas;
    build = {};
    if (instances.empty())
    {
        return tlas;
    }

    // InstanceDescs is a GPU address, read at build time.
	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs = build.inputs;
	inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
	inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
	inputs.InstanceDescs = commandList.UploadData(instances.data(), instances.size() * sizeof(D3D12_RAYTRACING_INSTANCE_DESC), D3D12_RAYTRACING_INSTANCE_DESCS_BYTE_ALIGNMENT);
	inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
	inputs.NumDescs = static_cast<UINT>(instances.size());

	// TLAS sizes depend on the instance count only.
	D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo = {};
	Application::Get().GetDevice()->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuildInfo);

	build.scratchSize = prebuildInfo.ScratchDataSizeInBytes;

	tlas.result = Application::Get().CreateAccelerationStructureBuffer(prebuildInfo.ResultDataMaxSizeInBytes, L"TLAS Result Buffer");
	tlas.numInstances = static_cast<UINT>(instances.size());

	return tlas;
}

void EV::RecordTlasBuild(CommandList& commandList, const Tlas& tlas, const TlasBuild& build, const std::shared_ptr<Buffer>& scratch)
{
	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC rtDesc = {};
	rtDesc.Inputs = build.inputs;
	rtDesc.DestAccelerationStructureData = tlas.result->GetD3D12Resource()->GetGPUVirtualAddress();
	rtDesc.ScratchAccelerationStructureData = scratch->GetD3D12Resource()->GetGPUVirtualAddress();
	rtDesc.SourceAccelerationStructureData = 0; // no update

	commandList.GetCommandList()->BuildRaytracingAccelerationStructure(&rtDesc, 0, nullptr);
	commandList.TrackResource(tlas.result->GetD3D12Resource()); // Ocean drops it next frame, this list may still run
}

void EV::ToInstanceTransform(DirectX::FXMMATRIX world, float (&transform)[3][4])
{
	// Transpose once here, then copy straight; the transposed row 3 is (0 0 0 1), which DXR drops.
	DirectX::XMFLOAT4X4 worldMatrix;
	XMStoreFloat4x4(&worldMatrix, DirectX::XMMatrixTranspose(world));

	for (int row = 0; row < 3; ++row)
	{
		for (int col = 0; col < 4; ++col)
		{
			transform[row][col] = worldMatrix.m[row][col];
		}
	}
}

Blas BlasCache::GetOrPrepare(const std::shared_ptr<Mesh>& mesh)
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
			m_pending.push_back(PrepareBlas(mesh));
			Blas newBlas = m_pending.back().blas;
			m_entries[key] = { std::weak_ptr<Mesh>(mesh), newBlas };
			m_builds++;
			return newBlas;
		}
	}
	else {
		m_pending.push_back(PrepareBlas(mesh));
		Blas newBlas = m_pending.back().blas;
		m_entries[key] = { mesh, newBlas };
		m_builds++;
		return newBlas;
	}
}

std::vector<BlasBuild> BlasCache::TakePendingBuilds()
{
	return std::exchange(m_pending, {});
}

// The retired list owns the BLAS from now on; CollectGarbage frees it kFramesInFlight frames later.
void BlasCache::Retire(Blas blas)
{
	m_retired.emplace_back(blas, Application::GetFrameCount());
}

// Ocean calls this at the start of every frame, before anything asks the cache for a BLAS.
void BlasCache::CollectGarbage()
{
	// Dead mesh, so hand its BLAS to the retired list and drop the entry (map items are key/value pairs).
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
	for (const auto& [mesh, entry] : m_entries)
	{
		stats.bytes += entry.blas.result->GetD3D12ResourceDesc().Width;
	}
	return stats;
}
