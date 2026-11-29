#pragma once

// M1 task 4b. Walks the scenes that are drawn and fills the per-frame instance list the TLAS (task 5) is built from:
// one D3D12_RAYTRACING_INSTANCE_DESC + one RaytracingInstanceInfo per mesh on a node.

#include <DX12/visitor.h>

#include <d3d12.h>

#include <memory>
#include <vector>

namespace EV
{
    class BlasCache;
    class CommandList;
    class Material;
    class Mesh;

    // What a hit on instance k needs later (M3 shading): InstanceID = the index into this table.
    struct RaytracingInstanceInfo
    {
        const Mesh*               mesh = nullptr;
        std::shared_ptr<Material> material;
    };

    class RaytracingSceneVisitor : public Visitor
    {
    public:
        // BLASes missing from the cache are prepared + queued there (task 6c: the graph builds them).
        RaytracingSceneVisitor(BlasCache& blasCache,
                               std::vector<D3D12_RAYTRACING_INSTANCE_DESC>& instances,
                               std::vector<RaytracingInstanceInfo>& instanceTable);

        void Visit(Scene&) override {}
        // Does all the work: a node knows its world transform AND holds its meshes as shared_ptr (the cache needs those).
        void Visit(SceneNode& sceneNode) override;
        // Nothing to do: Visit(Mesh&) only gets a reference, so meshes are handled by their node above.
        void Visit(Mesh&) override {}

    private:
        BlasCache&                                   m_blasCache;
        std::vector<D3D12_RAYTRACING_INSTANCE_DESC>& m_instances;
        std::vector<RaytracingInstanceInfo>&         m_instanceTable;
    };
}  // namespace EV
