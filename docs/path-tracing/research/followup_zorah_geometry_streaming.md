# Cut Zorah into clusters before tracing it

EV can path trace NVIDIA's Zorah, but only as a **streamed cluster-LOD scene**. At no point does the whole scene sit in
VRAM as acceleration structures. The workable plan has four parts. First, **an out-of-core converter** (cgltf +
meshoptimizer, mesh by mesh under a RAM budget) turns the MIT-licensed geometry-only export `zorah_main_public.v2`
(7.22 GB download, 9.32 GB unpacked, 1.63 G unique / 18.9 G instanced triangles) into EV's own pack file of 128-triangle
clusters and a Nanite-style LOD DAG. Second, a **coarse root level of every mesh stays resident** so every ray hits
something. Third, **a fixed 1–1.5 GB pool streams finer cluster groups**. Fourth, **the path tracer traces a
view-independent "RT cut" of that DAG**. Brute force cannot work on either PC. Compacted BLAS memory is about 48 B per
triangle on RDNA 4 and about 26 B on Ampere, so full-detail Zorah would need roughly 77 GB of BLAS on the RX 9070 XT
alone. Assimp cannot even open the file, because it lacks `EXT_meshopt_compression`. On retail DXR 1.1, EV must rebuild
ordinary BLASes from the selected clusters whenever the cut changes. That path works today on both GPUs, but it is the
slow case that clustered acceleration structures exist to fix. RTX Mega Geometry is the NVIDIA-branded form of that fix
(prebuilt per-cluster acceleration structures, a cheap BLAS built from cluster references, and a partitioned TLAS). EV
should **not** use its NVAPI form. The **cross-vendor DXR Clustered Geometry + Partitioned TLAS preview** (Agility SDK
1.722.0-preview, SM 6.10, 2026-10-28) lists both RX 9000 and "all RTX GPUs" as supported, so it belongs in the plan as an
**optional late milestone on an experiment branch**, measured against the retail path. Solis (VrKosachev/Solis) is a
compact, readable example of `clusterlod.h` + vk_lod_clusters-style traversal + 128 KB page streaming that really loads
Zorah. But Solis **rasterizes** Zorah (mesh shaders into a deferred G-buffer), and its ray-traced effects skip streamed
meshes. That is a design choice in its code, not a limit of the hardware or API. The thing to copy is its converter and
streaming code. The thing to avoid is its RT shortcut. The developer's goal is to **path trace** Zorah at reasonable
performance. A plausible end-state target [I] is a 1080p, 1 spp, 3-bounce frame (NEE) in **≤ 33 ms on the RX 9070 XT
while flying**, with ≤ 16.6 ms as a stretch, and **≤ 50 ms on the RTX 3070 Ti Laptop** at a coarser LOD, with no
streaming stalls. The public reference points are RTXMG's 15.5 ms on an RTX 5090 (4K, DLSS Quality) and zeux's 26 ms
ray traced on an 8 GB RTX 3050. The plan below adds an eleven-stage **Z track (Z0–Z10)**. Z0–Z6 are the minimum to
path trace full geometry-only Zorah. Z10 is a closing performance-tuning milestone. Z7 (DXR clusters) is optional for
correctness but probably needed for the performance target while the camera moves. Z8–Z9 are optional. The track slots
in as a side track after M3 + S0, with the heavy stages after O1 and M8a. The developer's machine decides one thing up front: with 31.7 GB of RAM and 146 GB free
on T:, the geometry-only Zorah and Junkworld fit, but the textured Zorah (about 200 GB with caches) does not.

Labels: **[V]** verified in a cited primary source. **[I]** inference, arithmetic or estimate by this report. **[S]**
secondary or second-hand source. EV facts come from `CLAUDE.md`, `docs/path-tracing/plan.md` and `build-log.md`. The
developer's RAM, disk and GPUs were verified by the coordinator, not by the research notes.

## Zorah is 1.63 billion unique triangles, and only the geometry-only export fits this PC

**Which file to use.** NVIDIA ships Zorah in two forms. The UE5 source project (`ZorahSample_UE5_Source_1.1.0.7z`, the
1.0.0 version was about 108 GB) needs NVIDIA's RTX branch of Unreal and is useless to EV
([NVIDIA RTX Kit](https://developer.nvidia.com/rtx-kit); [forum thread](https://forums.developer.nvidia.com/t/zorah-sample-download-link-broken/339157)).
The useful form is the **glTF export hosted for nvpro-samples**. The geometry-only `zorah_main_public.v2.gltf.7z` is
**7.22 GB, unpacks to 9.32 GB, has positions and normals only, and holds "1.63 G Triangles, with instancing 18.9 G
Triangles"**. NVIDIA's own renderer adds a 26 GB render cache and recommends at least 8 GB of VRAM. The textured
`zorah_textured_public.v1.7z` is **70 GB, unpacks to about 78 GB, has 4,418 textures**, and needs a 50 GB cache and
12 GB of VRAM. NVIDIA states the asset "is licensed under MIT License", so portfolio screenshots and videos are fine
with the notice kept and credit given as "NVIDIA Zorah (RTX Kit sample), MIT" ([V],
[vk_lod_clusters docs/scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)). Two
caveats. The RTXMG README counts the textured version as 4,357 textures and 2,034 meshes, so the counts disagree between
NVIDIA's own repos ([RTXMG](https://github.com/NVIDIA-RTX/RTXMG)). Also, the LICENSE text inside the archive should be
read after download. Some vegetation was removed to allow sharing, objects float slightly, and there is a
`no_mountains` config because "ray tracing performance does suffer from the background mountains overlapping with the
primary buildings" ([V], [scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)). The
press figure of "nearly 500 million triangles, over 30,000 materials" comes from TechSpot and TweakTown, and NVIDIA's
pages do not confirm it ([S], [TechSpot](https://www.techspot.com/downloads/7729-nvidia-zorah-tech-demo.html)).

**The scene is instance-heavy, not instance-numerous.** vk_lod_clusters says Junkworld's 2.0 M instances are "about 125
times as many instances as Zorah", which puts Zorah at **about 16 k instances** ([I] from
[vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)). That is trivial for EV's per-frame TLAS.
About 92 % of the 18.9 G instanced triangles are repeats [I]. The problem is the 1.63 G *unique* triangles, which no
"one BLAS per full mesh" design can hold. Individual meshes reach tens of millions of triangles. One source mesh had
about 90 M vertices for 30 M triangles and needed reindexing
([V], [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)).

**Assimp cannot load it, and neither can whole-scene loaders.** The 2026 export uses `EXT_meshopt_compression`, and
`KHR_mesh_quantization` "is _not_ part of the original Zorah scene"
([V], [zeux 2026 redux](https://zeux.io/2026/09/30/billions-of-triangles-redux/)). Assimp's glTF2 importer lists Draco,
basisu, webp and many `KHR_materials_*` extensions, but **no `EXT_meshopt_compression` and no
`EXT_mesh_gpu_instancing`** ([V], [assimp glTF2Asset.h](https://raw.githubusercontent.com/assimp/assimp/master/code/AssetLib/glTF2/glTF2Asset.h)).
cgltf and fastgltf both list the meshopt and GPU-instancing extensions
([cgltf](https://github.com/jkuhlmann/cgltf); [fastgltf](https://fastgltf.readthedocs.io/v0.7.x/api.html)). On the 2025
file, Blender ran out of memory after about 10 minutes and Unreal crashed in under 5. zeux memory-mapped the file with
cgltf ([V], [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)). Solis does the same thing in
practice: cgltf, memory-mapped `.bin` buffers, and its own `ensure_meshopt_decompressed` decoding meshopt buffer views
([V], [Solis GltfImporter.cpp](https://github.com/VrKosachev/Solis/blob/8a2fbec0442c14cb113278f37a6092e715c6be6e/Engine/src/Assets/GltfImporter.cpp)).
EV should keep Assimp for small scenes and write a separate **offline converter tool** for Zorah-class files [I].

**What 31.7 GB of RAM and 146 GB of disk allow.** NVIDIA's and zeux's preprocessing peaks at about **45 GB** after
optimisation (up from 180+ GB in the first version) on a 192 GB machine. RTXMG's first-load bake "can need up to 64 GB
RAM" ([V], [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/);
[RTXMG](https://github.com/NVIDIA-RTX/RTXMG)). That peak comes from many meshes processed in parallel, not from any
single mesh. A rough working-set estimate for the worst mesh is 90 M vertices × 24 B (float position + normal) + 30 M
triangles × 12 B ≈ 2.5 GB of raw input. With Solis's "4 × vertex+index bytes" rule
([V], [Solis GltfImporter.cpp L505](https://github.com/VrKosachev/Solis/blob/8a2fbec0442c14cb113278f37a6092e715c6be6e/Engine/src/Assets/GltfImporter.cpp))
that is about **10 GB in flight for one mesh** [I]. A converter that processes meshes biggest-first under a budget of
about 20 GB, with fewer threads when big meshes are in flight, therefore fits 31.7 GB. An unbounded "one mesh per core"
converter does not [I]. The disk budget is set by EV's own pack size. vk_lod_clusters' 26 GB cache for v2 works out to
about **16 B per source triangle**, and Nanite averages 14.4 B per input triangle on disk
([V], [Epic Nanite technical details](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-technical-details)).
So plan for an EV pack of **20–40 GB** [I].

| Asset | Download | Unpacked | Processed cache | Total on T: (146 GB free) | Fits? [I] |
|---|---|---|---|---|---|
| Junkworld v1 (CC0) | 5.95 GB | 8.47 GB | NVIDIA 13.3 GB; EV pack ~10–20 GB | ~25–35 GB | Yes |
| Zorah geometry-only v2 (MIT) | 7.22 GB | 9.32 GB | NVIDIA 26 GB; EV pack ~20–40 GB | ~37–57 GB (delete the 7z after unpacking) | Yes |
| Both of the above + NVIDIA's caches for vk_lod_clusters reference runs | | | +39 GB | ~100–130 GB | Tight |
| Zorah textured v1 | 70 GB | 78 GB | NVIDIA 50 GB; EV pack 50+ GB | ~200 GB | **No**, not without a new drive |

The download sizes and NVIDIA cache sizes come from
[scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md). Keep the packs off C: (51 GB
free). The geometry-only export also decides EV's look. It has positions and normals but no UVs or materials, so the
first Zorah renders are **clay renders**: one grey or white Lambert/GGX material, sun + sky. That suits a reference path
tracer and avoids the texture problem completely [I].

**A ladder of smaller scenes comes first.** NVIDIA's threedscans packs (7.9 M / 6.9 M triangles, 128 MB / 116 MB zips,
about 10 s of processing) give reference numbers from the same toolchain. Stanford Lucy (28 M triangles) is one mesh
bigger than a naive BLAS should hold. Bistro (about 2.8 M triangles, CC-BY 4.0) and Intel Sponza add materials and alpha.
**Junkworld** (681 M unique / 28 G instanced triangles, 6,712 geometries, 2.0 M instances, **CC0**) is the ideal step
before Zorah. It has the same author and format, but it stresses instance count where Zorah stresses density
([V], [scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md);
[Stanford repository](https://graphics.stanford.edu/data/3Dscanrep/);
[ORCA Bistro](https://developer.nvidia.com/orca/amazon-lumberyard-bistro)). Junkworld's 2.0 M instances will stress
EV's "TLAS rebuilt every frame" habit. Microsoft measured a full rebuild of more than 100 K instances at 2.88 ms
([V], [DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)). Linear scaling would put 2 M
instances in the tens of milliseconds [I], so a static scene in reference mode should rebuild its TLAS only when dirty.

## RTX Mega Geometry explained: prebuilt bricks instead of triangle soup

**The problem it solves.** A DXR bottom-level acceleration structure (BLAS) is built from a flat list of triangles. The
driver sorts them into a BVH, and the cost grows with the triangle count. NVIDIA's whitepaper calls the input "an
unorganized 'polygon soup' of triangles" ([V],
[NVIDIA dx_clusters_and_ptlas whitepaper](https://github.com/NVIDIA-RTX/Whitepapers/blob/main/dx_clusters_and_ptlas/README.md)).
That is fine when geometry never changes. In a Nanite-style renderer the geometry changes all the time. As the camera
moves, some 128-triangle clusters are swapped for coarser or finer versions. Each swap invalidates the BLAS of the mesh
it belongs to, and rebuilding a BLAS of millions of triangles every time a few clusters change is far too slow.
Microsoft's sample on an **AMD Radeon RX 9070** shows the size of the gap. Traditional BLAS rebuilds took **788 ms per
frame of AS build** against **3.11 ms** with clusters, and total AS memory was **7,519 MiB against 774 MiB**. The page
itself warns "DO NOT ASSUME GAMES WILL SEE THIS MAGNITUDE OF WINS"
([V], [DirectX blog, 2026-10-28](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)).

**Why the cluster is the unit, worked out for EV's DAG** [I]. In a cluster DAG, every simplification step replaces one
*group* of clusters by a smaller set of coarser clusters. A cluster is drawn when its own "generating" step was applied
and the next step (the one that would replace it) was not. That is the test in meshoptimizer's `clusterlod.h`: "render
a cluster if its own group's `simplified.error` is above the threshold, and either `refined == -1` or the refined
group's `simplified.error` is at or below it" ([V],
[clusterlod.h](https://raw.githubusercontent.com/zeux/meshoptimizer/master/demo/clusterlod.h)). So each cluster depends
on two different groups, and no bigger unit enters and leaves the cut together. The only exact unit is the single
cluster. An API that lets you build a cheap acceleration structure *per cluster, once*, and then assemble a BLAS from a
list of them, is the natural fit. RTX Mega Geometry is that API.

**The four pieces, in beginner terms.**

| Piece | What it is | Analogy [I] | Key facts |
|---|---|---|---|
| **CLAS** (cluster-level AS) | A tiny prebuilt AS for one cluster of **up to 256 triangles and 256 vertices** | A pre-assembled LEGO brick | Built once when the cluster streams in. Positions are in the owning BLAS's object space. Each has a 32-bit `ClusterID()` readable at the hit, and `PrimitiveIndex()` is local to the cluster. **No refit**: changing a CLAS invalidates every BLAS built from it ([V], [DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)) |
| **Cluster BLAS** | A BLAS built from a list of CLAS *references* instead of triangles | Snapping bricks into a model | Fast because there are about 100× fewer clusters than triangles. Many BLASes can share one CLAS, and TLAS instances still point at BLASes ([V], [DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/); [S], [mavenkim2](https://mavenkim2.github.io/2025/11/09/interactive-moana-part2.html)) |
| **Cluster templates** | Topology without positions. A compute shader writes positions, then the template is instantiated into a CLAS | A brick mould | For animated, tessellated or displaced geometry. NVIDIA's terrain sample uses 636 templates ([V], [whitepaper](https://github.com/NVIDIA-RTX/Whitepapers/blob/main/dx_clusters_and_ptlas/README.md)). This is EV's M11 "cluster-template ocean", not Zorah |
| **PTLAS** (partitioned TLAS) | A TLAS split into spatial partitions, where only changed partitions are rebuilt. `UPDATE_INSTANCE` swaps the BLAS an instance points to (an LOD swap) | Rebuilding one street instead of the whole city map | Domino sample (>100 K objects): full TLAS rebuild 2.88 ms against 0.79 ms with 4,702 localised writes, with slightly slower tracing ([V], [DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)) |

All of it is **GPU-driven**. `GetRTASOperationPrebuildInfo()` sizes a whole batch, and `ExecuteIndirectRTASOperations()`
reads argument arrays (and, where supported, counts) from GPU memory. Dependent stages need separate calls with
barriers: **cluster builds, then cluster-BLAS builds, then PTLAS builds**. With "implicit destinations" the driver packs
results and writes back their addresses ([V], [DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)).
In practice the host-side size estimates are "often 3-5x bigger than actual", so vk_lod_clusters keeps CLAS storage
sparse and grows it on demand ([V], [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)). Scratch
memory is much *higher* with clusters (526 MiB against 1.83 MiB static in Microsoft's test), and traversal can be
slightly slower. A second-hand report puts Alan Wake 2 at "~0.5 ms worse trace speed" ([V],
[DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/); [S],
[mavenkim2](https://mavenkim2.github.io/2025/11/09/interactive-moana-part2.html)).

**Two names, one idea.** "RTX Mega Geometry" is NVIDIA's brand. On DX12 it ships through **NVAPI**
(`NvAPI_D3D12_GetRaytracingMultiIndirectClusterOperationRequirementsInfo`, `NvAPI_D3D12_BuildRaytracingPartitionedTlasIndirect`
and related calls), and on Vulkan through `VK_NV_cluster_acceleration_structure` and
`VK_NV_partitioned_acceleration_structure`. It runs on all RTX GPUs from Turing on, and Blackwell adds dedicated
cluster hardware ([V], [NVAPI docs](https://docs.nvidia.com/nvapi/globals_func_n.html);
[vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters);
[S], [Tom's Hardware](https://www.tomshardware.com/pc-components/gpus/testing-nvidias-rtx-mega-geometry-tech-vram-reducing-tech-a-leap-forward-for-path-traced-rendering)).
**DXR Clustered Geometry + Partitioned TLAS** is Microsoft's standard version of the same concepts. It shipped as a
**preview on 2026-10-28** in Agility SDK **1.722.0-preview** with **SM 6.10** (DXC 1.10.2605.37), requires Windows
Developer Mode, and lists **all GeForce RTX, AMD Radeon RX 9000, Intel Arc B-series and WARP**. "No new hardware
capabilities are required beyond existing raytracing support". Inline ray tracing opts in through a clustered-geometry
`RayQuery` flag, and there is no retail date ([V],
[DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)). NVIDIA's DXR path needs Game Ready driver
621.01 or newer ([V], [whitepaper](https://github.com/NVIDIA-RTX/Whitepapers/blob/main/dx_clusters_and_ptlas/README.md)).
EV's laptop reported SM 6.8 on 2026-11-23 (`plan.md` Hardware table), so its driver needs an update before any of this.
Microsoft says RTXMG with Zorah "hasn't been tested on other vendors' GPUs yet", so nobody has published Zorah on AMD
through this path ([V], [DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)).

**AMD's own direction is a data format, not an API.** AMD's Dense Geometry Format (DGF) compresses meshlets to about
**3–4 bytes per triangle** for "future GPU architectures" to consume directly. Measured examples: 1.6 M triangles in
5.7 MB, and 12.7 M triangles in 41.3 MB ([V],
[GPUOpen: Solving the dense geometry problem](https://gpuopen.com/learn/problem_increasing_triangle_density/)). No
source says RDNA 4 decodes DGF in hardware, and the Vulkan extension `VK_AMDX_dense_geometry_format` is provisional
([V], [GPUOpen DGF Vulkan extension](https://gpuopen.com/learn/dense-geometry-format-amd-vulkan-extension/)). On the
9070 XT, DGF could only serve as an on-disk or streaming format decoded in a shader. It does not shrink RDNA 4's
48 B/triangle BLAS [I].

### Recommendation: keep the idea, skip the vendor API, treat the DXR preview as an optional late milestone

**Use NVAPI RTX Mega Geometry: no.** It would run only on the 8 GB laptop, which is below RTXMG's 10 GB recommendation
([RTXMG](https://github.com/NVIDIA-RTX/RTXMG)). It would also break EV's rule that vendor-only extras are never required
(`plan.md` D16).

**Use the DXR Clustered Geometry preview: yes, but as optional milestone Z7, on an experiment branch, after the retail
path works.** Four reasons [I]:

1. It is where DXR is going ("the most significant update since its debut in 2018"), so learning it is not a dead end
   ([DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)).
2. It runs on *both* of EV's GPUs and on WARP from one code path.
3. It is compatible with EV's inline-RayQuery compute design.
4. It is the only known way to change a cluster cut every frame at interactive AS cost.

**It must not be the foundation.** Four reasons:

1. It needs Agility 1.722-preview, SM 6.10 and Developer Mode, while EV's D3 says "Preview SDKs only on experiment
   branches".
2. The API can change before retail.
3. It is useless until EV has the DAG, the streaming and the cut selection, which are 80 % of the work.
4. Its benefit on RDNA 4 at Zorah scale is unmeasured.

Building the retail "cut BLAS" path first (Z5) also gives Z7 its A/B baseline: same cut, same image, build ms and
memory compared on both PCs. That turns the milestone into a measurement rather than an act of faith [I].

**With the performance goal, Z7 is "optional but expected".** For a correct path-traced Zorah, Z7 is not needed. For
reasonable frame times *while the camera moves*, it probably is [I]. Retail cut-BLAS rebuilds either stall frames or
lag behind the camera. CLAS is the only published way to keep AS work in the low milliseconds when the cut changes
every frame. Microsoft's RX 9070 sample measured 788 → 3.11 ms of AS build and 72.6 → 9.27 ms of per-frame ray tracing
([DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)). Plan for it, and decide at Z6 from the
measured Z5 rebuild cost.

## Seven ways to show Zorah, and only cluster LOD shows all of it

Every option can be ranked by how much of Zorah it shows on 16 GB and 8 GB. The budget arithmetic starts from zeux's
compacted `PREFER_FAST_TRACE` BLAS measurements on Bistro: **47.9 B/triangle on the RX 9070 (RDNA 4), 25.7 B on the
RTX 3050 (Ampere)**. That is a "2.5x disparity". zeux notes that fp16 or snorm16 positions are needed to get these
sizes, and that `LOW_MEMORY` builds can shrink BLASes on some drivers ([V],
[zeux, Measuring acceleration structures](https://zeux.io/2025/03/31/measuring-acceleration-structures/)). At those
rates the full 1.63 G unique triangles would need about **77 GB of BLAS on the 9070 XT and about 42 GB on the laptop**
[I]. Even the RTXMG "courtyard" view (56 M unique / 778 M instanced triangles resident) would be about 2.7 GB / 1.4 GB
at full detail [I from
[RTXMG](https://github.com/NVIDIA-RTX/RTXMG)]. NVIDIA's own renderers show the target. zeux ran Zorah with three 2 GB
pools (textures, geometry, CLAS) at "a bit over 7 GB" on a 12 GB RTX 5070. Measured geometry was 996 MB and CLAS 880 MB,
and "the 2 GB geometry pool still ran out during flythroughs" ([V],
[zeux 2026](https://zeux.io/2026/09/30/billions-of-triangles-redux/)). In 2025 it ran on an **8 GB RTX 3050 at 26 ms
ray traced** ([V], [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)).

| Option | Zorah on RX 9070 XT (16 GB) [I] | Zorah on RTX 3070 Ti Laptop (8 GB) [I] | Effort [I] | What it teaches | Verdict for EV [I] |
|---|---|---|---|---|---|
| (a) Brute force: one BLAS per unique mesh, instancing, compaction | A spatial **subset**, under ~10 % of unique triangles | Similar share (smaller BLAS, less VRAM) | 1–2 weeks after the converter | Compaction, instancing, memory accounting | Do it (Z2) as the full-detail ground truth for the LOD stages |
| (b) Offline LOD chains per mesh, distance-picked per instance | Whole scene at a coarse fixed budget; near detail capped | Same, half the budget | 2–4 weeks | Simplification error, LOD selection | Do it *from the DAG* (Z4 uniform cuts), not as separate chains. Stochastic LOD for no popping uses the 8-bit instance mask that M2w wants for ocean exclusion ([NVIDIA stochastic LOD](https://developer.nvidia.com/blog/implementing-stochastic-lod-with-microsoft-dxr)) |
| (c) Proxy meshes for rays, full detail for raster primaries (UE5 fallback meshes) | Fits, but biased | Fits, but biased | Medium, needs a raster primary pass | Proxy mismatch, self-shadowing | Not for a reference path tracer. UE users report RT shadow mismatches from exactly this ([S], [UE forum](https://forums.unrealengine.com/t/nanite-and-path-tracing/560698)). At most for M8b |
| (d) Meshlets without LOD | **No RT memory gain**: the BLAS still holds every triangle | Same | 1 week | Clusterization, bounds | Groundwork only (Z3) |
| (e) Cluster DAG + streaming + **plain DXR BLAS rebuilt from the cut** | Plausibly the **full scene**, with rebuild hitches and lower detail than CLAS | Full scene with smaller pools and a 2 px error | Months | DAG, error metrics, cracks, residency, async IO | **The retail core** (Z4–Z6) |
| (f) (e) + **DXR Clustered Geometry + PTLAS preview** | Full scene; the API's design point | Full scene at lower quality | +2–4 weeks on top of (e), plus preview risk | Modern RT geometry pipeline | Optional Z7 |
| (g) CPU reference (pbrt-v4 / Mitsuba 3) on a subset | n/a | n/a | Low | Ground truth independent of EV's LOD | Optional check on the Z2 subset; pbrt-v4 needed 32 GB of RAM for Moana ([V], [Pharr](https://pharr.org/matt/blog/2021/07/25/moana-gpu-part-1)), so full Zorah is out |
| (h) Camera-radius region chunks | Full detail near the camera, nothing or proxies beyond | Smaller radius | Medium | Spatial partitioning | Rejected: rays leaving the region hit nothing, which biases GI |

The value order for a learner is (a) → (d) → (e) → (f). Each stage reuses the previous one. The converter and pack
format from (a) carry the clusters of (d), (d)'s clusters are the DAG leaves of (e), and (e)'s resident clusters are
what (f) turns into CLASes. (c) and (h) are shortcuts that bias a ground-truth renderer, and they fit M8b's real-time
mode at best [I].

### The retail path tracer design: one RT cut, rebuilt BLASes, a frozen cut while accumulating

**One cut for all rays, chosen without the frustum.** A rasterizer's LOD cut is frustum- and occlusion-culled. A path
tracer needs geometry behind the camera too, for reflections, shadows and GI. vk_lod_clusters lets frustum and
occlusion "only influence the LoD factors per-instance through a simple heuristic" for RT
([V], [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)). Because EV traces primary rays as well, a
single RT cut gives automatic primary/secondary consistency. The mismatch problems that UE and NVIDIA's stochastic-LOD
article describe ("missed or spurious hits", "hole artifacts") only appear when raster primaries use a finer LOD than
the BLAS ([V], [NVIDIA stochastic LOD](https://developer.nvidia.com/blog/implementing-stochastic-lod-with-microsoft-dxr);
[GPUOpen multi-resolution BVH](https://gpuopen.com/learn/why-multi-resolution-geometric-representation-bvh-ray-tracing/)).
The selection metric is the standard projected sphere error: `error / max(distance(center, camera) − radius, znear)`
compared against a one-pixel threshold ([V], [clusterlod.h](https://raw.githubusercontent.com/zeux/meshoptimizer/master/demo/clusterlod.h);
[vk_lod_clusters lod_generation.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/lod_generation.md)).
It is applied by distance only, so off-screen surfaces near the camera stay detailed.

**BLASes are rebuilt from the cut, per unique mesh, on a budget** [I]. Without CLAS, the cheapest correct option is to
copy the selected clusters' (decoded, float3) triangles into a per-mesh BLAS input buffer and rebuild that mesh's BLAS
when its cut changes beyond a hysteresis margin. Rebuilds are capped at a few million triangles per frame, and the old
BLAS stays in the TLAS until the new one has finished. This matches vk_lod_clusters' "BLAS sharing lets instances reuse
another instance's BLAS" and its note that streaming demand is per geometry, so "the most demanding instance sets
detail for all" ([V], [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters);
[hitbased_streaming.md](https://raw.githubusercontent.com/nvpro-samples/vk_lod_clusters/main/docs/hitbased_streaming.md)).
Two refinements can follow later. The K nearest instances of a mesh can get their own cut, and big single meshes
(terrain, rock walls) get a spatially varying cut, because the DAG test is per group, not per mesh. A per-cluster BLAS
with one TLAS instance per selected cluster is the other retail option. At ~778 M instanced triangles / 128 it would mean
about 6 M TLAS instances per frame, so it is rejected [I]. EV already has a BLAS cache with deferred retirement (M1
task 3, `build-log.md`). The cut BLAS extends it rather than replacing it. No published number exists for plain-DXR
rebuild cost from cluster cuts, so Z5 must measure it ([V] gap in the notes).

**Reference mode must freeze the cut** [I]. EV's accumulation resets on a scene-version counter (`plan.md` D7). If the
LOD cut or streaming residency changes mid-accumulation, the image averages different geometries. The panel needs a
"cut frozen / settling" state. In reference mode, wait until the request queue is empty, freeze cut and residency, then
accumulate. In interactive mode, bump the scene version whenever a cut change is installed. The pixel error threshold
also becomes a bias knob in the M8c comparisons. The white furnace test is unaffected, but FLIP against the Z2
full-detail subset measures LOD error directly.

**Watertightness is a ray-tracing requirement, not a raster nicety.** Any hole in the cut leaks light in a path
tracer. The DAG guarantees crack-free borders only if each group's error and sphere are shared by its clusters, are
conservative (the sphere bounds the generating geometry), and never decrease toward coarser levels. "The angular error,
or whatever metric is compared to a threshold, must never decrease with each level of decimation"
([V], [lod_generation.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/lod_generation.md)). Position
quantisation must use **one mesh-global grid** so duplicated border vertices land on identical coordinates
([V], [AMD GPUOpen, Meshlet compression](https://gpuopen.com/learn/mesh_shaders/mesh_shaders-meshlet_compression/)).
Hobbyists hit these exact bugs. jglrxavpok found that clusters with `parentError == selfError` never render and that
group members must share bounds or you "expect missing meshlets, or overlapping meshlets!"
([S], [jglrxavpok](https://jglrxavpok.github.io/2024/04/02/recreating-nanite-runtime-lod-selection.html)). JMS55 calls
DAG quality "the most important part of virtual geometry (and the hardest to get right)"
([S], [Bevy 0.16](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16)).

**Don't write the DAG builder from a blank page.** meshoptimizer's MIT single header `demo/clusterlod.h` does
clusterize → partition → lock borders → simplify to 50 % → re-split, with monotonic group errors and spheres. Its RT
config (`clodDefaultConfigRT`: `max_vertices = min(256, 2·max_triangles)`, spatial clusters) is what zeux used for
Zorah at 128 triangles ([V], [clusterlod.h](https://raw.githubusercontent.com/zeux/meshoptimizer/master/demo/clusterlod.h);
[zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)). 128 triangles / up to 256 vertices fits the
DXR CLAS limit exactly, so the same clusters serve Z5 and Z7 [I]. NVIDIA archived its own `nv_cluster_lod_builder` on
2025-11-13 and points to `clusterlod.h` ([V], [nv_cluster_lod_builder](https://github.com/nvpro-samples/nv_cluster_lod_builder)).
For EV's learning style, the instructive route is to read `clusterlod.h` whole and re-implement its loop in the
converter by calling the meshoptimizer primitives (`meshopt_buildMeshletsSpatial`, `meshopt_partitionClusters`,
`meshopt_simplifyWithAttributes` with `LockBorder | Sparse | ErrorAbsolute`), keeping the header as the answer key [I].

**The raster half of Nanite is mostly optional for EV** [I]. Mesh/amplification shaders, two-pass HZB occlusion,
64-bit visibility buffers and software rasterization exist because a rasterizer must touch every visible triangle every
frame. A pure path tracer skips all of them. vk_lod_clusters' software raster only "pays off where triangles approach
pixel size, for example Zorah at 3840x2160", and Bevy measured software raster at only "10-20% faster than mesh shaders
in most scenes" ([V], [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters);
[S], [JMS55 Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15)). Meshlet raster matters only
if M8b's G-buffer has to show Zorah. In that case the simpler choice is **traced primaries from the same RT cut** (M2
already writes primary-hit depth/normal/instance from RayQuery). A mesh-shader raster of the cut is optional Z9.

## Streaming keeps a resident coarse floor and a 1–1.5 GB pool

**Nanite and vk_lod_clusters share one shape.** A small always-resident coarse part (Nanite root pages, vk_lod_clusters'
lowest-LOD group per geometry) sits next to a fixed pool of streamed units. The LOD traversal writes "wanted but
missing" requests and last-used stamps. The CPU trims them to a per-frame and memory budget and loads. A GPU update pass
patches address tables, and only then is evicted memory reused. The frame always renders the coarsest resident cut, so
latency shows up as temporary coarseness, never as holes ([V],
[vk_lod_clusters streaming.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/streaming.md);
[UIUC CS418 Nanite text](https://cs418.cs.illinois.edu/website/text/nanite.html)). Nanite's pool defaults to **512 MB**
of 128 KB pages. An undersized pool makes clusters stream in and out even for a static view, and resizing it is a full
teardown ([S], [Epic forum](https://forums.unrealengine.com/t/is-changing-r-nanite-streaming-streamingpoolsize-at-runtime-production-safe/2836829)).
For RT, vk_lod_clusters builds CLAS for newly loaded groups during the update step. It uploads positions only
temporarily and reads them back at hits through `TriangleObjectPositions()`, now an SM 6.10 intrinsic in the DXR
preview ([V], [streaming.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/streaming.md);
[DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)).

**Rays, not the camera, decide what is needed.** vk_lod_clusters' optional **hit-based streaming** works like this.
Closest-hit shaders `atomicMax` a packed (frame, ray-cone width) word per resident group, demand propagates through the
DAG, and groups unload fine to coarse after 16 + 32 frames without hits. On Zorah it cut residency from **32,641 groups
/ 1049 MiB to 18,188 groups / 648 MiB** for about 0.1 ms per frame. Most of the saving comes from the ray-cone LOD
adjustment, while hit recording alone saves only 1–4 %. Path-tracer bounces keep shifting demand on every frame, so
hysteresis is mandatory ([V],
[hitbased_streaming.md](https://raw.githubusercontent.com/nvpro-samples/vk_lod_clusters/main/docs/hitbased_streaming.md)).
In EV this is a second step after camera-driven streaming. After a committed triangle hit in the inline RayQuery loop,
`InterlockedMax` a packed word into `groupHit[groupId]` for primary and first-bounce hits only. The ray-cone code
doubles as texture-mip selection later [I].

**I/O: a worker thread first, DirectStorage as an upgrade.** DirectStorage **1.4 went GA on 2026-12-01** with Zstd next
to GDeflate. GDeflate "still has lower decode latency", and RX 9000 users need **Adrenalin 26.11.2 or newer** to avoid a
GACL PSO crash ([V],
[DirectX blog, DirectStorage 1.4 GA](https://devblogs.microsoft.com/directx/directstorage-1-4-and-the-game-asset-conditioning-library-1-2-are-now-available/)).
Microsoft's guidance is to read at least 32 KiB per request, compress each request on its own, put one fence signal per
batch rather than per read, and expect requests to complete out of order
([V], [DeveloperGuidance.md](https://raw.githubusercontent.com/microsoft/DirectStorage/main/Docs/DeveloperGuidance.md)).
PCIe 4 NVMe delivers about 7 GB/s raw, and GPU GDeflate reached 14.6–16.8 GB/s of decompressed output in PCGH's tests
([S], [Tom's Hardware](https://www.tomshardware.com/news/directstorage-performance-amd-intel-nvidia)). For a learner
the simpler first version is overlapped `ReadFile` on a worker thread, CPU `meshopt_decodeMeshlet` / vertex decode
(meshoptimizer's codecs decode at 3–10 GB/s on a desktop CPU), and an upload ring on EV's existing copy queue
([V], [meshoptimizer README](https://raw.githubusercontent.com/zeux/meshoptimizer/master/README.md)). Memory-mapped
reads on the render thread (Solis's approach) page-fault synchronously and hitch [I]. At 60 fps, 3–5 GB/s of random
128 KiB reads is about 400–650 pages per frame, so a cap of a few hundred pages per frame is the right order [I].

**Budgets per GPU** [I, starting points to measure]. Poll `IDXGIAdapter3::QueryVideoMemoryInfo` and size pools to about
90–95 % of `Budget` minus fixed allocations. Dawn caps at 0.95 ([V],
[Microsoft Learn Residency](https://learn.microsoft.com/en-ie/Windows/Win32/direct3d12/residency);
[Dawn ResidencyManagerD3D12](https://dawn.googlesource.com/dawn/+/4e2d7cff8fc304aa9cd7cb6476c7ff72f289ed95/src/dawn_native/d3d12/ResidencyManagerD3D12.cpp)).
Keep each pool buffer under 2 GB, the per-buffer cap that Nanite works within on D3D12
([S], [Epic forum](https://forums.unrealengine.com/t/cannot-allocate-more-root-pages/2651336)).

| Item (geometry-only Zorah, clay render) | RX 9070 XT 16 GB [I] | RTX 3070 Ti Laptop 8 GB [I] |
|---|---|---|
| OS/driver reserve (Budget < physical) | 1–1.5 GB | 0.7–1 GB |
| Render targets, accumulation, denoiser | 1–1.5 GB | 0.6–1 GB |
| Resident metadata + root groups + their BLASes | 0.5–1 GB | 0.5–1 GB |
| Geometry stream pool (vk_lod_clusters used 0.65–1.05 GiB for Zorah PT) | 1.5 GB | 0.6–0.8 GB |
| Cut BLASes (retail, ~48 / ~26 B/tri) or CLAS + scratch (Z7) | 3–5 GB | 1–2 GB |
| Upload/staging rings | 128–256 MB | 64–128 MB |

The laptop will need a coarser threshold (2 px) and a smaller pool. That is acceptable for a comparison machine.

**Textures are a separate project.** vk_lod_clusters does not stream textures at all. It loads them at init under a
4 GiB cap and drops fine mips round-robin ([V],
[docs/materials.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/materials.md)). Hardware sampler
feedback records raster/compute `Sample` calls, not explicit-LOD lookups from ray hits, so a path tracer needs a
software feedback buffer instead (texture id + wanted mip from ray cones) [I]. Since the textured Zorah does not fit
the disk anyway, texture streaming is optional Z8, gated on a bigger drive.

## Solis loads Zorah, but its path tracer never sees it

**What it is.** Solis is Vladimir Kosachev's solo C++ engine with a bindless Vulkan + DX12 RHI and a frame graph. It
has about 150 commits and 26 stars. It became **MIT only on 2026-12-01**, the day before this research
([V], [Solis repo](https://github.com/VrKosachev/Solis); [LICENSE](https://github.com/VrKosachev/Solis/blob/main/LICENSE)).
Its meshlet pipeline is ten months old, and page streaming was added on 2026-11-10
([V], [commits](https://github.com/VrKosachev/Solis/commits/main)). It is NVIDIA-centric (DLSS via Streamline, RTXDI,
NRD), and nothing shows it was tested on AMD.

**It really loads the geometry-only Zorah, with caveats.** The editor test scene hard-codes
`E:/nv_samples/zorah_scene/zorah_main_public.v2.gltf`, and a `remove_large_subentities` pass deletes every child larger
than 100 units on any axis or named "Fog". That likely removes the terrain and the mountains
([V], [EditorDefaultScene.h L144-188](https://github.com/VrKosachev/Solis/blob/8a2fbec0442c14cb113278f37a6092e715c6be6e/Engine/src/Editor/EditorDefaultScene.h#L144-L188)).
The README claims "36 copies into a single world … using up to 1 GB of VRAM". The committed loop renders one copy, and
the "1 GB" is the geometry pool only (`POOL_PAGE_COUNT = 8192` × 128 KB), excluding root pages, metadata, G-buffers and
RT ([V], [README](https://github.com/VrKosachev/Solis#geometry-streaming);
[GeometryStreaming.cpp](https://github.com/VrKosachev/Solis/blob/8a2fbec0442c14cb113278f37a6092e715c6be6e/Engine/src/Rendering/GeometryStreaming.cpp)).
The one screenshot shows 91 FPS at 1280×720 and 24.85 M triangles, untextured, with no GPU named
([V], [zorah-copies.png](https://github.com/VrKosachev/Solis/blob/main/.github/images/zorah-copies.png)).

**What EV can learn from it** (all verified in the source). The **importer** parses with cgltf and memory-maps the
buffers. It deduplicates meshes, sorts jobs biggest-first, and schedules worker threads against a RAM budget of
"available RAM minus 1 GB" with a "4 × vertex+index bytes" estimate, releasing mapped pages with `DiscardVirtualMemory`.
That is the exact recipe for out-of-core conversion on a 31.7 GB machine. The **builder** calls `clusterlod.h` with
`partition_spatial`, `partition_sort` and `partition_size = 16`, plus attribute weights and UV protection. It then
builds an **8-wide BVH over LOD groups** with `meshopt_spatialClusterPoints` and a conservative max error, which is the
traversal structure that `clusterlod.h` alone lacks. Positions are quantised to one per-mesh power-of-two grid with
per-meshlet bit widths, and indices are stored with `meshopt_encodeMeshlet`. Pages are written coarse→detailed, with a
pinned **64 KB root page** and **128 KB** streaming pages addressed as `page << 17 | offset`. **Streaming** takes about
320 lines: GPU `InterlockedMax` frame stamps for LRU, a deduplicated request list capped at 1024, readback with
frames-in-flight latency, and a CPU LRU that loads at most 64 pages per frame, coarser first
([V], [MeshletBuilder.cpp](https://github.com/VrKosachev/Solis/blob/8a2fbec0442c14cb113278f37a6092e715c6be6e/Engine/src/Rendering/MeshletBuilder.cpp);
[GltfImporter.cpp](https://github.com/VrKosachev/Solis/blob/8a2fbec0442c14cb113278f37a6092e715c6be6e/Engine/src/Assets/GltfImporter.cpp);
[GeometryStreaming.cpp](https://github.com/VrKosachev/Solis/blob/8a2fbec0442c14cb113278f37a6092e715c6be6e/Engine/src/Rendering/GeometryStreaming.cpp)).
The suggested reading order is `MeshletBuilder.cpp`, then `shaders/gpu_driven/streaming.h` (error metric), then
`GeometryStreaming.cpp`, then `meshlet_traverse.hlsl`.

**Solis rasterizes Zorah, it does not path trace it.** The streamed Zorah meshes are drawn by a mesh shader (or a
vertex-shader `DrawIndirect` fallback) into a classic deferred G-buffer
([V], [gbuffer.hlsl](https://github.com/VrKosachev/Solis/blob/8a2fbec0442c14cb113278f37a6092e715c6be6e/Engine/shaders/gbuffer.hlsl)).
Its ray-traced effects skip streamed meshes because of a **design choice in its code**, not because tracing them is
impossible. The RT scene builds BLASes only from "traditional" index/vertex buffers, and the streamed meshlet data is
never turned into a BLAS. Any engine that has the cluster data resident can build BLASes (retail) or CLASes (DXR
preview) from it, which is exactly what vk_lod_clusters and RTXMG do and what EV's Z5–Z7 add [I].

**What EV must not copy.** The decisive flaw for a path tracer: `RayTracingScene::setInstance` returns early when
`!mesh->indexed`, and meshlet meshes have no indexed geometry. Any glTF above 1 M vertices switches to meshlets
automatically. So **Zorah is invisible to Solis's DDGI, RT shadows and inline-RayQuery path tracer**, and "RTX Mega
Geometry" sits under "Coming next" ([V],
[RayTracingScene.cpp](https://github.com/VrKosachev/Solis/blob/8a2fbec0442c14cb113278f37a6092e715c6be6e/Engine/src/RHI/RayTracing/RayTracingScene.cpp);
[README](https://github.com/VrKosachev/Solis#coming-next)). The second flaw is the persistent-thread traversal
(`meshlet_traverse.hlsl`, "Reference: NVIDIA vk_lod_clusters"). It builds 32-bit lane masks for 32-thread groups
without `[WaveSize(32)]`. On RDNA, a wave64 compile would leave half the lanes unprocessed and overflow the masks [I].
Persistent spin loops also rely on forward progress that D3D12 does not guarantee, and NVIDIA itself disables its
persistent kernel "for non-NVIDIA hardware" ([V], [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)).
The smaller ones: a 1D `DispatchMesh` count can exceed D3D12's 65,535-per-dimension limit, mesh-shader outputs are fixed
at 128 while import settings allow 256, I/O is page faults on the render thread, the pool is fixed with no VRAM budget
query, and the README contradicts the code on meshlet size (64/124 against the default 128/128) and on backface culling
[I from code reading]. Much of Solis derives from `clusterlod.h` (MIT) and vk_lod_clusters (Apache-2.0), so EV is better
off learning from and crediting the originals, with Solis as a worked DX12-capable example [I].

**Other DX12 references are thin.** No complete open-source DX12 cluster-DAG renderer with ray tracing was found. The
closest DX12 hobby projects are Nyx (MiniEngine, SM 6.6, streams a prebuilt Zorah cache with 256 KB LZ4 pages, **no ray
tracing**), GuilBlack's 2026 course project (`clusterlod.h` + HLSL GPU traversal, single mesh, NVIDIA-only testing) and
SimNanite (BVH traversal instead of DAG traversal, no streaming)
([S], [Nyx](https://github.com/unitycoder/Nyx); [GuilBlack](https://guilblack.github.io/);
[SimNanite blog](https://shawntsh1229.github.io/2024/05/08/Simplified-Nanite-Virtualized-Geometry-In-MiniEngine)). For
the path-traced side, the full references are Vulkan's **vk_lod_clusters** (Apache-2.0, loads Zorah, path tracing,
streaming, hit streaming, PTLAS) and DX12 **RTXMG v2.2.0** (HLSL path tracer over Zorah, `--cluster-api dxr|nvapi`)
([vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters); [RTXMG](https://github.com/NVIDIA-RTX/RTXMG)). On
the 9070 XT, vk_lod_clusters' raster mode should run (it uses `EXT_mesh_shader` and falls back to raster without the NV
cluster extension). That makes it a free visual reference for the same Zorah views, if its 26 GB cache fits [I].

## "Reasonable" means about 33 ms at 1080p, 1 spp, on the 9070 XT

**Published reference points** come from other GPUs and other renderers. None was measured on an RX 9070 XT or an
RTX 3070 Ti Laptop.

| Source | GPU | What was measured | Number |
|---|---|---|---|
| RTXMG, Zorah courtyard ([V], [RTXMG](https://github.com/NVIDIA-RTX/RTXMG)) | RTX 5090 | Full frame, 4K output with DLSS Quality, 56 M unique / 778 M instanced triangles resident, 1.5 GB mesh + 2.3 GB CLAS | **15.5 ms** |
| zeux 2025 ([V], [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)) | RTX 3050 8 GB | vk_lod_clusters Zorah, ~2 GB geometry pool, ray traced vs rasterized (resolution not stated in the notes) | **26 ms RT**, 16 ms raster |
| vk_lod_clusters hit streaming ([V], [hitbased_streaming.md](https://raw.githubusercontent.com/nvpro-samples/vk_lod_clusters/main/docs/hitbased_streaming.md)) | RTX PRO 5000 Blackwell | Zorah path traced, 1440p–4K with DLSS RR, with/without hit streaming | 16.45 / 16.55 ms |
| Microsoft clustered sample ([V], [DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)) | **RX 9070** | Animated test scene (not Zorah): traditional BLAS vs clustered | 1.2 vs 79 FPS; RT 72.6 vs 9.27 ms; AS build 788 vs 3.11 ms |
| Solis screenshot ([V], [image](https://github.com/VrKosachev/Solis/blob/main/.github/images/zorah-copies.png)) | not named | **Raster**, 1280×720, untextured | 91 FPS (10.88 ms) |

These numbers are not like-for-like. RTXMG and vk_lod_clusters render at a lower internal resolution with DLSS, they
use NVIDIA-tuned shading, and zeux's resolution and shading load are not given [I]. The useful readings are three [I].
NVIDIA's full Zorah path tracers land around **15–16 ms on top-end Blackwell**. An **8 GB entry-level Ampere card**
still traces Zorah at **26 ms**, so 8 GB is a workable floor. And on the RX 9070 itself, the gap between rebuilding
BLASes and using clusters is an order of magnitude in AS build time.

**Proposed targets for EV** [I], as judgement to test, not sourced performance claims:

| | RX 9070 XT (16 GB) | RTX 3070 Ti Laptop (8 GB) |
|---|---|---|
| Interactive (flying the camera path) | 1920×1080, 1 spp, 3 bounces + NEE (sun, sky), clay material, τ = 1 px: **≤ 33 ms p95** (30 fps); stretch **≤ 16.6 ms** | 1920×1080 or 1600×900, 1 spp, 2–3 bounces, τ = 2 px: **≤ 50 ms p95** (20 fps) |
| AS work per frame | ≤ 3–5 ms (CLAS/BLAS + TLAS), never a single frame > 50 ms | ≤ 5–8 ms |
| Resident geometry + AS | ≤ ~4–5 GB | ≤ ~2–2.5 GB |
| Streaming | 0 stalls (no frame > 2× median from I/O); full detail ≤ 1 s after a camera jump | same, ≤ 2 s |
| Reference mode (static view) | ≥ 30 spp/s at 1080p once the cut is frozen; ~1,000 spp in under a minute | ≥ 20 spp/s |

The flying targets roughly double zeux's 3050 figure for a GPU budget in a much higher class (9070 XT), and allow the
laptop a coarser LOD. Treat the 9070 XT stretch goal as "matches NVIDIA's own sample class". EV's frame also contains
its full path-tracer shading, so the first honest Z6 measurement may well be 2–3× slower than these targets [I].
Denoising (M7 OIDN, M8b real-time denoiser) comes on top and is measured separately.

**Which stages give the biggest performance steps** [I, ordered by expected impact]:

1. **Z5 → Z7, cut changes without big BLAS rebuilds.** This is the largest single step for a moving camera. Microsoft's
   788 → 3.11 ms AS build on an RX 9070 shows the order of magnitude
   ([DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)). Retail Z5 gets part of the way with
   rebuild budgets, hysteresis and sharing BLASes across instances.
2. **Z4/Z5, LOD itself.** BVH traversal cost grows roughly logarithmically with triangle count, so LOD mainly buys
   memory. The memory is what lets the whole scene be resident at all, and fewer, larger-than-pixel triangles also mean
   fewer box/triangle tests near the camera.
3. **Scene overlap.** NVIDIA ships a `no_mountains` config because the background mountains overlapping the buildings
   hurt ray tracing ([scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)). Microsoft
   warns that overlapping PTLAS partitions hurt traversal
   ([DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)). Measure with and without the mountains,
   and split huge instances.
4. **Z6 hit-based streaming.** It saved 44 % resident geometry on Zorah for ~0.1 ms
   ([hitbased_streaming.md](https://raw.githubusercontent.com/nvpro-samples/vk_lod_clusters/main/docs/hitbased_streaming.md)).
   That is what makes τ = 1 px possible on the 8 GB laptop.
5. **TLAS policy.** Rebuild-on-dirty in reference mode, and PTLAS (Z7) for Junkworld's 2 M instances. A full rebuild
   of >100 K instances already costs 2.88 ms ([DirectX blog](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)).
6. **BLAS memory tricks.** Compaction, fp16/snorm16 positions, and possibly `LOW_MEMORY`
   ([zeux AS measurements](https://zeux.io/2025/03/31/measuring-acceleration-structures/)). These matter most on RDNA 4,
   whose BLASes are ~2× NVIDIA's.
7. **Path-tracer-side work** that EV's roadmap already has: O1 (reference renderer optimisation), M5c (wavefront and
   sorting), M8b (1 spp + denoiser), M9 caches as path terminators. Clay-render Zorah has one material, so divergence
   comes from geometry, not shading.

## An eleven-stage Z track for EV's roadmap

The developer writes every stage, so each one is small, ends in something visible or measurable, and names what it
teaches. **Core of the track: Z0–Z6**, which is the minimum to path trace full geometry-only Zorah on retail DXR, plus
**Z10**, the closing performance pass toward the targets above. **Optional: Z7–Z9**, plus the optional items marked
inside stages. Z7 is the optional stage most likely to be needed for the performance goal. The whole Z track is a side track. It does not block
the spectral/GI core (M4–M10), and per EV's rule each optional item gets an "ask now or skip?" at its moment. All
durations are part-time estimates [I], in line with JMS55's "several months" for a raster-only first version
([S], [Bevy 0.14](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14)). The total for Z0–Z6 is about
**4–6 months** [I]. Reaching the performance end state (Z7 + Z10) adds about 1–2 months [I].

| Stage | What it teaches | Prerequisites | Effort [I] | Optional parts |
|---|---|---|---|---|
| **Z0** AS memory accounting | Post-build info queries, BLAS compaction, VRAM budget API, B/tri on two vendors | M1 (BLAS cache) | 2–4 days | — |
| **Z1** Offline converter + EV pack | glTF internals and extensions, meshopt decoding, memory mapping, out-of-core scheduling under a RAM budget, binary formats | S0 tasks 1–2 (material/emissive plumbing), M3 GPU material struct | 2–3 weeks | fastgltf instead of cgltf |
| **Z2** Brute-force subset + instancing | Instancing at scale, global geometry buffer, TLAS rebuild-on-dirty, the memory ceiling | Z0, Z1; M8a **or** one global vertex/index buffer | 1–2 weeks | pbrt-v4/Mitsuba render of the same subset |
| **Z3** Clusters + cluster debug views | Clusterization (spatial/RT builder), bounds, ID mapping at hits | Z2 | ~1 week | — |
| **Z4** Cluster DAG + uniform cuts | Group-decimate-split, locked borders, monotonic errors, crack testing, discrete LOD from a DAG | Z3 | 3–5 weeks (hardest for quality) | Stochastic LOD between two cuts (instance-mask bits, conflicts with M2w) |
| **Z5** Continuous RT cut + cut-BLAS rebuilds | View-independent LOD selection, BVH over groups, amortised AS rebuilds, hysteresis, accumulation vs changing geometry | Z4 | 2–4 weeks | GPU cut (level-by-level dispatches, no persistent threads) |
| **Z6** Streaming full Zorah v2 | Residency, LRU pools, async I/O, request feedback, budget-driven pools | Z5; O1 done is preferable | 4–6 weeks | DirectStorage 1.4 (GDeflate); hit-based streaming with ray cones |
| **Z7** (optional) DXR Clustered Geometry + PTLAS | CLAS/BLAS-from-CLAS/PTLAS, indirect GPU-driven AS ops, preview toolchains | Z6; experiment branch; Agility 1.722-preview + SM 6.10 DXC; Developer Mode; AMD preview driver, NVIDIA ≥ 621.01 | 2–4 weeks | `TriangleObjectPositions()` to drop resident positions |
| **Z8** (optional) Texture streaming | Ray-cone mip feedback, per-texture mip residency, BC formats | Z6; a drive with ~200 GB free for textured Zorah | 3–5 weeks | Tiled resources; Zstd + GACL |
| **Z9** (optional) Mesh-shader raster of the cut | Mesh shaders, ExecuteIndirect `DispatchMesh`, AMD/NVIDIA meshlet tuning | Z5; only if M8b's raster G-buffer must show Zorah | 2–3 weeks | Two-pass HZB occlusion |
| **Z10** Zorah performance pass | Profiling a streaming path tracer end to end: AS build vs trace vs streaming cost, budget trade-offs, one-change-at-a-time method (as O1/O2) | Z6 (+ Z7 if built); M8c `--benchmark` CLI + camera paths; O1 method | 2–4 weeks | Real-time variant with M8b denoiser |

**Where it slots into the roadmap** [I]. Z0 needs only M1 and can run any time, best right after M3 so its numbers land
in `performance.md` next to the first path-traced scenes. Z1–Z2 fit as a side track after M3 + S0, next to the M8c
"scale test (Sponza → Bistro)" and the San Miguel stress scene they help with. Z3–Z4 can follow at any time after Z2.
The natural moment is after M5, when the spectral water core is done. Z5–Z6 are the big ones, and they go after O1 and
M8a, so the reference renderer is optimised first and the many-buffer geometry has a bindless home (a single global
geometry buffer with offsets is the alternative to waiting for M8a, and it is the layout the cluster stages want
anyway). That puts Zorah before or alongside M8b, and M8b can use traced primaries from the same RT cut. Z7 comes after
Z6 on an experiment branch (`plan.md` D3: "Preview SDKs only on experiment branches"). Its PTLAS and template knowledge
also feeds M11's cluster-template ocean, so if Z7 is done, M11's ocean item gets cheaper. Z8 waits for disk space, and
Z9 is decided when M8b starts. Z10 closes the track after Z6 (and Z7, if built). It needs M8c's `--benchmark` CLI and
camera paths, so it falls after M8c, ideally next to O2, which uses the same budget-table method. Like the GI-track milestones, the Z stages have no tutor entry in `knowledge.md` §10 yet.
Write one when each comes up, with the reading list: Karis 2021 Nanite deck → `clusterlod.h` → vk_lod_clusters
`lod_generation.md` / `streaming.md` / `hitbased_streaming.md` → Microsoft's `D3D12RaytracingClusteredGeometry` sample and
`Raytracing2.md` → RTXMG `docs/ClusterLOD.md`.

**Scene per stage** [I]. Z0 and Z2 start on Bistro or Sponza (zeux's B/tri table uses Bistro) and finish on a spatial
crop of Zorah v2. Z1 is tested on threedscans, then Junkworld (many small meshes, low RAM per mesh), then Zorah v2. Z3–Z4
run on Stanford Dragon and Lucy (one 28 M-triangle mesh) before Zorah meshes. Z5 runs on the Zorah crop, then all of
Zorah v2 if the resident cut fits without streaming on 16 GB. Z6 runs on full Zorah v2, then Junkworld for instance
scale. Z7 repeats Z6's camera paths.

### Ready-to-paste milestone table

| M | Build | Verify |
|---|---|---|
| **Z0** (Zorah track; after M1, any time) AS memory accounting | `EmitRaytracingAccelerationStructurePostbuildInfo` (compacted size) per BLAS; compaction pass in the BLAS cache (`PREFER_FAST_TRACE` + `ALLOW_COMPACTION`, copy-compact, retire the original); panel: BLAS bytes pre/post, vertex/index bytes, instances, triangles, `QueryVideoMemoryInfo` Budget/Usage | Bytes/triangle on Bistro (or Sponza) on both GPUs vs zeux's table (47.9 RDNA 4 / 25.7 Ampere); compaction saving % recorded in `performance.md` |
| **Z1** (Zorah track; after S0 tasks 1–2 + M3 material struct) Offline converter + EV pack format | Separate console tool: cgltf + meshopt decode (`EXT_meshopt_compression`, `EXT_mesh_gpu_instancing`), memory-mapped input, reindex per mesh, biggest-first worker scheduler under a RAM budget (~20 GB on the 31.7 GB PC), one checkpoint per mesh (resumable), writes `[header][mesh table][instance table][geometry blobs]`; spatial-crop option (AABB) for Zorah subsets; EV loads the pack next to Assimp | threedscans + Bistro: pack-loaded traced image = Assimp-loaded image (pixel diff 0); Junkworld and Zorah v2 convert without exceeding the RAM budget (peak RSS logged); conversion time + pack size per scene |
| **Z2** (Zorah track; after Z0 + Z1; M8a or one global geometry buffer) Brute-force subset path trace | One BLAS per unique mesh shared by all instances; one global vertex/index buffer with per-mesh offsets; grey "clay" material mode for attribute-less scenes; TLAS rebuilt only when dirty; largest Zorah crop that fits on each GPU | Largest crop (unique/instanced triangles) per GPU; time to first pixel; furnace test still passes; optional: pbrt-v4/Mitsuba render of the same crop agrees within noise; this crop becomes the full-detail reference for Z4–Z6 |
| **Z3** (Zorah track; after Z2) Clusters without LOD | Converter: 128-triangle RT clusters (`meshopt_buildMeshletsSpatial`, ≤ 256 vertices), mesh-global quantisation grid; per-BLAS hit → cluster mapping buffer; debug views in the path tracer: colour by cluster ID / cluster size | Traced image identical to Z2 (same triangles, reordered); cluster count and fill stats; no RT memory gain (expected) |
| **Z4** (Zorah track; after Z3) Cluster DAG + uniform cuts | Own DAG loop following `clusterlod.h` (partition ~16, lock borders, simplify 50 %, re-split, shared monotonic group error + conservative sphere); store the DAG in the pack; build per-mesh BLASes from uniform-threshold cuts (e.g. τ = 1, 2, 4, 8… object-space units) and pick one per instance by distance; debug views: DAG level, error heatmap, forced mixed-level crack test | No cracks or overlaps in the forced mixed-level view (traced, against a black-white background); DAG reaches 1 or few roots on Dragon/Lucy; whole Zorah v2 at a fixed triangle budget on both GPUs; FLIP vs the Z2 crop at equal memory |
| **Z5** (Zorah track; after Z4) Continuous RT cut + cut-BLAS rebuilds | 8-wide BVH over groups (Solis-style `meshopt_spatialClusterPoints`, max error); CPU cut on a worker thread: distance-only projected error (no frustum), per unique mesh from its nearest instance; copy selected clusters → per-mesh BLAS input, rebuild with hysteresis, capped triangles per frame, old BLAS kept until the new one is built; reference mode: "settling → frozen" cut, scene-version bump on every installed change. Optional: GPU cut with level-by-level indirect dispatches | Error-threshold slider (px) changes detail with no holes; rebuild ms + triangles rebuilt per frame on both GPUs; accumulation never mixes cuts (frozen flag in panel); FLIP vs Z2 crop at τ = 1 px |
| **Z6** (Zorah track; after Z5, preferably after O1) Streaming full Zorah v2 | Pack pages: groups packed coarse→fine into 128 KiB pages, 64 KiB root page per mesh always resident; fixed-slot pool sized from `QueryVideoMemoryInfo` (≤ 2 GB per buffer); request + last-used stamps from the cut, LRU eviction that never drops a parent of resident children; worker-thread overlapped `ReadFile` + CPU meshopt decode + upload ring on the copy queue, a few hundred pages per frame cap; install pass then cut/BLAS update. Optional: DirectStorage 1.4 GDeflate queue (AMD driver ≥ 26.11.2); hit-based feedback (`InterlockedMax` frame + ray-cone width per group for primary + first-bounce hits) | Fly-through on the camera path without stalls (p99 frame time); MB/s and pages/frame; frames until full detail after a camera jump; pool size vs FLIP curve on 16 GB and 8 GB; resident MiB vs vk_lod_clusters' 648–1049 MiB |
| **Z7** (optional; after Z6; experiment branch only, D3) DXR Clustered Geometry + PTLAS (preview) | Agility 1.722.0-preview + DXC 1.10.2605.37 (SM 6.10) build config; `CheckFeatureSupport1` → `ClustersAndPTLASSupported`; CLAS built once per streamed cluster (implicit destinations), BLAS from CLAS lists per mesh cut via `ExecuteIndirectRTASOperations`, clustered `RayQuery` flag, `ClusterID()` for hit mapping; then PTLAS with `UPDATE_INSTANCE` for LOD swaps. Optional: drop resident positions, read them via `TriangleObjectPositions()` | Same image as Z6 (FLIP ≈ 0 at the same cut); AS build ms and AS + scratch memory vs Z5/Z6 cut-BLAS on both GPUs and on WARP; trace ms (expect slightly slower); CLAS MB vs zeux's 880 MB |
| **Z8** (optional; after Z6; needs ~200 GB free disk) Texture streaming for textured Zorah | Converter: BC7 albedo / BC5 normals / BC4 masks, mip tails always resident; hit shader computes mip from the ray cone and `InterlockedMin`s wanted mip per texture; CPU raises/lowers each texture's resident top mip within a budget; shader clamps to the resident mip | Texture VRAM stays within budget on both GPUs; no missing-texture frames after a camera jump (tail always there); FLIP vs all-mips-resident on a crop |
| **Z9** (optional; with M8b, only if its raster G-buffer must show Zorah) Mesh-shader raster of the cut | Compute cull of the cut → visible-cluster list → ExecuteIndirect `DispatchMesh` (128-thread mesh shader, tight output counts, 2D dispatch to stay under 65,535 per dimension); writes the M8b G-buffer | Raster depth − traced depth ≈ 0 on the same cut; ms per GPU vs traced primaries from Z5's cut |
| **Z10** (Zorah track; after Z6 + Z7 if built, and M8c's `--benchmark`; next to O2) Zorah performance pass | Fixed Zorah v2 camera paths (fly-through, camera jump, static view) at 1080p 1 spp 3 bounces; per-frame CSV of AS build ms (CLAS / BLAS / TLAS separately), trace ms per bounce, rays/s, resident geometry MiB, AS + scratch MiB, pages/frame, MB/s, pending requests, stall frames (> 2× median), time to settle after a jump; then one change at a time from the list: τ 1 vs 2 px, pool size, rebuild budget, `no_mountains`, compaction / fp16 positions / `LOW_MEMORY`, BLAS sharing (K nearest instances), PTLAS partition size, hit streaming on/off, DirectStorage vs worker thread | Budget table per GPU in `performance.md` (p50/p95/p99 frame, AS ms, trace ms, MiB, stalls) against the targets (9070 XT ≤ 33 ms p95, laptop ≤ 50 ms p95, AS ≤ 3–5 ms, 0 stalls); before/after row per change; remaining gap to the target written down if not met |

## Conclusion

The research shifts where the difficulty lies. For a path tracer, Zorah is mostly a **data-engineering and
acceleration-structure problem, not a rendering one**. The famous Nanite raster machinery (software rasterization,
visibility buffers, two-pass HZB) is nearly irrelevant to EV. What matters is a converter that respects 31.7 GB of RAM,
a DAG whose borders are exactly watertight because every leak shows up as light, and a way to keep the BLASes in step
with a moving cut. The cut analysis also explains why clustered acceleration structures had to be invented: the only
unit that enters and leaves a DAG cut cleanly is the single cluster. That turns "RTX Mega Geometry" from an NVIDIA
showcase into a natural next step that EV can measure against its own retail baseline. Since 2026-10-28 that step runs
on the developer's AMD card through standard DXR, which the earlier assumption (Mega Geometry is NVIDIA-only, so
laptop-only) had ruled out.

Three EV-specific consequences are easy to miss. First, a reference path tracer that accumulates over many frames must
treat LOD and streaming changes as scene changes. "Freeze the cut once settled" is a design requirement from day one,
not a polish item, and the pixel-error threshold becomes a bias parameter that belongs in the M8c comparison matrix.
Second, the performance goal changes how optional Z7 is. The retail path proves correctness, but on the published
evidence only clustered acceleration structures keep AS work in the few-millisecond range that a ≤ 33 ms frame on the
9070 XT leaves for it. So the realistic route to "reasonable" is Z6 → Z7 → Z10, with Z5's measured rebuild cost as the
deciding number. Third, the most useful public example of Zorah streaming in a DX12-capable hobby engine, Solis,
rasterizes Zorah and leaves the streamed geometry out of its ray tracer by design. EV is therefore not following a well-trodden hobby path. The full combination of
own DAG, streaming and DXR path tracing on an AMD GPU has no published hobby implementation, so EV's measurements (B/tri,
cut-rebuild cost, CLAS against BLAS on RDNA 4 and Ampere) would be new data and worth a blog post of their own.
