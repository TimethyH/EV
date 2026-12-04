# Meshlets and cluster-LOD "virtual geometry" (Nanite-style) for a DX12 hobby engine

Scope: the meshlet / cluster-LOD technique and its raster side, for EV (DX12, DXR 1.1 inline RayQuery path tracer, one BLAS per mesh, TLAS per frame, vertex-shader raster today, RX 9070 XT + RTX 3070 Ti Laptop). Ray tracing of clusters (CLAS / RTX Mega Geometry / AMD DGF) and disk/IO streaming are covered by other researchers; this note only flags where choices made here affect them. Research date: 2026-12-02. Older sources are marked with their year.

Note on the primary Nanite source: Karis, Stubbe, Wihlidal, "Nanite: A Deep Dive", SIGGRAPH 2021 Advances course, https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf . The PDF is over 10 MB, so it could not be read in this session (fetch limit, and there was no local PDF text tool). Nanite numbers below come from secondary sources that cite the deck. They are marked as such and should be checked against the slides.

---

## 1. Meshlet basics: sizes, why, vendor preferences, building, bounds and cones

### Takeaway
A meshlet is a small, fixed-budget triangle cluster: typically 64 vertices with 124 or 126 triangles (NVIDIA), or 128 vertices with up to 256 triangles (AMD's suggestion). The 128-triangle cluster has become the common unit for cluster LOD. Build meshlets offline with meshoptimizer. Use `meshopt_buildMeshlets` (raster/culling), `meshopt_buildMeshletsFlex` (LOD-friendly, spatial) or `meshopt_buildMeshletsSpatial` (SAH, ray-tracing-friendly). Each meshlet stores a bounding sphere and a normal cone for culling.

### Cited Findings
**Sizes and why**
- NVIDIA recommends "up to 64 vertices and 126 primitives" (Turing, 2018). 126 comes from memory layout: primitive indices are allocated in 128-byte units with 4 bytes reserved for the count, so 3 × 126 + 4 fits one 384-byte block. 84 and 40 triangles are other good maxima. Example task/mesh shaders use 32-thread groups. — [NVIDIA, Introduction to Turing Mesh Shaders (2018)](https://developer.nvidia.com/blog/introduction-turing-mesh-shaders/)
- NVIDIA "Advanced API Performance: Mesh Shaders" (Oct 2021) gives 64 vertices / 126 primitives, with 40/84 as an intermediate sweet spot. It says to keep the amplification payload under 108 bytes if possible, otherwise under 236 bytes, and not to rebuild meshlets per frame. — [NVIDIA Advanced API Performance: Mesh Shaders (2021)](https://developer.nvidia.com/blog/advanced-api-performance-mesh-shaders/)
- A 2023 NVIDIA slide deck states that the best meshlet size is below the maximum, ideally 64 vertices and 84/126 triangles, on NVIDIA hardware. — [NVIDIA Micro-Mesh Rasterization slides](https://developer.download.nvidia.com/ProGraphics/nvpro-samples/slides/Micro-Mesh_Rasterization.pdf) (seen as a search snippet only)
- AMD (GPUOpen, Jan 2024):
  - D3D12 caps vertices and primitives at 256 each per meshlet.
  - For manifold-like meshlets, V < T < 2V.
  - Recommended size is V̂ = 128, T̂ = 256. V̂ = 64, T̂ = 126 "performs similarly but duplicates more vertices."
  - Make V̂ a multiple of the thread group size, and use 128 threads (the D3D12 maximum) for a 1:1 thread-to-vertex mapping.
  - Bunny example: the vertex duplication factor drops from 4.13 (unoptimized) to 1.40 (vertex-cache optimized) to 1.24 (meshlets).
  - Source: [AMD GPUOpen, Mesh shaders: Optimization and best practices (2024-01-16)](https://gpuopen.com/learn/mesh_shaders/mesh_shaders-optimization_and_best_practices/)
- zeux (Jan 2023): vertex transform efficiency falls from about 80% for 64-triangle meshlets to about 66% for 256-triangle meshlets, which can cancel the other gains of bigger meshlets. — [zeux, Meshlet size tradeoffs](https://zeux.io/2023/01/16/meshlet-size-tradeoffs/)
- meshoptimizer (v1.3 README):
  - Recommends `max_vertices = 64`, `max_triangles = 126`, `cone_weight = 0` (0.25 if you use cone culling). "For NVidia the values of 64 and 126 are recommended."
  - For older AMD GPUs, matching limits such as 64/64 or 128/128 work best, and 64/96 is a compromise.
  - In v0.25 and earlier, `max_triangles` had to be divisible by 4.
  - Mesh shading hardware: NVIDIA Turing+, AMD RDNA2+, Intel Arc, Apple M3+.
  - Source: [meshoptimizer README, "Clusterization"](https://github.com/zeux/meshoptimizer/blob/master/README.md)
- Nanite and most cluster-LOD implementations use 128-triangle clusters: a 128-thread software-raster group handles one triangle per thread. — [Tricky Bits, Nanite Deep Dive Part 1 (2024)](https://trickybitsblog.github.io/2024/04/20/nanite.html); [Scthe nanite-webgpu README](https://github.com/Scthe/nanite-webgpu). meshoptimizer's `clusterlod.h` accepts `max_triangles` from 4 to 256. zeux's Zorah build used `clodDefaultConfigRT(128)`. — [clusterlod.h](https://raw.githubusercontent.com/zeux/meshoptimizer/master/demo/clusterlod.h); [zeux, Billions of triangles in minutes (2025-09-30)](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- A Nanite-style visibility buffer usually gives 7 bits to the triangle index, which limits a cluster to 128 triangles. Bevy packs a 25-bit cluster ID with a 7-bit triangle ID. — [JMS55, Virtual Geometry in Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15)

**Builders (meshoptimizer v1.3)**
- `meshopt_buildMeshlets` balances vertex reuse against culling efficiency (small radius, low normal divergence). It is the recommended offline builder "even if cone culling is not used."
- `meshopt_buildMeshletsScan` is a fast load-time builder that greedily groups consecutive triangles of a cache-optimized index buffer.
- `meshopt_buildMeshletsFlex(min_triangles, max_triangles, split_factor≈2.0)` prioritizes spatial locality "which helps hierarchical LOD and advanced culling", at the cost of partly filled meshlets.
- `meshopt_buildMeshletsSpatial` builds SAH-based, ray-tracing-friendly clusters. Example settings: `max_vertices=64, min_triangles=16, max_triangles=64, fill_weight=0.5`, with `min_triangles ≤ max_triangles/2` (ideally `/4`). Use `max_vertices = max_triangles` for raster with few seams, and a higher `max_vertices` for many seams or RT.
- `meshopt_optimizeMeshlet` reorders vertices and triangles inside a meshlet. It also helps CLAS fast-build.
- Source for this group: [meshoptimizer README](https://github.com/zeux/meshoptimizer/blob/master/README.md)
- zeux (2024): triangle order inside a meshlet measurably affects performance. — [zeux, Meshlet triangle locality matters](https://zeux.io/2024/04/09/meshlet-triangle-locality/) (title and snippet only)
- Bevy 0.16 replaced `meshopt_buildMeshlets` for LOD 0 with METIS triangle partitioning. Virtual geometry wants meshlets that share as few vertices as possible, not culling-optimal ones. Settings: METIS `UFactor = 1`, `partition_count = ceil(tris/126)` for a 128-triangle maximum. This cut down tiny (<10-triangle) meshlets that "got stuck" and never simplified. — [JMS55, Virtual Geometry in Bevy 0.16](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16)

**Bounds and cones**
- `meshopt_computeMeshletBounds` returns a bounding sphere (frustum and occlusion culling) and a normal cone. Cone test: reject when `dot(normalize(cone_apex - camera_position), cone_axis) >= cone_cutoff`.
- Cluster culling "should ideally run at a lower frequency than mesh shading", in a task/amplification shader or a separate compute dispatch.
- Source for both: [meshoptimizer README](https://github.com/zeux/meshoptimizer/blob/master/README.md)
- AMD found cone culling gives up to 2× on average, but almost nothing on meshes like a rock where nearly all meshlets face the camera. — [AMD GPUOpen, Meshlet compression (2024-11-01)](https://gpuopen.com/learn/mesh_shaders/mesh_shaders-meshlet_compression/)
- nanite-webgpu removed per-meshlet cone culling from its final release. Cone computation took about 30% of preprocessing time. — [Scthe nanite-webgpu](https://github.com/Scthe/nanite-webgpu)

### Inferences
- For EV, pick 128 triangles and 128 vertices (or 64v/126t for the plain meshlet-raster step) and make both compile-time constants, so the 7-bit triangle ID in a visibility buffer stays valid. This matches AMD's 128-thread advice and the Nanite/clusterlod convention.
- RT impact: raster meshlets (`buildMeshlets`) and RT clusters (`buildMeshletsSpatial`) are optimized differently. If EV later wants one cluster set for both raster and CLAS-style RT, use the RT config (`clodDefaultConfigRT`). It allows up to 2× vertices (≤256).
- Cone culling matters less in a cluster-LOD renderer: far clusters are coarse and their normals diverge. It is optional.

### Gaps
- No official AMD document found with RDNA 4-specific meshlet sizes. The GPUOpen guidance covers RDNA 2/3 only.
- zeux's promised follow-up post on hardware efficiency per size was not found.

---

## 2. Building the cluster DAG (Nanite-style): grouping, METIS, locked-border simplification, errors, monotonicity, no cracks

### Takeaway
Build LOD 0 clusters. Then repeat: group about 4–32 neighbouring clusters (graph partitioning on shared edges or vertices, METIS or `meshopt_partitionClusters`), lock the group's outer boundary, simplify the group to about 50% of its triangles, and re-split it into about half as many clusters. Stop when one root, or a few roots, remain. Each group stores a conservative bounding sphere and an error that must never decrease toward coarser levels. At runtime a cluster is drawn iff parent error > threshold ≥ own error. Groups switch as a whole, so their locked borders always match neighbours and there are no cracks. Because the next level's groups cross the previous level's locked borders, those borders get simplified at the next level and do not stay as dense seams forever.

### Cited Findings
**Algorithm and structure**
- Group-decimate-split: group 2N clusters, decimate with the group boundary fixed, split into N clusters (N ≥ 2). Unreal 5 uses METIS offline for the partitioning. The structure is a DAG. Clusters have about 100 triangles at high resolution and about 50 at low (lecture description). — [UIUC CS418, "Streaming, Level of Detail, and Occlusion" (Nanite case study citing Karis 2021), §3.2–3.6](https://cs418.cs.illinois.edu/website/text/nanite.html)
- vk_lod_clusters / meshoptimizer `clusterlod.h` pipeline:
  - Clusterize with `meshopt_buildMeshletsSpatial` or `buildMeshletsFlex`.
  - Partition clusters into groups, encouraging new groups to cross the previous level's borders.
  - Compute and lock vertices shared between groups.
  - `simplify` each group to halve its triangles.
  - Loop `while (pending.size() > 1)` until one cluster represents the mesh.
  - Relationships never skip levels. Each group tracks its "generating" group.
  - Source: [vk_lod_clusters docs/lod_generation.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/lod_generation.md)
- `clusterlod.h` defaults (`clodDefaultConfig(max_triangles)`, MIT, single header):
  - `max_vertices = max_triangles`, `min_triangles = max_triangles/3`
  - `partition_size = 16`, `partition_spatial = true`, `cluster_spatial = false`, `cluster_split_factor = 2.0`
  - `simplify_ratio = 0.5`, `simplify_threshold = 0.85`, `simplify_error_clamped = true`, `simplify_permissive = true`, `simplify_fallback_sloppy = true`, `simplify_error_factor_sloppy = 2.0`
  - RT variant `clodDefaultConfigRT`: `min_triangles = max/4`, `max_vertices = min(256, 2*max_triangles)`, `cluster_spatial = true`, `cluster_fill_weight = 0.5`
  - API: `clodBuild(config, mesh, ctx, callback)`. The callback is called once per group with `clodGroup{depth, simplified bounds+error}` and `clodCluster{refined, bounds, indices,...}`.
  - Source: [meshoptimizer demo/clusterlod.h](https://raw.githubusercontent.com/zeux/meshoptimizer/master/demo/clusterlod.h)
- `meshopt_partitionClusters` groups clusters into partitions of similar size (maximum `target + target/3`; the README example uses 24). It favours topological locality (clusters sharing indices; use `meshopt_generateShadowIndexBuffer` / `generatePositionRemap` across attribute seams). Passing positions adds spatial locality. Without positions, disconnected clusters never merge. — [meshoptimizer README, "Partitioning"](https://github.com/zeux/meshoptimizer/blob/master/README.md)
- With the default topological-only partitioning, `clusterlod.h` sometimes left too many DAG roots. zeux later fixed this in `meshopt_partitionClusters`. — [zeux, Billions of triangles in minutes](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- Simplifier flags that matter:
  - `meshopt_SimplifyLockBorder` keeps border edges so independently simplified subsets join without cracks.
  - `meshopt_SimplifySparse` is for meshlet/group subsets (use with absolute errors).
  - `meshopt_SimplifyErrorAbsolute`.
  - `meshopt_SimplifyPermissive` allows collapses across attribute seams except protected vertices.
  - `meshopt_SimplifyErrorClamped` is recommended "if the error drives LOD selection."
  - `meshopt_simplifyWithAttributes` weights: normals and colours about 1.0, UVs about 10–100 or `1/sqrt(avg UV area)`.
  - Source: [meshoptimizer README, "Simplification"](https://github.com/zeux/meshoptimizer/blob/master/README.md)
- nv_cluster_lod_builder (NVIDIA, C++20, Apache-2.0) does the same pipeline: nv_cluster_builder clustering, min-cut grouping weighted by shared vertices, meshoptimizer `simplify` with locked borders, `decimationFactor 0.5`, plus a bounding-sphere hierarchy. It was **archived on 2025-11-13**, and its README points to meshoptimizer `demo/clusterlod.h` as the maintained equivalent. It ignores normals and UVs (texture seams not preserved). — [nv_cluster_lod_builder](https://github.com/nvpro-samples/nv_cluster_lod_builder)

**Error metric and monotonicity (why no overlap or holes)**
- Error is the quadric error (approximate object-space distance to the original), kept as a conservative maximum vertex error per group. Angular error is "the arcsine of the error divided by the distance to the closest point on the bounding sphere." The threshold is the angular size of one pixel at the projection centre, so it is constant across the image. — [vk_lod_clusters lod_generation.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/lod_generation.md)
- Overlap failure: a decimated group's sphere can sit far enough away that its angular error drops below that of its source group, which double-draws geometry. The fix is to enlarge each group's sphere so it bounds its generating geometry. Rule: "the angular error, or whatever metric is compared to a threshold, must never decrease with each level of decimation." All clusters in a group share one sphere and one error, so the group switches LOD together and stays watertight. — [vk_lod_clusters lod_generation.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/lod_generation.md)
- Cut test: render iff `parentError > threshold && clusterError <= threshold`. Child errors smaller than parent errors are raised so the test can run locally and in parallel. The error is converted to pixels by dividing by view distance, and the acceptable error is below 1 pixel. — [UIUC CS418 Nanite case study, §3.5](https://cs418.cs.illinois.edu/website/text/nanite.html)
- The `clusterlod.h` form of the same rule: render a cluster if its own group's `simplified.error` (the error of the coarser version) is above the threshold, and either `refined == -1` or the refined group's `simplified.error` is at or below it. Screen error = `bounds.error / max(distance(center, cam) - radius, znear) * (proj * 0.5)` × screen height. Per-cluster `bounds.error` "is not monotonic across DAG" and should only be used for culling. — [clusterlod.h header comments](https://raw.githubusercontent.com/zeux/meshoptimizer/master/demo/clusterlod.h)

**Implementer lessons**
- Bevy 0.14 (2024):
  - 64v/64t meshlets, METIS groups of about 4, weighted by shared-edge count.
  - Simplify to about 50% using positions only.
  - Error made cumulative by adding the max child error.
  - Split back into about 2 meshlets.
  - Stored a `self_lod` sphere and a `parent_lod` sphere per meshlet.
  - Most meshes did not reach a single root.
  - Source: [JMS55, Virtual Geometry in Bevy 0.14](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14)
- Bevy 0.15 changes:
  - Groups grew from 4 to 8 meshlets.
  - Only group-border vertices are locked, so the top LOD reaches about one meshlet.
  - Switched to `simplifyWithAttributes` (normals count toward error).
  - Error stored as f16, packed with the parent error into a u32.
  - Bunny DAG depth went from 7 to 12 levels, and the worst-level fill rate went from about 20% to 76%.
  - Source: [JMS55, Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15)
- JMS55: "DAG quality [is] the most important part of virtual geometry (and the hardest to get right)." — [JMS55, Bevy 0.16](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16)
- nanite-webgpu stopped simplifying when fewer than about 6% of triangles were removed, which left many roots. Its author calls meshoptimizer's projected error "not a great metric for Nanite" (normals on faces were a problem). Karis slide 95 says all Nanite LOD graphs end at a single root cluster of 128 triangles. — [Scthe nanite-webgpu](https://github.com/Scthe/nanite-webgpu)
- jglrxavpok ("Recreating Nanite", C++ engine "Carrot"): 64v/128t meshlets, groups of about 4, `METIS_PartGraphKway` with edge weights = shared edges, `meshopt_SimplifyLockBorder`, 50% target. Faceted meshes (DamagedHelmet) got stuck until vertices were welded. Welding without UVs scrambled textures, and respecting UVs left holes. — [jglrxavpok, Recreating Nanite: LOD generation (2024-01-19)](https://jglrxavpok.github.io/2024/01/19/recreating-nanite-lod-generation.html)

### Inferences
- In December 2026 there is no reason to write METIS integration yourself. `clusterlod.h` (MIT, maintained) gives clusterize → partition → lock → simplify → split with monotonic group errors and spheres. For a learning project, the instructive path is to read `clusterlod.h` and reimplement its loop in EV's asset pipeline, calling the meshoptimizer primitives directly.
- Store error per group, not per cluster, and make spheres conservative (each group's sphere contains its generating group's sphere). This single invariant is what makes the parallel, stateless LOD test correct.
- RT impact: a crack-free DAG is also needed for ray tracing. Any hole in the selected cut leaks light in a path tracer. Locked borders with matching vertex positions across groups mean that, if EV builds a BLAS from the same cut, rays cannot slip between clusters. Position quantization must use one mesh-global grid (see section 7) so duplicated border vertices land on exactly the same coordinates.

### Gaps
- The exact Nanite group size (often quoted as 8–32 clusters per group) and its exact error formula could not be verified from the Karis deck in this session. They are commonly quoted, but no fetched source confirmed them.

---

## 3. Runtime: per-frame LOD cut on the GPU, hierarchy traversal, culling (frustum, cone, two-pass HZB)

### Takeaway
Each frame a GPU pass walks a bounding-sphere hierarchy over cluster groups (one tree per LOD level, roots merged). It descends while a node's max error is above the threshold and tests frustum and HZB occlusion at each node. At leaves it applies the per-cluster parent/self test. Visible clusters are appended to a list that feeds the rasterizers. Nanite and vk_lod_clusters do this with a persistent-thread kernel and an atomic MPMC work queue. A simpler first version does a flat per-cluster test over all clusters (Bevy 0.14). Occlusion is two-pass: draw what was visible against last frame's HZB, rebuild the HZB, then re-test only the rejects.

### Cited Findings
- vk_lod_clusters hierarchy:
  - A bounding-sphere tree built by recursive spatial clustering, one per LOD level, with roots merged.
  - Leaves hold a group's sphere and generated error. Internal nodes take the max error and an enclosing sphere.
  - Descent stops when a node's error is under the threshold. At leaves, clusters do the per-cluster check.
  - `traversal_init.comp.glsl` seeds instance roots and can insert the lowest-detail cluster directly when only the furthest LOD would be traversed. `traversal_run.comp.glsl` does the hierarchical traversal.
  - Everything is indirect on the device with "no readbacks to host."
  - The persistent kernel's thread count uses "a crude heuristic" and **is disabled on non-NVIDIA hardware**.
  - Sources: [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters); [lod_generation.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/lod_generation.md)
- Nanite (secondary sources):
  - The GPU traversal tree has a fixed branching factor of 8.
  - A job queue is seeded with tree roots. Threads pop jobs and push children with atomics.
  - LOD culling is combined with occlusion culling in one dispatch.
  - Source: [UIUC CS418 §3.6](https://cs418.cs.illinois.edu/website/text/nanite.html)
  - "The CPU launches just enough worker threads to fill the GPU", consuming an MPMC queue. Only nodes spawn work; clusters are only consumed. If a child is not resident, the parent is drawn.
  - Source: [Tricky Bits, Nanite Deep Dive Part 1](https://trickybitsblog.github.io/2024/04/20/nanite.html)
- Two-pass occlusion:
  - Pass 1 traverses and draws against last frame's HiZ (with last frame's matrices). The HiZ is rebuilt from pass-1 depth. Pass 2 draws only what pass 1 rejected.
  - The default "reject list" variant records rejected instances, inner nodes, groups, and a per-group bitmask of rejected clusters. Pass 2 then re-runs only the visibility test, because the traversal matrix and error threshold are identical, so LOD decisions match.
  - Everything is frustum-filtered before recording.
  - Most of the gain comes from skipping `traversal_init` over all instances, so the benefit scales with instance count.
  - Builds on Haar & Aaltonen (SIGGRAPH 2015) and Nanite 2021.
  - Source: [vk_lod_clusters docs/raster_twopass_culling.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/raster_twopass_culling.md)
- HZB construction: take the max (for standard depth) of each 2×2 block. Nanite's initial release tests at the HZB level where the box covers ≤16 pixels (an empirical choice). Two-pass culling runs per instance, then per cluster. — [UIUC CS418 §5.2, §5.5](https://cs418.cs.illinois.edu/website/text/nanite.html)
- Nanite's HZB is FP16 single-channel, min/max. Instance culling uses the mip where the screen rect is under 4×4 pixels. Node records are 8 bytes in the main pass and 12 bytes in the post pass (extra enabled bitmask). — [Tricky Bits, Nanite Deep Dive Part 1](https://trickybitsblog.github.io/2024/04/20/nanite.html)
- Bevy 0.14 (flat, no BVH):
  - A per-frame "fill cluster buffers" compute pass expands per-instance data (8 bytes per instance uploaded) into per-cluster IDs on the GPU. Uploading per-cluster IDs from the CPU would be 122 MB, about 7.6 ms over PCIe.
  - Cull pass 1 does frustum, LOD (error < 1 px and parent's not) and occlusion against the previous frame's depth pyramid.
  - Then raster, an SPD depth downsample, cull pass 2 and raster pass 2.
  - Timings on an RTX 3080 at 2240×1260, 3092 bunnies of 144k triangles: fill 0.22 ms, cull1 0.49 ms, raster1 1.85 ms, pyramid 0.03 ms, cull2 0.11 ms, total about 2.78 ms.
  - Storing per-cluster visibility across frames breaks with LOD changes, so reuse the depth pyramid instead.
  - Source: [JMS55, Bevy 0.14](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14)
- Bevy 0.15/0.16: culling became "the biggest bottleneck" (cliff scene, 847 instances: cull pass 1 is 1.27 ms of 2.32 ms total). BVH culling was the next step and was done by other contributors for 0.17. — [JMS55, Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15); [JMS55, Bevy 0.16](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16); [JMS55, Bevy's Fifth Birthday](https://jms55.github.io/posts/2025-09-03-bevy-fifth-birthday)
- Bevy hit an ID-space overflow: a 25-bit cluster ID limits the scene to 33,554,432 visible-candidate clusters, and 1042 cliffs × 32217 meshlets overflowed it. Lesson: test at scale early. — [JMS55, Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15)

### Inferences
- Build order for EV's culling: (1) flat per-cluster compute cull (frustum + LOD test) writing an append buffer; (2) add HZB single-pass from the previous frame; (3) two-pass; (4) the hierarchy over groups with a work queue. At Zorah scale (about 18.9B instanced triangles), a flat pass over every cluster is not viable: 1.64B unique triangles ≈ 13M LOD-0 clusters before instancing. So the BVH or queue step is required for Zorah, not optional.
- Persistent-thread queues depend on forward-progress assumptions that D3D12 does not guarantee, and NVIDIA disables its persistent kernel on non-NVIDIA GPUs. On the RX 9070 XT, a safer first design is level-by-level traversal: one indirect dispatch per tree depth, with ping-pong node lists (about 8–12 dispatches). Work Graphs are the API-sanctioned way to get queue-style expansion (section 4).
- RT impact: the raster cut is view-dependent and frustum/occlusion-culled. A path tracer needs geometry outside the frustum (reflections, GI, shadows). The LOD cut for RT must be selected without frustum and occlusion culling. vk_lod_clusters uses a "simple heuristic for ray tracing culling", and Nanite RT uses a fallback mesh or CLAS. Expect two cuts per frame (raster cut, RT cut), or one RT-safe cut used for both. With DXR 1.1 and one BLAS per mesh, every cut change forces a BLAS rebuild of that mesh. This is the main reason clustered RT APIs exist (covered by the other researcher).

### Gaps
- Exact Nanite persistent-culling details (BVH arity confirmation, queue layout) come from secondary sources only.
- No public measurement found of persistent-thread culling hangs or stalls on RDNA 4 under D3D12.

---

## 4. DX12 implementation choices: mesh + amplification shaders (SM 6.5) vs compute + ExecuteIndirect vs Work Graphs mesh nodes (SM 6.9)

### Takeaway
Three viable raster submission paths:
1. Compute cull → visible-cluster list → one `DispatchMesh` via ExecuteIndirect, where each mesh-shader group draws one cluster (the most common, and recommended).
2. Amplification shader culling batches of 32–64 clusters → mesh shaders (good for a first meshlet renderer and the MS samples).
3. No mesh shaders at all: compute writes triangle or index lists → `DrawIndexedInstanced` / `DrawInstanced` indirect (Bevy's route; works but costs memory).

Work Graphs mesh nodes would merge traversal and drawing into one GPU-fed graph. As of the Work Graphs spec v1.012 (Feb 2026) they are still described as experimental, and they were not in the SM 6.9 retail list of Agility SDK 1.619. Treat them as an optional later experiment.

### Cited Findings
- Amplification shaders (AMD):
  - Cull at least 32 or 64 meshlets per amplification group, compacting with `WavePrefixCountBits` / `WaveActiveCountBits`.
  - Launch at least 32 mesh groups per amplification group for LOD/amplification.
  - Payload up to 16 KB, but keep it small.
  - Amplification dispatches go through an in-order ring buffer, so many consecutive groups that launch nothing create gaps. Batch more meshlets per group.
  - RGP shows amplification shaders running as compute on the async queue.
  - Source: [AMD GPUOpen, Mesh shader best practices](https://gpuopen.com/learn/mesh_shaders/mesh_shaders-optimization_and_best_practices/)
- NVIDIA:
  - Amplification stage: cull clusters or make LOD decisions. Mesh stage: cull primitives.
  - Amplification overhead "is generally negligible".
  - Avoid large amplification outputs. Payload ≤108 B ideally, ≤236 B otherwise.
  - Don't emulate fixed-function. Don't re-segment per frame.
  - Source: [NVIDIA Advanced API Performance: Mesh Shaders](https://developer.nvidia.com/blog/advanced-api-performance-mesh-shaders/)
  - "Do not expect mesh shader pipelines to always provide substantial wins" over the VTG pipeline.
  - On first-generation hardware, a task workgroup can emit up to 64K mesh workgroups.
  - Source: [NVIDIA, Introduction to Turing Mesh Shaders](https://developer.nvidia.com/blog/introduction-turing-mesh-shaders/)
- Bevy (wgpu, no mesh shaders) compared non-mesh-shader raster paths:
  - Indexed indirect: about 10–20% faster, but 12 B/triangle of index buffer. Rejected.
  - Single non-indexed indirect draw from a 4 B/triangle "draw triangle buffer": used in 0.14.
  - Later: fixed `64*3` vertices per cluster with NaN-ed unused vertices (0.15). Dummy triangles waste fixed-function time.
  - Multi-draw with one draw per cluster: command-processor overhead. Rejected.
  - Sources: [JMS55, Bevy 0.14](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14); [JMS55, Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15)
- The Microsoft D3D12 mesh shader samples (DirectX 12 Ultimate) are the closest DX12 reference: MeshletRender (basic), MeshletInstancing (packs partial meshlets of several instances into one group), MeshletCull (amplification-shader culling), DynamicLOD (amplification-shader per-instance frustum cull + LOD selection), plus a Wavefront converter using DirectXMesh. — [microsoft/DirectX-Graphics-Samples D3D12MeshShaders](https://github.com/microsoft/DirectX-Graphics-Samples/tree/master/Samples/Desktop/D3D12MeshShaders)
- Work Graphs mesh nodes:
  - Announced 2024-07-18 with preview Agility SDK 1.715. Requires `[NodeLaunch("mesh")]` and SM 6.9 (lib_6_9), D3D12_WORK_GRAPHS_TIER_1_1.
  - Sources: [Microsoft DirectX blog, D3D12 Mesh Nodes in Work Graphs (2024-07-18)](https://devblogs.microsoft.com/directx/d3d12-mesh-nodes-in-work-graphs/); [AMD GPUOpen, Work graphs mesh nodes: getting started](https://gpuopen.com/learn/work_graphs_mesh_nodes)
  - The spec (v1.012, 2026-02-04) still calls mesh nodes experimental and "part of graphics nodes, which aren't supported yet."
  - Constraints: mesh nodes are leaf-only (or standalone entry), there is no amplification shader (upstream nodes amplify), dispatch dims < 64k, total groups ≤ 2^22, and input order is unordered.
  - Source: [D3D12 Work Graphs spec](https://microsoft.github.io/DirectX-Specs/d3d/WorkGraphs.html)
  - The 2026-02-26 retail release (Agility SDK 1.619, SM 6.9) lists Long Vectors, DXR 1.2 HLSL (OMM, SER) and others. Mesh nodes are not listed.
  - Source: [Microsoft DirectX blog, Shader Model 6.9 retail and more (2026-02-26)](https://devblogs.microsoft.com/directx/shader-model-6-9-retail-and-more/)
  - AMD and NVIDIA have published work-graph mesh-node material: [AMD GPUOpen, Work graphs mesh nodes tips & best practices](https://gpuopen.com/learn/work_graphs_mesh_nodes/work_graphs_mesh_nodes-tips_tricks_best_practices/); [NVIDIA, Advancing GPU-driven rendering with work graphs in D3D12](https://developer.nvidia.com/blog/advancing-gpu-driven-rendering-with-work-graphs-in-direct3d-12) (titles from search results; not read in detail)

### Inferences
- Recommended for EV: compute traversal/cull → `RWByteAddressBuffer` visible-cluster list + counter → ExecuteIndirect `DispatchMesh(count,1,1)` with a mesh shader of 128 threads (1 vertex + 1 triangle per thread). This avoids amplification-shader payload and ordering pitfalls and keeps the cull pass reusable for software raster and for the RT cut. Amplification shaders are worth doing once, in a learning step (the MeshletCull sample pattern).
- Agility SDK 1.620 in EV (newer than 1.619) should expose SM 6.9 retail. Whether it includes mesh nodes as retail is unknown, so check the 1.620 release notes before planning on them.
- RT impact: none directly. The visible-cluster list from the compute path can be reused to build or refresh RT geometry, which is harder if culling lives inside amplification shaders.

### Gaps
- No source confirmed mesh-node retail status in Agility SDK 1.620, or driver support on RX 9070 XT / RTX 3070 Ti for Work Graphs tier 1.1.
- No public benchmark found comparing ExecuteIndirect DispatchMesh against amplification-shader culling on RDNA 4.

---

## 5. Software rasterization of small triangles, the visibility buffer, material resolve, and relation to path-traced primary hits

### Takeaway
Nanite writes a 64-bit-per-pixel visibility buffer: depth in the high bits, and a cluster ID plus 7-bit triangle ID in the low bits, via 64-bit atomic max/min. Both a compute software rasterizer (small triangles) and the hardware rasterizer can write it. Materials are then resolved per pixel from the IDs (barycentrics recomputed). Software raster gains only matter when triangles approach pixel size. Bevy measured only about 10–20% over mesh shaders in most scenes, so build it last. A visibility buffer is structurally the same thing a path tracer's primary-ray pass produces (triangle ID + barycentrics), so it can replace primary rays.

### Cited Findings
- Bit layout: Nanite uses 30 bits of depth, 27 bits of cluster index and 7 bits of triangle index (about 134M clusters, 128 triangles each). — [Schütz et al., CuRast (arXiv 2604.21749, Apr 2026)](https://arxiv.org/pdf/2604.21749) (as reported in the search summary; the abstract page did not repeat it). A different description ("32-bit depth + 32-bit IDs") appears in [Tricky Bits](https://trickybitsblog.github.io/2024/04/20/nanite.html). Treat 30/27/7 as well supported but not verified from the Karis deck.
- Selection between software and hardware raster:
  - Nanite: triangles go to the software rasterizer when their screen box is under 256 pixels (tuned for UE5) and fully on screen. Both paths do a 64-bit atomic min of packed (depth, IDs). — [UIUC CS418 §8.2](https://cs418.cs.illinois.edu/website/text/nanite.html)
  - Bevy: a cluster goes to software raster if its screen AABB is under 64 px on both axes. Near-plane-crossing clusters always go to hardware. — [JMS55, Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15)
  - JMS55 says Nanite uses software raster for "over 90% of its clusters." — [JMS55, Bevy 0.14](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14)
  - The often-quoted "software raster is about 3× faster for tiny triangles" is secondary (vrarwiki; Tricky Bits says "maybe 3x or 4x").
- Bevy software raster:
  - One workgroup per cluster, threads = max triangles. Vertices go to shared memory, one thread per triangle.
  - Per-pixel or per-scanline iteration by bbox size. No fixed-point and no top-left rule.
  - u64 visbuffer with `atomicMax` (reverse-Z).
  - Bugs hit: stray pixels from bboxes ignoring off-screen parts, missing backface culling, and missing near-plane clipping (fullscreen garbage triangles).
  - Some AMD GPUs limit dispatch dims to 65536, so remap to 2D.
  - Advice: "software raster is only about 10-20% faster than mesh shaders in most scenes", add it late.
  - Moving the visbuffer to R64Uint storage textures with texture atomics was "a little faster."
  - Source: [JMS55, Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15); [JMS55, Bevy 0.16](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16)
- Material resolve: Bevy 0.14 writes a material ID into a depth buffer and draws one fullscreen triangle per material with depth-equal testing. Fragments rebuild barycentrics and derivatives from the three vertices. Adding a `discard` for background pixels doubled the resolve passes' speed. — [JMS55, Bevy 0.14](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14); [JMS55, Bevy 0.16](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16)
- Nanite pipeline: pass 1 stores depth, instance ID and triangle ID. Pass 2 reconstructs attributes from barycentrics. Pass 3 does one draw per material. — [UIUC CS418 §8.1](https://cs418.cs.illinois.edu/website/text/nanite.html). Related reading: [Scthe, Notes from "Nanite GPU Driven Materials"](https://scthe-github-io.vercel.app/blog/nanite-materials-notes); [Wolfgang Engel, Triangle Visibility Buffer](https://de.slideshare.net/WolfgangEngel/triangle-visibility-buffer)
- vk_lod_clusters ships a compute software rasterizer (`--swraster`, on by default when culling is on) for small clusters, next to NV/EXT mesh shaders. — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)
- CuRast (TU Wien, Apr 2026): a CUDA software rasterizer for hundreds of millions to billions of triangles without precomputed acceleration structures. It is 2–5× faster than Vulkan for unique meshes and up to 12× for instanced meshes, but an order of magnitude slower on low-poly meshes. It uses no LOD (clustered LOD is listed as future work). — [arXiv 2604.21749](https://arxiv.org/abs/2604.21749)
- nanite-webgpu could not build a real visibility buffer without 64-bit atomics (lossy 32-bit packing caused z-fighting). In its 1.7B-triangle scene, nearly 98% of triangles were software-rasterized. — [Scthe nanite-webgpu](https://github.com/Scthe/nanite-webgpu)

### Inferences
- D3D12 requirement for the atomic visbuffer: SM 6.6 64-bit integer atomics on typed resources (an R64_UINT texture or a 64-bit structured/raw buffer). Check `D3D12_FEATURE_DATA_D3D12_OPTIONS9.AtomicInt64OnTypedResourceSupported` (and the Heap/Group-shared variants). This was not verified from a spec page in this session, but EV's SM 6.6 minimum matches it.
- Relation to EV's path tracer: the visbuffer gives, per pixel, the exact (instance, cluster, triangle) hit and lets you recompute barycentrics, which is what EV's primary RayQuery returns. A "raster primary + trace secondary" hybrid can feed the path tracer's bounce 1 from the visbuffer. That avoids primary-ray BVH cost and lets primary visibility use the full-detail raster cut while secondary rays use a coarser RT cut.
  - Caveat: if primary hits come from a finer LOD than the BLAS, secondary rays leaving that surface can self-intersect or leak through the coarser RT surface. You need a ray-origin offset scaled by the LOD error, or the same cut in both.
  - Mixing raster primaries with RT also makes per-pixel results differ from a pure path-traced reference, which matters for EV's furnace / A-B tests.
- Software raster is only useful once LOD 0 is denser than the screen (Zorah-like). For a first working Zorah load, hardware mesh-shader raster with a 1-pixel error threshold already keeps triangles near pixel size. Treat software raster as the last step.

### Gaps
- No fetched primary source gives Nanite's exact software/hardware threshold. The 256-px box (CS418) and the "edge < 32 px" figure often attributed to the slides were not cross-checked.
- No fetched source measured visbuffer + material resolve cost against a path tracer's primary rays.

---

## 6. Mesh shader performance and support: AMD RDNA 3/4 vs NVIDIA Ampere; pitfalls

### Takeaway
Both of EV's GPUs support D3D12 mesh shaders (RDNA 2+ and Turing+). On AMD: 128-thread groups (usually wave64), declare output sizes as small as possible, call `SetMeshOutputCounts` early, and don't stage all vertices in groupshared. RDNA 3 removed the RDNA 2 "hidden thread" export workaround, and no RDNA 4-specific official guidance was found. On NVIDIA (Turing/Ampere): 64v/126t (or 40/84), 32-thread waves, and small amplification payloads (≤108 B ideal).

### Cited Findings
- AMD RDNA (2024):
  - Output declarations: the geometry engine reserves export space based on the declared max vertices and primitives, so declare them tight.
  - Map thread i → vertex i and primitive i. On RDNA 2 each thread exports one vertex and one primitive, and hidden threads handle the rest. RDNA 3 has a wave-wide export offset (i and i+N) and needs no groupshared.
  - Call `SetMeshOutputCounts` early.
  - Simple mesh shaders reach the rasterizer's triangle throughput at about 25% occupancy.
  - Mesh shaders usually compile to wave64. Instructions like `WavePrefixSum` can force wave32 and double the wave count.
  - Pixel shaders get priority over mesh shaders, so heavy PS work throttles mesh shading.
  - `SV_CullPrimitive` culled primitives still count toward the primitive total.
  - On RDNA 3, vertex attributes are written to memory (RDNA 2 used `exp param`).
  - Use RGP 1.15+ for mesh shader profiling.
  - Source: [AMD GPUOpen best practices (2024-01-16)](https://gpuopen.com/learn/mesh_shaders/mesh_shaders-optimization_and_best_practices/)
- AMD GDC 2024 talk "Mesh Shaders in AMD RDNA 3 Architecture": [PDF](https://gpuopen.com/gdc-presentations/2024/GDC2024_Mesh_Shaders_in_AMD_RDNA_3_Architecture.pdf) (found, not read)
- NVIDIA mesh shader guidance is in section 1 and section 4 (64/126, payload ≤108/236 B, 32-thread examples). — [NVIDIA 2018](https://developer.nvidia.com/blog/introduction-turing-mesh-shaders/); [NVIDIA 2021](https://developer.nvidia.com/blog/advanced-api-performance-mesh-shaders/)
- Hardware support list: NVIDIA Turing+, AMD RDNA2+, Intel Arc, Apple M3+. — [meshoptimizer README](https://github.com/zeux/meshoptimizer/blob/master/README.md)
- Search results about "RDNA 4 mesh shader culling bugs" (markaicode) appear to be generated content with no AMD backing, and were disregarded.

### Inferences
- A single meshlet budget that runs well on both GPUs: 128 triangles and 64–128 vertices, with a 128-thread mesh shader. That is AMD-preferred and fine on NVIDIA (4 warps), with tight output declarations. Profile on both machines. The laptop (Ampere, 8 GB) will be the memory-limited target, and the 9070 XT the throughput target.
- Pitfall list for EV: groupshared overuse, wave32 forcing, oversized output declarations, NaN-padding unused vertices (Bevy's non-MS path), the 65,535 per-dimension dispatch limit (remap to 2D), and `SetMeshOutputCounts` placement (it must be called before writing outputs).

### Gaps
- No official RDNA 4 mesh-shader or geometry-engine changes found (whitepaper not fetched).
- No head-to-head numbers found for mesh shaders on RX 9070 XT vs RTX 3070 Ti.

---

## 7. Storage per cluster, memory per million triangles, preprocess/build time

### Takeaway
Quantized positions (about 16 bits per axis, meshlet-relative on one mesh-global grid) plus 8-bit local indices (or the meshopt meshlet codec at about 9–12 bits per triangle including vertex references) bring geometry to roughly 10–20 bytes per source triangle including all LOD levels. Nanite averages 14.4 B per input triangle on disk (about 13.8 MB per million triangles). Zorah (1.64B unique triangles) is a 35 GB geometry-only cluster cache in vk_lod_clusters. zeux built its full cluster DAG in about 2.5–3 minutes on a 16-core CPU, with a 45–57 GB RAM peak.

### Cited Findings
- Nanite on disk: "Nanite meshes average 14.4 bytes per input triangle", and "an average one million triangle Nanite mesh will be ~13.8 megabytes (MB) on disk" (Valley of the Ancients). A 1,545,338-triangle mesh is 19.64 MB as Nanite vs 148.95 MB as a standard mesh with 4 LODs (7.6× smaller). — [Epic, Nanite Technical Details, "Data Size"](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-technical-details)
- Nanite in-memory layout (lecture): per-cluster bit-packed ranges (for example a 10-bit x range), about 17 bits per triangle for indices in 128-triangle clusters, LZ on disk. — [UIUC CS418 §8.5](https://cs418.cs.illinois.edu/website/text/nanite.html)
- Position quantization:
  - `meshopt_computePositionExponent` computes a shared exponent. The example uses `min_exp = -13`, `max_bits = 16` "matching DXR2 limits"; Nanite uses up to 21 bits per axis. — [meshoptimizer README](https://github.com/zeux/meshoptimizer/blob/master/README.md)
  - AMD uses a mesh-global quantization grid, with per-meshlet offsets, about 16 bits per axis local, to avoid cracks. — [AMD GPUOpen, Meshlet compression](https://gpuopen.com/learn/mesh_shaders/mesh_shaders-meshlet_compression/)
- Index compression:
  - meshopt meshlet codec: 5–7 bits per triangle for triangle data and 9–12 bits per triangle including vertex references. Decodes at 7–10 GB/s on a CPU. Run `meshopt_optimizeMeshletLevel` (level 3 recommended) first. — [meshoptimizer README, "Meshlet compression"](https://github.com/zeux/meshoptimizer/blob/master/README.md)
  - vk_lod_clusters uses `meshopt_encodeMeshlet` for triangle indices ("typically shrinks them by around 3x") and bit-packs positions and UVs by dropping mantissa bits. — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)
  - AMD's GPU-decodable generalized-triangle-strip encoding gives about 4:1 vs a meshlet baseline and 16:1 vs the vertex pipeline. Decompression generally costs some rendering speed. — [AMD GPUOpen, Meshlet compression](https://gpuopen.com/learn/mesh_shaders/mesh_shaders-meshlet_compression/)
- Bevy 0.15 storage:
  - Per-meshlet vertex copies (for streaming).
  - Positions on a `1/2^p` grid (p = 4 default, cm), packed per axis with `ceil(log2(range+1))` bits.
  - Octahedral normals in one u32. UVs as full f32x2. Tangents derived at shading (saves 16 B per vertex).
  - Meshlet metadata 32 B.
  - A test mesh went from 110 MB to 64 MB in memory. Cliff scene: 63.0 MB in memory, 49.83 MB on disk.
  - Source: [JMS55, Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15)
- Zorah:
  - 1.64B triangles (18.9B with instancing), 36.1 GB glTF, 62 GB render cache, mostly position-only meshes.
  - Some meshes needed reindexing ("90M vertices for 30M triangles").
  - Blender ran out of memory after about 10 minutes, and Unreal crashed in under 5.
  - Source: [zeux, Billions of triangles in minutes](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
  - vk_lod_clusters: Zorah textured about 130 GB on disk with the render cache, geometry-only about 35 GB. It "must be streamed." — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)
- Build time (zeux, Ryzen 7950X 16C/32T, 192 GB RAM):
  - Baseline: about 9m20s (raster) / 7m10s (RT), using 54.6 / 57.6 GB.
  - After sparsity fixes, largest-mesh-first scheduling, SIMD boxes, Morton sort and per-thread arenas: about 2m35s on Linux (RT config), 2m38s on Windows, about 45 GB peak.
  - The original code took about 30 minutes and over 180 GB with 8 threads.
  - `meshopt_buildMeshletsSpatial` was two-thirds of runtime.
  - Parallelize one mesh per thread, cap in-flight triangles for low-RAM machines, avoid O(vertex_count) memsets per sub-mesh, and use a per-thread bump allocator on Windows.
  - The vk_lod_clusters integration takes about 3m20s including writing the 62 GB cache.
  - Rendering on a GeForce 3050 8 GB with a ~2 GB geometry pool: 26 ms ray traced, 16 ms rasterized.
  - Source: [zeux, Billions of triangles in minutes](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- Bevy: preprocessing is slow and should be cached as an asset. Switching from bincode to bytemuck casting cut a 5 MB asset load from 102 ms to 12 ms. — [JMS55, Bevy 0.14](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14); [Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15)

### Inferences
- Arithmetic: 35 GB / 1.64B unique triangles ≈ 21 B per source triangle for vk_lod_clusters' geometry-only Zorah cache (all LOD levels, lightly compressed). This is consistent with Nanite's 14.4 B/triangle with stronger compression. Plan about 15–25 B per source triangle for EV's on-disk cluster format. A full Zorah conversion is therefore about 25–40 GB on disk, and it cannot be resident in 16 GB (9070 XT), let alone 8 GB (laptop). Streaming is mandatory (other researcher).
- RAM: zeux needed about 45 GB peak with 16 threads. If EV's PC has less RAM, the in-flight-triangle limiter is essential. Note that Assimp is likely to struggle with a 36 GB glTF. zeux used cgltf with memory-mapped buffers, and Blender and Unreal failed. This is a hint that EV's Assimp loader should not be the Zorah path. Use cgltf (or similar) plus memory mapping in an offline converter tool.
- RT impact: DXR position formats limit what the BLAS can consume. 16-bit quantized positions fit `DXGI_FORMAT_R16G16B16A16_SNORM`-style vertex formats only after dequantize or rescale, and many DXR 1.1 paths need float3 or an unorm/snorm format with a transform. The simplest route for EV's current one-BLAS-per-mesh design is to dequantize into a scratch float3 buffer before BLAS build. That costs memory and bandwidth per rebuild.

### Gaps
- Exact Nanite in-memory (GPU-resident) bytes per triangle and streaming page size were not verified (128 KB pages are often quoted but unconfirmed here).
- No build-time figure found for nv_cluster_lod_builder, or for METIS-based Bevy preprocessing on large meshes.

---

## 8. Open-source implementations a student can read

### Takeaway
Best reading order for EV: (1) Microsoft D3D12MeshShaders samples (DX12, mesh/amplification basics); (2) meshoptimizer `demo/clusterlod.h` + README (MIT, the DAG builder); (3) zeux/niagara streams (Vulkan, culling and occlusion, meshlets); (4) JMS55's three Bevy posts (the whole pipeline with failures and timings); (5) nvpro-samples vk_lod_clusters + its docs folder (Apache-2.0, complete GPU traversal, two-pass, software raster, streaming, Zorah); (6) Nanite slides and the UE5 source as reference only (licence).

### Cited Findings
| Project | API / lang | Licence | Completeness | Source |
|---|---|---|---|---|
| meshoptimizer (+ `demo/clusterlod.h`) | C/C++ library | MIT | Meshlets, spatial/RT clusters, partitioning, simplification, meshlet codec, full DAG builder in one header; v1.3 | [README](https://github.com/zeux/meshoptimizer/blob/master/README.md); [clusterlod.h](https://raw.githubusercontent.com/zeux/meshoptimizer/master/demo/clusterlod.h) |
| nvpro-samples/vk_lod_clusters | Vulkan 1.4, GLSL, C++ | Apache-2.0 | Full continuous cluster LOD: GPU traversal, mesh-shader + compute software raster, two-pass HiZ, discrete-LOD mode, RAM→VRAM streaming, CLAS RT (NVIDIA extension), loads Zorah. Uses a modified `clusterlod.h`. CLAS needs driver 572.16+; falls back to raster | [README](https://github.com/nvpro-samples/vk_lod_clusters); docs: `lod_generation.md`, `raster_twopass_culling.md`, `streaming.md`, `raster_hybrid.md`, `raster_discrete_lod.md`, `scene_processing.md` |
| nv_cluster_lod_builder | C++20 | Apache-2.0 | Archived 2025-11-13; points to clusterlod.h | [repo](https://github.com/nvpro-samples/nv_cluster_lod_builder) |
| zeux/niagara | Vulkan 1.4, C++ | MIT | Streamed series (33 episodes): GPU culling, cone culling, meshlet occlusion culling + depth pyramid, task/mesh shading, LOD, ray tracing, shadows, opacity micromaps. Not a full cluster-DAG renderer per README | [repo](https://github.com/zeux/niagara) |
| Bevy virtual geometry (`bevy_pbr` meshlet module) | Rust, wgpu/WGSL | MIT/Apache-2.0 (Bevy) | Experimental. METIS DAG, two-pass HZB culling, software + hardware raster to a 64-bit visbuffer, material resolve; BVH culling added in 0.17 by others; no streaming in 0.15 | [Bevy 0.14 post](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14); [0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15); [0.16](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16); [Fifth birthday](https://jms55.github.io/posts/2025-09-03-bevy-fifth-birthday) |
| Scthe/nanite-webgpu | WebGPU/WGSL, TypeScript + WASM (meshoptimizer, METIS) | MIT | DAG, per-instance + per-meshlet frustum/occlusion, software raster (32-bit lossy), impostors; no visbuffer, no two-pass, no streaming | [repo](https://github.com/Scthe/nanite-webgpu) |
| jglrxavpok "Recreating Nanite" blog series (engine Carrot, C++) | C++ | (not checked) | Plan, cluster rendering, LOD generation, faster LOD generation posts | [The Plan](https://jglrxavpok.github.io/2023/11/12/recreating-nanite-the-plan.html); [LOD generation](https://jglrxavpok.github.io/2024/01/19/recreating-nanite-lod-generation.html) |
| Microsoft D3D12MeshShaders samples | D3D12, HLSL | (repo LICENSE, MIT for DirectX-Graphics-Samples per repo; not confirmed on page) | MeshletRender, MeshletInstancing, MeshletCull, DynamicLOD, OBJ→meshlet converter (DirectXMesh) | [repo folder](https://github.com/microsoft/DirectX-Graphics-Samples/tree/master/Samples/Desktop/D3D12MeshShaders) |
| bdwhst/Vulcanite (UPenn CIS 565) | Vulkan | (not checked) | Student Nanite reimplementation | [repo](https://github.com/bdwhst/Vulcanite) |
| Tricky Bits "Nanite Deep Dive" | blog | n/a | Reads UE5 Nanite at code level (culling, HZB, node records) | [Part 1](https://trickybitsblog.github.io/2024/04/20/nanite.html) |
| UE5 Nanite source | C++/HLSL | Unreal EULA (source visible to registered users; not open source; code must not be copied into EV's public repo) | Production reference | via Epic's GitHub org (account-linked) |

- Karis et al. SIGGRAPH 2021 deck (primary design source) — [PDF](https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf). nanite-webgpu cites specific slides: 50 (hierarchies hard to build), 95 (single 128-tri root), 96 (merging far objects), 97 (impostors). — [Scthe nanite-webgpu](https://github.com/Scthe/nanite-webgpu)
- Tencent "NanoMesh" (SIGGRAPH 2024) is cited for a distance- and device-based error threshold formula. — [Scthe nanite-webgpu](https://github.com/Scthe/nanite-webgpu)

### Inferences
- No complete open-source DX12 cluster-LOD renderer was found in this session. The DX12 pieces (MS samples) stop at meshlets + amplification LOD, and the complete systems are Vulkan (vk_lod_clusters, niagara) or wgpu (Bevy). Porting vk_lod_clusters' compute traversal (GLSL) to HLSL is the most direct path for EV, and the concepts map 1:1 to D3D12 (ExecuteIndirect instead of `vkCmdDrawMeshTasksIndirect`).
- Licence hygiene for a public EV repo: meshoptimizer (MIT) and vk_lod_clusters (Apache-2.0) can be read and adapted with attribution. UE5 source must not be copied.

### Gaps
- No well-maintained DX12-native Nanite-style project was verified. Some may exist, but none surfaced in searches.
- Licences of the jglrxavpok and Vulcanite repos were not checked.

---

## 9. Rough effort estimate and build order for EV

### Takeaway
A single developer writing everything by hand should expect several months of part-time work for a working cluster-LOD raster path (offline builder + GPU LOD cut + culling + mesh-shader raster), and more for streaming, two-pass occlusion, software raster and RT integration. JMS55 needed three Bevy release cycles (about 9–12 months) to reach "still experimental." Order the work so each step renders something and can be checked against the previous step.

### Cited Findings
- JMS55's Bevy timeline: first version in 0.14 (June 2024), a near-full rewrite in 0.15 (Nov 2024), METIS and texture-atomics work in 0.16 (Mar 2025), and BVH culling by other contributors in 0.17. The author then moved to another project. — [Bevy 0.14](https://jms55.github.io/posts/2024-06-09-virtual-geometry-bevy-0-14); [0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15); [0.16](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16); [Fifth birthday](https://jms55.github.io/posts/2025-09-03-bevy-fifth-birthday)
- JMS55's advice: add software raster late, don't over-tune hardware raster without mesh shaders, test at scale early (ID overflow), and treat DAG quality as the hardest part. — [Bevy 0.15](https://jms55.github.io/posts/2024-11-14-virtual-geometry-bevy-0-15); [0.16](https://jms55.github.io/posts/2025-03-27-virtual-geometry-bevy-0-16)
- vk_lod_clusters offers a "Discrete LoD" mode (`--discretelod`) next to continuous LOD, which is a useful intermediate. — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)

### Inferences (proposed order; durations are rough guesses, not sourced)
1. **Offline converter tool** (cgltf + mmap, not Assimp, for Zorah): meshlets via `meshopt_buildMeshlets`, then serialize. Test on Bistro or Sponza. *1–2 weeks.*
2. **Mesh-shader meshlet raster** (D3D12 MS, 128 threads, one group per meshlet, colour by meshlet ID). Follow the MeshletRender sample. Add an amplification-shader frustum + cone cull (MeshletCull pattern) as a learning step. *2–3 weeks.*
3. **GPU-driven submission**: compute cull → visible list → ExecuteIndirect `DispatchMesh`. Add instancing (Zorah has 18.9B instanced triangles). *1–2 weeks.*
4. **Cluster DAG builder** (reimplement the `clusterlod.h` loop with `meshopt_partitionClusters`, `meshopt_simplifyWithAttributes` + LockBorder/Sparse/ErrorAbsolute, monotonic group spheres and errors), with debug views: colour by DAG level, error heatmap, crack check by forcing mixed levels. *3–5 weeks; the hardest step for quality.*
5. **Flat per-cluster LOD cut** (`parent > τ ≥ self`, 1-pixel τ) in the compute cull. Verify no cracks and no overlap while moving the camera. *1–2 weeks.*
6. **HZB occlusion**: single-pass from the previous frame, then two-pass with reject lists (vk_lod_clusters design). The render graph helps here. *2–3 weeks.*
7. **Hierarchy over groups + traversal** (level-by-level indirect dispatches first; persistent queue or Work Graphs later). Required for Zorah-scale cluster counts. *2–4 weeks.*
8. **Compression and quantization** (global grid, meshopt meshlet codec or 8-bit local indices). Prerequisite for streaming. *1–2 weeks.*
9. **Streaming of cluster groups** (other researcher's area: page residency, feedback from the cut, fallback to the coarser parent when a group isn't resident). *4+ weeks.*
10. **Visibility buffer + material resolve** (64-bit atomics), optionally feeding path-tracer primary hits. *2–3 weeks.*
11. **Software rasterizer** for tiny clusters, only if profiling shows the hardware raster is bound by small triangles. *2–4 weeks.*
12. **RT integration**: an RT cut without frustum/occlusion culling, and BLAS strategy per cluster or per group (other researcher: CLAS / DGF). On EV's current DXR 1.1 one-BLAS-per-mesh model, this means rebuilding BLASes whenever a mesh's cut changes. *Open-ended.*

- Points where these choices affect ray tracing:
  - Cluster builder config (raster vs RT-spatial).
  - Monotonic, crack-free DAG (holes leak light).
  - Global quantization grid (watertight borders in BLAS).
  - Separate RT cut (no frustum or occlusion culling).
  - Visbuffer primary hits vs a coarser BLAS (self-intersection offset).
  - Per-cut BLAS rebuild cost under DXR 1.1.
  - The 7-bit triangle / ~25–27-bit cluster ID budget, which also bounds how RT hit IDs can be packed if shared with raster.

### Gaps
- No published effort data for a solo, from-scratch DX12 implementation. The durations above are informed guesses.
- No source on how the EV render graph or the RT BLAS lifecycle should own cluster buffers. That is engine-specific.
