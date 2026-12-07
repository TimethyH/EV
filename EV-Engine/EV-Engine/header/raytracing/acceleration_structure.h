#pragma once

// DXR acceleration structures (M1). A BLAS (bottom level) holds the triangles of one mesh in the driver's own BVH
// layout; the TLAS (top level, task 5) places BLASes in the world.

#include <d3d12.h>
#include <DirectXMath.h>

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace EV
{
    class Buffer;
    class CommandList;
    class Mesh;

    // One built BLAS. `result` is what a TLAS instance points at, so it must outlive every TLAS that uses it.
    struct Blas
    {
        std::shared_ptr<Buffer> result;
    };

    // How DXR sees one triangle mesh: where its positions and indices live in GPU memory, and how many there are.
    D3D12_RAYTRACING_GEOMETRY_DESC DescribeTriangles(Mesh& mesh);

    // Builds are split in two (M1 task 6): Prepare* before the render graph (prebuild + result), Record* inside a graph
    // pass that declares the inputs, so the graph places the transitions and UAV barriers.

    // One BLAS waiting for the "Build BLASes" pass.
    struct BlasBuild
    {
        std::shared_ptr<Mesh>          mesh;
        Blas                           blas;  // allocated, built once the pass runs
        D3D12_RAYTRACING_GEOMETRY_DESC geometry = {};
        UINT64                         scratchSize = 0;
    };

    BlasBuild PrepareBlas(const std::shared_ptr<Mesh>& mesh);
    // `build` must not move until this returns: the inputs point at build.geometry.
    void RecordBlasBuild(CommandList& commandList, const BlasBuild& build, const std::shared_ptr<Buffer>& scratch);

    // The scene's TLAS, rebuilt every frame from the instance list.
    struct Tlas
    {
        std::shared_ptr<Buffer> result;
        UINT                    numInstances = 0;
    };

    // TOP_LEVEL inputs hold only GPU addresses, so they can wait for the "Build TLAS" pass.
    struct TlasBuild
    {
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
        UINT64 scratchSize = 0;
    };

    // Empty `instances` gives no result (nothing to build).
    Tlas PrepareTlas(CommandList& commandList, const std::vector<D3D12_RAYTRACING_INSTANCE_DESC>& instances, TlasBuild& build);
    void RecordTlasBuild(CommandList& commandList, const Tlas& tlas, const TlasBuild& build, const std::shared_ptr<Buffer>& scratch);

    // Converts the EV world matrix (row vectors) to the DXR instance transform (3×4, column vectors).
    void ToInstanceTransform(DirectX::FXMMATRIX world, float (&transform)[3][4]);

    // M1 task 3. One BLAS per mesh, built the first time the mesh is asked for and reused after that. Scenes own their
    // meshes; the cache only WATCHES them (weak_ptr), so it never keeps a removed mesh alive. A BLAS whose mesh died is
    // retired and freed kFramesInFlight frames later, when no frame still running on the GPU can use it.
    class BlasCache
    {
    public:
        // The mesh's BLAS. On a miss it is prepared and queued for TakePendingBuilds.
        Blas GetOrPrepare(const std::shared_ptr<Mesh>& mesh);

        // This frame's queued builds; record them all this frame, before the TLAS build.
        std::vector<BlasBuild> TakePendingBuilds();

        // Once per frame, before the first GetOrPrepare: retire entries whose mesh died, free old retirees.
        void CollectGarbage();

        struct Stats
        {
            size_t   entries = 0; // live meshes with a BLAS
            size_t   retired = 0; // BLASes waiting to be freed
            uint64_t builds  = 0; // GetOrPrepare misses
            uint64_t hits    = 0; // GetOrPrepare hits
            uint64_t freed   = 0; // retired BLASes released
            uint64_t bytes   = 0; // result buffers of the live entries (VRAM table in performance.md)
        };
        Stats GetStats() const;

    private:
        struct Entry
        {
            std::weak_ptr<Mesh> mesh; // "is the mesh still alive?" without keeping it alive
            Blas                blas;
        };

        struct Retired
        {
            Blas     blas;
            uint64_t retiredFrame; // Application::GetFrameCount() when it was retired
        };

        // Hands a BLAS to the retired list instead of freeing it now.
        void Retire(Blas blas);

        // SwapChain::BufferCount: Present waits for the frame that used this back buffer 3 frames ago, so a frame
        // that started kFramesInFlight frames after the retirement can't overlap any GPU work that used the BLAS.
        static constexpr uint64_t kFramesInFlight = 3;

        std::unordered_map<const Mesh*, Entry> m_entries;
        std::vector<Retired>                   m_retired;
        std::vector<BlasBuild>                 m_pending; // prepared this frame, not built yet
        uint64_t m_builds = 0;
        uint64_t m_hits   = 0;
        uint64_t m_freed  = 0;
    };
}  // namespace EV
