# Real-time surfel GI fundamentals and implementations beyond EA SEED's GIBS (research notes, 2026-12-01)

Scope: what is new compared with `docs/path-tracing/research/followup_gi_world_caches.md` §1. That note already covers
GIBS 2018–2024: spawning, MSME, radial depth, the trapezoidal grid, the 2024 Skate timings and the W298/SurfelGI
constants. This note adds five things:
- **Wicked Engine's surfel GI** (open source, DX12/Vulkan, heavily reworked in 2026);
- **SRC-DGI**, "Surfel Radiance Cascades", a 2025 BUas student project. It is directly relevant to this folder's name;
- **SurfelPlus** (UPenn, SIGGRAPH 2025 poster);
- **two Nordic MSc theses**: Chalmers 2022 (Ekberg) and Lund 2023 (Dellson);
- **a kajiya check**: did it use surfels?

Tags: [V] = verified from the cited primary source (code, PR, thesis text) during this session. [I] = my inference.
[U] = unverified recollection. All URLs were accessed 2026-12-01.

## Other surfel GI implementations and their design choices

### Takeaway
Three open-source implementations beyond W298/SurfelGI are worth reading:
- **Wicked Engine** (`turanszkij/WickedEngine`, master as of 2026-11-30). It is the most production-like: an 8-level
  cascaded hash grid, 100k capacity with an 80k live target, surfels anchored to a `primitiveID` and barycentric
  coordinates, L1 SH irradiance, Morton-sorted rays, temporal ray amortisation, and a well-commented constants header.
- **SRC-DGI** by Max "mxcop" (BUas, 2025, MIT). It is compact Slang/Vulkan code. Its multi-level spatial hash grid
  chooses the level from log2(distance), and it uses surfels as radiance-cascade probes.
- **SurfelPlus** (UPenn, SIGGRAPH 2025 poster). It stores 6×6 directional radiance per surfel and uses a non-uniform
  grid.

The two MSc theses supply measured failure modes (the per-pixel gather cost explodes) and a worked count → prefix-sum
→ scatter binning. kajiya tried PICA PICA surfels only in a 2021 experimental branch. Its final design is the
ircache, which is not surfels.

### Cited Findings
**Wicked Engine (Turánszki János, `turanszkij/WickedEngine`, C++, DX12 + Vulkan)**
- [V] Surfel GI first landed on 2021-09-05 in the commit "DX11 removal, Surfel GI". Later dated commits on the
  interop header include "Emitter, surfelgi, GPU sort refactor (#1541)" (2026-02-08) and "Surfel GI: performance
  overhaul, quality improvements, and stability fixes (#1671)" (2026-07-05). Next came "world-space gather for water
  and secondary cameras (#1676)" (2026-07-24) and a grid-offsets dispatch fix (#1716, 2026-09-29) — [GitHub commits API, ShaderInterop_SurfelGI.h](https://github.com/turanszkij/WickedEngine/commits/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)
- [V] The pipeline is split into these shaders: `surfel_coverageCS` (per-pixel gather + spawn), `surfel_updateCS`,
  `surfel_gridoffsetsCS` (prefix offsets), `surfel_binningCS`, `surfel_raytraceCS` / `surfel_raytraceCS_rtapi`
  (compute vs. inline ray tracing API), `surfel_integrateCS`, `surfel_denoiseCS` and `surfel_indirectprepareCS` — [repo tree](https://github.com/turanszkij/WickedEngine/tree/master/WickedEngine/shaders)
- [V] Constants (current master): `SURFEL_CAPACITY = 100000`, `SURFEL_LIVE_TARGET = 80000`,
  `SURFEL_GRID_DIMENSIONS = uint3(128, 64, 128)`, `SURFEL_GRID_LEVELS = 8` ("level L has cell/radius SURFEL_MIN_RADIUS
  << L (3, 6, 12, 24, 48, 96, 192, 384)"), `SURFEL_CELL_LIMIT = 512`, `SURFEL_SPAWN_BUDGET = 8192`,
  `SURFEL_RAY_BUDGET = 100000`, `SURFEL_RAY_BOOST_MIN/MAX = 8/64`, `SURFEL_RADIUS_PIXELS = 32` and
  `SURFEL_MOMENT_RESOLUTION = 4` (4×4 depth moments per surfel, in an atlas) — [ShaderInterop_SurfelGI.h](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)
- [V] Feature toggles: `SURFEL_GRID_CULLING`, `SURFEL_USE_HASHING`, `SURFEL_ENABLE_INFINITE_BOUNCES` and
  `SURFEL_RAY_SORTING` — [same header](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)
- [V] PR #1671 (opened 2026-07-04) lists:
  - "Ray sorting by surfel-origin locality (Morton key) for BVH-coherent tracing";
  - "Temporal ray amortization: distant, low-frequency surfels re-trace on a cadence that grows with distance";
  - "Ray count scaled down with cascade level";
  - "Relevance-based recycler bounding the live working set";
  - skipping placement "on transparent, fully-metallic, and strongly-emissive surfaces";
  - "Edge-aware à-trous denoiser on the half-res GI output (…output-side only so it can't feed back into the cache)";
  - "SH-guided bounce sampling";
  - "Pop-free spawns: newborns seeded from the neighbor cache (clamped to the brightest neighbor…) and faded in";
  - "Tangent-plane anti-leak in the coverage apply".
  — [PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)
- [I] No Wicked Engine blog post about surfel GI turned up in two searches. The best documentation is the code, the
  header comments and PR #1671. The brief said "verify", so the answer is: the implementation exists (2021 → 2026),
  but I did not find a dedicated blog post.

**SRC-DGI, "Surfel Radiance Cascades Diffuse Global Illumination" (Max / `mxcop`, BUas)**
- [V] Repo created 2025-03-11, last push 2026-08-10, MIT. The README says it was written "while studying at BUAS".
  The pipeline is "surfel maintenance" (spawn and recycle) plus radiance gathering: "Gathering" traces probe rays,
  "Merging" merges the surfel cascades top-down and "Compositing" integrates per-pixel flux from cascade 0 —
  [mxcop/src-dgi](https://github.com/mxcop/src-dgi), [fork II-Day-II/src-dgi](https://github.com/II-Day-II/src-dgi)
- [V] Shaders (Slang, Vulkan bindings): `surfels/{spawn,recycle,count,accelerate,gather,merge,composite,cascade}.slang`,
  plus `prefix-sum/{prefix_sum,prefix_segments,prefix_merge}.slang` and `shared/{hash,wave,atomic,octahedral}.slang` — [repo tree](https://github.com/mxcop/src-dgi/tree/main/assets/shaders)
- [V] Surfel storage is two `float4` buffers: `surfel_posr` ("xyz = position, w = radius squared") and `surfel_norw`
  ("xyz = normal, w = recycle marker"). Radiance lives in a texture ("Radiance data is stored in a texture, e.g. 16
  intervals = 4x4 square") — [spawn.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/spawn.slang), [cascade.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/cascade.slang)
- [V] Cascades: `SPATIAL_FACTOR = 4` and `ANGULAR_FACTOR = 4`. Cascade *i* has `c0_probe_capacity / 4^i` surfels,
  probe radius `c0_probe_radius · 2^(i+1)` and `c0_interval_count · 4^i` directions. Merge rule:
  `radiance = near.rgb + near.w · far.rgb` and `visibility = near.w · far.w` — [cascade.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/cascade.slang)
- [V] The author's blog link (`m4xc.dev/blog/surfel-maintenance/`) returned HTTP 404 on 2026-12-01 — (fetch attempt)

**SurfelPlus (Zhen Ren, Ruipeng Wang, Jinxiang Wang; UPenn CIS 565; SIGGRAPH 2025 poster, ACM DL 2025-08-10)**
- [V] It is built on NVIDIA's `vk_raytrace` (Vulkan). The ACM record says it "does not yet support indirect
  illumination for dynamically moving objects" — [GitHub](https://github.com/WANG-Ruipeng/SurfelPlus), [ACM DL](https://dl.acm.org/doi/10.1145/3721250.3742969)
- [V] Each surfel has a "6x6 texel quad" of directional radiance packed into a 4K atlas, plus a depth map. The
  temporal estimator is MSME, with "maximum 64 rays in each frame" per surfel, "divided into 4 packs". A uniform grid
  was replaced by "a non-uniform structure", which gave "a 15% fps increase" in a stadium scene. Surfels "check the
  surrounding 3x3 cells" — [project page](http://wangruipeng.com/SurfelPlus)

**MSc theses**
- [V] **Hampus Ekberg, "Diffuse Global Illumination using Surfels", Chalmers 2022** (supervisor Erik Sintorn). It is
  a DX12 GIBS re-implementation compared against the RTXGI sample on a **GTX 1660 Super at 1920×1080**. The abstract
  says the ray count went down, but the implementation's other costs ended up "overriding the gains from reducing
  number of rays in many cases" — [Chalmers ODR PDF](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)
- [V] **Elmer Dellson, "Dynamic Diffuse Global Illumination Using Probes and Surfels", Lund 2023** (supervisors
  Michael Doggett and Calle Lejdfors (Tencent Games, AMD)). It is a hybrid: "The system places surfels from the probes
  using ray tracing… This information is used to light the surfels, which feed the lighting data into the probes."
  Surfels have no radius: "we… use the distance from the probe they belong to to scale their contributions". It runs
  on DX12 + DXR on an **RTX 2070 SUPER at 1920×1080** — [LUP PDF](https://lup.lub.lu.se/student-papers/record/9131265/file/9131266.pdf)

**Other projects**
- [V] **TediShopov/SurfelBasedGI_DX12** (MiniEngine, DXR, undated). It combines surfels with horizon-based indirect
  lighting (HBIL): "NFSS instances are placed in regions of high occlusion, guided by a combination of SSAO values and
  bent-cone aperture". The HBIL result is "an augmenting term, not a competing one", to avoid double counting. The
  page gives no numbers — [project page](https://tedishopov.github.io/SurfelBasedGI.html)
- [V] **kajiya**: h3r2tic's gist (2021-11-23) describes a `restir-meets-surfel` branch that revives "olde surfel
  experiments, and generously sprinkle ReSTIR on top". The surfels are "almost exactly like in PICA PICA. As a result,
  they are quite splotchy." The shipped kajiya design is the ircache (12×32³ clipmaps, L1 SH), already covered in
  followup §2 — [gist](https://gist.github.com/h3r2tic/ba39300c2b2ca4d9ca5f6ff22350a037)
- [V] Blender EEVEE Next has a "GI surfels debug display" (PR #105802). EEVEE Next uses surfels for its baked
  irradiance-volume capture, not as a runtime cache [I: from the PR title only; content not read] — [Blender PR](https://projects.blender.org/blender/blender/pulls/105802)

### Inferences
- [I] For EV (DX12, inline RayQuery in compute), **Wicked Engine is the closest reference**: a C++ DX12 engine with
  both a compute-fallback and an "rtapi" ray-trace shader, and every tuning constant documented in one header.
  **SRC-DGI is the smallest readable code** for the spawn → count → prefix sum → insert → recycle loop, and it comes
  from the same university.
- [I] Two design families exist:
  - **GIBS-style**: screen-spawned, irradiance per surfel, the per-pixel apply loops over the cell's surfels.
    W298, Wicked, Chalmers and SurfelPlus are in this family.
  - **Surfel-as-probe**: directional radiance per surfel, then cascades or probes do the final gather. SRC-DGI and
    Lund are in this family; SurfelPlus sits in between with its 6×6 directional radiance.

### Gaps
- I found nothing for: Traverse Research / Breda surfel work, Unity/Unreal plugins, Godot/Bevy experiments, and any
  Activision/Ubisoft/Remedy surfel talk. Also no AMD/NVIDIA surfel sample: their samples are DDGI/RTXGI, GI-1.x and
  SHaRC. The tool budget ran out before targeted searches.
- I found no 2023–2026 peer-reviewed full paper on a real-time surfel radiance cache besides the SurfelPlus poster.
  An extended search returned only Gaussian-splat "surfel" radiance-field papers, which are a different meaning of
  "surfel".
- [U] teamwisp.github.io (cited as secondary in the followup) is, I believe, a BUas student renderer (2019). Not
  verified.

## Spawning and coverage

### Takeaway
Every implementation uses the same idea: one candidate per screen tile, namely the least-covered pixel, picked with a
groupshared atomic on a packed key `(coverage << k) | threadIndex`. The candidate then has to pass a coverage
threshold and a random test.

The implementations differ in where the coverage comes from (a per-pixel gather, or a temporally reprojected one),
in the radius rule (fixed, or screen-projected via `radius ∝ depth · tan(fov)`, optionally distance-grown), and in the
surfaces they refuse: grazing angles, transparent, metallic, emissive, and NaN normals.

### Cited Findings
- [V] Chalmers 2022, the packed-min trick: one thread per texel in 16×16 groups. Each thread builds an int from "the
  thread ID within the group" (low 8 bits) and "the surfel coverage… multiplied by some large number… bitshifted 8
  bits to the left", then calls `InterlockedMin` on groupshared memory. A surfel is placed if the thread is the
  winner, its coverage is below the threshold, and "a random check" passes. A "coverage threshold of one resulted in
  adequately spaced out surfels"; above one placed duplicates, below one left gaps — [Chalmers thesis §4.x](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)
- [V] Chalmers 2022, latency: surfels "are placed as the final step on surfaces being rendered, meaning that the very
  first frame a surfel is needed it can not be there", and the random gate delays them further — [Chalmers thesis §6](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)
- [V] SRC-DGI `spawn.slang`, in order:
  - 8×8 groups, run on "1:4 pixels". The pixel is `thread_id * 2 + (frame & 1, (frame >> 1) & 1)`, a rotating 2×2
    offset;
  - rejects depth ≤ 0 or ≥ 1000 ("Important to avoid NaN Surfels");
  - rejects grazing views with `dot(-pixel_dir, pixel_normal) < 0.01` ("to avoid floating point imprecision");
  - offsets the position by `pixel_normal * 0.0001`;
  - runs the coverage test only against the surfels in the pixel's own hash cell, with an early out once covered;
  - packs `(score << 16) | local_idx` and takes a groupshared `atomic_max`;
  - gates randomly with `pcg1d(seed) > SPAWN_CHANCE / 2^cascade`, so coarser cascades spawn less often;
  - pops the free stack with an `atomic_inc` and clamps it back if the stack is full;
  - sets radius = `max(min_radius, probe_radius · pixel_depth · fov)`.
  — [spawn.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/spawn.slang)
- [V] SRC-DGI coverage metric: `point_coverage = dist² / radius² − 1` ("Anything below 0.0 lies within the Surfel").
  The normal term is commented out — [surfel.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/surfel.slang)
- [V] Wicked Engine:
  - spawning is controlled by a Poisson-style spacing gate (`SURFEL_SPAWN_MIN_SPACING = 0.2` near and
    `SURFEL_SPAWN_MAX_SPACING = 0.5` far, as fractions of the radius) plus `SURFEL_SPAWN_PER_CELL = 3`, a per-frame
    `SURFEL_SPAWN_BUDGET = 8192` and a hard `SURFEL_CELL_LIMIT = 512`;
  - coverage is gathered fully on only 1/8 of the tiles per frame (`SURFEL_COVERAGE_REFRESH_PERIOD = 8`, a rotating
    set); the rest reuse a reprojected history (`SURFEL_COVERAGE_TEMPORAL_BLEND = 0.2`).
  — [ShaderInterop_SurfelGI.h](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h), [PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)
- [V] Wicked radius rule:
  - `surfel_level_continuous` takes the "desired radius from the screen-space footprint" (`SURFEL_RADIUS_PIXELS = 32`)
    and scales it by `(1 + dist / SURFEL_RADIUS_GROWTH_DISTANCE)` with `GROWTH_DISTANCE = 50`. That is
    "SUPER-linearly with distance", so far surfels are larger than constant-screen-size ones;
  - the result is quantised to a power-of-two level, with hysteresis and a per-surfel dither "so surfels don't all
    change level on the same frame".
  — [ShaderInterop_SurfelGI.h](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)
- [V] Wicked rejects bad sources. PR #1671 fixed "Black/white rectangles on foliage": `surface.N` could be NaN from
  "`normalize(0)` on degenerate/cancelling vertex normals—foliage cards, billboards". The fix guards with "a
  camera-facing fallback" and makes the code "reject non-finite face normals at creation" — [PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)
- [V] Chalmers used a **fixed radius** ("scenes it is intended for are not large enough to require dynamically sized
  surfels"), so no radius is stored — [Chalmers thesis §4.1](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)
- [V] Lund 2023 spawns **off-screen, from probes, by ray tracing**. Each probe casts rays in a "hand-picked" pattern.
  The ray length is capped at one probe-grid layer, a miss marks the surfel invalid, and each hit stores albedo,
  position and normal. Surfels are re-placed only when needed (see the Lifetime section) — [Lund thesis §3.3](https://lup.lub.lu.se/student-papers/record/9131265/file/9131266.pdf)
- [V] SurfelPlus: spawning by screen coverage, with radius "bounded by cell size to keep surfels right in their
  cells", plus "adaptive removal" in over-covered areas — [project page](http://wangruipeng.com/SurfelPlus)

### Inferences
- [I] In SRC-DGI's non-scalar path, `v_coverage` starts at `1e30` and is updated with `max(...)`, so the packed score
  always saturates to 65535. The tile winner then reduces to the highest `local_idx` among uncovered pixels instead of
  "least covered". That is a fine fallback but not what the comment says. Worth noticing if the developer ports this
  code.
- [I] Recipe for EV: use the G-buffer's **vertex/geometric normal** (GIBS 2024 and the Wicked NaN fix both point
  there), a grazing-angle reject, a 1:4 pixel checkerboard to cut cost, a winner-takes-tile atomic, and coverage
  threshold ≈ 1. Use a screen-projected radius `r = k · depth · tan(fov/2) · (2/H) · R_px`, quantised to the grid
  level.

### Gaps
- No source spawns from **ray hits off screen** the GIBS way (surfels at the hit points of other surfels' rays) with
  published details. Lund's probe-ray placement is the only off-screen spawning variant found.
- I found no quantitative data on over-spawning on detailed geometry beyond Wicked's `SURFEL_CELL_LIMIT` ceiling and
  GIBS's own remarks.

## Lookup acceleration

### Takeaway
The standard structure is a **counting-sort grid**, rebuilt every frame:
1. clear the counts;
2. one thread per surfel atomically increments every cell the surfel's sphere overlaps;
3. a prefix sum gives each cell its offset;
4. a second pass scatters surfel IDs with an atomic on the per-cell cursor.

The grid can be a uniform camera-relative grid (W298, Chalmers), a log-distance multi-level **spatial hash** with no
key check (SRC-DGI), or an 8-level cascaded grid that is hashed or flat (Wicked). Hashing gives an unbounded world at
the cost of collisions. The per-cell ceilings are 512–1024 surfels.

### Cited Findings
- [V] Chalmers 2022, the binning in detail:
  - the buffers are an ID array plus, per tile, `Offset` and `OffsetToEnd`;
  - **count**: one thread per surfel. It transforms the object-space position and normal to world space ("retrieving
    the object ID and multiplying… with the transformation matrix"), then atomically adds 1 to the cell and "all
    neighboring tiles" (following Brinck et al.);
  - **prefix sum**: hierarchical `WaveActivePrefixSum`. Each level grows the summed range by the wave size (32) and is
    repeated "until one group encompasses the entire range";
  - **finalise**: atomically increment `OffsetToEnd` "while keeping track of the old value" and write the surfel ID
    at that index.
  — [Chalmers thesis §4.2](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)
- [V] SRC-DGI hash grid (`shared/hash.slang`):
  - level = `HG_LVL_BIAS + log(dist²) · 0.7213477`, which equals log2(distance), clamped;
  - cell size = `2^level / (scene_scale · 4)`;
  - key = `xxhash32(packed(x % HG_POS_MAX, y, z, level)) % grid_capacity`;
  - a surfel is inserted into every overlapped cell at both the level of its near edge and the level of its far edge
    (`surfel_grid_level_minmax` along the view direction);
  - the passes are `count.slang` (atomic_inc per hashed cell) → `prefix-sum/*` → `accelerate.slang` (`atomic_dec` on
    the cell end, then write the ID; the list is bounded by `probe_capacity · 16`). The comment notes the structure
    "is re-done at the start of each frame, because the acceleration structure moves".
  — [hash.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/shared/hash.slang), [count.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/count.slang), [accelerate.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/accelerate.slang)
- [V] Wicked:
  - 8 cascaded levels of `128×64×128` cells (1,048,576 cells per level, 8.4 M in total), with "a per-level base offset"
    so that "a cell never collides across levels";
  - with hashing, the index is the XOR of coordinates × primes (`73856093`, …) mod the table size. The header comment
    reads: "hashing is good because it supports infinite world trivially, but slower due to hash collisions";
  - each surfel bins into up to 27 cells, and the `SURFEL_CELL_LIMIT` comment warns: "setting it too low starves
    cells via neighbour-bleed - an empty cell reads a high count purely from its full neighbours and never spawns,
    leaving grid-aligned empty squares";
  - `SURFEL_GRIDOFFSETS_NUMTHREADS = 256`, sized so the cell count / 256 "fits the 65535 thread group limit of a
    dispatch dimension" (fix #1716).
  — [ShaderInterop_SurfelGI.h](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)
- [V] Chalmers 2022, the per-pixel gather became the bottleneck. After flying around the scene, many cells held "70
  or more" surfels (heat map), and the apply pass took 12.2 ms. Following GIBS's "first N surfels" cap "resulted in a
  lot of flickering as the acceleration structure sort is inherently unstable". The author suggests deferred
  splatting (Stachowiak) as an alternative — [Chalmers thesis §6](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)
- [V] SurfelPlus replaced the uniform grid with a non-uniform one (+15 % fps) and searches 3×3 cells — [project page](http://wangruipeng.com/SurfelPlus)

### Inferences
- [I] Why the flicker happens and how to fix it: the scatter order within a cell depends on atomic timing, so "first
  N" picks a different subset each frame. Three ways around it:
  - sort the IDs within each cell (cheap when cells are small);
  - pick the N with the highest weight instead of the first N;
  - keep a spacing gate strong enough (Wicked) that cells never exceed N in the first place.
- [I] SRC-DGI's hash has **no key or tag check**: colliding cells simply merge their lists. That is correct, because
  every candidate is still tested by distance and normal, but it costs gather time. With a 32-bit tag per cell, a
  probe could skip foreign cells; the GI-1.0/SHaRC style uses linear probing with a stored key.
- [I] Memory example: Wicked's 8.4 M cells × (count + offset, 8 B) ≈ 67 MB if the grid is stored flat. That is why it
  hashes into `SURFEL_TABLE_SIZE` per level. For EV, a hash table of about 4–8 × live surfels is a reasonable start [E].

### Gaps
- No source found uses a **BVH of surfels** for lookup. A DXR alternative is a procedural-AABB BLAS of surfels with a
  RayQuery point query. No measurements were found for that.
- GIBS's "binning twice per frame" (after spawn) is not visible in the code of the open implementations I read.
  SRC-DGI inserts spawned surfels directly ("Spawned Surfels are immediately inserted into the acceleration
  structure", per its header comment), but the scatter code for that was not read.

## Lifetime, recycling and budget

### Takeaway
Everyone uses a pre-allocated pool with a **GPU free-ID stack** (atomic inc/dec on `stack[0]`, IDs in `stack[1..]`)
and **stochastic recycling** driven by a heuristic: over-coverage, time unseen, distance, and pressure against a live
target. Wicked is the most refined: a recency window, a distance boost, and a fill-gated trickle. Off-screen surfels
are kept while there is headroom, which is what makes the cache persistent. Lund keeps surfels until the geometry they
sample moves.

### Cited Findings
- [V] Chalmers: "a stack is initialized containing all surfel IDs. When a new surfel is needed, the program
  decrements a stack counter and retrieves the ID". Recycling is a heuristic plus "a random chance… If an area has
  too much coverage and a completely deterministic metric was used, all the surfels in that area would be
  recycled" — [Chalmers thesis §3.1, §4.1](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)
- [V] SRC-DGI `recycle.slang`, run "at the end of each frame":
  - updates the radius: `probe_radius · max(1, dist) · fov`;
  - decrements a recycle marker by `0.125` per frame; a negative marker means "[100%]" recycle;
  - otherwise adds `+0.2` per neighbour in the same cell whose centre lies well inside it (`point_coverage < 0.5`);
  - recycles if `random < heuristic`;
  - push: `posr.w = 0` (dead), then `slot = atomic_dec(stack[0]) − 1`, then `stack[1 + slot] = id`;
  - flags `FRUSTUM_RECYCLING` and `COVERAGE_RECYCLING` exist, with `FRUSTUM_ERROR = 0.5` and
    `COVERAGE_THRESHOLD = 0.25`.
  — [recycle.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/recycle.slang)
- [V] Wicked recycling constants:
  - `SURFEL_RECYCLE_RECENCY_MIN = 32` ("frames a surfel must go unseen before it becomes eligible") and
    `SURFEL_RECYCLE_RECENCY_MAX = 200`;
  - `DISTANCE_FAR = 200` and `DISTANCE_BOOST = 3` (a probability multiplier for far surfels);
  - `PRESSURE_FLOOR = 0.02`;
  - `TRICKLE_START = 0.75` of the live target ("Below this the pool has ample headroom, so off-screen surfels are
    KEPT");
  - `OVERFLOW_GAIN = 0.25` ("so an all-visible view… can't grow the set without bound");
  - "a surfel seen this frame is never recycled". Life and recycle counters are 8-bit fields in
    `SurfelData.properties`.
  — [ShaderInterop_SurfelGI.h](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)
- [V] PR #1671 fixes: "Recycle-counter repair, stop recycling still-visible surfels, persist off-screen surfels while
  the pool has headroom". Also "skip load-failed surfels in binning (kept grid counting and binning in sync, fixing
  cell corruption)" — [PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)
- [V] SurfelPlus recycles by "lifespan, distance from the camera", total count and visibility. Its caveat: surfels in
  unseen areas get removed and must re-converge when the camera returns — [project page](http://wangruipeng.com/SurfelPlus)
- [V] Lund: surfel caching cut the probe-update time by "85% for the Room With Door, and an 86% decrease for the
  Cornell Box" versus re-tracing every frame, measured while animating, "the worst case for the surfels". Probes
  re-place surfels only if moving geometry overlaps their (extended) AABB region — [Lund thesis §5.4](https://lup.lub.lu.se/student-papers/record/9131265/file/9131266.pdf)

### Inferences
- [I] Camera cuts: none of the sources has an explicit cut handler. The behaviour follows from the design:
  - the spawn budget (Wicked: 8192 per frame) limits how fast a new view fills, so a 100k-surfel view needs roughly
    12+ frames;
  - newborns are "seeded from the neighbor cache… and faded in" (Wicked) to hide the gap;
  - GIBS 2024 relies on probes "to give us an initial estimate when surfel coverage is low".
  For EV, temporarily raising the spawn budget and the newborn ray boost on a cut is a simple addition.
- [I] Pitfall from the SRC-DGI push code: `atomic_dec` followed by a separate store of the ID means a concurrent pop
  in the same frame could read a stale slot. Keep spawn (pop) and recycle (push) in **separate dispatches** with a UAV
  barrier between them, which SRC-DGI and Wicked effectively do.

### Gaps
- No source gives budget-control loops in numbers (for example, adapting the live target to the measured ms).

## Moving and skinned geometry

### Takeaway
There are three anchoring schemes:
1. **object ID + object-space position/normal**, re-transformed each frame (GIBS, Chalmers);
2. **`primitiveID` + barycentrics**, re-evaluated against the current mesh (Wicked). This handles skinning and
   deformation for free, but drops every surfel on an LOD swap or geometry stream-out;
3. **no anchoring**: world-space surfels, so moving objects are unsupported (SurfelPlus, SRC-DGI as read).

### Cited Findings
- [V] Chalmers stores "Position and normal in both object-space and world-space, with object space being persistent,
  and world space being recalculated every frame", plus an "Object ID… Zero is reserved to mean that the surfel has not
  yet been placed". Moving objects carry their surfels with them. Their lighting lags when moved into different light,
  but "the light converges very fast thanks to the mean estimator… as well as… sending more rays from a surfel if the
  irradiance is uncertain" — [Chalmers thesis §4.1, §6](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)
- [V] Wicked `SurfelData` = `uint64_t uid; uint2 primitiveID; uint bary; uint raydata (24-bit rayOffset, 8-bit
  rayCount); uint properties; float max_inconsistency`. PR #1671: "Surfels are anchored to a `primitiveID` +
  barycentric, and `surface.load` fails when the underlying geometry is swapped by an LOD change… an LOD swap discards
  all surfels on that mesh and the GI has to re-converge" — [ShaderInterop_SurfelGI.h](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h), [PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)
- [V] SurfelPlus "does not yet support indirect illumination for dynamically moving objects" — [ACM DL](https://dl.acm.org/doi/10.1145/3721250.3742969)

### Inferences
- [I] For EV: object-space anchoring needs a stable per-instance ID in the G-buffer (EV already has per-instance data
  for its emitters). The primitive + barycentric scheme fits DXR naturally: `CommittedPrimitiveIndex()` and
  `CommittedTriangleBarycentrics()` are what RayQuery returns. It needs the vertex data of the current frame, so
  skinned meshes must have their skinned vertex buffer bound as a raw SRV.

### Gaps
- No open implementation demonstrates skinned characters with numbers.

## Irradiance storage per surfel, estimators, ray counts

### Takeaway
The storage options seen are:
- plain RGB irradiance + MSME (GIBS, W298, Chalmers);
- **L1 SH irradiance** + MSME + SH-guided sampling (Wicked 2026);
- 6×6 octahedral directional radiance + depth (SurfelPlus);
- n×n radiance intervals for a radiance-cascade merge (SRC-DGI).

Ray counts are adaptive: Wicked uses 8–64 per surfel, scaled down by cascade level, plus a distance-based re-trace
period. Leak prevention uses 4×4 depth moments (Wicked) or a tangent-plane test.

### Cited Findings
- [V] Wicked:
  - `SurfelVarianceData{float3 mean, shortMean, variance; float vbbr, inconsistency}`, packed into `uint4` RGBE +
    half2. This is the MSME state;
  - `SurfelRayDataPacked` = half4 direction + depth, R11G11B10 radiance, and the surfel index;
  - depth moments are 4×4 per surfel in an atlas of `ceil(sqrt(100000)) · 4` texels per side.
  — [ShaderInterop_SurfelGI.h](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)
- [V] Wicked PR #1671:
  - "L1 SH irradiance can ring negative; clamp to `max(0, ...)` in both the visible gather and the raytrace
    multi-bounce so negative energy never subtracts light or feeds back into the cache";
  - "clamp ray radiance before packing so a sky/sun hit can't unpack as `Inf` and blow up the temporal estimator
    (`Inf - Inf = NaN`)";
  - temporal ray amortisation: "distant… surfels re-trace on a cadence that grows with distance (staggered per-surfel
    to avoid pulsing)", with `SURFEL_RAY_UPDATE_PERIOD_MAX = 8` and `_CAP = 32` frames.
  — [PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671), [header](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)
- [V] SurfelPlus: 6×6 radiance per surfel in a 4K atlas, a depth map, MSME, and at most 64 rays per surfel per frame
  in 4 packs — [project page](http://wangruipeng.com/SurfelPlus)
- [V] Chalmers summarises GIBS: "On average, one ray is cast per surfel". It tested 2 and 4 rays per surfel (see the
  Costs section) — [Chalmers thesis §3.1.3, §5](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)
- [V] Lund: each probe has 8 principal directions, and each surfel is assigned to the closest one. The tested
  configurations are 64–160 surfels per probe; more surfels made "no noteworthy change" because the scenes had no
  textures — [Lund thesis §3.3, §5](https://lup.lub.lu.se/student-papers/record/9131265/file/9131266.pdf)

### Inferences
- [I] For EV's path-tracer termination, L1 SH (Wicked) is the step up from RGB irradiance. It costs 4× the colour
  storage (12 floats, or 4 × RGB half). It fixes normal-mapped detail inside a surfel's footprint and enables guided
  sampling. Clamp negative values as Wicked does.
- [I] Any cache fed by its own lookups (infinite bounce) needs NaN/Inf guards **before** the MSME update. One bad
  sample poisons a surfel permanently, and through the feedback loop it spreads to its neighbours.

### Gaps
- No source compares RGB, SH and octahedral surfel storage in quality against cost.

## Measured costs

### Takeaway
Student DX12 implementations land at roughly 5–6 ms at 1080p on GTX 1660/RTX 2070-class GPUs. The per-pixel apply
pass dominates, not the rays. Wicked's 2026 overhaul is all about bounding that cost, but it publishes no ms figures.

### Cited Findings
- [V] Chalmers 2022, GTX 1660 Super, 1920×1080, "Overview" scene, converged with the camera still (ms):

  | Stage | DDGI, 50 rays/probe | Thesis, 2 rays/surfel | DDGI, 100 rays/probe | Thesis, 4 rays/surfel |
  |---|---|---|---|---|
  | Raycasting | 2.4 | 0.32 | 4.450 | 0.58 |
  | Application | 1.750 | 4.28 | 1.75 | 4.46 |
  | Misc | 0.25 | 0.25 | 0.24 | 0.25 |
  | Total | 4.4 | 4.85 | 6.44 | 5.29 |

  Worst case, after flying around the whole scene, at 4 rays/surfel: raycasting 3.1, application **12.2**, misc 0.25,
  total **15.55 ms** — [Chalmers thesis §5.2](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)
- [V] Lund 2023, RTX 2070 SUPER, 1080p, Cornell box with 9261 probes and Room With Door with 5292 probes. Totals are
  around 1.8–3.2 ms in the extracted charts, and surfel caching cut the probe update by 85–86 % — [Lund thesis §5](https://lup.lub.lu.se/student-papers/record/9131265/file/9131266.pdf)
  ([I] the per-chart values could not be matched to their labels reliably from the PDF text extraction, so only the
  85/86 % figures are quoted as firm.)
- [V] SurfelPlus: "over 120 FPS" at 2560×1440, GPU not stated — [project page](http://wangruipeng.com/SurfelPlus)
- [V] Wicked added "per-pass GPU profiler ranges" but published no numbers in the PR — [PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)

### Inferences
- [I] Memory examples from the read layouts:
  - SRC-DGI: 32 B per surfel for geometry, plus `memory_width²` × RGBA texels;
  - Wicked: about 8 + 8 + 16 B of `SurfelData`, a 16 B packed MSME state, 4×4 moments, plus a separate surfel
    position/normal/radius struct that I did not read, for 100k surfels. That is likely a few tens of MB in total.

### Gaps
- No published per-stage ms for Wicked, SRC-DGI or W298. No RDNA (AMD) measurements of any surfel implementation were
  found, which matters for EV's RX 9070 XT.

## Practical DXR pitfalls

### Takeaway
The recurring problems are:
- NaN/Inf poisoning through the feedback loop;
- degenerate normals;
- the hard 65535 thread-group limit per dispatch dimension;
- count and scatter passes falling out of sync, which corrupts cells;
- atomic-order-dependent "first N" selection, which flickers;
- per-pixel gather loops that need scalarising;
- ray coherence, fixed by Morton-sorting the surfel rays.

The ray-origin offset needs care. SRC-DGI uses a tiny normal offset (1e-4) at spawn. GIBS 2024 stores the
depth-reconstruction error.

### Cited Findings
- [V] Wicked PR #1671:
  - "Ray sorting by surfel-origin locality (Morton key) for BVH-coherent tracing";
  - "Raytrace dispatch is bounded to the ray budget";
  - the "Colored blobs on viewport resize" fix: "clear the ping-pong temporal history on the first frame after
    (re)creation";
  - "skip load-failed surfels in binning (kept grid counting and binning in sync, fixing cell corruption)".
  — [PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)
- [V] Wicked: `SurfelIndirectArgs` holds indirect dispatch arguments for "iterate, raytrace, and integrate". The
  `SurfelStats` counters (count, next count, cell allocator, ray count, spawn count, ray-sort count, dead count,
  shortage) feed them — [ShaderInterop_SurfelGI.h](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)
- [V] Wicked fix #1716: "keep the grid offsets dispatch within the thread group limit" — [commit list](https://github.com/turanszkij/WickedEngine/commits/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)
- [V] SRC-DGI has a scalarised coverage loop behind `#if SCALAR`: `s_offset = WaveActiveMin(v_offset)`, and only the
  matching lanes process that surfel, which keeps the surfel loads wave-uniform. It is disabled by default
  (`#define SCALAR 0`) — [spawn.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/spawn.slang)
- [V] SRC-DGI uses an `is_nan` helper in recycling, rejects depth outside (0, 1000), and offsets spawn positions by
  `normal · 1e-4` — [recycle.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/recycle.slang), [spawn.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/spawn.slang)
- [V] Chalmers: a sequential prefix sum is unusable. The fix is the hierarchical `WaveActivePrefixSum` described above,
  which assumes a wave size of 32 or 64 — [Chalmers thesis §4.2.2](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)

### Inferences
- [I] For EV on RDNA4, query `WaveGetLaneCount()` at runtime. RDNA compute can run wave32 or wave64, so a hierarchical
  scan hard-coded for 32 lanes is a bug risk. A single-pass decoupled-lookback scan, or a simple 3-dispatch
  reduce-then-scan, is safer.
- [I] Ray offset for surfel rays: offset the origin along the surfel normal by `max(ε_abs, ε_rel · |p|)`, and
  additionally by the stored reconstruction error if the surfel came from a depth-reconstructed G-buffer position
  (GIBS 2024). Alternatively, reconstruct from the stored `primitiveID` + barycentrics (Wicked) and use the RTG
  "offset ray origin" integer trick — that gives an exact surface point and avoids depth error entirely.
- [I] Inline RayQuery in a compute shader suits the surfel ray pass best: one thread per ray from a compacted,
  Morton-sorted ray list, using `RAY_FLAG_CULL_NON_OPAQUE` where alpha is not needed. Wicked's
  `surfel_raytraceCS_rtapi.hlsl` is a compute shader using the hardware RT API. I did not read it, so whether it uses
  inline RayQuery is unverified.

### Gaps
- No measured comparison of RayQuery vs. TraceRay for surfel rays, and no atomics-contention measurements, were found.
