#pragma once

// DXR acceleration structures (M1). A BLAS (bottom level) holds the triangles of one mesh in the driver's own BVH
// layout; the TLAS (top level, task 5) places BLASes in the world.

#include <d3d12.h>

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

    // Records the build of one BLAS for `mesh` on `commandList` (DIRECT or COMPUTE). The caller executes the list.
    Blas BuildBlas(CommandList& commandList, Mesh& mesh);

    // M1 task 3. One BLAS per mesh, built the first time the mesh is asked for and reused after that. Scenes own their
    // meshes; the cache only WATCHES them (weak_ptr), so it never keeps a removed mesh alive. A BLAS whose mesh died is
    // retired and freed kFramesInFlight frames later, when no frame still running on the GPU can use it.
    class BlasCache
    {
    public:
        // The mesh's BLAS. On a miss the build is recorded on `commandList`; the caller executes the list.
        Blas GetOrBuild(CommandList& commandList, const std::shared_ptr<Mesh>& mesh);

        // Once per frame, before the first GetOrBuild: retire entries whose mesh died, free old retirees.
        void CollectGarbage();

        struct Stats
        {
            size_t   entries = 0; // live meshes with a BLAS
            size_t   retired = 0; // BLASes waiting to be freed
            uint64_t builds  = 0; // GetOrBuild misses
            uint64_t hits    = 0; // GetOrBuild hits
            uint64_t freed   = 0; // retired BLASes released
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
        uint64_t m_builds = 0;
        uint64_t m_hits   = 0;
        uint64_t m_freed  = 0;
    };
}  // namespace EV
