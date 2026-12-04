# Solis engine (VrKosachev/Solis) as a reference for Zorah, geometry streaming and meshlets

Snapshot read: commit `8a2fbec0442c14cb113278f37a6092e715c6be6e` on `main` (2026-12-01), shallow clone, read only (nothing built or run). Code links below use base `B` = https://github.com/VrKosachev/Solis/blob/8a2fbec0442c14cb113278f37a6092e715c6be6e/ . Tags: **[code]** = verified in source; **[README]** / **[blog]** = author claim only; **[inference]** = my reasoning.

## What is Solis (author, API, licence, activity, maturity, build, GPUs)?

### Takeaway
Solis is one developer's C++ hobby engine (Vladimir Kosachev). It has a Vulkan + DX12 RHI and MIT licence since 1 Dec 2026, about 150 commits, 26 stars and no issues. The Nanite-style meshlet pipeline and streaming are recent work (Feb to Nov 2026). It is NVIDIA-centric: DLSS, RTXDI and NRD, with nothing showing it was ever tested on AMD.

### Cited Findings
- Description: "C++ engine with a bindless RHI (Vulkan, Direct3D 12), frame graph, deferred PBR, HLSL, ray tracing, geometry streaming, DLSS". Stats on 2026-12-02: 26 stars, 5 forks, MIT, homepage vrkosachev.com/blog/solis — [gh repo view](https://github.com/VrKosachev/Solis)
- Licence: MIT, "Copyright (c) 2026 Vladimir Kosachev". The LICENSE file was only added in the last commit, "Create LICENSE", 2026-12-01. Before that the repo had no licence, so code may be read and copied with attribution only from that commit on — [LICENSE](https://github.com/VrKosachev/Solis/blob/main/LICENSE); [commits](https://github.com/VrKosachev/Solis/commits/main)
- History [code/git]: about 150 commits (100 + 50 via the GitHub API). Commit authors are "Vladimir Kosachev" and "Vovan675" (the README still clones from `github.com/Vovan675/Solis`). Milestones:
  - Initial commit 2024-02-26.
  - DX12 renderer and RHI 2025-03-01.
  - "WIP Meshlets: Added Mesh Shader and Compute based Meshlets rendering" 2026-02-07.
  - "Meshlet Hierarchy (Continuous LODs)" 2026-02-12.
  - "Meshlets Hierarchy Streaming, GLTF fast loading, new mesh format" 2026-04-20.
  - "New Two Pass occlusion culling" 2026-04-24.
  - Renamed to Solis 2026-09-08.
  - "Meshlet vertex positions quantization" 2026-11-06.
  - "Meshlet 1 byte indices encoded using meshopt" 2026-11-07.
  - "Meshlet streaming by pages (128kb, 64 for root)" 2026-11-10.
  - README sections on meshlet LOD and Zorah copies 2026-11-24.
  
  Source: [commits](https://github.com/VrKosachev/Solis/commits/main)
- Open or closed GitHub issues: none (the API returned an empty list) — [issues](https://github.com/VrKosachev/Solis/issues)
- Author blog page: "Vladimir Kosachev, Graphics Programmer", posted 2026-06-04, updated 2026-11-30. It repeats the README, names no GPU and gives no FPS — [blog](https://vrkosachev.com/blog/solis)
- Languages: C++ (about 1.94 MB), HLSL (about 211 KB), plus Lua (premake) and Python tools — [gh repo view](https://github.com/VrKosachev/Solis)
- Build [README]: "Windows only for now. Using premake5 and Visual Studio … Needed Vulkan SDK and a GPU with mesh shader and ray tracing support". Heavy assets come from releases via `download_assets.bat` — [README](https://github.com/VrKosachev/Solis#building)
- DX12 device [code]: created at `D3D_FEATURE_LEVEL_12_2` (`Engine/src/RHI/DX12/DX12DynamicRHI.cpp` L66). Shaders compile as `*_6_6`, including `ms_6_6` and `as_6_6` (`Engine/src/RHI/ShaderCompiler.cpp` L121-142). Vulkan requires `VK_EXT_mesh_shader` (`Engine/src/RHI/Vulkan/Device.cpp` L114) — [B]+paths
- NVIDIA dependencies [code]: the submodules are RTXDI, NRD, NVIDIA MathLib, ShaderMake, PhysX, glm and meshoptimizer. DLSS comes through Streamline — [.gitmodules](https://github.com/VrKosachev/Solis/blob/main/.gitmodules)
- No NVAPI, no `VK_NV_cluster_acceleration_structure`, no DirectStorage and no VRAM-budget query (`QueryVideoMemoryInfo` / `VK_EXT_memory_budget`) anywhere in `Engine/src` [code, grep]. RTX Mega Geometry is listed under "Coming next" — [README](https://github.com/VrKosachev/Solis#coming-next)
- Tests: there are no unit or integration test files in `Engine/src` [code, glob]. Validation is visual, plus a Mitsuba 3 ground-truth bridge (`tools/mitsuba/`) — [README](https://github.com/VrKosachev/Solis#other-features)

### Inferences
- MIT makes it legally fine for EV to adopt ideas or code with attribution. But the licence is one day old, and much of the meshlet pipeline is derived from MIT/Apache sources: meshoptimizer `clusterlod.h` and nvpro `vk_lod_clusters`, which the shader names as its reference. Learning from the originals is often the cleaner route.
- Maturity: an "experimental" solo engine (its own word). The streaming system is three weeks old at snapshot time.
- AMD: nothing in the repo or blog claims AMD or RDNA testing. The NVIDIA middleware (DLSS via Streamline) is optional ("Make streamline dlls optional", 2025-08-25). RTXDI and NRD are vendor-agnostic HLSL. So in principle it could run on AMD, but that is unverified (see the wave32 risk below).

### Gaps
- Which GPU the author uses (blog and README are silent; the screenshot overlay shows no adapter name).
- Whether it has ever run on AMD, Intel or the Vulkan backend with streaming on. There are no posts, videos or Reddit/X threads about Solis that web searches could find.

## Does it really load Zorah? How (release, conversion, format, counts, VRAM, performance, screenshots)?

### Takeaway
Yes. Solis imports NVIDIA's public Zorah glTF (`zorah_main_public.v2.gltf`) with its own multithreaded cgltf + meshoptimizer importer into a baked `.mesh` file, then streams it. The path is hard-coded to the author's `E:` drive. The importer strips every entity larger than 100 units and every "Fog" entity. The "36 copies in 1 GB VRAM" claim is README-only: the code in the repo loops 1x1. The single screenshot shows 91 FPS at 1280x720 with no GPU named.

### Cited Findings
- [code] Zorah is a hard-coded editor test scene. `AssetManager::getModelAsset("E:/nv_samples/zorah_scene/zorah_main_public.v2.gltf")` sits inside `for x<1, y<1` loops with a `x*20 / y*20` offset. The previous path, `zorah_main_public.gltf`, is commented out. `remove_large_subentities` destroys any child whose bbox exceeds 100 on any axis or whose name contains "Fog" — `Engine/src/Editor/EditorDefaultScene.h` L144-188 ([B]Engine/src/Editor/EditorDefaultScene.h#L144-L188)
- [code] `download_assets.bat` / `tools/get_assets.py` never mention Zorah (grep). The scene must be downloaded separately from NVIDIA — [B]tools/get_assets.py
- [README] "One copy of NVIDIA's Zorah scene is ~10 GB as glTF and ~70 GB once baked into meshlets and LODs - the engine packs 36 copies into a single world and renders it using up to 1 GB of VRAM" — [README](https://github.com/VrKosachev/Solis#geometry-streaming)
- Conflicting size: NVIDIA's vk_lod_clusters lists Zorah geometry-only `zorah_main_public` at about 35 GB, and textured `zorah_textured_public` at about 130 GB with render cache — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters). zeux reports 36.1 GB on disk, 1.64B triangles (18.9B with instancing), mostly position-only meshes — [zeux.io](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/). Solis's importer decodes `EXT_meshopt_compression` buffer views (`ensure_meshopt_decompressed`, `Engine/src/Assets/GltfImporter.cpp` L28-100) [code].
- [code] The "1 GB VRAM" figure matches the fixed streaming pool: `POOL_PAGE_COUNT = 8192; // 128kb * 8193 = 1 GB` (`Engine/src/Rendering/GeometryStreaming.cpp` L13). The pool does not include root pages, LOD metadata, textures, G-buffers or RT data, so "up to 1 GB" means geometry pool only.
- [code] Conversion path, `GltfImporter::import` (`Engine/src/Assets/GltfImporter.cpp` L417-686):
  - Parses with cgltf and memory-maps the .bin buffers (L431-445).
  - Deduplicates meshes by key.
  - Sorts jobs biggest-first.
  - Turns meshlets on automatically when total vertices exceed 1,000,000 (`AUTO_MESHLET_VERTEX_COUNT`, L397, L516-522).
  - Runs `hardware_concurrency()` worker threads. Each takes the biggest job if it fits a RAM budget, otherwise the smallest. The budget is available RAM minus 1 GB, with the estimate "4 × vertex+index bytes" (L505, L549-595).
  - Per primitive it decompresses, extracts vertices, deduplicates, and releases the mapped pages (`DiscardVirtualMemory`).
  - It then calls `MeshletBuilder::build` and streams each mesh block into one output `.mesh` file under a mutex (L604-644).
- [code] Runtime load: the `.mesh` file is memory-mapped (`MeshSerializer::load`, `model->mesh_file_memory.open`, `Engine/src/Assets/MeshSerializer.cpp` L284-287). Meshlet meshes only upload LOD metadata at load (`Mesh::initMeshleted` → `uploadMeshletMetadata`, `Engine/src/Rendering/Mesh.cpp` L17-56). Page data stays in the mapped file until streamed.
- [screenshot `.github/images/zorah-copies.png`] Overlay shows:
  - "FPS: 91 (10.88 ms)", "Render: 1280 x 720", "Output: 1280 x 720".
  - "Triangles: 24851486", "Vertices: 9335709".
  - A grid of many Zorah building clusters floating in the sky, with no terrain (consistent with the >100-unit filter) and untextured materials.
  
  No GPU is named — [image](https://github.com/VrKosachev/Solis/blob/main/.github/images/zorah-copies.png)
- [blog] No FPS, GPU or VRAM measurements beyond the README text — [blog](https://vrkosachev.com/blog/solis)

### Inferences
- The "36 copies" demo was presumably made by editing the hard-coded loop locally. The committed code renders one copy. It works as instancing of the same meshes: `registerMesh` is per mesh, not per instance, so 36 copies do not need 36x pages unless many are seen up close.
- Removing all entities larger than 100 units likely drops Zorah's terrain and other large or atmospheric pieces. That is a significant simplification of the "real" scene.
- 24.85M triangles at 720p (about 0.92M pixels) is far more than a 1-pixel error target would suggest. The counter probably sums all views (shadow cascades, both culling passes) or the threshold used was larger. This is not resolvable from the repo.
- The "~10 GB glTF" figure may refer to a meshopt-compressed "v2" repack of Zorah, which the importer supports. I could not find NVIDIA documentation of a `.v2.gltf`, so treat it as unverified.

### Gaps
- GPU model, driver, API backend (DX12 or Vulkan) and VRAM totals used for the screenshot or the 36-copy claim.
- Import time for Zorah and the real size of the baked `.mesh` (the README says about 70 GB; no log is in the repo).
- What `zorah_main_public.v2.gltf` exactly is and where it is published.

## Geometry pipeline: meshlets, LOD DAG, error metric, runtime LOD, culling, mesh shaders vs compute, visibility buffer, software raster

### Takeaway
The build is meshoptimizer's `clusterlod.h` (zeux's DAG builder), plus Solis's own position quantization, page packing and an 8-wide BVH over LOD groups. The runtime is a port of NVIDIA vk_lod_clusters' persistent-thread traversal. It does sphere-based screen-space error LOD, AABB frustum culling and two-pass HiZ occlusion. Raster uses a mesh shader with one meshlet per group, or a per-meshlet `DrawIndirect` vertex-shader fallback, into a classic deferred G-buffer. There is no visibility buffer, no software raster and no cone/backface culling, despite the README.

### Cited Findings
- [code] DAG build uses `#define CLUSTERLOD_IMPLEMENTATION #include "clusterlod.h"` (meshoptimizer `demo/clusterlod.h`, included via `premake5.lua` L31-32; submodule commit `9e1f07b`). The `clodConfig` comes from `clodDefaultConfig(settings.meshlet_max_triangles)` with:
  - `max_vertices` from settings
  - `partition_spatial = true`
  - `partition_sort = true`
  - `partition_size = 16`
  - `simplify_dilate_borders` for two-sided materials
  
  Attribute weights: normal 0.5, tangent 0.01, UV 1.0, with UVs protected via `attribute_protect_mask`. `clodBuild` fills a callback per group: center, radius, error, plus per-cluster `refined` group id — `Engine/src/Rendering/MeshletBuilder.cpp` L301-414 ([B]Engine/src/Rendering/MeshletBuilder.cpp#L301-L414)
- [code] Default import settings are `meshlet_max_vertices = 128` and `meshlet_max_triangles = 128` (editable 32-256) — `Engine/src/Assets/ModelImportSettings.h` L26-34. The README says "~64 vertices / ~124 triangles" [README], so the code defaults and the README disagree.
- [code] Error metric is clusterlod's simplification error stored per group (`lod_group.error = group.simplified.error`). Runtime test in `streaming.h`:
  - `getError = error / max(distance(center, camera) - radius, z_near)`.
  - Compared against `error_threshold = 2 * LOD_ERROR_PIXELS / (proj[1][1] * render_height)`, with `LOD_ERROR_PIXELS` default 1.0 (a CVar injected as a shader define).
  - Instance scale is applied as the max axis scale.
  
  Source: `Engine/shaders/gpu_driven/streaming.h` L5-46 ([B]Engine/shaders/gpu_driven/streaming.h)
- [code] The hierarchy over the DAG is built after clusterlod. Every LOD group becomes a leaf `LodNode`. Levels are clustered with `meshopt_spatialClusterPoints` into `NODE_WIDTH = 8` parents. Parent sphere = `meshopt_computeSphereBounds` of the children; parent error = max of children ("conservative"), up to a single root — `MeshletBuilder.cpp` L424-489
- [code] Per-meshlet position quantization:
  - One power-of-two scale per mesh (`calc_position_scale`, starting from about 7 bits per average LOD0 meshlet and limited to 16 bits via `meshopt_computePositionExponent`).
  - Per-meshlet `bound_min`, with per-axis bit counts packed in `position_bits`.
  - Bit-packed offsets (`write_positions`).
  
  Source: `MeshletBuilder.cpp` L13-79, L266-290
- [code] Triangles are stored on disk as `meshopt_encodeMeshlet` and decoded on the CPU at upload into 1-byte local indices (`fill_page`, `meshopt_decodeMeshlet`) — `MeshletBuilder.cpp` L292; `GeometryStreaming.cpp` L37-66
- [code] Traversal is `meshlet_traverse.hlsl`, headed "Reference: NVIDIA vk_lod_clusters". It is a persistent-threads producer/consumer queue: `PERSISTENT_THREAD_GROUPS = 512` of `THREADGROUP_SIZE` 32, a queue of up to 2^22 items, and `globallycoherent` buffers. Wave-packed subtask distribution is "magic from nvidia sample". Node items descend while the child is "too coarse"; leaf nodes enqueue the group only if its pages are resident (`requestGroupPages`). For each meshlet in a group, it is selected if it is not most-detailed and its `refined_group` is either not resident or already fine enough. That is the DAG cut, with a fallback to coarser data when finer pages are missing — `Engine/shaders/gpu_driven/meshlet_traverse.hlsl` L50-189, L208-356 ([B]Engine/shaders/gpu_driven/meshlet_traverse.hlsl)
- [code] Culling has three parts:
  - Instance culling pass (`meshlet_cull_instances.hlsl`).
  - Per-meshlet AABB frustum test (8 projected corners, `getFrustumCullData`) plus a HiZ test (4x4 samples at a chosen mip, reverse-Z aware) — `Engine/shaders/gpu_driven/culling.h` L74-261; `meshlet_common.h` L12-33.
  - Grep for cone/backface in `shaders/gpu_driven`, `gbuffer.hlsl` and `meshlet_vertex.h` found no normal-cone or backface cluster culling. The README/blog claim "frustum + backface + occlusion" ([README](https://github.com/VrKosachev/Solis#gpu-driven-culling)).
- [code] Two-pass occlusion, `MeshletPass::addMainCullingPasses` / `addFixCullingPasses`:
  - Pass 1 culls against the previous frame's HiZ.
  - Occluded instances and meshlets are appended to lists.
  - The "fix" pass re-tests them against the new HiZ with indirect dispatch.
  
  Source: `Engine/src/Renderers/MeshletPass.cpp` L32-56, L295-366
- [code] Raster:
  - Mesh shader `MSMainMeshlet`: `[NumThreads(32,1,1)]`, outputs up to 128 vertices and 128 triangles, one meshlet per group, no amplification shader (`Engine/shaders/gbuffer.hlsl` L68-99). It is dispatched with `DispatchIndirect` args `uint3(visible_count, 1, 1)` (`Engine/shaders/gpu_driven/build_indirect_args.hlsl` L15-21).
  - Fallback `VSMainMeshlet`: one `DrawIndirect` per meshlet, `vertex_count = tris*3` (`meshlet_common.h` L46-61; `gbuffer.hlsl` L101-120), selected by the `render_meshlets_mesh_shaders` CVar.
  - Output is a deferred G-buffer. No visibility buffer and no software rasterizer exist.
- [README] "mesh shader rasterization (with a compute fallback)". In the code the "compute fallback" is compute traversal + vertex-shader indirect draws, not compute raster [code, above].

### Inferences
- **wave32 assumption (risk on AMD).** `processAllSubTasks` builds 32-bit lane masks (`1u << rel_start_in_run`, and `lane_index >= 31 ? 0xFFFFFFFF`) with groups of 32 threads (`meshlet_traverse.hlsl` L208-264). If a driver runs this compute shader as wave64 (possible on RDNA), `WaveGetLaneCount() = 64` with only 32 live lanes. Half of each run's slots would then go unprocessed and the masks would overflow. There is no `[WaveSize(32)]` attribute. EV on an RX 9070 XT would need to force wave32 (SM 6.6 `[WaveSize(32)]`) or rewrite the packing for any lane count.
- **Persistent-threads spin loops** rely on all 512 groups making forward progress. D3D12 and Vulkan do not guarantee that. It works on NVIDIA and is probably fine when everything is resident, but it is a known portability hazard.
- **DX12 mesh dispatch limit.** D3D12's DispatchMesh limits each dimension to 65535 groups. A 1D `visible_count` above about 65k meshlets (the screenshot's 24.8M triangles would be about 200k meshlets if in one view) would exceed that. Either the demo used Vulkan/NVIDIA (larger `maxMeshWorkGroupCount[0]`) or the counter sums several views. Unverified; worth noting for EV, which is DX12-only.
- Mesh shader output arrays are fixed at 128 while import settings allow up to 256 vertices or triangles, so non-default settings would break the MS path.

### Gaps
- Whether LOD selection also drives the shadow cascades. Each cull view has its own `view_id`, but the LOD error uses `culling_camera_position`; I did not trace shadow view setup in full.
- No performance numbers per pass are published (Tracy per-pass stats exist in code, but no results).

## Streaming: what, page size, residency/feedback/eviction, IO, memory budget

### Takeaway
Only meshlet geometry is streamed, not textures. It uses fixed 128 KB pages (a 64 KB root page per mesh stays pinned), a GPU page table, GPU-written request lists and last-used-frame stamps read back a few frames later, and a CPU LRU over a fixed 1 GB pool. IO is synchronous reads from a memory-mapped file on the main thread, at most 64 pages (8 MB) per frame, with no DirectStorage and no VRAM budget awareness. It is simple and readable, and a good template for EV, but naive.

### Cited Findings
- [code] Page layout (`MeshletPageWriter`, `MeshletBuilder.cpp` L81-209):
  - Groups are written coarse→detailed.
  - Each page has sections [Meshlet structs][packed vertices][triangles].
  - The first page is capped at `ROOT_PAGE_SIZE` = 64 KB and the others at `MESHLET_PAGE_SIZE` = 128 KB (`Engine/src/Rendering/ShaderStructs.h` L158-163).
  - A group records its first page + `page_count`.
  - Locations are packed as `page << 17 | offset` in a uint (`ShaderStructs.h` L166-180).
- [code] Residency (`GeometryStreaming::registerMesh`, `GeometryStreaming.cpp` L144-184):
  - One flat page-table range per mesh, allocated with a free-list.
  - Page 0 (root) is decoded and uploaded outside the pool and is always resident.
  - All other entries start as `MESHLET_PAGE_NOT_RESIDENT` (`0xFFFFFFFF`).
  - Page-table values are 32-bit byte addresses into one global geometry buffer.
- [code] GPU feedback (`requestGroupPages`, `meshlet_traverse.hlsl` L50-73):
  - Stamps `page_frames[page]` with the current frame via `InterlockedMax` (LRU info).
  - Appends missing pages to `stream_requests`, capped at `MAX_STREAMING_REQUESTS = 1024` per frame (`ShaderStructs.h` L161) and deduplicated by the frame stamp.
  - A frame-graph "Streaming Readback Copy" pass copies both buffers to per-frame-in-flight readback buffers (`GeometryStreaming.cpp` L249-263).
- [code] CPU side (`process_gpu_requests`, `GeometryStreaming.cpp` L265-323):
  - Maps the readback from `MAX_FRAMES_IN_FLIGHT` frames ago.
  - Sorts missing pages ascending (coarser first).
  - Collects all slots not used since the readback frame, then `partial_sort`s them by oldest frame, breaking ties by evicting the finer page.
  - Uploads `min(requests, free slots, MAX_PAGES_PER_FRAME = 64)` pages.
  - `upload_page` decodes into a staging range and records a copy on the main command list; page-table edits are uploaded as dirty dwords (L88-99, L210-240).
- [code] Budget: a fixed `POOL_PAGE_COUNT = 8192` (1 GB). The page table grows by doubling (`INITIAL_PAGE_CAPACITY = 65536`). There are no `QueryVideoMemoryInfo`, `VK_EXT_memory_budget` or DirectStorage calls (grep) — `GeometryStreaming.cpp` L13-16.
- [code] Source data is memory-mapped (`MeshletFileView::pages_data` "like data from mapped file", `Engine/src/Rendering/Mesh.h` L9-13), so disk reads happen as page faults inside `fill_page`'s `memcpy` on the render thread.

### Inferences
- Latency is at least `MAX_FRAMES_IN_FLIGHT` frames, plus the 64-pages-per-frame throttle. Fast camera moves would show coarse LODs for a while, which is acceptable because the coarse fallback always renders.
- Page-fault IO on the main thread can hitch on HDD or cold cache. A worker thread with async file IO, or DirectStorage, is the obvious upgrade.
- 32-bit page-table addresses cap the global meshlet geometry buffer at 4 GB, which is fine for a 1 GB pool.
- Eviction ignores the DAG structure: a parent group's pages can be evicted while children stay. That is safe here because traversal walks the separate BVH, and a group is drawn only when it and its own pages are resident.
- The tie-break "evict finer" compares flat page indices across different meshes, which only means "finer" within one mesh. It is a minor heuristic flaw.

### Gaps
- No measured streaming bandwidth, hitch data or VRAM traces are published.
- Texture streaming: none found. Textures appear to be loaded fully (not investigated in depth).

## Ray tracing: does the RT path see the streamed geometry? Mega Geometry? AMD?

### Takeaway
No. Meshlet (streamed) meshes are not in the TLAS at all. `RayTracingScene::setInstance` returns early for meshes without traditional index/vertex buffers, and meshlet meshes have none. DDGI, RTAO, RTXDI shadows and the inline-RayQuery path tracer therefore only see "traditional" meshes. RTX Mega Geometry is only planned. The RT code is standard DXR 1.1 RayQuery and is vendor-neutral.

### Cited Findings
- [code] `RayTracingScene::setInstance`: `if (!mesh->indexed) return;`. `ensure_blas` builds one BLAS per mesh from `mesh->indexed->vertex_buffer` / `index_buffer` (R32G32B32 float, UINT32), and the TLAS is rebuilt from all instances in `update()` — `Engine/src/RHI/RayTracing/RayTracingScene.cpp` L4-79 ([B]Engine/src/RHI/RayTracing/RayTracingScene.cpp)
- [code] Meshlet meshes have no `indexed` geometry. The glTF importer only fills `indexed` when meshlets are disabled, then calls `res.engine_mesh->indexed.reset()` (`GltfImporter.cpp` L619-636). The loader calls `initMeshleted()` (metadata only) for meshlet meshes and `initTraditional()` otherwise (`MeshSerializer.cpp` L326-333). `Mesh` holds `optional<IndexedGeometry> indexed` and `optional<MeshletGeometry> meshlet_data` (`Mesh.h` L76-79).
- [code] Auto mode turns meshlets on for any glTF with more than 1M total vertices (`GltfImporter.cpp` L397, L516-522), so Zorah is always meshlet-only.
- [code] RT shaders use inline `RayQuery<…>`:
  - `rt/path_tracing.hlsl` L47, L136
  - `ddgi/ddgi_trace_rays.hlsl` L68
  - `ao/rtao.hlsl` L40
  - `ray_tracing.h` L34
  - `rtxdi/.../RAB_LightSampling.hlsli` L65
  
  A `TraceRay` pipeline exists only in `rt/rt_shader_save.hlsl`.
- [README] "Coming next: RTX Mega Geometry - use meshlet cluster data in ray tracing" — [README](https://github.com/VrKosachev/Solis#coming-next). The blog confirms it does not currently say meshlet geometry is ray traced — [blog](https://vrkosachev.com/blog/solis)

### Inferences
- In the Zorah demo, ray-traced effects (DDGI, RT shadows, path tracer) cannot hit Zorah geometry, and the path tracer would show an empty scene for meshlet meshes. Solis offers no answer to the part EV cares most about: path tracing streamed LOD geometry.
- Because the planned route is NVIDIA's RTX Mega Geometry (CLAS/PTLAS through NVAPI or `VK_NV_cluster_acceleration_structure`), any future RT support would likely be NVIDIA-only unless DXR 1.3 / Shader Model 6.10 cluster AS support becomes standard.

### Gaps
- Whether the author plans an interim fallback (BLAS of the root/coarse LOD) for AMD. Nothing is stated.

## Code quality and readability for a student; hacks, limits, known issues

### Takeaway
The meshlet and streaming code is compact, about 1,000 lines for builder, streaming, traversal and culling. It is readable, sensibly commented and names its sources, so it is a good study object. It has prototype traits: hard-coded paths and debug scene code, CVars as shader defines, fixed magic limits, no tests and no issue tracker activity.

### Cited Findings
- [code] Comments explain intent and credit sources, e.g. "Mental model: +1 bigger exponent = twice bigger size" and "Like in meshoptimizer/demo/main.cpp" (`MeshletBuilder.cpp` L21, L56), "Reference: NVIDIA vk_lod_clusters" and "magic from nvidia sample" (`meshlet_traverse.hlsl` L2, L236), and an ASCII diagram of wave packing (L191-206).
- [code] Hard-coded limits:
  - `MAX_MESHLETS_PER_FRAME = 1<<23`, `MAX_TRAVERSAL_TASKS = 1<<22`, `PERSISTENT_THREAD_GROUPS = 512` (`MeshletPass.cpp` L12-17).
  - `POOL_PAGE_COUNT`, `MAX_PAGES_PER_FRAME` (`GeometryStreaming.cpp` L13-15).
  - `MAX_STREAMING_REQUESTS = 1024`.
  
  Queue overflow is silently dropped (`slot < max_queue_size` checks, `meshlet_traverse.hlsl` L128-129).
- [code] Debug leftovers:
  - `#if GLTF_IMPORT_MESH_START/LIMIT` job trimming (`GltfImporter.cpp` L524-534).
  - Many commented-out scene paths (`EditorDefaultScene.h` L176-215).
  - Typos in comments ("coarase", "slats").
  - A stray `Engine/merged_result.txt` in the repo.
- [code] The whole engine sits behind a large custom RHI (bindless, frame graph, reflection, EASTL), so the meshlet code depends on many in-house helpers (`GlobalBufferCache`, `gUploadManager`, `GFXRID`, `gGlobalPipeline`).
- GitHub issues: none, open or closed — [issues](https://github.com/VrKosachev/Solis/issues)

### Inferences
- For a student, the best files to read are, in order:
  1. `MeshletBuilder.cpp` (DAG → pages → BVH)
  2. `shaders/gpu_driven/streaming.h` (error metric)
  3. `meshlet_traverse.hlsl` (traversal)
  4. `GeometryStreaming.cpp` (residency)
  5. `MeshletPass.cpp` (frame-graph wiring)
- Correctness risks spotted while reading (not reported issues):
  - The wave32 assumption.
  - The D3D12 65535 mesh-dispatch limit.
  - MS output size vs configurable meshlet size.
  - Meshlet meshes being invisible to RT.

### Gaps
- No bug reports, CI or benchmarks exist to judge stability. All quality judgements here are from reading, not running.

## What EV could learn or adopt, and what to avoid

### Takeaway
Solis is a compact worked example of "meshoptimizer clusterlod + vk_lod_clusters-style traversal + simple page streaming" in a DX12-capable engine, which is worth studying. It does not solve the hard part for EV, ray tracing streamed geometry, so EV must look elsewhere for the RT side (other researchers: CLAS/DGF/proxy BLAS).

### Cited Findings
- Adoptable patterns, all verified above [code]:
  1. Use meshoptimizer's `clusterlod.h` as the offline DAG builder instead of writing one (`MeshletBuilder.cpp` L306-414).
  2. Build an 8-wide BVH over LOD groups with `meshopt_spatialClusterPoints` and conservative max error (L424-489). This is the traversal acceleration zeux says `clusterlod.h` lacks ([zeux.io](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)).
  3. Use a per-mesh power-of-two position grid with per-meshlet bit widths, plus `meshopt_encodeMeshlet` on disk (L13-79, L266-292).
  4. Pack fixed-size pages coarse→detailed, with a pinned small root page (L81-209).
  5. Do GPU-driven requests + frame-stamp LRU with readback and a fixed pool (`GeometryStreaming.cpp`). It is about 320 lines and maps directly onto EV's render graph as one extra readback pass.
  6. Use a memory budget and biggest-first multithreaded import to process Zorah on a desktop (`GltfImporter.cpp` L505-675).
- Things to avoid or do differently [code-based inference]:
  - Do not copy the traversal without adding `[WaveSize(32)]` or making the packing lane-count agnostic (RDNA 4 main PC).
  - Split mesh-shader dispatches into 2D or several dispatches to respect D3D12 limits.
  - Size the pool from `IDXGIAdapter3::QueryVideoMemoryInfo`, especially for the 8 GB RTX 3070 Ti laptop.
  - Move IO off the render thread (DirectStorage or a worker thread).
  - Above all, keep a ray-traceable representation for streamed meshes. Solis's skip in `RayTracingScene::setInstance` would leave EV's path tracer blind to Zorah.

### Inferences
- A minimal EV path that stays vendor-neutral (DXR 1.1 on the RX 9070 XT):
  - Raster or visibility via a Solis-like meshlet pipeline.
  - For the path tracer, BLASes built from a fixed coarse LOD cut per mesh (or per resident group), rebuilt as pages stream.
  
  Solis provides the page and LOD metadata needed to build that, but none of the RT logic.
- Licence-wise (MIT), EV may reuse code with attribution. Where Solis code is derived from vk_lod_clusters (Apache-2.0) or meshoptimizer (MIT), crediting the upstream sources is the safer practice.

### Gaps
- No measurements exist to compare Solis's streaming performance with vk_lod_clusters or EV. Any perf expectations for the RX 9070 XT or RTX 3070 Ti Laptop would have to be measured.
