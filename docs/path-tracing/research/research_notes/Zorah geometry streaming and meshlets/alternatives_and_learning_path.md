# Alternatives to full virtual geometry for Zorah in EV, reference projects, learning path and milestone staging

Researched 2026-12-02. Scope: the alternatives to full Nanite-style streamed virtual geometry, how they compare, which
reference projects and learning resources to use, hobbyist experience reports, and a milestone sequence for EV. Other
notes cover the Zorah asset, meshlet LOD details, RT acceleration structures (Mega Geometry / DGF) and disk streaming in
depth. Facts that matter for the comparison are repeated here briefly.

EV context, read from `CLAUDE.md` and the `plan.md` roadmap: DXR 1.1 inline RayQuery in compute, one BLAS per mesh, TLAS
per frame, Assimp loader, Agility SDK 1.620.x, minimum RT tier 1.1 / SM 6.6 / binding tier 3. M3 (reference PT) is in
progress, with S0 (loader fixes) alongside it. Later: M8a (persistent bindless heap, SM 6.6 `ResourceDescriptorHeap[]`)
and M11 (optional DXR pipeline / SER / cluster-template ocean). The main PC has an RX 9070 XT (16 GB) and the laptop an
RTX 3070 Ti Laptop (8 GB).

Sources marked **[experience report]** are personal blogs or project READMEs from hobbyists, students or indies. They
show what people ran into, not verified facts.

---

## Q1. The alternatives and their limits: how much of Zorah each could show on 16 GB / 8 GB, the effort, and what each teaches

### Takeaway
Brute force cannot hold Zorah. It has 1.64 B unique triangles (18.9 B instanced), and compacted BLAS memory alone is
about 48 B/triangle on RDNA4 and about 26 B/triangle on Ampere, so the BLAS alone would be tens of GB on either GPU.
Every workable path is view-dependent:
- discrete LODs per instance (needs streaming or a hard cap on the finest LOD);
- cluster LOD, with BLAS rebuilt from the selected clusters;
- cluster LOD with the new clustered-geometry RT APIs.

NVIDIA's own reference renders Zorah with about 1 GB of resident geometry plus about 0.9 GB of CLAS. The most important
news for EV: since 2026-10-28, **DXR Clustered Geometry + Partitioned TLAS is in preview in the Agility SDK
(1.722.0-preview, SM 6.10) with support listed for AMD Radeon RX 9000 and "all RTX GPUs"**. The cluster-AS path is
therefore no longer NVIDIA-only, and it works with inline RayQuery.

### Cited Findings

**Zorah scale and what a view-dependent system needs (baseline for all options)**
- Zorah glTF: "1.64B triangles, 18.9B triangles with instancing", 36.1 GB on disk, 62 GB render cache; most meshes have
  only positions (2025 version) — [zeux, Billions of triangles in minutes (2025-09-30)](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- 2026 re-export with full attributes and textures: glTF scene data ~32 GB, full download 70 GB, NVIDIA's attribute-less
  texture-less version 9 GB. The files use `EXT_meshopt_compression`. The file holds ~3.26 B triangles (~54.9 GB before
  the meshlet codec, 47.0 GB after) — [zeux, Billions of triangles redux (2026-09-30)](https://zeux.io/2026/09/30/billions-of-triangles-redux/)
- On a 12 GB RTX 5070, zeux set each of three pools (textures, geometry, CLAS) to 2 GB, "a bit over 7 GB" in total, and
  "the 2 GB geometry pool still ran out during flythroughs". Measured geometry / CLAS footprints were 996 MB / 880 MB at
  baseline and 678 MB / 574 MB with clamped attribute error — [zeux redux](https://zeux.io/2026/09/30/billions-of-triangles-redux/)
- 2025: rendering Zorah with a ~2 GB geometry pool took "26ms when using ray tracing and 16ms when using rasterization"
  on an **8 GB RTX 3050** — [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- vk_lod_clusters: Zorah "Must be streamed, cannot be pre-loaded". Textured ~130 GB on disk with render cache,
  geometry-only ~35 GB. Textures are not streamed and their VRAM is capped by `--maxtexturemegabytes` (default 4096) —
  [nvpro-samples/vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)
- Preprocessing needs lots of RAM. The baseline clusterization used ~54.6 / ~57.6 GB (raster / raytrace), later ~45 GB,
  on a 192 GB machine. Unreal's importer ran out of memory in "just under 5 minutes" and Blender after ~10 min —
  [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/). The Nyx DX12 renderer recommends 32 GB+ RAM,
  48 GB+ preferred, for building large caches — [Nyx README](https://github.com/unitycoder/Nyx)

**(a) Brute force: load everything, instancing + BLAS compaction**
- Compacted BLAS size per triangle (Bistro, 1.754 M triangles, `PREFER_FAST_TRACE`, positions fp16):
  - RDNA4 (RX 9070): 47.9 B/tri
  - RDNA3: 57.0 B/tri
  - Ampere (RTX 3050): 25.7 B/tri
  - Ada: 25.7 B/tri
  - Blackwell: 18.8 B/tri
  - Intel Xe2: 45.0 B/tri

  `LOW_MEMORY` may shrink this but was not measured — [zeux, Measuring acceleration structures (2025-03-31)](https://zeux.io/2025/03/31/measuring-acceleration-structures/)
- Instancing in a path tracer: each instanced object gets one BVH, and each use is a lightweight record (handle +
  transform). Moana has "over 39 million instances", and even small per-instance CPU work adds up —
  [Pharr, Moana on the GPU part 1](https://pharr.org/matt/blog/2021/07/25/moana-gpu-part-1)
- vk_lod_clusters warns that `--streaming 0` (preloaded scene) "can use a lot of memory", and Zorah cannot be preloaded —
  [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)

**(b) Offline decimation to a fixed budget + discrete LOD chains per instance**
- meshoptimizer's simplifier offers permissive mode (stable), `meshopt_SimplifyErrorClamped` (experimental) and border
  dilation for foliage. zeux advises using "output error for LOD selection rather than a fixed triangle budget" —
  [zeux redux](https://zeux.io/2026/09/30/billions-of-triangles-redux/)
- Discrete LODs in DXR without popping: stochastic LOD through the 8-bit instance mask. The ray mask stays fixed along a
  path, and each LOD instance gets a bit share in proportion to the transition. Limits:
  - only 8 transition levels;
  - the masks can't be used for anything else;
  - more divergence;
  - TLAS instance count doubles.

  Source: [NVIDIA, Implementing Stochastic LOD with Microsoft DXR (Lloyd et al.)](https://developer.nvidia.com/blog/implementing-stochastic-lod-with-microsoft-dxr)
  (read through search excerpts only).
- Microsoft's D3D12 mesh shader samples include "Instancing Culling & Dynamic LOD Selection" (per-instance frustum
  culling + LOD selection on the GPU in amplification shaders) — [D3D12MeshShaders](https://github.com/microsoft/DirectX-Graphics-Samples/tree/master/Samples/Desktop/D3D12MeshShaders)

**(c) Proxy / fallback meshes for rays, full detail only for primary visibility (UE5 approach)**
- UE5 uses a Nanite fallback mesh for "hardware ray tracing reflections with Lumen" and other engine features. "Fallback
  Triangle Percent" and "Fallback Relative Error" control it, and a custom fallback can use traditional LODs —
  [Epic, Nanite technical details](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-technical-details)
- Newer UE uses cluster acceleration structures for Nanite RT (`r.RayTracing.Nanite.Mode 2`). "On a GPU without that
  support, Nanite logs a warning and ray tracing uses fallback meshes instead". The CLAS pool defaults to 512 MB (max
  2048), and quality scaling lowers RT detail when the pool is over budget (thresholds 85 % / 70 %, MinScale 0.3) —
  [Epic, Nanite technical details](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-technical-details)
- Community threads report that the UE path tracer used the fallback mesh rather than Nanite. Setting the relative error
  to 0 fixes RT shadow mismatches, but Epic staff say memory is "quite limited" — [UE forum: Nanite and path tracing](https://forums.unrealengine.com/t/nanite-and-path-tracing/560698)
  (forum, not documentation)

**(d) Meshlets without LOD (culling only)**
- What meshlets give a rasterizer: niagara's feature list covers cluster cone culling, meshlet occlusion culling, cluster
  compute culling and task command submission — [zeux/niagara](https://github.com/zeux/niagara)
- Scthe found per-meshlet backface cone culling gave "limited" gains and dropped it — [nanite-webgpu README](https://github.com/Scthe/nanite-webgpu) **[experience report]**

**(e) Full cluster-LOD DAG + streaming**
- vk_lod_clusters does continuous cluster LOD "inspired by Epic's Nanite", with RAM→VRAM streaming. For RT it builds CLAS
  and BLAS from the selected clusters. Features: hybrid renderer, path tracing, hit-based streaming, BLAS
  sharing/merging/caching, partitioned TLAS. Licence Apache-2.0 — [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)
- Zorah processing with `clusterlod.h` takes ~3m 45s on 16 cores (2026). `clusterlod.h` now provides `clodBuildHierarchy`
  (a BVH over the DAG for runtime selection) and `partition_sort` (Morton order for streaming locality) —
  [zeux redux](https://zeux.io/2026/09/30/billions-of-triangles-redux/)

**(f) Vendor / API paths (NVIDIA Mega Geometry, AMD DGF, and now DXR Clustered Geometry)**
- **DXR Clustered Geometry + PTLAS preview, 2026-10-28:**
  - Agility SDK 1.722.0-preview; clustered intrinsics need SM 6.10 (DXC v1.10.2605.37).
  - Hardware: NVIDIA "All RTX GPUs", "AMD Radeon™ RX 9000 series GPUs", Intel Arc B-series, WARP. "Support for some
    older raytracing GPUs is to be determined".
  - "Inline raytracing uses the corresponding clustered-geometry `RayQuery` flag".
  - PTLAS `UPDATE_INSTANCE` can swap a BLAS for LOD changes.
  - Samples: `D3D12RaytracingClusteredGeometry` and `D3D12RaytracingPartitionedTLAS` in DirectX-Graphics-Samples; spec
    `d3d/Raytracing2.md`.

  Source: [Microsoft DirectX blog, CLAS/PTLAS preview](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- RTXMG (NVIDIA RTX Mega Geometry):
  - Two paths: Cluster LOD (streams pre-baked clusters; Zorah, 70 GB download) and Cluster Tessellation (Catmull-Clark,
    "tessellated and displaced on the fly").
  - DX12 + Vulkan; on DX12 it uses "DXR clusters or NVAPI".
  - Needs an NVIDIA RTX GPU for the NVAPI/Vulkan paths, "10 GB VRAM recommended".
  - DXR clusters are experimental in the 1.722 preview and require Windows Developer Mode.

  Source: [NVIDIA-RTX/RTXMG](https://github.com/NVIDIA-RTX/RTXMG). Microsoft says RTXMG v2.2.0 "hasn't been tested on
  other vendors' GPUs yet" — [MS blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- AMD DGF:
  - The SDK is open source (encoder, CPU/GPU decoders, HLSL decompression), supports DX12/Vulkan, and v1.2 adds DGFS
    supercompression and a meshoptimizer-clustering sample.
  - Vulkan has `VK_AMDX_dense_geometry_format` for AS builds from DGF data.
  - Hardware-accelerated DGF is announced for "future" RDNA (reported as RDNA 5). On RDNA4 it is shader/software decode.

  Sources: [GPUOpen DGF SDK](https://gpuopen.com/dgf), [GPUOpen Vulkan DGF](https://gpuopen.com/learn/dense-geometry-format-amd-vulkan-extension/),
  [PCGH on RDNA 5 DGF](https://www.pcgameshardware.de/AMD-Radeon-Grafikkarte-255597/News/RDNA-5-Hardware-Beschleunigung-fuer-DGF-mit-mehr-Details-1483300/)
  (secondary press). I found no AMD statement of hardware DGF on RDNA4.
- Clustered RT needs 3 bytes per triangle of index input, because "the driver expects a specific input layout" —
  [zeux redux](https://zeux.io/2026/09/30/billions-of-triangles-redux/)

**(g) Out-of-core / CPU reference (pbrt-v4, Embree)**
- pbrt-v4 on Moana: 32,101 MB of system RAM during load, an early GPU memory snapshot of 1,156 MB on an RTX A6000, 72–97 s
  to first pixel — [Pharr, Moana GPU part 1](https://pharr.org/matt/blog/2021/07/25/moana-gpu-part-1). Pharr's BufferCache
  stored duplicate vertex/index buffers once and saved 4.9 GB on Moana — [Pharr, Moana GPU instances](https://pharr.org/matt/blog/2021/07/27/moana-gpu-instances.html)
  (search excerpt)
- Out-of-core GPU path tracing of Moana with spatially partitioned chunks streamed through a GPU geometry cache: "under 19
  minutes" for a solid-colour Moana on a 24 GB RTX 5000 with ~13 GB for the cache (39.3 M instances, 82.4 B instanced
  quads) — [Cal Poly thesis](https://digitalcommons.calpoly.edu/theses/2491) (search excerpt only; two Cal Poly theses
  appeared and I couldn't confirm which URL holds which number)

**(h) Displacement / tessellated clusters; region chunks**
- vk_tessellated_clusters: "dynamic tessellation with displacement that requires per-frame generation of clusters for ray
  tracing". It uses cluster templates per tessellation pattern (up to 11 segments per edge) and Vulkan
  `VK_NV_cluster_acceleration_structure`; Apache-2.0. Read `vk_animated_clusters` first —
  [vk_tessellated_clusters](https://github.com/nvpro-samples/vk_tessellated_clusters)
- In RTXMG the Zorah scene uses the Cluster LOD path. Tessellation is shown on the Amy Kitchen subdivision scene —
  [RTXMG](https://github.com/NVIDIA-RTX/RTXMG)
- Region chunks: see the Cal Poly out-of-core thesis under (g).

### Inferences (my estimates, not measured; the report writer should present them as rough)

The estimates below use these assumptions:
- BLAS sizes: zeux's compacted bytes/triangle.
- Shading data: plus ~20–30 B/triangle for vertex data and indices EV's shaders need (fp32 positions + normal/uv +
  32-bit indices).
- Usable VRAM: ~10–11 GB on 16 GB and ~5 GB on 8 GB, after textures, render targets and the OS.

| Option | Zorah on 16 GB (9070 XT) | Zorah on 8 GB (3070 Ti Laptop) | Student effort | What it teaches | Main limit |
|---|---|---|---|---|---|
| (a) Brute force + instancing + compaction | ~150 M unique triangles at ~70–80 B/tri → **under ~10 % of unique geometry**; instances are cheap (TLAS entries), so a subset region with full instancing works | ~150–200 M at Ampere's ~26 B/tri + data → also **~10 %** | Low (1–2 weeks once the loader handles the format) | BLAS compaction, instancing, memory accounting, TLAS scale (Zorah has roughly 16 k instances, derived from vk_lod_clusters' "Junkworld 2.0 M = about 125× Zorah") | Hard ceiling; the RDNA4 BLAS is ~2× the NVIDIA one |
| (b) Offline decimation + discrete LOD chains per instance, distance-selected on the CPU | The whole scene at a coarse fixed budget (e.g. 100–150 M triangles) fits; near detail is capped unless LOD0 of near meshes is streamed | Same idea, ~half the budget | Low–medium (2–4 weeks): meshoptimizer simplify + own binary format + per-instance LOD pick at TLAS build | Simplification error, LOD selection, stochastic LOD with instance masks | Popping (stochastic LOD fixes it but takes the instance-mask bits EV's M2w plan wants for ocean exclusion); big meshes (terrain/rock) need splitting, since one LOD per mesh is too coarse |
| (c) Proxy meshes for rays, full detail for primary hits | Only useful with a raster/visibility-buffer primary pass; EV's PT traces primaries too, so this would be a **hybrid**: primary rays against detailed geometry need it in a BLAS anyway, unless primaries come from a raster G-buffer (M8b real-time mode) | Same | Medium; needs (b) first | Proxy/shading mismatch (self-shadow artefacts, light leaks): exactly UE's fallback problems | Biased reference; doesn't fit a ground-truth path tracer, better for M8b real-time mode |
| (d) Meshlets without LOD | **No memory gain for RT**: meshlets reorder triangles but the BLAS still holds them all | Same | Low (1 week with meshopt_buildMeshlets) | Clusterization, bounds, cone culling (raster) | Pure groundwork; value is as the input format for (e)/(f) |
| (e) Full cluster-LOD DAG + streaming, **BLAS rebuilt from the selected clusters with plain DXR 1.1** | Plausibly the **full scene** (NVIDIA reaches it at ~1 GB geometry + ~1 GB AS), but plain-DXR BLAS rebuilds of large cuts are slow, so expect hitches and lower detail than CLAS | Same with smaller pools; zeux ran Zorah on an 8 GB 3050 with CLAS | High: months (see Q4) | DAG build, error metrics, cracks, GPU traversal, residency, async IO | Build cost of per-frame/periodic BLAS rebuilds without CLAS |
| (f) Cluster LOD + **DXR Clustered Geometry preview** (CLAS → BLAS, PTLAS) | Full scene: the design point of the API; **now runs on the 9070 XT** per Microsoft's list | Full scene at lower quality (RTX 30 is covered by "All RTX GPUs") | High (on top of e) + preview risk (SM 6.10, Agility 1.722-preview, Developer Mode, drivers) | Modern RT geometry pipeline, matches RTXMG / vk_lod_clusters | Preview API may change; tooling/PIX support unknown |
| (g) CPU reference (pbrt-v4 / Embree) | Not a GPU option; limited by system RAM (Moana needed ~32 GB in pbrt-v4; Zorah's 1.64 B unique triangles is far larger) | n/a | Low (exporter to pbrt-v4 scene format) | Ground truth images to compare EV against | Probably needs a decimated or subset Zorah unless the PC has a lot of RAM |
| (h1) Region chunks loaded by camera | Whatever fits in the cache budget around the camera at full detail; distant regions missing or replaced by (b) LODs | Smaller radius | Medium | Spatial partitioning, async loading, residency | Rays leave the loaded region (reflections, sky occlusion, GI) and hit nothing or a proxy, biasing the image |
| (h2) Tessellation / displaced clusters | Not applicable to Zorah's baked dense meshes; relevant for EV's ocean (M11 cluster-template ocean) | Same | High | Cluster templates, displacement | Wrong tool for Zorah |

- Order of value for a learner: (a) → (b) → (d) → (e) → (f). Each step reuses the previous one: (b)'s simplifier and
  binary format feed the DAG builder, (d)'s clusters are the DAG leaves, and (e)'s resident clusters are what (f) turns
  into CLAS.
- (c) and (h1) are shortcuts that bias a reference path tracer. They fit EV's later real-time mode (M8b) better than M3.
- (g) is cheap and worth having early as a ground-truth source for whichever subset EV can load (it fits EV's existing
  "M3 vs Mitsuba 3 / pbrt-v4" check).
- Because DXR Clustered Geometry lists RX 9000 support, the earlier assumption that Mega Geometry-style RT is NVIDIA-only
  (and so laptop-only for EV) no longer holds. Both EV GPUs are on the preview's hardware list.

### Gaps
- I found no measured DX12 numbers for plain-DXR BLAS rebuild times from per-frame cluster cuts (option e without CLAS).
  The "slow" judgement is an inference.
- Zorah's instance count is not stated directly: vk_lod_clusters says Junkworld's 2.0 M instances are "about 125 times
  as many instances as Zorah", which implies ~16 k instances (derived, not stated).
- Whether Assimp can read `EXT_meshopt_compression` glTF (the 2026 Zorah files use it) was not checked. If not, EV needs
  cgltf/fastgltf + meshoptimizer decoding for Zorah.
- No source for Embree or pbrt-v4 bytes/triangle at Zorah scale, or for the RAM on the developer's PC (which decides (g)
  and preprocessing feasibility).
- Whether the DXR clustered preview works on the 3070 Ti Laptop (Ampere) with current laptop drivers is not confirmed:
  "All RTX GPUs" is Microsoft's wording.
- PIX / RGP / Nsight support for clustered AS in the preview is unknown.

---

## Q2. Reference projects to read (API, licence, completeness, why they matter)

### Takeaway
For EV, the highest-value references are:
- **vk_lod_clusters** (complete Zorah-capable cluster LOD + streaming + path tracing; Vulkan; Apache-2.0);
- **meshoptimizer's `clusterlod.h`** (the DAG builder those samples use);
- **niagara** + its streams (how to build a GPU-driven renderer from scratch; MIT);
- **Microsoft's new DXR clustered geometry samples** (the exact DX12 API EV would use);
- **RTXMG** (DX12 path tracer over Zorah);
- the small DX12 student/hobby projects (GuilBlack's NaniteStyleClusterLOD, Nyx, SimNanite) as approachable,
  incomplete DX12 code.

### Cited Findings

| Project | API | Licence | Completeness / content | Why it matters for EV |
|---|---|---|---|---|
| [nvpro-samples/vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters) | Vulkan, `VK_NV_cluster_acceleration_structure`, mesh shaders, partitioned TLAS ext; Vulkan SDK ≥ 1.4.341.0, driver ≥ 572.16 | Apache-2.0 | Cluster LOD + RAM→VRAM streaming + CLAS/BLAS + path tracing + BLAS sharing/caching + PTLAS. Docs: `lod_generation.md`, `streaming.md`, `clas_allocation.md`, `blas_sharing.md`, `partitions_and_ptlas.md`. Limited test coverage and few OOM checks | The reference for exactly "Zorah in a path tracer". Uses a modified `clusterlod.h` |
| [meshoptimizer `demo/clusterlod.h`](https://raw.githubusercontent.com/zeux/meshoptimizer/master/demo/clusterlod.h) | API-agnostic C++ | MIT (meshoptimizer) | Single-header DAG builder + `clodBuildHierarchy` BVH; "not part of the core library", uses STL to stay readable ([zeux redux](https://zeux.io/2026/09/30/billions-of-triangles-redux/)) | Short enough to read whole; a student can either use it or re-implement it as a learning exercise |
| [zeux/niagara](https://github.com/zeux/niagara) + [YouTube playlist](https://www.youtube.com/playlist?list=PL0JVLUVCkk-l7CWCn3-cdftR0oajugYvd) | Vulkan 1.4, no third-party Vulkan code | MIT | 33 numbered episodes: meshlet/cluster culling, task submission, LOD, bindless, ray tracing, materials, shadows, "cooking geometry", descriptor heaps, opacity micromaps | The best "write it yourself from scratch" model, the same working style as EV |
| [Microsoft D3D12MeshShaders](https://github.com/microsoft/DirectX-Graphics-Samples/tree/master/Samples/Desktop/D3D12MeshShaders) | DX12 Ultimate | Repo LICENSE (MIT per my knowledge of the repo; not confirmed on the page) | Wavefront converter (meshlets via DirectXMesh), Meshlet Viewer, Meshlet Instancing, Meshlet Culling, Instancing Culling & Dynamic LOD Selection | DX12 meshlet basics in EV's API |
| DirectX-Graphics-Samples `D3D12RaytracingClusteredGeometry` and `D3D12RaytracingPartitionedTLAS` ([announced here](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)) | DX12, Agility 1.722.0-preview, SM 6.10 | Repo licence | Minimal API samples | The exact API for EV stage (f); spec `d3d/Raytracing2.md` |
| [NVIDIA-RTX/RTXMG](https://github.com/NVIDIA-RTX/RTXMG) | DX12 (DXR clusters or NVAPI) + Vulkan | LICENSE.txt (type not named on the page) | Cluster LOD streaming (Zorah) + cluster tessellation + HLSL reference path tracer + HiZ culling + BLAS sharing + DLSS-RR | A **DX12 HLSL path tracer over Zorah**, closest in API to EV; untested on non-NVIDIA per Microsoft |
| [vk_tessellated_clusters](https://github.com/nvpro-samples/vk_tessellated_clusters) | Vulkan | Apache-2.0 | Per-frame tessellated/displaced clusters with templates; read `vk_animated_clusters` first | Reference for EV's M11 cluster-template ocean, not for Zorah |
| vk_partitioned_tlas (listed as related in [vk_tessellated_clusters](https://github.com/nvpro-samples/vk_tessellated_clusters)) | Vulkan | (not checked) | "New extension to manage incremental TLAS updates" | PTLAS concepts for many instances |
| [Bevy virtual geometry](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14) (Rust/wgpu) | wgpu | Bevy is MIT/Apache (not checked here) | Raster only: DAG, two-pass occlusion, software raster, visibility buffer; BVH culling in 0.17 by others ([JMS55, fifth birthday](https://jms55.github.io/posts/2025-09-03-bevy-fifth-birthday)) | The best-documented hobby-scale journey (blog per release) |
| [Scthe/nanite-webgpu](https://github.com/Scthe/nanite-webgpu) | WebGPU | MIT | DAG via meshoptimizer+METIS (WASM), software raster, impostors, culling; no streaming, no visibility buffer | Small and readable; honest notes on simplification problems |
| [GuilBlack/NaniteStyleClusterLOD](https://guilblack.github.io/) (code linked from the article) | **DX12** + mesh shaders | Not stated | 2026 course project: `clusterlod.h` build, node hierarchy, GPU traversal with a task queue in HLSL (`TraversalRun.hlsl`); single mesh, NVIDIA-only tested; 1k dragons (~247 M polys) at ~1.5–1.7 ms vs 40–60 ms without | A **DX12 + HLSL** student implementation of exactly the traversal part |
| [Nyx](https://github.com/unitycoder/Nyx) (fork of moonlovelj/Nyx) | **DX12** SM 6.6, MiniEngine, mesh shaders | MIT (assets separate) | DAG/BVH traversal, indirect `DispatchMesh`, async page IO with LZ4 pages (256 KB), two-pass HZB culling, prebuilt Zorah cache; **no ray tracing** | The only DX12 hobby project found that streams Zorah |
| [SimNanite (ShawnTSH1229)](https://github.com/ShawnTSH1229/SimNanite) ([blog](https://shawntsh1229.github.io/2024/05/08/Simplified-Nanite-Virtualized-Geometry-In-MiniEngine)) | DX12 MiniEngine | Code licence not stated (blog CC BY 4.0) | METIS clusters, groups of 4–8, DAG serialized to disk, BVH traversal with persistent MPMC queue, HW + SW raster; no streaming or compression | Shows simplifications that work (global simplification, BVH instead of DAG traversal) |
| [Vulcanite (UPenn CIS 565)](https://github.com/bdwhst/Vulcanite) | Vulkan | (not checked) | Nanite builder, DAG builder, BVH cluster culling, visibility buffer | Student-project scale reference |
| [Carrot (jglrxavpok)](https://jglrxavpok.github.io/2024/04/02/recreating-nanite-runtime-lod-selection.html) | Vulkan | (not checked) | Blog series; CPU LOD selection first | Bug write-ups (see Q4) |
| [AMD DGF SDK](https://gpuopen.com/dgf) | DX12 + Vulkan | (open source; licence not checked) | Encoder, decoders, HLSL decompression, DGFS sample with meshoptimizer clustering | Compressed cluster storage that works on RDNA4 via shader decode |

- Falcor: I found nothing tying Falcor to cluster LOD or Zorah. It is not relevant for this topic beyond being a general
  path-tracing reference (no source fetched).

### Inferences
- Suggested reading order of code:
  1. Microsoft D3D12MeshShaders, Meshlet Viewer + Culling (API basics in DX12).
  2. niagara streams on meshlets/culling.
  3. `clusterlod.h` (the whole file).
  4. GuilBlack's DX12 traversal.
  5. vk_lod_clusters docs (`lod_generation.md` → `streaming.md` → `clas_allocation.md` → `blas_sharing.md`).
  6. Microsoft's clustered geometry sample + `Raytracing2.md`.
  7. RTXMG's Cluster LOD path for the DX12 HLSL path tracer side.
- Nyx's and RTXMG's prebuilt Zorah data and caches are proprietary formats. EV would still need its own converter, which
  is the learning goal anyway.

### Gaps
- I did not verify the licences of DirectX-Graphics-Samples, RTXMG (LICENSE.txt type), Vulcanite, Carrot, vk_partitioned_tlas
  or the DGF SDK on their pages.
- I found no AMD-authored DX12 cluster-LOD sample (AMD's relevant material is DGF). I found no complete open-source DX12
  hobby project combining a cluster DAG with ray tracing.

---

## Q3. Learning resources in reading order (meshlets → DAG LOD → streaming → RT clusters)

### Takeaway
Start with meshlet basics in DX12, then Karis 2021 (the canonical Nanite talk), then the hobby write-ups that turn it into
working code (jglrxavpok, GuilBlack, JMS55). Next come zeux's Zorah posts and the vk_lod_clusters docs for scale and
streaming. Finish with the clustered RT material (Microsoft blog + spec, RTXMG docs) and zeux's AS measurements. For the
non-DAG alternatives, add Lloyd's stochastic LOD article and Epic's Nanite fallback/RT docs.

### Cited Findings (in proposed order)
1. **Meshlets in DX12**: [Microsoft D3D12MeshShaders samples](https://github.com/microsoft/DirectX-Graphics-Samples/tree/master/Samples/Desktop/D3D12MeshShaders).
   Read the Meshlet Viewer, Meshlet Culling, then Dynamic LOD readmes.
2. **GPU-driven culling from scratch**: [niagara stream playlist](https://www.youtube.com/playlist?list=PL0JVLUVCkk-l7CWCn3-cdftR0oajugYvd).
   Topics include triangle culling, meshlet occlusion culling, cluster compute culling, LOD, bindless and ray tracing
   ([niagara README](https://github.com/zeux/niagara)).
3. **Canonical design**: Karis, Stubbe, Wihlidal, "A Deep Dive into Nanite Virtualized Geometry", SIGGRAPH 2021 Advances —
   [slides PDF](https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf),
   [course page](https://advances.realtimerendering.com/s2021/). The deck opens by ruling out voxels, subdivision
   surfaces, displacement maps and points before choosing triangles (per the search summary), which is useful context for
   Q1.
4. **Hobby walkthrough of the DAG**: jglrxavpok's "Recreating Nanite" series:
   - [cluster rendering (2023-12-07)](https://jglrxavpok.github.io/2023/12/07/recreating-nanite-cluster-rendering.html)
   - [LOD generation (2024-01-19)](https://jglrxavpok.github.io/2024/01/19/recreating-nanite-lod-generation.html)
   - [runtime LOD selection (2024-04-02)](https://jglrxavpok.github.io/2024/04/02/recreating-nanite-runtime-lod-selection.html)
5. **DX12 + HLSL traversal with `clusterlod.h`**: [GuilBlack, "Nanite-Style Hierarchical Meshlet LODs 101" (2026-04-19)](https://guilblack.github.io/)
6. **Experience over several releases**: JMS55 —
   - [Bevy 0.14 (2024-06-09)](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14), which has its own
     reading list: Karis 2021, Aaltonen & Hær SIGGRAPH 2015, Epic Nanite docs, UE 5.4 GPU-driven materials, Hable's
     visibility buffer series, The Forge visibility buffer, FidelityFX SPD
   - [0.15 (2024-11-14)](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15)
   - [0.16 (2025-03-27)](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16)
7. **Scale (Zorah preprocessing, compression, error metrics)**: [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/),
   [zeux 2026 redux](https://zeux.io/2026/09/30/billions-of-triangles-redux/)
8. **Streaming + CLAS memory management**: vk_lod_clusters docs `streaming.md`, `clas_allocation.md`, `blas_sharing.md`,
   `partitions_and_ptlas.md` (listed in the [README](https://github.com/nvpro-samples/vk_lod_clusters))
9. **AS memory facts**: [zeux, Measuring acceleration structures](https://zeux.io/2025/03/31/measuring-acceleration-structures/)
10. **Clustered RT in DX12**: [Microsoft CLAS/PTLAS preview blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
    → spec `DirectX-Specs/d3d/Raytracing2.md` → [RTXMG ClusterLOD.md](https://github.com/NVIDIA-RTX/RTXMG/blob/main/docs/ClusterLOD.md)
11. **Displacement clusters (for the ocean, M11)**: [vk_tessellated_clusters](https://github.com/nvpro-samples/vk_tessellated_clusters),
    [RTXMG ClusterTess.md](https://github.com/NVIDIA-RTX/RTXMG/blob/main/docs/ClusterTess.md)
12. **Alternatives**: [Lloyd et al., stochastic LOD in DXR](https://developer.nvidia.com/blog/implementing-stochastic-lod-with-microsoft-dxr);
    [Epic Nanite technical details (fallback + RT sections)](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-technical-details);
    [Pharr's Moana GPU series](https://pharr.org/matt/blog/2021/07/25/moana-gpu-part-1)
13. **Compressed geometry**: [AMD DGF open standard article](https://gpuopen.com/learn/amd-dgf-an-open-geometry-compression-standard/),
    [Solving the dense geometry problem](https://gpuopen.com/learn/problem_increasing_triangle_density/)

### Inferences
- For a student who writes everything: read items 3–5 before writing the DAG builder, and item 7 before trying the real
  Zorah file. Zorah is a data-engineering problem (RAM, parallel preprocessing, compression) as much as a rendering one.

### Gaps
- I couldn't extract exact slide numbers for the Karis deck sections (cluster DAG, error / LOD selection, streaming) or
  episode numbers for the niagara meshlet streams. The developer should skim the deck's section headers. The niagara
  README lists episode topics in order.
- The other researchers' notes cover a peer-reviewed paper on LOD for ray tracing; I didn't search for one.

---

## Q4. Experience reports from hobbyists / indies who built Nanite-like systems

### Takeaway
Hobbyists say a basic meshlet LOD hierarchy is "quite easy to get working", but quality and performance take months.
The recurring hard parts:
- DAG quality (clusters that won't simplify, multiple roots);
- error metrics (monotonic parent error, groups sharing bounds and error);
- GPU traversal (DAG traversal is too complex, so a BVH over groups is used);
- occlusion culling.

Burnout appears in at least one long-running project.

### Cited Findings
- **JMS55 (Bevy)** **[experience report]**:
  - Worked "for several months" before 0.14. The occlusion culling shader was "written and rewritten it several times",
    "very performance and bug sensitive".
  - The QEM error is "a somewhat meaningless value"; "Perceptual simplification is very much an unsolved problem"; most
    meshes failed to reduce to a single root.
  - Failed ideas: CPU per-cluster uploads (~7.63 ms PCIe), last-frame per-cluster visibility (conflicts with LOD
    changes), NaN dummy-triangle padding, one multi-draw per cluster.
  - Bug: floor instead of ceil for the depth pyramid mip.

  Source: [Bevy 0.14 post](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14)
- JMS55, 0.16 **[experience report]**:
  - DAG quality is "the most important part of virtual geometry (and the hardest to get right)".
  - Switched to METIS because meshoptimizer's meshlets optimize for culling/vertex reuse, not minimal shared vertices.
    Tiny "<10 triangles meshlets ... get 'stuck'"; fixed with METIS UFactor 1 and a partition-count undershoot.
  - Culling was "the biggest bottleneck".
  - The work came after a break "due to burnout".

  Source: [Bevy 0.16 post](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16). BVH culling was later
  done by other contributors and the author stepped back ([Bevy fifth birthday](https://jms55.github.io/posts/2025-09-03-bevy-fifth-birthday)).
  Note: meshoptimizer has since added `meshopt_partitionClusters`, and zeux fixed a too-many-roots issue in it ([zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)).
- **Scthe (nanite-webgpu)** **[experience report]**:
  - "Meshlet LOD hierarchy is quite easy to get working", doing it efficiently "will be a pain".
  - Jinx simplification stalled, so multiple DAG roots were allowed, and "a lot of meshlets did not reduce triangles that
    much".
  - Projected simplification error "is not a great metric for Nanite".
  - Freezing culling can make "10+ million 1 px-sized ... triangles" fullscreen.
  - Recommends building the simpler GPU-driven steps first.

  Source: [README](https://github.com/Scthe/nanite-webgpu)
- **jglrxavpok (Carrot)** **[experience report]**:
  - Clusters with `parentError == selfError` never render, so the max child error is added to the parent (monotonic
    errors).
  - Meshlets in a group must share error and bounds or you "expect missing meshlets, or overlapping meshlets!".
  - Fixed error projection using the wrong camera position, and fixed cluster bounds.
  - CPU LOD selection "not performant at all".

  Source: [runtime LOD selection](https://jglrxavpok.github.io/2024/04/02/recreating-nanite-runtime-lod-selection.html)
- **SimNanite (DX12 MiniEngine)** **[experience report]**:
  - "it was too complicated to traverse to DAG in the compute shader", so they switched to BVH traversal.
  - Simplified the mesh "globally rather than ... per cluster" to avoid LOD cracks.
  - Slow mesh building led to an on-disk DAG cache. No streaming.

  Source: [blog](https://shawntsh1229.github.io/2024/05/08/Simplified-Nanite-Virtualized-Geometry-In-MiniEngine)
- **GuilBlack (DX12 course project, 2026)** **[experience report]**: an "entry" level implementation, not suited for
  production; single mesh, NVIDIA-only testing — [article](https://guilblack.github.io/)
- **zeux (Zorah preprocessing)**:
  - The first baseline took ~30 min and ~180+ GB RAM.
  - Got down to ~2.5–3 min by:
    - parallelizing across meshes, largest first;
    - reindexing (source meshes had 90 M vertices for 30 M triangles);
    - avoiding O(vertex_count) work per call;
    - Morton-sorting triangles;
    - per-thread arenas on Windows;
    - memory-mapping inputs;
    - a memory limiter.

  Source: [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- **vk_lod_clusters known issues**: occlusion culling "can cause artifacts during fast motion"; few OOM checks —
  [README](https://github.com/nvpro-samples/vk_lod_clusters)
- UE users report RT shadow artefacts when the RT fallback differs from the Nanite mesh (the proxy mismatch of option c) —
  [UE forum](https://forums.unrealengine.com/t/nanite-and-path-tracing/560698) **[experience report]**

### Inferences
- Plausible time for this developer, building everything themselves with tutoring alongside the M-track: weeks for
  (a)/(b)/(d), and 2–4+ months for a working DAG + traversal + streaming. That is consistent with JMS55's "several
  months" for a raster-only first version. Clustered RT (f) adds more on top, but less than the DAG itself, because
  Microsoft's samples cover the API.
- A path tracer avoids some raster-side pain (software raster, visibility buffer, two-pass occlusion culling, overdraw).
  It adds RT-specific work instead:
  - LOD selection for secondary rays (off-screen geometry must be resident too);
  - per-frame AS builds;
  - shading-normal / geometry mismatches between LOD levels and rays.
- Common bug classes to plan debug views for:
  - cracks (group borders not locked, groups not sharing error/bounds);
  - holes or overlap from a non-monotonic error;
  - popping (thresholds too large, no hysteresis);
  - clusters stuck at high detail (bad partitioning);
  - streaming stalls (synchronous IO, no fallback to the parent LOD while loading).

### Gaps
- No hobbyist report found on ray tracing a self-built cluster DAG with DXR, and no time estimates from anyone combining
  RT + DAG + streaming outside NVIDIA/Epic.
- Explicit "what I would do differently" statements are scarce. JMS55's planned changes and Scthe's "build simpler
  GPU-driven steps first" are the closest.

---

## Q5. A staged milestone sequence for EV and where it fits in the roadmap

### Takeaway
Treat Zorah as a side track ("Z") that starts after M3 has a working reference path tracer and S0's loader fixes. Each
stage is useful on its own and ends in a measurable result:
- Z0: memory accounting;
- Z1: brute force on a subset;
- Z2: offline LOD chains;
- Z3: clusters;
- Z4: cluster DAG with CPU cut and plain-DXR BLAS rebuilds;
- Z5: streaming;
- Z6: DXR clustered geometry / PTLAS on both GPUs;
- Z7 (optional): tessellated clusters for the ocean.

M8a (bindless heap) and a GPU material table are prerequisites before many-mesh scenes. A CPU/pbrt-v4 reference on
subsets gives ground truth throughout.

### Cited Findings (facts the staging depends on)
- EV already has DXR 1.1 inline RayQuery, one BLAS per mesh, a TLAS per frame and an Assimp loader. M3 adds a GPU material
  struct and texture table, S0 adds the loader fixes, M8a the persistent bindless heap with SM 6.6
  `ResourceDescriptorHeap[]`, and M11 the cluster-template ocean (EV `docs/path-tracing/plan.md`, Roadmap table, read
  locally).
- DXR clustered geometry needs Agility 1.722.0-preview + SM 6.10 (EV is on 1.620.x / SM 6.6 minimum) and works with
  inline RayQuery through a flag — [MS blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/); RTXMG notes
  Windows Developer Mode is required for the preview — [RTXMG](https://github.com/NVIDIA-RTX/RTXMG)
- Zorah processing needs large RAM (45–58 GB in zeux's runs) — [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/).
  Nyx recommends 48 GB+ — [Nyx](https://github.com/unitycoder/Nyx)
- The 2026 Zorah files use `EXT_meshopt_compression` — [zeux redux](https://zeux.io/2026/09/30/billions-of-triangles-redux/)
- vk_lod_clusters does not stream textures; it caps them instead — [README](https://github.com/nvpro-samples/vk_lod_clusters)

### Inferences (proposal; the developer decides, per EV's "ask now or skip" rule for optional items)

| Stage | Build (developer writes it, Claude tutors) | Prerequisites | Verify / measure |
|---|---|---|---|
| **Z0** Memory accounting + scene stats | Panel showing per-BLAS pre/post-compaction size (`EmitRaytracingAccelerationStructurePostbuildInfo`), vertex/index bytes, instance count, VRAM budget (`IDXGIAdapter3::QueryVideoMemoryInfo`) | M1 (done) | Bytes/triangle on the 9070 XT and the 3070 Ti vs zeux's 47.9 / 25.7 table on Bistro or Sponza |
| **Z1** Brute force on a subset + BLAS compaction + instancing | Compaction pass; instance reuse (one BLAS per unique mesh, many TLAS instances); an offline converter (cgltf/fastgltf + meshopt decode) cutting a spatial subset of Zorah to EV's own binary format, since Assimp on a 32–70 GB meshopt-compressed glTF is unlikely to work | S0 loader, M3 materials, M8a bindless (many buffers), or one big global vertex/index buffer with offsets | Largest subset that fits on each GPU; time-to-first-pixel; pbrt-v4 render of the same subset as reference (option g) |
| **Z2** Offline LOD chains + per-instance distance LOD | meshoptimizer simplify (error-based, permissive, attribute-clamped); 4–6 LODs per mesh; CPU picks the LOD per instance at TLAS build (projected error from distance); optional stochastic LOD with instance masks (conflicts with the M2w ocean mask use, pick bits deliberately) | Z1 | Whole Zorah at a fixed triangle budget on 16 GB and 8 GB; FLIP vs the full-detail subset; popping measured with M8c's flicker metric on a camera path |
| **Z3** Clusters (meshlets) without LOD | `meshopt_buildMeshlets` / clusterization; cluster debug view (colour by cluster); bounds | Z1 | Same image as Z1 (pixel-identical traced depth); cluster stats; no memory gain expected for RT, by design |
| **Z4** Cluster-LOD DAG (offline) + CPU LOD cut + plain-DXR BLAS from the cut | Own DAG builder following Karis + `clusterlod.h` (or use it and re-implement parts); group-shared error/bounds, monotonic error; BVH over groups (`clodBuildHierarchy`-style); cut chosen per frame or every N frames on the CPU, BLAS rebuilt from the selected clusters' triangles | Z3; preprocessing machine RAM | Crack view (colour by LOD/group), error-threshold slider, no holes in a furnace-style test; BLAS rebuild ms per GPU; quality vs Z2 at equal memory |
| **Z5** Streaming | Page format on disk (cluster groups, Morton-sorted), async IO (DirectStorage optional), residency + LRU, request feedback from the cut (and from ray hits for secondary rays, like vk_lod_clusters' hit-based streaming), parent fallback while pages load | Z4 | Fly-through without stalls; IO MB/s; frames until full detail after a jump; pool-size vs quality curve on 16 GB and 8 GB |
| **Z6** DXR Clustered Geometry + PTLAS | Agility 1.722-preview + SM 6.10 build config (kept separate from the stable build); CLAS per resident cluster, BLAS from CLAS lists, PTLAS updates; RayQuery clustered flag | Z5; preview drivers on both PCs; Developer Mode | Build time vs Z4's triangle BLAS rebuilds; trace ms; memory vs zeux's 880 MB CLAS figure; same image as Z4 |
| **Z7** (optional) Tessellated / template clusters | Ocean as displaced cluster templates (ties into M11 "cluster-template ocean") | Z6 | Ocean refit/rebuild cost vs M2's BLAS refit path |

- Placement: Z0–Z1 could run right after M3 + S0, because they also help M8c's "scale test (Sponza → Bistro)" and the
  stress scenes (San Miguel). Z2 can follow at any time. Z4–Z6 are large and fit after O1 (or after M5), so they don't
  displace the spectral and real-time core.
- M8a (bindless heap) should come before Z1 if EV keeps per-mesh buffers. Otherwise one global geometry buffer indexed by
  offsets avoids it, and that is the layout the cluster stages want anyway.
- Textures: Zorah's textured version is huge. Plan a texture cap or a geometry-only/white-material mode first (as
  vk_lod_clusters does with its texture cap). Texture streaming is a separate topic.
- Measurement throughout: the M8c harness (EXR dumps, FLIP/relMSE, flicker) is the natural tool for LOD quality and
  popping. The CPU/pbrt-v4 reference (option g) on subsets gives ground truth independent of EV's LOD choices.

### Gaps
- The developer's PC RAM and disk space decide whether full-Zorah preprocessing is possible locally. Not known from the
  sources I read.
- Not checked: preview driver availability and stability for the RX 9070 XT and the RTX 3070 Ti Laptop under Agility
  1.722-preview, and PIX support for clustered AS.
- No source compares plain-DXR BLAS rebuild cost (Z4) against CLAS builds (Z6) on the same data. Z6's benefit should be
  measured, not assumed.
