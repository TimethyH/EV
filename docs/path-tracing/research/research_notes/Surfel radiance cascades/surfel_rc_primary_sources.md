# Surfel radiance cascades: primary sources (research notes, 2026-12-01)

Scope: radiance cascades (RC, Sannikov) where the probes are attached to surfaces, i.e. built on surfels, instead
of screen-space or world-grid probes. This note goes past what `followup_radiance_cascades.md` §4 already has
(src-dgi constants `SPATIAL_FACTOR = 4`, `ANGULAR_FACTOR = 4`, the interval formula, the `near + near.w · far` merge,
and a one-line Love and Deepspace mention). New here:
- a full read of the src-dgi shaders and host setup (merge, composite, spawn, recycle, memory layout);
- the timing figures (read from the profiler screenshots);
- the YouTube description and two secondary summaries of the Love and Deepspace talk;
- a list of what does NOT exist.

Labels: **[V]** = verified in the cited source (quote or code). **[I]** = my inference or arithmetic. **[S]** = from a
secondary or unverified source.

---

## 1. Who has built or proposed surfel-based radiance cascades?

### Takeaway
Only **two** surfel + RC systems exist as of 2026-12-01:
1. **Max Coppen (GitHub "mxcop", X "@mxacop"), "SRC-DGI".** A solo, 8-week BUAS student project. Vulkan + Slang,
   MIT licence, published 2025-03-11 and archived 2026-08-10. It is the only one with code, and the only one where the
   **surfels themselves are the RC probes**.
2. **Tianlong Ruan (Infold Games), "Love and Deepspace".** A GDC 2026 talk (2026-03-10, presented by Arm) about a
   shipping mobile game. The secondary sources suggest that here the surfels are the **ray-tracing targets**
   (software ray tracing against surfel discs), and the RC probes are a camera-following world-space grid.

I found no paper (arXiv, JCGT, HPG, EGSR, I3D, SIGGRAPH) whose main subject is surfel RC. Split RC (2026) only cites
Coppen as related work.

### Cited Findings
**SRC-DGI (Coppen)**
- [V] Repo title "Surfel Radiance Cascades Diffuse Global Illumination (SRC-DGI)". README: "This repository contains an
  experimental implementation of diffuse global illumination. Making use out of Radiance Cascades (RC) consisting of
  Surfel Probes." — [github.com/mxcop/src-dgi](https://github.com/mxcop/src-dgi)
- [V] Dates, from `gh api repos/mxcop/src-dgi/commits`:
  - "init" and "docs: readme" on 2025-03-11;
  - "docs: fix blog post link" and "fix: missing final.slang" on 2026-08-10;
  - GitHub shows the repo as "archived by the owner on Aug 10, 2026", read-only.

  — [repo](https://github.com/mxcop/src-dgi)
- [V] The author's project page lists `team = "Solo"`, `duration = "8 Weeks"`, tags c++ / experimental / vulkan —
  [mxcop/mxcop content/projects/src-dgi.md](https://github.com/mxcop/mxcop/blob/main/content/projects/src-dgi.md)
- [V] README footer: "I wrote this implementation while studying at BUAS." — [repo](https://github.com/mxcop/src-dgi)
- [V] Earliest public mention, a post on X dated 2025-01-25 (read via the fxtwitter API): "I wrote a blog post on my
  implementation of the Surfel maintenance pipeline from my Surfel Radiance Cascades project. Most of what I learned
  came from 'SIGGRAPH 2021: Global Illumination Based on Surfels' a great presentation from EA SEED" —
  [x.com/mxacop/status/1883179213823623484](https://x.com/mxacop/status/1883179213823623484)
- [V] Blog post "Surfel Maintenance for Global Illumination", dated 2025-01-22. It is the only write-up and covers
  maintenance only, not the RC part — [m4xc.dev/articles/surfel-maintenance](https://m4xc.dev/articles/surfel-maintenance/)
- [V] The same author's "Fundamentals of Radiance Cascades" (2024-10-22) is about 2D RC concepts, not surfels —
  [m4xc.dev/articles](https://m4xc.dev/articles/)
- [V] Split RC (Freeman, Sannikov, Pitt-Francis, arXiv 2607.20384) cites it as "Surfel RC [Coppen 2025] uses
  surfels… however interpolation artifacts are noticeable" (already in `followup_radiance_cascades.md` §4) —
  [arXiv 2607.20384](https://arxiv.org/pdf/2607.20384)
- [V] A fork, II-Day-II/src-dgi, only adds build fixes: "fix build errors, add mouse camera rotation" and "make vs
  show shader files", both 2025-03-12 — [fork](https://github.com/II-Day-II/src-dgi)
- [V] Community reaction (2025-02-11/12). An issue on alexmalyutindev/unity-urp-radiance-cascades points to the X post.
  The maintainer replies: "Surfels are quite a different topic, and I'm not sure if I'll cover them in this repo." —
  [issue #12](https://github.com/alexmalyutindev/unity-urp-radiance-cascades/issues/12)
- [V] The community wiki lists src-dgi as the only "Surfel Radiance Cascades (3D)" variant:
  - "Surfels avoid some volumetric memory issues (they only exist on surfaces) but introduce challenges around
    distribution, coverage gaps, and temporal stability";
  - "Research-stage work. 3D RC remains largely an open problem."

  — [OrionReed/radiance-wiki surfel-rc.md](https://github.com/OrionReed/radiance-wiki/blob/main/content/variants/surfel-rc.md)

**Love and Deepspace (Infold Games / Papergames, GDC 2026)**
- [V] YouTube upload by "Arm Game Developers", published 2026-06-30, length 2700 s (45 min). Title: "The Evolution of
  Real-Time Global Illumination in Love and Deepspace (GDC 2026)". The description lists:
  - "How a surfel-based real-time GI system was designed for mobile";
  - "How a 3D radiance cascade improves ray tracing performance";
  - "How surfels are pre-generated per asset during import to eliminate runtime baking";
  - "How software ray tracing is performed efficiently on surfels";
  - "How surfel BVH structures and a hit-hash cache optimize collision and irradiance queries";
  - "Lessons learned from previous approaches, including spherical harmonic warping and simplified ReSTIR-based
    techniques".

  — [YouTube H49TUZY1pL0](https://www.youtube.com/watch?v=H49TUZY1pL0)
- [V] Session abstract (GDC Vault ID 1035619; quoted from a GDC-Vault summary repo, because gdconf.com returned
  HTTP 403):
  - "We developed a real-time GI algorithm based on Surfel and 3D Radiance Cascade, which runs smoothly on mobile,
    supports dynamic transformations of objects and light sources, and offers performance comparable to mainstream PC
    algorithms";
  - "We precalculate surfel data during the model asset importing phase, avoiding any baking operations during game
    runtime or scene editing".

  Speaker: Tianlong Ruan (Infold Games), 45 min. — [gdcvault 1035619](https://gdcvault.com/play/1035619),
  [rochero/gdcvault_summary 2026_pg.md](https://github.com/rochero/gdcvault_summary/blob/main/markdown/2026_pg.md)
- [V] Split RC describes it as "Love and Deepspace utilizes Radiance Cascades in 3D [Ruan 2026] to increase the
  efficiency of standard irradiance probes for use on mobile devices" — [arXiv 2607.20384](https://arxiv.org/pdf/2607.20384)

**Look-alikes that are NOT surfel RC**
- [V] Jure Triglav, "Surfel-based global illumination on the web" (2026-01-29, WebGPU, repo jure/webgiya):
  - its "cascades" are a "camera-centered cascaded 3D spatial index" for surfels (a GIBS-style grid with hysteresis);
  - it is not radiance cascades;
  - the post says the pipeline is "almost identical to" GIBS.

  — [juretriglav.si](https://juretriglav.si/surfel-based-global-illumination-on-the-web/)
- [V] alexmalyutindev's Unity URP RC is screen-space and explicitly not surfels (issue #12 above).

### Inferences
- [I] "Surfel RC" in the literature (Split RC's [Coppen 2025]) refers to the src-dgi GitHub repo. No peer-reviewed
  version exists.
- [I] The two systems differ in what the surfel is for:
  - in src-dgi the surfel **is** the probe (each surfel stores an octahedral radiance map per cascade);
  - in Love and Deepspace (from the Split RC wording "standard irradiance probes" plus the secondary summaries in §2)
    surfels are the **scene proxy you trace against**, and RC organises world-space probes.

  For EV, only src-dgi is a "surfel-probe RC" reference.

### Gaps
- No slides, paper or transcript for the Love and Deepspace talk were readable:
  - gdconf.com returned 403;
  - the GDC Vault video is paywalled;
  - I tried to download the YouTube auto-caption track, and the permission system blocked it.

  The mechanism details for Love and Deepspace (§2) are therefore secondary only.
- Searches for surfel RC in Bevy, Godot, Shadertoy, Traverse Research, kajiya/Stachowiak, Sannikov, Jason McGhee,
  Yaazarai and mytino found nothing. Searches for arXiv/JCGT/HPG/EGSR/I3D/SIGGRAPH surfel RC papers also found
  nothing. Not searched directly: the RC Discord (not indexable) and Bluesky/Mastodon (no hits in web search).

---

## 2. How do cascades map onto surfels? (spacing, angular storage, intervals, tracing, merge, gather, temporal, bounces)

### Takeaway
src-dgi keeps **6 separate surfel sets, one per cascade**. Each set has its own spawn, recycle, hash grid and
radiance texture. Per cascade going up:
- surfel capacity drops ×1/4;
- surfel radius grows ×2 (a 2D surface density, so 4× fewer surfels);
- directions grow ×4 (octahedral tile edge ×2: 4×4 → 128×128);
- the interval moves out ×4.

Rays go through a **software BVH in compute** (no DXR). Merging works per destination surfel: take the 4 nearest
parent-cascade surfels (by position plus normal distance), use inverse-distance weights, and pre-average 2×2 parent
directions per child direction. This is "vanilla" RC interpolation, without the bilinear fix. Pixels gather from the
4 nearest cascade-0 surfels with a cosine-weighted sum over the 16 directions.

By default src-dgi has no temporal accumulation and only one light bounce. Love and Deepspace (secondary) uses
3 clipmap levels of world-space probes, software ray tracing against surfel discs, and 28-frame amortisation.

### Cited Findings: src-dgi (all [V] from the shader and host code in the repo, 2025-03-11 snapshot)
**Pipeline and pass order**
- README: "The entire render pipeline consists of 2 interleaved parts, Surfel maintenance & Radiance gathering". Then:
  "1. Gathering Ray-tracing the probe rays through the scene to gather radiance. 2. Merging Merging Surfel cascades
  from top to bottom in typical RC fashion. 3. Compositing Integrating the flux passing through each on-screen pixel
  using Cascade 0." — [readme](https://github.com/mxcop/src-dgi/blob/main/readme.md)
- `stages/global-illumination.cpp`:
  1. maintenance per cascade (count → prefix sum → insert → spawn);
  2. gather per cascade (one dispatch each);
  3. merge for `i = CASCADE_COUNT-2 … 0` with src = cascade i+1 and dst = cascade i;
  4. composite with cascades[0];
  5. recycle per cascade.

  `CASCADE_COUNT = 6u` (`pipelines/global-illumination/cascade.h`). —
  [global-illumination.cpp](https://github.com/mxcop/src-dgi/blob/main/src/wyre/platform/vulkan/stages/global-illumination.cpp)

**One surfel set per cascade**
- The blog says "6 individual Cascades of Surfels" and "Each Surfel Cascade has `1/4` the Surfel count of the previous
  one, with the first having `262.144` Surfels at most." — [blog](https://m4xc.dev/articles/surfel-maintenance/)
- The code agrees: `get_probe_capacity(i) = c0_probe_capacity / 4^i` —
  [cascade.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/cascade.slang)

**Parameters** (`cascade.cpp`)

| Parameter | Value | Code comment |
|---|---|---|
| `c0_grid_capacity` | `(512u * 512u) - 1u` | |
| `c0_grid_scale` | `70.0f` | |
| `c0_memory_width` | `4u` | "4x4 = 16 intervals" |
| `c0_probe_capacity` | `MAX_SURFEL_COUNT` | |
| `c0_probe_radius` | `0.002f` | |
| `max_solid_angle` | `0.005f` | |
| `SAS_CELL_CAPACITY` | `12u - 1u` | |

— [cascade.cpp](https://github.com/mxcop/src-dgi/blob/main/src/wyre/platform/vulkan/pipelines/global-illumination/cascade.cpp)

**Radius, grid and spawn rate per cascade**
- `get_probe_radius(i) = c0_probe_radius * (SPATIAL_FACTOR/2)^(i+1)`, i.e. ×2 per cascade.
- The radius is "in screen-space" and becomes world size at spawn and recycle:
  `radius = max(min_radius, probe_radius * pixel_depth * renderview.fov)` (spawn) and
  `probe_radius * max(1, distance_to_camera) * fov` (recycle, every frame).
- `get_grid_scale(i) = c0_grid_scale / 2^i`.
- Spawn chance is `SPAWN_CHANCE / 2^i` per winning tile.

— [cascade.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/cascade.slang), [spawn.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/spawn.slang), [recycle.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/recycle.slang)

**Angular storage**
- Code comment: "Radiance data is stored in a texture, e.g. 16 intervals = 4x4 square".
- `get_memory_width(i) = c0_memory_width * 2^i`, so `interval_count = 16 · 4^i`.
- Directions use full-sphere octahedral mapping: `oct_decode(interval_uv * 2.0 - 1.0)`.
- Each cascade has two textures, `surfel_rad` and `surfel_merge`, of size
  `cache_width = memory_width * sqrt(surfel_cap)`, format `R16G16B16A16Sfloat`, with rgb = radiance and
  w = visibility.

— [gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang), [cascade.cpp](https://github.com/mxcop/src-dgi/blob/main/src/wyre/platform/vulkan/pipelines/global-illumination/cascade.cpp)

**Interval lengths**
- `get_interval(i) = base * interval_scale(i)`, with `base = max_solid_angle * c0_count / 4π`.
- `interval_scale(0) = (0, 4)` and `interval_scale(i) = (4^i, 4^{i+1})`.
- The ray starts at `posr.xyz + dir * interval.x` and has length `tmax = interval.y - interval.x`.

— [cascade.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/cascade.slang), [gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang)

**Tracing**
- Rays go through `trace_bvh(ro, rd, tmax, scene_bvh, scene_prims)`, a software BVH: a 64-byte `basic_node` with two
  child AABBs, traced from a compute shader at `[numthreads(16,16,1)]`, one thread per interval.
- There is no hardware ray tracing; the CPU builds the BVH (`scene/bvh.cpp`, `bvh-packer.cpp`).

— [gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang), [bvh.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/shared/bvh.slang)

**What a ray returns** (only light from emitters and sky)
- On a miss: `visibility = 1`, and radiance = sky **only if `cascade_index == 5u`**.
- On a hit: `visibility = 0`, and radiance = the triangle colour only if it is emissive (`any(material > 0)`), else 0.
- No hit-point shading is done and no surfel lookup happens at the hit.
- The cosine is not applied: `cos_theta = 1.0`. The comment says "applying it here also results in artifacts...".

— [gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang)

**Temporal options (off by default)**
- `#define TEMPORAL 0`: when enabled, it would "Only trace 1:16 rays each frame" (a 4×4 interleave).
- `#define JITTER 0`: when enabled, directions are jittered and blended with `lerp(..., 1/8)` (`JITTER_FRAMES 8`).
- With both off, radiance is recomputed from scratch each frame.

— [gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang)

**Merge** (`merge.slang`, per destination interval)
1. Hash-grid lookup in the **parent** cascade at `dst_pos + dst_normal * 0.01`.
2. Keep the 4 candidates with the smallest `dist² + (1 − dot(n_dst, n_src))²`.
3. Skip a candidate if `dist² > r²_src · 25` (5 radii).
4. Weights are `1 / (d + 0.0001)`, normalised.
5. Per parent surfel, take the 2×2 parent texels at `dst_interval_id * 2 + {0,1}²` ("angular branch factor 4x").
   Merge each with `merge_intervals(near, far)` and average with ×0.25.
6. The top cascade reads raw `surfel_rad`; the others read `surfel_merge`.
7. Using a parent sets that surfel's `norw.w = 1.0` (a "used" marker for recycling).
8. A commented-out line tried a hardware bilinear sampler for the 4-texel average.

The merge rule (`cascade.slang`): `radiance = near.rgb + near.w * far.rgb; visibility = near.w * far.w`. —
[merge.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/merge.slang)

**Composite** (`composite.slang`, per pixel, `[numthreads(8,8,1)]`)
1. Rebuild the world position from the G-buffer.
2. Hash lookup in cascade 0; keep the 4 nearest by the same position + normal metric, with an initial cutoff
   `dists = 8.0`.
3. Per surfel, sum over all 16 directions: `merged.rgb * (1/π) * max(0, dot(pixel_normal, dir))`.
4. Multiply by `1/memory_width²` and by 4π, then by albedo. The pass also applies ACES and writes `g_albedo`.
5. A TODO: "I can already apply Lambert's cosine law during the merge! Because I already know the surface normal,
   which is the Surfel normal."

— [composite.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/composite.slang)

**Multi-level hash grid** (blog)
- "9 bits per axis (x, y, z) plus 5 bits for the level", hashed with xxhash32.
- The level comes from a logarithm of the squared distance to the camera.
- Cells point into a surfel ID list built in three passes (count, prefix sum, insert).
- Surfels are inserted into all cells they overlap, and into both levels at level transitions.
- "Hash collisions can return distant Surfels."

— [blog](https://m4xc.dev/articles/surfel-maintenance/)

**Sample scenes** in `assets/models`: `sponza_66k.glb`, `dragon_800k.glb`, `mitsuba_knob.glb`, `tree.glb`, `box.glb`,
`sphere.glb`. The blog's "Surfel Radiance Cascades (by me)" figure is a 1920×1080 render of the dragon lit by two
emissive boxes. — [repo tree](https://github.com/mxcop/src-dgi), [figure](https://m4xc.dev/img/articles/surfel-maintenance/surfel-radiance-cascades.png)

### Cited Findings: Love and Deepspace (secondary, [S], unverified against the talk)
- GDC-Vault summary repo (Chinese, apparently machine-written). It calls the method "Surface-Based Radiance Cascade
  GI" and paraphrases the talk as follows:
  - split scene objects into small base surfaces;
  - use **software ray marching** for occlusion, "with built-in hash grid acceleration";
  - RC adjusts ray density by distance;
  - a "transparent outer ring" closes gaps against light leaks, so indoor and outdoor do not leak;
  - probes follow the camera automatically;
  - super-resolution for low-end devices;
  - "在 iPhone 12 上跑起来只要两毫秒" ("only two milliseconds on iPhone 12");
  - earlier attempts were SH (too blurry) and simplified path tracing (ghosting, hand-placed probes).

  — [rochero/gdcvault_summary 2026_pg.md](https://github.com/rochero/gdcvault_summary/blob/main/markdown/2026_pg.md)
- A third-party design blueprint (Chinese) in the prisma-rust/prisma repo. It is labelled "备选设计蓝图（尚未落地代码）"
  ("alternative design blueprint, not yet implemented") and calls SRC GI a "GIBS@SIGGRAPH2021 移动端变体" (mobile
  variant of GIBS). Its details match the talk outline closely, but the doc does not cite it:
  - **Tracing**: rays intersect surfel discs of uniform radius, `(position, radius, normal)`, found through a 32-bit
    spatial hash per `(loc, level)`. Empty cells are skipped and ray–disc tests replace ray–triangle tests. Max trace
    distance is 64 m.
  - **Probes**: world-space probes in a **3-level clipmap** of `32×32×16` each, LOD 0 spacing about 1 m, doubling per
    level, about 64 m coverage.
  - **Cascades**: per cascade, spatial resolution ×1/8 and angular ×4 ("64 → 256 directions").
  - **Layout**: "direction-first" so that the hardware does trilinear filtering.
  - **Pre-averaging**: upper cascades are pre-averaged over 4 directions, about 1/4 of the memory.
  - **Irradiance storage**: luminance as SH, chroma as a scalar, 16 bits per channel in a `uint3` texture (credited to
    Assassin's Creed Shadows).
  - **Amortisation**: 28 frames per bounce by default, 5 frames in fast mode; a hit-hash cache skips re-marching for
    unchanged geometry.
  - **Resolution**: GI at 70 % with FSR1 or Arm NSS upscaling.
  - **Leaks**: a "transparent outer ring" on surfels against leaks through single-sided thin sheets, plus probe
    classification by indoor volume.

  — [prisma-rust/prisma docs/src-gi-design.md](https://github.com/prisma-rust/prisma/blob/main/docs/src-gi-design.md)

### Inferences
- [I] src-dgi derived numbers (my arithmetic from the constants above; capacity 262,144 from the blog):

  | Cascade | Max surfels | Directions | Texture (px) | Interval [start, end] (scene units) |
  |---|---|---|---|---|
  | c0 | 262,144 | 16 (4×4) | 2048² | [0, 0.0255] |
  | c1 | 65,536 | 64 | 2048² | [0.0255, 0.102] |
  | c2 | 16,384 | 256 | 2048² | [0.102, 0.407] |
  | c3 | 4,096 | 1,024 | 2048² | [0.407, 1.63] |
  | c4 | 1,024 | 4,096 | 2048² | [1.63, 6.52] |
  | c5 | 256 | 16,384 (128×128) | 2048² | [6.52, 26.1] |

  - base = 0.005 · 16 / 4π ≈ 0.006366.
  - Every cascade has 4,194,304 intervals at full capacity, about **25.2 M rays/frame** across 6 cascades.
  - Memory: 2 × 2048² × 8 B = 64 MiB per cascade, **≈ 384 MiB total** for radiance alone.
  - The equal cost per cascade is the RC "constant cost per cascade" property, here on a 2D surface (because
    count ×1/4 matches directions ×4).
  - The scene is very short-range by default: cascade 5 reaches only about 26 units. Sky light enters only at
    cascade 5's misses.
- [I] Merging is **vanilla interpolation, not the bilinear fix**. The child's own near interval is merged with each
  parent's far interval; no ray is re-traced from the child surfel towards each parent. The weights are
  inverse distance over the 4 nearest surfels, not trilinear, so they are not a partition of unity on a lattice. This
  likely explains Split RC's "interpolation artifacts are noticeable".
- [I] The 3D analogue of the bilinear fix for surfels would be: for each child interval and each of the 4 parent
  surfels, trace from the child to `parent_pos + dir · t_start(i+1)` and merge with that parent's interval. No source
  implements this for surfels.
- [I] The light model is a single bounce from emitters and sky only. A surfel that is lit (not emissive) gives no
  indirect light, and sun-lit diffuse hits are not shaded. This is "RC as a final gather of emissive and sky
  radiance". Adding multiple bounces would need either a hit-point lookup into last frame's cascade-0 surfel irradiance
  (as GIBS does) or direct light at the hit.
- [I] Pixel gather is a 4-nearest search in the hash grid with an inverse-distance plus normal metric. It has no
  visibility or depth test, so it can pick surfels across a thin wall when their normals match (see §3).

### Gaps
- `MAX_SURFEL_COUNT` was not found in the files I read; 262,144 comes from the blog.
- The scene unit (metres?) is not stated, so interval lengths in metres are unknown.
- The `gather_tx4.slang` and `merge_tx4.slang` variants are not wired into the host (the host uses
  `SurfelGatherPipeline` and `SurfelMergePipeline`). Their purpose ("tx4") was not examined.
- For Love and Deepspace, no primary data on: per-cascade counts, intervals, how surfels and probes are linked, merge
  weights, or temporal method.

---

## 3. Spawning per cascade, coverage, recycling, thin walls and leaks

### Takeaway
src-dgi runs the full GIBS-style maintenance once per cascade:
- spawn from screen tiles at the least-covered pixel;
- a stack allocator;
- a multi-level hash grid;
- recycle by a "used" marker plus random recycling by overlap.

Upper cascades get larger radii and a halved spawn chance per level. There is **no** leak or thin-wall handling
beyond a normal-similarity term. Love and Deepspace (secondary) adds a "transparent outer ring" and indoor-volume
probe classification against leaks.

### Cited Findings
**Spawn** ([V] blog + code)
- "The screen is split into 16x16 pixel tiles. Each tile picks the pixel with the least Surfel coverage" (blog).
- The code uses 8×8 thread groups over a 1:4 pixel subset (2×2 cycling by frame index), which covers 16×16 pixels per
  group.
- Coverage is `dist² / r² − 1` (`point_coverage`), packed as `min(65535, coverage * 1000) << 16 | local_idx` and
  reduced with `atomic_max`.
- A candidate is rejected if any existing surfel has coverage `< 1.0`.
- No spawn at grazing angles (`dot(-view, n) < 0.01`) or when `depth >= 1000`.
- Optimisation: checking 1/4 of pixels "dropped from about 6 ms to about 1 ms" on the AMD 890M.

— [blog](https://m4xc.dev/articles/surfel-maintenance/), [spawn.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/spawn.slang)

**Allocation** ([V])
- A preallocated stack of surfel IDs; spawn does `atomic_inc` on the stack pointer and clamps at the cascade capacity.
- A recycled surfel gets radius 0 (marking it dead) and its ID is pushed back.

— [blog](https://m4xc.dev/articles/surfel-maintenance/), [recycle.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/recycle.slang)

**Recycle** ([V] code)
1. Every frame, the radius is recomputed from the camera distance, so surfels grow and shrink with distance.
2. `norw.w` starts at 2.0 at spawn, drops by 0.125 per frame, and is reset to 1.0 whenever merge or composite uses the
   surfel. If `norw.w < 0` the surfel is recycled with probability 1.
3. Otherwise `heu += 0.2` for each neighbour overlapping with coverage `< 0.5`, and the surfel is recycled when
   `random < heu`.
4. Frustum-based and deterministic coverage-based recycling exist only as commented-out code.

Blog: the heuristic combines "time since last sampled, nearby Surfel coverage, and live Surfel count". —
[recycle.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/recycle.slang)

**Moving objects** ([V] blog)
- The surfel transform pass (GIBS's attaching of surfels to object transforms) was "skipped".
- So surfels are static in world space: no dynamic objects.

— [blog](https://m4xc.dev/articles/surfel-maintenance/)

**Thin walls** ([V])
- The blog does not discuss thin walls or leaking.
- In code, the only guards are:
  - the normal term `(1 − n·n')²` in the merge and composite metrics;
  - a normal offset of `+0.01` for the merge lookup and `+1e-4` / `+1e-5` for spawn and composite positions;
  - the merge cutoff of 5 parent radii.

— [merge.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/merge.slang), [composite.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/composite.slang)

**Love and Deepspace** ([S])
- Surfels are pre-generated per asset at import.
- A "transparent outer ring" (透明外环) fades the edge of each surfel to block leaks through gaps and through
  single-sided sheets that have no thickness.
- Probes are classified by indoor volume.

— [gdcvault summary](https://github.com/rochero/gdcvault_summary/blob/main/markdown/2026_pg.md), [prisma doc](https://github.com/prisma-rust/prisma/blob/main/docs/src-gi-design.md), [YouTube description](https://www.youtube.com/watch?v=H49TUZY1pL0)

### Inferences
- [I] Because the upper cascades are separate surfel sets with radius ×2 per level, a parent surfel at cascade 4–5 can
  span both sides of a thin wall. Since the merge has no visibility test, light from one side can leak to the other
  whenever the normals are similar (for example a wall with an outward-facing room on both sides). EV's Cornell scenes
  would show this at the box edges.
- [I] Option for EV, not taken from any source: a visibility-aware merge, either a short shadow ray from child to
  parent or a depth/moment test like GIBS's or DDGI's.

### Gaps
- The src-dgi author states no actual coverage or thresholds per cascade, nor any numbers on spawn convergence time.
- No source measures leaks.

---

## 4. Reported costs, timings, memory, artefacts, limitations and comparisons

### Takeaway
The only measurements are src-dgi profiler screenshots:
- a README timeline: frame 16.27 ms, GPU command buffer 10.84 ms, **gathering 5.35 ms**, **merging 2.04 ms**;
  GPU and resolution not stated;
- the blog's maintenance-only timings for 6 cascades:
  - RTX 4070 Mobile: about 0.8 ms in total;
  - AMD 890M: about 2.45 ms.

Love and Deepspace claims about 2 ms on iPhone 12 (secondary). Nobody has published a measured comparison against
GIBS, DDGI, SPWI or Split RC.

### Cited Findings
**src-dgi, README timeline** ([V], read from the image)
- Frame 0 (16.27 ms) (active = 12.15 ms).
- Vulkan Context (11.36 ms).
- vkQueueSubmit / VkCommandBuffer (10.84 ms).
- Labelled ranges: "Surfel Gathering (5.35ms)", "Surfel Merging (2.04ms)", plus Geometry, Surfel Spawn, a short
  Surfel Composite and Recycle range.
- The image has no caption, so GPU, resolution and scene are unknown.

— [pipeline.png](https://github.com/mxcop/src-dgi/blob/main/.github/pipeline.png)

**src-dgi, blog maintenance timings** ([V], read from the images; "these timings are for 6 individual Cascades of
Surfels, so you can expect timings normally to be better")

| Stage | AMD Radeon 890M iGPU | RTX 4070 Mobile |
|---|---|---|
| Spawning | 0.6 ms | 0.18 ms |
| Hash counting | 0.25 ms | 0.10 ms |
| Prefix sum | 0.2 ms | 0.15 ms |
| Hash insertion | 1.0 ms | 0.19 ms |
| Recycling | 0.4 ms | 0.20 ms |

- The 4070 capture's whole command buffer is 6.85 ms.
- Text: on the 890M, insertion is the most expensive pass "because it waits on an atomic"; on the 4070, recycling is
  the most expensive.

— [890M figure](https://m4xc.dev/img/articles/surfel-maintenance/surfel-performance-890m.png), [4070 figure](https://m4xc.dev/img/articles/surfel-maintenance/surfel-performance-4070.png), [blog](https://m4xc.dev/articles/surfel-maintenance/)

**Memory** ([V] format and sizes): two `R16G16B16A16Sfloat` textures of `memory_width · sqrt(capacity)` texels per side,
per cascade; the size calculation is in §2 Inferences. — [cascade.cpp](https://github.com/mxcop/src-dgi/blob/main/src/wyre/platform/vulkan/pipelines/global-illumination/cascade.cpp)

**Artefacts and limits** ([V])
- Split RC: "interpolation artifacts are noticeable" — [arXiv 2607.20384](https://arxiv.org/pdf/2607.20384)
- Code comments about the cosine term: "doing it in the composite pass causes artifacts / However, applying it here
  also results in artifacts" — [gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang)
- The top cascade index is hard-coded: "TODO: Don't hardcode highest cascade!" — [merge.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/merge.slang)
- The wiki names "distribution, coverage gaps, and temporal stability" as the challenges — [radiance-wiki](https://github.com/OrionReed/radiance-wiki/blob/main/content/variants/surfel-rc.md)
- The author calls the code "experimental" (README) — [repo](https://github.com/mxcop/src-dgi)

**Comparisons** ([V], qualitative only)
- Against GIBS, src-dgi says only:
  - "Most of what I learned came from" GIBS (X post);
  - it uses a multi-level hash grid instead of GIBS's trapezoidal grid;
  - it skips GIBS's transform pass.

  — [blog](https://m4xc.dev/articles/surfel-maintenance/)
- Love and Deepspace claims "performance comparable to mainstream PC algorithms" (abstract) and ([S]) about 2 ms on
  iPhone 12 — [gdcvault summary](https://github.com/rochero/gdcvault_summary/blob/main/markdown/2026_pg.md)

### Inferences
- [I] Gathering (5.35 ms) plus merging (2.04 ms) is about 7.4 ms. At about 25 M software-BVH rays per frame (if all
  cascades are full), that gives the order of magnitude: a DXR/RayQuery port on EV's RX 9070 XT should cut gathering
  a lot, because the rays are short and coherent per surfel. The merge cost (4 parents × 4 texels × hash walk per
  interval) would remain.
- [I] Compared with Split RC (EV's planned M9r), surfel RC:
  - avoids the world hash of volume probes;
  - pays for 6 separate maintenance pipelines;
  - has no visibility-correct merge.

  Split RC's authors evidently found the interpolation quality worse.

### Gaps
- GPU, resolution and scene are not stated for the README timeline.
- No quality metric (RMSE against a reference) for either system.
- No measured head-to-head against GIBS, DDGI, SPWI or Split RC in any source.
- The Love and Deepspace 2 ms figure is unverified (secondary, machine-summarised).

---

## 5. Is source code available, and under which licence and API?

### Takeaway
Only src-dgi has code: MIT licence, C++20-style engine "wyre" on **Vulkan** (vulkan-hpp) with **Slang** shaders,
CMake, EnTT. It is archived (read-only) since 2026-08-10. Love and Deepspace is proprietary, with no code.

### Cited Findings
- [V] "© 2025 Max <mxcop>, All rights reserved — MIT" and `license.md`. GitHub reports "MIT License" —
  [repo](https://github.com/mxcop/src-dgi)
- [V] Layout:
  - `src/wyre/platform/vulkan/...` (Vulkan pipelines for spawn, accel, prefix, count, gather, merge, composite,
    recycle, heatmap, ground-truth);
  - `assets/shaders/**/*.slang`;
  - `CMakeLists.txt` and `CMakePresets.json`;
  - `extern/entt`;
  - an example at `examples/basic/main.cpp`.

  A `ground_truth.slang` path-traced reference exists. — [repo tree](https://github.com/mxcop/src-dgi)
- [V] Shaders bind with `[[vk::binding]]` and push constants, i.e. Slang targeting SPIR-V. Porting them to
  HLSL/DXC means remapping the bindings to root signatures and turning `trace_bvh` into a RayQuery. —
  [gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang)
- [V] Love and Deepspace: no code; the talk is on GDC Vault and YouTube only — [YouTube](https://www.youtube.com/watch?v=H49TUZY1pL0)

### Inferences
- [I] src-dgi was written at BUAS, the same school as EV's developer, so it is directly comparable as a student-scope
  reference. The MIT licence allows reading and adapting it with attribution. EV's tutoring rule (the developer writes
  the code) means it should be used as a reference, not copied.
- [I] For an EV milestone, the parts that port cleanly:
  - the per-cascade parameter table;
  - the octahedral tile layout;
  - `merge_intervals`;
  - the stack + hash-grid maintenance, which EV would share with a GIBS M9c milestone.

  The parts to redo: the software BVH (replace with RayQuery against EV's TLAS), and the merge, which should get a
  visibility-aware variant.

### Gaps
- No build verification was done (not required). The fork's "fix build errors" commit suggests the original does not
  build cleanly as-is.
