#include <DX12/dx12_includes.h>

#include <raytracing/raytracing_scene_visitor.h>

#include <raytracing/acceleration_structure.h>

#include <DX12/scene_node.h>
#include <resources/buffer.h>
#include <resources/material.h>
#include <resources/mesh.h>

using namespace EV;

RaytracingSceneVisitor::RaytracingSceneVisitor(BlasCache& blasCache,
                                               std::vector<D3D12_RAYTRACING_INSTANCE_DESC>& instances,
                                               std::vector<RaytracingInstanceInfo>& instanceTable)
    : m_blasCache(blasCache)
    , m_instances(instances)
    , m_instanceTable(instanceTable)
{
}

void RaytracingSceneVisitor::Visit(SceneNode& sceneNode)
{
	// One instance per mesh on this node. InstanceID = the index of its table entry: a hit only reports InstanceID(),
	// the table says what was hit.
	DirectX::XMMATRIX worldTransform = sceneNode.GetWorldTransform();
    for(auto& mesh : sceneNode.GetMeshes())
    {
        auto blas =m_blasCache.GetOrPrepare(mesh);

		D3D12_RAYTRACING_INSTANCE_DESC instanceDesc = {};
		instanceDesc.AccelerationStructure = blas.result->GetD3D12Resource()->GetGPUVirtualAddress();
		ToInstanceTransform(worldTransform, instanceDesc.Transform);
        instanceDesc.InstanceMask = 0xFF; // all bits on: this instance is visible to all ray types
        instanceDesc.InstanceContributionToHitGroupIndex = 0;
        instanceDesc.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
		instanceDesc.InstanceID = static_cast<UINT>(m_instanceTable.size());

		m_instances.push_back(instanceDesc);

		RaytracingInstanceInfo instanceInfo = {};
		instanceInfo.material = mesh->GetMaterial();
		instanceInfo.mesh = mesh.get();
		m_instanceTable.push_back(instanceInfo);
    }

}
