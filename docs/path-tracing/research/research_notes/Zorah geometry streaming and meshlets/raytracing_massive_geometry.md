# Ray tracing massive, cluster-LOD, streamed geometry on DX12 (focus: AMD RX 9070 XT vs RTX 3070 Ti Laptop)

Research date: 2026-12-02. Scope: the acceleration-structure (AS) side only. Zorah asset details, raster meshlet LOD and disk streaming are covered by other researchers.

Headline finding (changes the picture for AMD): on **2026-10-28 Microsoft shipped a PREVIEW of standard DXR "Clustered Geometry" (CLAS) + "Partitioned TLAS" (PTLAS) in Agility SDK 1.722.0-preview / Shader Model 6.10 preview, with AMD Radeon RX 9000 series listed as supported** (preview driver, Windows Developer Mode). So the Mega-Geometry-style path is no longer NVIDIA-only on paper, but it is preview-only (not retail) as of today.

---

## Mega Geometry explained (beginner section requested by the user)

### Takeaway
RTX Mega Geometry is NVIDIA's set of AS-building techniques that let a ray tracer keep up with Nanite-style cluster LOD: instead of rebuilding a big triangle BLAS whenever the LOD cut changes, you build tiny per-cluster acceleration structures (CLAS) once, then build a BLAS out of *references to clusters* (cheap, because there are ~100x fewer clusters than triangles), and you split the TLAS into partitions so only changed regions are rebuilt. It is only useful once an engine already has a cluster LOD hierarchy (DAG) plus streaming and a GPU-side LOD selection pass; on DX12 it was NVAPI-only (all RTX GPUs incl. Ampere) and is now being standardised in DXR (preview since 2026-10-28, which AMD RX 9000 supports).

### Cited Findings

**What problem it solves**
- Before this, "BLAS builds took an unorganized 'polygon soup' of triangles"; clustered geometry builds clusters into CLASes, which are then built into a BLAS — [NVIDIA Whitepaper dx_clusters_and_ptlas](https://github.com/NVIDIA-RTX/Whitepapers/blob/main/dx_clusters_and_ptlas/README.md)
- Worst-case motivating numbers from Microsoft's sample on an **AMD Radeon RX 9070** (one configuration, page warns "DO NOT ASSUME GAMES WILL SEE THIS MAGNITUDE OF WINS"): traditional BLAS rebuild vs clustered — 1.2 FPS vs 79 FPS; per-frame AS prep/build 788 ms vs 3.11 ms (~254x); per-frame ray tracing 72.6 ms vs 9.27 ms (~7.8x); static AS memory 723 MiB vs 527 MiB (-27.0%); animated AS memory 6,794 MiB vs 244 MiB (-96.4%); total AS memory incl. TLAS 7,519 MiB vs 774 MiB (-89.7%). Scratch is much *higher* with clusters: static 1.83 MiB vs 526 MiB, animated 8.25 MiB vs 179 MiB — [Microsoft DirectX Dev Blog, 2026-10-28](https://devblogs.microsoft.com/directx/clas-ptlas-preview/). (Some outlets reported 1.8→84 FPS instead — [hwbusters](https://hwbusters.com/news/directx-raytracing-gets-its-biggest-update-since-2018-and-a-test-scene-jumps-from-1-8-to-84-fps/); the primary source says 1.2→79.)

**Step 1 — CLAS (cluster-level acceleration structure)**
- A CLAS holds an indexed mesh of **up to 256 triangles and 256 vertices**. Vertex positions are in the owning Cluster BLAS's object space (no per-CLAS transform). Each CLAS has a 32-bit ClusterID readable in hit shaders via `ClusterID()`; `PrimitiveIndex()` is local to the hit CLAS — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- Vertex formats: float and normalized integer, optional truncation of low mantissa bits; `COMPRESSED1` = fixed-point with per-cluster anchor + power-of-two scale — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- Clustered geometry **does not support refit**; changing a referenced CLAS's contents or address invalidates every Cluster BLAS built from it — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)

**Step 2 — Cluster BLAS**
- A Cluster BLAS is built from a list of CLAS references; many Cluster BLASes can share one CLAS; TLAS instances reference BLASes, never CLASes directly — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- "the BLAS build over clusters is faster because there are far fewer clusters than triangles" (third-party summary) — [mavenkim2, Interactive Moana part 2](https://mavenkim2.github.io/2025/11/09/interactive-moana-part2.html)

**Step 3 — Cluster templates (for animated / generated geometry)**
- A template stores topology and non-positional data, not positions, and cannot be traced. Workflow: build templates (optionally with example positions as hints) → write positions in a compute shader → instantiate templates into CLASes → build Cluster BLAS → update TLAS instances. Properties `VertexInstantiationFormat` and `VertexSourceFormat` — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- NVIDIA's terrain sample uses 636 tessellation patterns, one template per pattern — [NVIDIA Whitepaper](https://github.com/NVIDIA-RTX/Whitepapers/blob/main/dx_clusters_and_ptlas/README.md)
- OptiX blog: cluster templates can speed up the AS rebuild "by an order of magnitude" vs a single flat GAS (OptiX claim, not DX12-measured) — [NVIDIA blog, OptiX 9 + Mega Geometry](https://developer.nvidia.com/blog/fast-ray-tracing-of-dynamic-scenes-using-nvidia-optix-9-and-nvidia-rtx-mega-geometry)

**Step 4 — Partitioned TLAS (PTLAS)**
- Functional superset of a normal TLAS; instances are assigned to spatial partitions; unchanged partitions keep their built structures. A **global partition** holds frequently moving instances (each behaves as its own partition). Overlapping partition bounds can hurt traversal — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- Ops: `WRITE_INSTANCE` (full instance record, rebuilds affected partitions), `UPDATE_INSTANCE` (only BLAS address + hit-group contribution — i.e. **LOD swaps** — with explicit bounds it must fit, otherwise may expand bounds and refit), `TRANSLATE_PARTITION` (origin-relative large-world coordinates). PTLAS allocations must cover declared instance and partition capacities — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- Domino sample (>100K falling dominoes): full TLAS rebuild 2.88 ms vs PTLAS with 4,702 localized writes 0.79 ms; trace slightly slower with PTLAS — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)

**Step 5 — "Multi-indirect" GPU-driven builds (how LOD selection feeds the builder)**
- DXR preview API: `GetRTASOperationPrebuildInfo()` (sizes for the whole batch) and `ExecuteIndirectRTASOperations()` (argument arrays and, where supported, counts live in GPU memory). Ops in one call may run in any order; dependent stages need separate calls with barriers: **cluster builds → Cluster BLAS builds → PTLAS builds**. Op types: `BUILD_CLAS_FROM_TRIANGLES`, `BUILD_BLAS_FROM_CLAS`, `D3D12_RTAS_OPERATION_TYPE_PARTITIONED_TLAS`; modes `D3D12_RTAS_OPERATION_MODE_IMPLICIT_DESTINATIONS` (driver packs results in one buffer and writes addresses) or explicit destinations. Structs: `D3D12_RTAS_OPERATION_INPUTS`, `D3D12_RTAS_OPERATION_PREBUILD_INFO`, `D3D12_RTAS_BATCHED_OPERATION_DATA` (`BatchResultData`, `BatchScratchData`, `ResultAddressArray`, `IndirectArgumentArray`), `D3D12_RTAS_OPERATION_DESC`, `D3D12_RTAS_PARTITIONED_TLAS_OPERATION_DATA` — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- In practice (Vulkan Moana renderer): CPU size queries return worst-case estimates so tight allocation needs a GPU→CPU readback; disabled instances still count toward `maxInstancePerPartitionCount`; duplicate `instanceIndex` values in one build call are an error — [mavenkim2](https://mavenkim2.github.io/2025/11/09/interactive-moana-part2.html). vk_lod_clusters: host-side size estimates are "often 3-5x bigger than actual", CLAS storage is sparse to grow on demand — [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)
- In vk_lod_clusters the per-frame flow is: traverse the LOD hierarchy on GPU → pick clusters → build/reuse CLAS and BLAS; "BLAS sharing lets instances reuse another instance's BLAS", plus merging and caching (a debug view colours BLASes from pre-built/cached to "built for this instance alone this frame") — [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)

**What an engine must already have**
- vk_lod_clusters: cluster + LOD data generated with meshoptimizer, "on-demand streaming from RAM to VRAM", Zorah "Must be streamed, cannot be pre-loaded" (~130 GB on disk textured, ~35 GB geometry-only) — [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)
- NVIDIA's libraries `nv_cluster_builder` (spatial clustering) and `nv_lod_cluster_builder` (decimated clusters that combine seamlessly across LoD levels) — [NVIDIA blog, Mega Geometry Vulkan samples, 2025-02-06](https://developer.nvidia.com/blog/nvidia-rtx-mega-geometry-now-available-with-new-vulkan-samples). Pre-clustered meshes can be made offline with meshoptimizer — [NVIDIA Whitepaper](https://github.com/NVIDIA-RTX/Whitepapers/blob/main/dx_clusters_and_ptlas/README.md)

**DX12 API surface via NVAPI (vendor path)**
- `NvAPI_D3D12_GetRaytracingMultiIndirectClusterOperationRequirementsInfo` (memory/scratch requirements) — [NVAPI docs](https://docs.nvidia.com/nvapi/struct__NVAPI__GET__RAYTRACING__MULTI__INDIRECT__CLUSTER__OPERATION__REQUIREMENTS__INFO__PARAMS__V1.html)
- Cluster op execution: params struct `NVAPI_RAYTRACING_EXECUTE_MULTI_INDIRECT_CLUSTER_OPERATION_PARAMS_V1` (fields `version`, `pDesc` → `NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_DESC`); the doc page names the function `NvAPI_D3D12_RaytracingMultiIndirectClusterOperation()` (struct name suggests "Execute…"; check nvapi.h) — [NVAPI docs](https://docs.nvidia.com/nvapi/struct__NVAPI__RAYTRACING__EXECUTE__MULTI__INDIRECT__CLUSTER__OPERATION__PARAMS__V1.html)
- Arg structs: `NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_MULTI_INDIRECT_TRIANGLE_CLUSTER_ARGS`, `..._MULTI_INDIRECT_CLUSTER_ARGS` (BLAS from CLAS), `..._MULTI_INDIRECT_INSTANTIATE_TEMPLATE_ARGS`, `..._MULTI_INDIRECT_MOVE_ARGS` — [NVAPI docs](https://docs.nvidia.com/nvapi/struct__NVAPI__D3D12__RAYTRACING__ACCELERATION__STRUCTURE__MULTI__INDIRECT__TRIANGLE__CLUSTER__ARGS.html)
- PTLAS: `NvAPI_D3D12_GetRaytracingPartitionedTlasIndirectPrebuildInfo`-style prebuild params (`NVAPI_GET_BUILD_RAYTRACING_PARTITIONED_TLAS_INDIRECT_PREBUILD_INFO_PARAMS_V1`) and `NvAPI_D3D12_BuildRaytracingPartitionedTlasIndirect`; inputs `instanceCount`, `maxInstancePerPartitionCount`, `partitionCount`, global-partition instance limit — [NVAPI docs](https://docs.nvidia.com/nvapi/struct__NVAPI__D3D12__BUILD__RAYTRACING__PARTITIONED__TLAS__INDIRECT__INPUTS.html); [NVAPI function index](https://docs.nvidia.com/nvapi/globals_func_n.html). Docs labelled "Release 590 (Feb 19 2026)".
- Blackwell whitepaper: DX12 gets cluster + PTLAS through NVAPI; Mega Geometry supported on all RTX GPUs starting with Turing — [NVIDIA RTX Blackwell architecture PDF](https://images.nvidia.cn/aem-dam/Solutions/geforce/blackwell/nvidia-rtx-blackwell-gpu-architecture.pdf) (via search summary)

**Vulkan**
- `VK_NV_cluster_acceleration_structure` + `VK_NV_partitioned_acceleration_structure`; cluster extension "available since driver version 572.16 from 1/30/2025"; vk_lod_clusters needs Vulkan SDK 1.4.341.0+ — [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters); samples vk_animated_clusters, vk_partitioned_tlas (>100K objects), vk_tessellated_clusters, vk_lod_clusters — [NVIDIA blog 2025-02-06](https://developer.nvidia.com/blog/nvidia-rtx-mega-geometry-now-available-with-new-vulkan-samples)

**Support on EV's two GPUs**
- RTX 3070 Ti Laptop (Ampere): NVAPI/Vulkan path on "all RTX GPUs" since Turing ([Blackwell PDF](https://images.nvidia.cn/aem-dam/Solutions/geforce/blackwell/nvidia-rtx-blackwell-gpu-architecture.pdf), [Tom's Hardware](https://www.tomshardware.com/pc-components/gpus/testing-nvidias-rtx-mega-geometry-tech-vram-reducing-tech-a-leap-forward-for-path-traced-rendering)); DXR preview path needs Game Ready driver **621.01**, "on all RTX GPUs" — [NVIDIA Whitepaper](https://github.com/NVIDIA-RTX/Whitepapers/blob/main/dx_clusters_and_ptlas/README.md). Blackwell adds dedicated cluster hardware (Tom's: 2x ray-triangle rate vs 3rd-gen RT cores) — Ampere runs it without that — [Tom's Hardware](https://www.tomshardware.com/pc-components/gpus/testing-nvidias-rtx-mega-geometry-tech-vram-reducing-tech-a-leap-forward-for-path-traced-rendering)
- RX 9070 XT (RDNA 4): **no NVAPI**; but the DXR preview lists "Radeon RX 9000 series" with a dedicated preview driver (release-notes id `RN-RAD-MS-AGILITY-SDK-26-20-12-01`); RDNA3 not mentioned; "older raytracing GPUs: to be determined" — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- Also: Intel Arc B-series, Core Ultra 200V/Series 3; Qualcomm Snapdragon X2 "targeted Q1/Q2 2027"; "No new hardware capabilities are required beyond existing raytracing support" — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)

**Licence / SDK**
- RTXMG (NVIDIA-RTX/RTXMG) v2.2.0: DX12 + Vulkan sample; cluster LOD with streaming, Catmull-Clark tessellation via templates, BLAS sharing/caching, HiZ, DLSS-RR; selects DXR or NVAPI at startup (`--cluster-api dxr|nvapi`), NVAPI-only build via `-DNVRHI_D3D12_WITH_DXRCLUSTER=OFF`; known issue: NVAPI cluster intrinsics return invalid data under GPU-based validation with the 1.722 preview. Licence is in LICENSE.txt (name not shown on README) — [RTXMG README](https://github.com/NVIDIA-RTX/RTXMG/blob/main/README.md); [Release v2.2.0](https://github.com/NVIDIA-RTX/RTXMG/releases/tag/v2.2.0)
- RTXMG requirements: NVIDIA RTX GPU for NVAPI/Vulkan paths, **10 GB VRAM recommended**, driver 621.01+, default pools 2048 MB streamed geometry + 2048 MB CLAS + 4096 MB texture budget (adjustable) — [RTXMG README](https://github.com/NVIDIA-RTX/RTXMG/blob/main/README.md)
- Microsoft: the RTXMG sample (with Zorah) "hasn't been tested on other vendors' GPUs yet" — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)

**Reported numbers**
- Zorah courtyard, RTX 5090, 4K DLSS Quality: 15.5 ms/frame; 56 M unique / 778 M instanced triangles, 1.5 GB resident mesh, **2.3 GB CLAS**. Zorah Textured: 1.6 B unique (18.9 B instanced) triangles, 2,034 meshes, 4,357 textures; first load up to 64 GB RAM; 70 GB download — [RTXMG README](https://github.com/NVIDIA-RTX/RTXMG/blob/main/README.md)
- Moana (Vulkan, 8 GB GPU): CLAS saves "roughly 50% per unique mesh" (isIronwoodA1: 422,890 KB CLAS vs 808,734 KB triangle BLAS); 1549 MB total AS saved; PTLAS ~900 MB for max 4,194,304 instances; Alan Wake 2 saw "~0.5 ms worse trace speed" with CLAS (second-hand) — [mavenkim2](https://mavenkim2.github.io/2025/11/09/interactive-moana-part2.html)
- Games: Gears of War: E-Day uses clustered geometry through NVIDIA's vendor API — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/); UE5 NvRTX 5.6 branch (Bonsai Diorama demo) — [PurePC](https://www.purepc.pl/nvidia-udostepnia-demo-bonsai-diorama-z-rtx-mega-geometry-i-pelnym-path-tracingiem-w-unreal-engine-5-6-1)

### Inferences
- **Pros of putting it in EV's plan:** (1) it is now the *standard* direction of DXR, so learning it is not a dead end; the DXR preview API (`ExecuteIndirectRTASOperations`) is the version to learn, since it runs on *both* the 9070 XT and the 3070 Ti, while NVAPI only runs on the laptop. (2) It is the only known way to ray trace a streamed cluster-LOD scene with per-frame-changing LOD at interactive build cost (788 ms → 3.11 ms in MS's AMD test). (3) It teaches GPU-driven work submission (indirect args, implicit destinations, batch sizing, barriers between dependent stages), memory pools, and the CLAS/BLAS/TLAS ownership graph.
- **Cons:** (1) preview only: Developer Mode, `D3D12EnableExperimentalFeatures(D3D12ExperimentalShaderModels, D3D12RaytracingPreview)`, Agility 1.722-preview + SM 6.10 preview DXC instead of EV's 1.620 retail; can't ship, APIs may change before retail (no retail date). (2) Useless until EV has the cluster LOD DAG + streaming + GPU LOD selection; it is a *late* step, not a first step. (3) Higher scratch memory (hundreds of MiB). (4) Slightly slower traversal (PTLAS domino, Alan Wake 2 ~0.5 ms). (5) 8 GB laptop is below RTXMG's 10 GB recommendation.
- Recommended framing: core path = ordinary BLAS per cluster group / per page + instancing (works today, retail); "DXR clusters (preview)" = optional milestone on the 9070 XT *and* laptop once the DAG exists; NVAPI = skip unless the DXR preview proves broken on one vendor (RTXMG's dual-path code is a good reference for that fallback).
- Because the preview requires inline RayQuery to opt in with a RayQuery flag (and pipelines with `D3D12_RAYTRACING_PIPELINE_FLAG_ALLOW_CLUSTERED_GEOMETRY`), EV's inline-RayQuery compute path is compatible in principle.

### Gaps
- No public per-GPU numbers for the DXR cluster preview on RTX 30 or on the 9070 XT beyond Microsoft's single RX 9070 test.
- Exact AMD driver version number for the preview driver (only the release-notes id) and whether it is an Adrenalin preview/dev driver.
- Exact NVAPI execute-function spelling (doc text vs struct name disagree); minimum NVAPI SDK/driver for the DX12 NVAPI path (docs are R590; Vulkan path since 572.16).
- RTXMG licence name not visible in README.

---

## Is DXR standardising cluster / partitioned AS? Exact status and dates

### Takeaway
Yes — announced and shipped as **preview** on 2026-10-28 (Agility SDK 1.722.0-preview, SM 6.10 preview), with RX 9000 (RDNA 4), all RTX, Intel Arc B-series drivers; not in any retail Agility SDK yet. DXR 1.2 (SER + OMM, SM 6.9) went retail in Feb 2026.

### Cited Findings
- DXR timeline in the post: DXR debut Mar 2018; Tier 1.1 (inline RT) Nov 2019; SM 6.6 payload access qualifiers Apr 2021; **SM 6.9 / Tier 1.2 with SER and OMM, Feb 2026**; clusters+PTLAS preview Oct 28 2026 ("the most significant update since its debut in 2018"), released alongside Agility SDK **1.620 retail** — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- Tooling: DXC SM 6.10 preview `v1.10.2605.37` (NuGet Microsoft.Direct3D.DXC 1.10.2605.37-preview), WARP 1.65535.22-preview, PIX preview support; feature query `ID3D12Device16::CheckFeatureSupport1` with `D3D12_FEATURE_D3D12_OPTIONS_RAYTRACING2` → `ClustersAndPTLASSupported` — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- SM 6.10 intrinsics: `ClusterID()`, `TriangleObjectPositions()`, `CandidateTriangleObjectPositions()`, `CommittedTriangleObjectPositions()` (need data access enabled at build) — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- Samples: D3D12RaytracingClusteredGeometry (start with `BuildClasImplicit`, `BuildBlasFromClasIndirect`), D3D12RaytracingPartitionedTLAS, NVIDIA dx12_forest_ray_tracing (60 M plants over 25 km², WIP) — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/); [NVIDIA Whitepaper](https://github.com/NVIDIA-RTX/Whitepapers/blob/main/dx_clusters_and_ptlas/README.md)
- No retail date: feedback could help "go to retail as soon as possible" — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- Spec cross-references "Clustered Geometry" and "Partitioned TLAS" in a separate `raytracing2.md` — [DirectX-Specs Raytracing](https://microsoft.github.io/DirectX-Specs/d3d/Raytracing.html)

### Inferences
- Status labels: **Announced+shipped (preview)**: DXR clusters/PTLAS on RX 9000 + RTX. **Shipped retail**: DXR 1.2 SER/OMM. **Hardware-accelerated clusters**: Blackwell only (NVIDIA cluster engines); on RDNA 4/Ampere the driver implements it on existing RT hardware ("no new hardware capabilities are required").
- Using the preview keeps EV on a single code path for both PCs; NVAPI becomes unnecessary for learning purposes.

### Gaps
- Whether Vulkan will get a multi-vendor `VK_EXT`/`VK_KHR` cluster extension: not found.

---

## AMD's side: Dense Geometry Format (DGF) and AMD-specific paths

### Takeaway
DGF is AMD's open, lossy, block-compressed meshlet format (~3–4 bytes/triangle) designed to be consumed *directly by future* RT hardware; it is not CLAS (CLAS is an API object, DGF is a data format that could sit under one). No source says RDNA 4 decodes DGF in hardware; the Vulkan extension `VK_AMDX_dense_geometry_format` is provisional and first appeared in a preview driver. For EV on RDNA 4, the practical AMD path is the standard DXR cluster preview, not DGF.

### Cited Findings
- DGF paper: Barczak, Benthin, McAllister (AMD), HPG 2024, ACM PACMCGIT vol. 7 issue 3; "ray tracing friendly block-compressed data format" for future fixed-function RT hardware — [DGF paper PDF](https://gpuopen.com/download/DGF.pdf)
- Measured (RX 7900 XT frame times): Bike 1.6 M tris 29 MB → 5.7 MB (3.73 B/tri), Crab 2.1 M 37 → 6.2 MB (3.05 B/tri), Powerplant 12.7 M 271 → 41.3 MB (3.39 B/tri); quantization is "the only source of error"; DGF "will be directly supported by future GPU architectures"; SDK "runs on any hardware", decode can be emulated in shaders; post dated 2025-02-06 — [GPUOpen: Solving the Dense Geometry Problem](https://gpuopen.com/learn/problem_increasing_triangle_density/)
- `VK_AMDX_dense_geometry_format` (2025-08-05): passes DGF data straight to AS builds (`VK_GEOMETRY_TYPE_DENSE_GEOMETRY_FORMAT_TRIANGLES_AMDX`), first in Adrenalin 25.10.25.02 preview driver; benefits "hardware with native DGF support"; no BLAS numbers; no GPUs named — [GPUOpen DGF Vulkan extension](https://gpuopen.com/learn/dense-geometry-format-amd-vulkan-extension/)
- SDK v1.2 adds DGF SuperCompression (DGFS) and animation-aware encoding; AMD + Samsung working on a multivendor Vulkan extension — [GPUOpen DGF SDK](https://gpuopen.com/dgf/); [GPUOpen: DGF open standard](https://gpuopen.com/learn/amd-dgf-an-open-geometry-compression-standard/); [Animating geometry with DGF](https://gpuopen.com/learn/animating-geometry-with-amd-dgf/)
- Parallel DGF topology decompression, EGSR/EG short 2025 (Meyer, Barczak, Reitter, Benthin) — [EG Digital Library](https://diglib.eg.org/handle/10.2312/egs20251050)
- Fixed-function DGF in next-gen "UDNA" GPUs is press speculation, not confirmed by AMD — [Fudzilla](https://www.fudzilla.com/news/graphics/61804-amd-teases-dgf-tricks-for-next-gen-udna-gpus)
- AMD's take on multi-resolution BVH for RT LOD — [GPUOpen: The "why" of multi-resolution geometric representation using BVH](https://gpuopen.com/learn/why-multi-resolution-geometric-representation-bvh-ray-tracing/)

### Inferences
- DGF can still help EV as a *storage/streaming* format (disk + VRAM page cache ~3–4 B/tri), decoded in compute to vertex/index buffers before building BLAS/CLAS on RDNA 4. It does not reduce RDNA 4's BLAS size.
- RDNA 4 BLAS is ~48 B/tri (see below) vs ~3.4 B/tri DGF — that ~14x gap is what future DGF hardware targets.

### Gaps
- Whether RDNA 4 drivers expose `VK_AMDX_dense_geometry_format` and whether it is emulated; no DX12 DGF API found; no DGF-vs-CLAS comparison; no AMD "Toyshop"-style big-scene RT post found in this pass.

---

## Without vendor cluster APIs: ordinary BLAS per cluster group / page, compaction, memory, budgets

### Takeaway
Ordinary DXR 1.1 BLASes cost ~48 B/tri on RDNA 4 and ~26 B/tri on Ampere (compacted, fast-trace), so the full 1.6 B-tri Zorah can never be resident as BLAS; even the 56 M-unique-tri courtyard is ~2.7 GB (AMD) / ~1.4 GB (Ampere) at a single full-detail LOD. Rebuilding a large triangle BLAS per LOD change is the 788 ms case; the workable non-cluster design is coarse BLASes per streamed page/cluster group built once (compacted) and swapped via instances.

### Cited Findings
- Bistro (1.754 M tris, compacted, PREFER_FAST_TRACE): RDNA4 RX 9070 84 MB = **47.9 B/tri**; RDNA3 7900 GRE 57.0; RTX 3050 (Ampere) 45 MB = **25.7 B/tri**; RTX 2080 26.5; RTX 4090 25.7; RTX 5070 (Blackwell) 18.8; Arc B580 45.0. "2.5x disparity" AMD vs NVIDIA; AMDVLK improved 1.5x over nine months (88.4 → 57.0 B/tri on RDNA3); "you need to be using either fp16 or snorm16 position components"; `LOW_MEMORY` flag can shrink BLAS on some drivers at traversal cost — [zeux.io, Measuring acceleration structures (2025-03-31)](https://zeux.io/2025/03/31/measuring-acceleration-structures/)
- Same post on clusters: "they do not solve the difference in memory consumption directly and are not supported by anyone except NVidia quite yet" (written before the DXR preview) — [zeux.io](https://zeux.io/2025/03/31/measuring-acceleration-structures/)
- Tellusim: RTX 3080 BLAS 33 MB → 15 MB compacted (scene size not given); best AMD BLAS build time "twice bigger than on Nvidia", AMD Vulkan builder much slower than D3D12 — [Tellusim RT perf](https://tellusim.com/rt-perf/); [Tellusim RT vs animation](https://tellusim.com/rt-anim/)
- MS cluster test: traditional BLAS rebuild path 788 ms/frame AS build on RX 9070 vs 3.11 ms clustered — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- Full TLAS rebuild of >100K instances: 2.88 ms (GPU not stated) — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)

### Inferences
- Memory arithmetic (inference from zeux B/tri): 56 M tris × 47.9 B ≈ 2.7 GB on 9070 XT; × 25.7 B ≈ 1.44 GB on 3070 Ti; 1.6 B tris × 47.9 B ≈ 77 GB (impossible). RTXMG's 2.3 GB CLAS for the courtyard implies a streamed LOD cut, not full detail.
- Non-cluster design for EV: build one compacted BLAS per *cluster group / streaming page at a given LOD level* when it streams in (async, a few per frame), never per frame; LOD changes = swap which BLAS an instance points to (TLAS rebuild, cheap at ≤100K–1M instances). Cracks between pages of different LOD must be handled by the DAG's group boundaries (locked edges) as in Nanite.
- Prefer fast-trace + compaction for static pages; snorm16/fp16 positions (page-local quantization) cut AMD memory.

### Gaps
- No reliable "ms per million triangles" BLAS build throughput for RDNA 4 or Ampere was found. TLAS instance limit constant (believed 2^24 = 16,777,216 from d3d12.h) and BLAS primitive limit not verified this session (spec page truncated).

---

## LOD for ray tracing: UE5 Nanite, ray cones, secondary-ray consistency, stochastic LOD

### Takeaway
UE5 historically traced low-LOD "fallback" meshes; `r.RayTracing.Nanite.Mode 1` (experimental) traces Nanite at near-full detail, and NVIDIA's NvRTX 5.6 branch adds Mega Geometry. All sources agree secondary rays must see the same (or consistent) LOD as primary hits or you get holes/leaks/self-intersection; ray-driven (hit-based) streaming exists in vk_lod_clusters.

### Cited Findings
- `r.RayTracing.Nanite.Mode 1` = native RT of Nanite meshes, "preserves all detail while using significantly less GPU memory than zero-error Fallback Meshes", experimental — [Epic docs (zh-cn)](https://dev.epicgames.com/documentation/zh-cn/unreal-engine/nanite-virtualized-geometry-in-unreal-engine); 5.6 added a Ray Tracing Proxy setting; users report VRAM growth/crashes with mode 1 in 5.6/5.7 — [UE forum](https://forums.unrealengine.com/t/nanite-and-raytracing-using-increasing-amounts-of-vram-in-5-6-1-after-upgrading-from-5-4-4/2657184/15)
- UE ignores WPO when building the RT scene, "which can cause self-intersections artifacts" — [UE RT performance guide](https://dev.epicgames.com/documentation/en-us/unreal-engine/ray-tracing-performance-guide-in-unreal-engine)
- Intel HPG 2023 / CGF 42(8) paper (Benthin & Peters, "Real-Time Ray Tracing of Micro-Poly Geometry with Hierarchical Level of Detail" — title from memory, PDF returned 403): each selected cluster is decompressed into a small BVH in hardware format, then a BVH is built over cluster bounds; notes Nanite's RT built BLAS "on top of a low LOD of the Nanite meshes, independently of which LOD would be suitable" — [CGF PDF](https://diglib7.eg.org/bitstream/handle/10.1111/cgf14868/v42i8_04_14868.pdf) (via search snippet)
- vk_lod_clusters: for RT, "Frustum and occlusion culling only influence the LoD factors per-instance through a simple heuristic"; RT renders more clusters than raster; `--hitstreaming 1` lets rays drive loading — groups no ray reaches are unloaded, reflections/shadows request only needed detail — [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)
- Stochastic LOD in DXR: rays pick an LOD stochastically via instance/ray masks; same mask along a path for consistency; only 8 mask bits → max 8 LOD levels — [NVIDIA blog: Implementing Stochastic LOD with DXR](https://developer.nvidia.com/blog/implementing-stochastic-lod-with-microsoft-dxr); hardware RT LOD proposal — [Utah SIGGRAPH Asia 2023](https://hwrt.cs.utah.edu/papers/siga23_ray_tracing_lod.pdf)
- Mismatch between primary and secondary representation → missed or spurious hits (NVIDIA) / "hole artifact" (AMD) — [NVIDIA blog](https://developer.nvidia.com/blog/implementing-stochastic-lod-with-microsoft-dxr); [GPUOpen multi-resolution BVH](https://gpuopen.com/learn/why-multi-resolution-geometric-representation-bvh-ray-tracing/)
- Reducing AS geometry or update frequency "causes self-intersection artifacts" in shipped titles — [mavenkim2](https://mavenkim2.github.io/2025/11/09/interactive-moana-part2.html)

### Inferences
- For EV (pure path tracer, no raster G-buffer): primary and secondary rays trace the same TLAS, so consistency is automatic; the issue is choosing a view-independent-enough LOD so off-screen geometry (reflections, shadows behind camera) isn't missing. Use a distance-based LOD per cluster group around the camera (not frustum-based), plus hit-feedback streaming like `--hitstreaming`.
- If EV later rasterizes primary visibility at a finer LOD than the AS, offset secondary-ray origins by the geometric error bound of the AS LOD to avoid self-shadowing.

### Gaps
- No source found giving concrete ray-cone-based cluster LOD selection for secondary rays in a shipping engine; UE 5.7 mainline Mega Geometry status unconfirmed.

---

## Instancing and TLAS scale

### Takeaway
Zorah is massively instanced (1.6 B unique vs 18.9 B instanced triangles; courtyard 56 M unique vs 778 M instanced), and Moana-class scenes run 31–36 M instances; PTLAS ~900 MB for a 4.2 M-instance capacity shows instance memory itself becomes a budget item.

### Cited Findings
- Zorah courtyard 56 M unique / 778 M instanced tris; Zorah Textured 1.6 B unique / 18.9 B instanced, 2,034 meshes — [RTXMG README](https://github.com/NVIDIA-RTX/RTXMG/blob/main/README.md)
- Junkworld: 2.0 M instances of 6,712 unique meshes, "about 125 times Zorah's instance count" — [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)
- Moana: ~600 M triangles before instancing, 31 M instances, 33 GB textures — [Wald et al., ray queue cycling](https://www.sci.utah.edu/~wald/Publications/2023/rqs/rqs-preprint.pdf); ~36 M instances (~23 M single-instanced pebbles/flowers/sand); PTLAS ~900 MB at max 4,194,304 instances; sub-pixel instances disabled; partitions <1024 instances via binned sweep SAH — [mavenkim2](https://mavenkim2.github.io/2025/11/09/interactive-moana-part2.html)
- pbrt-v4 GPU Moana: BVH build via OptiX on GPU; BufferCache saves 4.9 GB on the instanced scene — [Pharr, Moana GPU instances](https://pharr.org/matt/blog/2021/07/27/moana-gpu-instances.html); [Pharr, Part 10](https://pharr.org/matt/blog/2021/07/29/moana-rendered-on-the-gpu); GPU-Motunui: GAS+IAS alone 18.5 GB, OptiX has no out-of-core — (search snippet) [GPU Motunui write-up](https://symmetricaldatasecurity.blogspot.com/2020/10/moana-motunui-renderer-on-gpu.html)
- Moana fits a 48 GB AMD card (30 GB unpacked), helped by multi-level instancing in HIP RT 2.2 — [CG Channel 2024-02-06](https://www.cgchannel.com/2024/02/see-disneys-moana-island-data-set-ray-traced-on-an-amd-gpu)
- Instance mask is 8 bits, ANDed with ray's InstanceInclusionMask — [DirectX-Specs Raytracing](https://microsoft.github.io/DirectX-Specs/d3d/Raytracing.html)

### Inferences
- Zorah instance count ≈ 2.0 M / 125 ≈ 16 K instances (inference) — trivial for a TLAS; the problem is unique triangles, not instances. ~92–93% of Zorah's triangles are instance repeats (1 − 1.6/18.9).
- DXR has only one instancing level (TLAS→BLAS); Moana-style nested instancing must be flattened (memory ~ instance count × ~64 B instance desc + TLAS nodes; ~215 B/instance capacity in the PTLAS case, inferred from 900 MB / 4.19 M).

### Gaps
- Per-instance TLAS node memory on RDNA 4 vs Ampere not found.

---

## Opacity micromaps, displacement micromaps, alpha-tested foliage

### Takeaway
OMM is retail in DXR 1.2 / SM 6.9 (Feb 2026) and usable from inline RayQuery; no AMD-specific OMM speedup data found. Displacement micromaps are not in DXR.

### Cited Findings
- OMM in Tier 1.2: 4^N micro-triangles on a 2^N×2^N barycentric grid; 1-bit (opaque/transparent) and 2-bit (adds unknown-transparent/unknown-opaque); 2-state mode avoids any-hit; SM 6.9 RayQuery takes an extra template parameter with `RAYQUERY_FLAG_ALLOW_OPACITY_MICROMAPS`; unknown hits return a *candidate* to the inline shader; OMM arrays built with `BuildRaytracingAccelerationStructure()` — [DirectX-Specs Raytracing](https://microsoft.github.io/DirectX-Specs/d3d/Raytracing.html)
- DXR 1.2 (SER + OMM) Feb 2026 — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)

### Inferences
- For EV's inline path, OMM turns most foliage alpha tests into hardware-resolved opaque/transparent decisions; only "unknown" micro-triangles return candidates for the shader alpha test. Zorah foliage clusters would need per-cluster OMMs, and how OMM interacts with clustered geometry in the preview is not stated.

### Gaps
- OMM performance on RDNA 4 (whether hardware-accelerated or driver-emulated), and OMM + CLAS compatibility: not found. Displacement micromap status (NVIDIA-only VK/NVAPI; reportedly de-emphasised on Blackwell) not verified.

---

## Software / compute ray tracing as fallback

### Takeaway
No reliable published numbers comparing a compute CWBVH (e.g. TinyBVH) against hardware RT on RDNA 4/Ampere were found; sources only say compute traversal is slower than hardware RT.

### Cited Findings
- TinyBVH CWBVH = 80-byte 8-wide node layout (Ylitie et al. 2017); README claims "state-of-the-art #RTXOff performance; expect billions of rays per second" (no measured hardware) — [tinybvh](https://github.com/jbikker/tinybvh)
- Unity tinybvh: compute-shader samples "are not as fast as hardware ray tracing" — [unity-tinybvh](https://github.com/andr3wmac/unity-tinybvh)
- BVH quality/build comparison for GPU RT — [Meister et al., JCGT 2022](https://jcgt.org/published/0011/04/01/paper.pdf)

### Inferences
- A custom compute BVH over clusters (two-level: own top BVH over cluster bounds + small per-cluster BVHs, as in the Intel HPG 2023 paper) is the only vendor-agnostic *retail* way to get per-frame cluster LOD without rebuild costs, but it gives up RT-core traversal; on the 9070 XT the DXR cluster preview is now likely a better bet.

### Gaps
- Measured Mrays/s for compute CWBVH vs DXR inline on RDNA 4 / Ampere.

---

## Out-of-core / production lessons: rays hit off-screen geometry

### Takeaway
Production and research renderers treat streaming as *ray-driven*, not view-driven: Moana needs 18.5–25 GB of AS on GPU without LOD, and out-of-core GPU work pages geometry and/or rays; vk_lod_clusters' hit-based streaming is the real-time analogue.

### Cited Findings
- Out-of-core: geometry and/or rays temporarily paged to disk/host — [Wald et al. 2023 ray queue cycling](https://www.sci.utah.edu/~wald/Publications/2023/rqs/rqs-preprint.pdf); data-parallel Moana: 25 GB on most loaded rank, 7.9 FPS at 1 spp — [Wald & Parker (islands)](https://www.sci.utah.edu/~wald/Publications/2022/islands/islands.pdf)
- 26 Moana islands (1.02 B instances, 2.14 T instanced quads, ~230 GB if resident) rendered out-of-core in under 1h28m — [Cal Poly thesis](https://digitalcommons.calpoly.edu/theses/2491)
- Hit-based streaming: rays request groups; unreached groups unloaded — [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)
- Hobby out-of-core Moana renderer post-mortem — [schuttejoe](https://schuttejoe.github.io/post/disneypostmortem)

### Inferences
- For EV: keep a conservative low-LOD "always resident" representation of the whole scene in the TLAS (so off-screen rays always hit *something*), refine around the camera by distance, and feed back hit cluster IDs (`ClusterID()` in the DXR preview, or `InstanceID`/`GeometryIndex` today) into the streaming request queue.

### Gaps
- Disney Hyperion-specific ray-sorting/out-of-core details were not retrieved in this pass.

---

## Summary matrix: what works on which EV GPU (as of 2026-12-02)

### Takeaway
9070 XT: ordinary BLAS/TLAS (retail) + DXR clusters/PTLAS (preview) + OMM (retail). 3070 Ti Laptop: the same plus NVAPI/Vulkan NV Mega Geometry, limited by 8 GB VRAM.

### Cited Findings
- RX 9000 + all RTX supported by DXR cluster/PTLAS preview — [MS DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)
- NVAPI/Vulkan Mega Geometry: NVIDIA RTX only, Turing+ — [RTXMG README](https://github.com/NVIDIA-RTX/RTXMG/blob/main/README.md); [Tom's Hardware](https://www.tomshardware.com/pc-components/gpus/testing-nvidias-rtx-mega-geometry-tech-vram-reducing-tech-a-leap-forward-for-path-traced-rendering)
- DGF hardware path: "future GPU architectures" only — [GPUOpen](https://gpuopen.com/learn/problem_increasing_triangle_density/)

### Inferences
| Approach | RX 9070 XT (RDNA 4, 16 GB) | RTX 3070 Ti Laptop (Ampere, 8 GB) | Status |
|---|---|---|---|
| BLAS per page/cluster group + compaction + instance swaps | yes (~48 B/tri) | yes (~26 B/tri) | retail |
| DXR clusters + PTLAS (Agility 1.722-preview, SM 6.10) | yes (preview driver, Dev Mode) | yes (driver ≥ 621.01) | preview |
| NVAPI Mega Geometry | no | yes | vendor, shipping in games |
| VK_NV_cluster / partitioned AS | no | yes (driver ≥ 572.16) | vendor |
| OMM (DXR 1.2) | yes (perf unknown) | yes | retail |
| DGF hardware decode | no (future HW) | no | provisional |
| Compute BVH over clusters | yes | yes | DIY |

### Gaps
- No hands-on report yet of RTXMG/Zorah running via the DXR path on AMD.
