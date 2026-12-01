# Surfel radiance cascades: build them as an experiment

Surfel radiance cascades (surfel RC) attach Sannikov's radiance cascades to surfels instead of to screen pixels or a
world grid. As of 2026-12-01 the idea has **one public implementation and no paper**. That implementation is
**SRC-DGI by Max Coppen ("mxcop")**, an 8-week solo BUAS student project in Vulkan + Slang. It is MIT-licensed,
published 2025-03-11 and archived 2026-08-10. A second system, **Love and Deepspace** (Infold Games, GDC 2026), combines
surfels with "3D Radiance Cascade" on mobile, but only a talk outline and secondary summaries are public. SRC-DGI keeps
**six separate surfel sets, one per cascade**. Each cascade going up has ¼ the surfels, twice the radius, 4× the
directions and an interval 4× farther out. Rays are traced through a software BVH, light comes only from emitters and the
sky (one bounce), and the merge uses inverse-distance weights over the 4 nearest parent surfels with no visibility test.
Split RC, the 2026 paper by the RC inventor's group, cites it and says its "interpolation artifacts are noticeable". The
cost is high by construction: at full capacity SRC-DGI traces **about 25 M short rays per frame** and keeps **about
384 MiB** of fp16 radiance. That is roughly 100× GIBS's ray budget and 10× Split RC's. Surfel GI itself (GIBS) is
mature and shipped. So for EV, surfel RC is research, not a technique to copy. The right shape is an **optional 2–4 week
milestone, "M9c-rc", after M9c (GIBS-lite) and M9r (Split RC), before the M9x bake-off**. It reuses M9c's surfel
maintenance and M8d/M9r's interval and merge code. It adds what SRC-DGI lacks (RayQuery, multi-bounce, temporal
amortisation, a visibility-aware merge) and tests one question nobody has measured: do **persistent** surfel probes plus RC
beat a **per-frame** sparse hash plus RC (Split RC) at equal time?

Labels used below: **[V]** verified in the cited primary source (code, paper, thesis, blog). **[I]** inference or
arithmetic by this report. **[S]** secondary or unverified (a summary, a third-party write-up, or a search snippet). The
RC basics (penumbra condition, merge rule, bilinear fix, pre-averaging) are in `followup_radiance_cascades.md` §1–§2.
The GIBS details (spawning, MSME, radial depth, trapezoidal grid, 2024 timings, W298/SurfelGI) are in
`followup_gi_world_caches.md` §1. This report does not repeat them.

## Two systems exist, and only the student one has code

**SRC-DGI is the reference meant by "Surfel RC [Coppen 2025]".** The repo title is "Surfel Radiance Cascades Diffuse
Global Illumination (SRC-DGI)". The README calls it "an experimental implementation of diffuse global illumination.
Making use out of Radiance Cascades (RC) consisting of Surfel Probes" and ends with "I wrote this implementation while
studying at BUAS" ([V], [github.com/mxcop/src-dgi](https://github.com/mxcop/src-dgi)). The author's project page lists
it as solo, 8 weeks, Vulkan ([V], [project page](https://github.com/mxcop/mxcop/blob/main/content/projects/src-dgi.md)).
The commit history shows "init" on 2025-03-11 and the last fixes on 2026-08-10, when the owner archived it ([V], GitHub
API). Split RC's reference list cites exactly this repo as "Max Coppen. 2025. Surfel Radiance Cascades", so there is no
peer-reviewed version ([V], [arXiv 2607.20384](https://arxiv.org/pdf/2607.20384)). The only write-up is the blog post
"Surfel Maintenance for Global Illumination" (2025-01-22). It covers spawning, the hash grid and recycling, not the RC
part, and the author credits EA SEED's SIGGRAPH 2021 GIBS talk for "most of what I learned" ([V],
[m4xc.dev](https://m4xc.dev/articles/surfel-maintenance/),
[X post 2025-01-25](https://x.com/mxacop/status/1883179213823623484)). A promised RC article at
`m4xc.dev/articles/surfel-radiance-cascades/` returns 404 ([V], checked 2026-12-01). The community radiance-cascades wiki
lists SRC-DGI as the only "Surfel Radiance Cascades (3D)" variant and calls it "research-stage work" with "challenges
around distribution, coverage gaps, and temporal stability" ([V],
[radiance-wiki](https://github.com/OrionReed/radiance-wiki/blob/main/content/variants/surfel-rc.md)).

**Love and Deepspace is the production system, but its mechanism is known only second-hand.** Tianlong Ruan (Infold
Games) presented "The Evolution of Real-Time Global Illumination in Love and Deepspace" at GDC 2026, hosted by Arm. The
abstract says: "We developed a real-time GI algorithm based on Surfel and 3D Radiance Cascade, which runs smoothly on
mobile, supports dynamic transformations of objects and light sources", with surfels precalculated "during the model
asset importing phase" ([V] abstract quoted in
[gdcvault_summary](https://github.com/rochero/gdcvault_summary/blob/main/markdown/2026_pg.md); gdconf.com returned 403).
The YouTube upload (2026-06-30, 45 min) lists "software ray tracing… on surfels", "surfel BVH structures and a hit-hash
cache", and earlier failed attempts with spherical-harmonic warping and simplified ReSTIR ([V],
[YouTube H49TUZY1pL0](https://www.youtube.com/watch?v=H49TUZY1pL0)). Split RC describes it as using RC "to increase the
efficiency of standard irradiance probes" ([V], [arXiv 2607.20384](https://arxiv.org/pdf/2607.20384)). Read together,
this points to a different design from SRC-DGI. In Love and Deepspace the surfels are the **scene proxy that rays hit**
(ray–disc tests replace ray–triangle tests), and the RC probes are a **camera-following world grid** [I]. A third-party
design blueprint, explicitly labelled "not yet implemented", fills in plausible details: a 3-level clipmap of 32×32×16
probes from about 1 m spacing, spatial ×1/8 and angular ×4 per cascade, a "transparent outer ring" on each surfel
against leaks, 28-frame amortisation per bounce, and GI at 70 % resolution with upscaling ([S],
[prisma src-gi-design.md](https://github.com/prisma-rust/prisma/blob/main/docs/src-gi-design.md)). The machine-written
summary claims "only two milliseconds on iPhone 12" ([S],
[gdcvault_summary](https://github.com/rochero/gdcvault_summary/blob/main/markdown/2026_pg.md)). Slides, transcript
and video were not readable, so none of this is verified.

Two look-alikes are not surfel RC. Jure Triglav's WebGPU surfel GI (2026-01-29) uses "cascades" for a camera-centred
spatial index and says its pipeline is "almost identical to" GIBS ([V],
[juretriglav.si](https://juretriglav.si/surfel-based-global-illumination-on-the-web/)). The Unity URP RC project is
screen-space, and its maintainer replied that "Surfels are quite a different topic" ([V],
[issue #12](https://github.com/alexmalyutindev/unity-urp-radiance-cascades/issues/12)). Searches of arXiv, JCGT, HPG,
EGSR, I3D, SIGGRAPH, Bevy, Godot, Shadertoy and Traverse Research found nothing more. For EV this means **SRC-DGI is the
only surfel-as-probe reference**, and it comes from the developer's own school.

## Six surfel sets, one per cascade: how SRC-DGI works

### Cascade layout and the surface version of the penumbra condition

SRC-DGI runs two interleaved parts each frame: surfel maintenance and radiance gathering. The host code orders them as
maintenance per cascade (count → prefix sum → insert → spawn), gather per cascade, merge from cascade 4 down to 0,
composite from cascade 0, then recycle per cascade ([V],
[global-illumination.cpp](https://github.com/mxcop/src-dgi/blob/main/src/wyre/platform/vulkan/stages/global-illumination.cpp)).
`CASCADE_COUNT = 6`, `SPATIAL_FACTOR = 4` and `ANGULAR_FACTOR = 4` ([V],
[cascade.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/cascade.slang)). The blog states the
budget: "Each Surfel Cascade has 1/4 the Surfel count of the previous one, with the first having 262.144 Surfels at
most" ([V], [m4xc.dev](https://m4xc.dev/articles/surfel-maintenance/)). The per-cascade rules in code are capacity
`c0 / 4^i`, radius `0.002 · 2^(i+1)` (screen-relative, turned into world size by depth and FOV), grid scale `70 / 2^i`,
spawn chance halved per level, and directions `16 · 4^i` stored as a square octahedral tile of edge `4 · 2^i` ([V],
[cascade.cpp](https://github.com/mxcop/src-dgi/blob/main/src/wyre/platform/vulkan/pipelines/global-illumination/cascade.cpp),
[cascade.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/cascade.slang)). Intervals are
`[4^i, 4^{i+1}] · base` (cascade 0 starts at 0), with `base = max_solid_angle · c0_count / 4π` and
`max_solid_angle = 0.005` ([V], same files).

| Cascade | Max surfels | Directions | Atlas (px) | Interval (scene units) [I] |
|---|---|---|---|---|
| c0 | 262,144 | 16 (4×4) | 2048² | 0 – 0.0255 |
| c1 | 65,536 | 64 | 2048² | 0.0255 – 0.102 |
| c2 | 16,384 | 256 | 2048² | 0.102 – 0.407 |
| c3 | 4,096 | 1,024 | 2048² | 0.407 – 1.63 |
| c4 | 1,024 | 4,096 | 2048² | 1.63 – 6.52 |
| c5 | 256 | 16,384 | 2048² | 6.52 – 26.1 |

*Derived from the constants above; base ≈ 0.00637. The scene unit is not stated.*

The 4× spatial factor is the surface form of RC's scaling [I]. A surfel set samples a 2D manifold. Doubling the spacing
cuts the count by 4, not 8 as in a volume grid. With directions ×4 per cascade, rays and memory per cascade stay
constant. That is Sannikov's "surface radiance field" case, where memory per cascade is `M_i = M_0` and the total is
`N · M_0` ([V], [RadianceCascades.tex](https://github.com/Raikiri/RadianceCascadesPaper/blob/main/RadianceCascades.tex);
summarised in `followup_radiance_cascades.md` §1). The interval growth of 4 matches Split RC's recommendation, which
balances angular and spatial error per cascade ([V], [arXiv 2607.20384](https://arxiv.org/pdf/2607.20384)). Three RC
conveniences break on surfels [I]. First, interval doubling by self-merging only works on rectilinear grids; Sannikov
says it is "not possible for 3d screenspace cascades where every probe has its own depth value"
([V], [RadianceCascades.tex](https://github.com/Raikiri/RadianceCascadesPaper/blob/main/RadianceCascades.tex)), so
every interval is a real ray. Second, there are no lattice neighbours, so bilinear or trilinear parent weights do not
exist and parents must be searched. Third, a coarse probe is no longer a point in free space; a parent surfel can sit
in a corner or near both sides of a thin wall. One more mismatch appears in SRC-DGI's own numbers [I]: surfel radius
grows with camera distance, but intervals are fixed in world units. Far surfels are therefore spaced wider than their
interval start, which breaks the penumbra condition (spacing ≲ interval start) exactly where surfels are biggest.

### Spawning, lookup and recycling run six times

Each cascade runs the full GIBS-style maintenance loop on its own pool. Spawning splits the screen into 16×16 tiles and
picks "the pixel with the least Surfel coverage" ([V], [blog](https://m4xc.dev/articles/surfel-maintenance/)). The code
tests only 1 pixel in 4 (a 2×2 offset cycling with the frame index), packs `min(65535, coverage·1000) << 16 | lane`, and
takes a groupshared `atomic_max`; coverage is `dist²/r² − 1`. It rejects grazing views (`dot(−view, n) < 0.01`) and
depth ≥ 1000, and pops a free-ID stack with `atomic_inc` ([V],
[spawn.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/spawn.slang)). The quarter-pixel test cut
spawn cost on an AMD Radeon 890M "from about 6 ms to about 1 ms" ([V], [blog](https://m4xc.dev/articles/surfel-maintenance/)).
Reading the non-scalar path, the per-thread coverage starts at `1e30` and is updated with `max`, so the packed score
saturates; the winner is then the highest lane index among uncovered pixels, not the least covered one [I]. That is
harmless, but a port should not copy the comment's claim.

Lookup uses a multi-level spatial hash: "9 bits per axis (x, y, z) plus 5 bits for the level", hashed with xxhash32,
with the level from log2 of camera distance ([V], [blog](https://m4xc.dev/articles/surfel-maintenance/),
[hash.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/shared/hash.slang)). A surfel goes into every
cell it overlaps, at both levels when it straddles a level change. The cell lists are rebuilt every frame in three
passes (count, prefix sum, insert). The hash stores no key, so "hash collisions can return distant Surfels" ([V],
[blog](https://m4xc.dev/articles/surfel-maintenance/)). Recycling runs at the end of the frame. It recomputes each
radius from the camera distance, decrements a "used" marker by 0.125 per frame (merge and composite reset it to 1), and
recycles with certainty when the marker goes negative. Otherwise it adds 0.2 to a probability for each neighbour
overlapping with coverage < 0.5 and recycles at random ([V],
[recycle.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/recycle.slang)). The GIBS transform
pass that lets surfels follow moving objects "was skipped", so the cache is static-world only ([V],
[blog](https://m4xc.dev/articles/surfel-maintenance/)).

### Tracing, merging, angular storage and the pixel gather

**Tracing is a software BVH in compute, one thread per interval** (`[numthreads(16,16,1)]`, a 64-byte two-child node
built on the CPU). There is no hardware ray tracing ([V],
[gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang),
[bvh.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/shared/bvh.slang)). A ray starts at
`pos + dir · t_start` with length `t_end − t_start`. A miss returns visibility 1 and the sky, but only in cascade 5. A
hit returns visibility 0 and the triangle colour only if it is emissive. No hit is shaded and no cache is read at the
hit, so the result is **one bounce from emitters and sky** [V/I]. The cosine term is set to 1, with the comment "doing
it in the composite pass causes artifacts / However, applying it here also results in artifacts" ([V],
[gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang)). Temporal options exist
but are compiled off: `TEMPORAL` would trace 1 of 16 rays per frame and `JITTER` would blend jittered directions with
weight 1/8 ([V], same file). By default every interval is re-traced every frame.

**Angular storage is a full-sphere octahedral tile per surfel per cascade.** Each cascade owns two
`R16G16B16A16Sfloat` textures, `surfel_rad` and `surfel_merge`, with rgb = radiance and w = visibility (transmittance).
Directions come from `oct_decode` over the whole sphere ([V],
[cascade.cpp](https://github.com/mxcop/src-dgi/blob/main/src/wyre/platform/vulkan/pipelines/global-illumination/cascade.cpp),
[gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang)). Half the c0 directions
point into the surface the surfel lies on, so about half the c0 rays are wasted [I]. The merge must stay per direction
because `L_near + β_near · L_far` needs a transmittance per bin; projection bases such as SH cannot carry β [I]. Only
the final cascade-0 result is low-frequency enough to compress into SH L1 or the hemispherical H-basis, where "6
coefficients are sufficient to accurately represent an irradiance signal on the hemisphere" ([V],
[Habel & Wimmer 2010](https://www.cg.tuwien.ac.at/research/publications/2010/Habel-2010-EIN/Habel-2010-EIN-paper.pdf)).

**The merge is vanilla RC interpolation on irregular parents.** For each destination interval, `merge.slang` looks up
the parent cascade's hash at `pos + n · 0.01`. It keeps the 4 candidates with the smallest
`dist² + (1 − n·n')²`, drops any beyond 5 parent radii, and weights the rest by `1 / (d + 0.0001)`, normalised. For each
parent it averages the 2×2 parent texels that cover the child direction (pre-averaging for angular factor 4), applies
`radiance = near.rgb + near.w · far.rgb; visibility = near.w · far.w`, and marks the parent "used" ([V],
[merge.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/merge.slang),
[cascade.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/cascade.slang)). No ray goes from
child to parent, so there is **no bilinear fix and no visibility test** [I]. Inverse-distance weights over 4 irregular
neighbours are not a partition of unity on a lattice, which is the likely source of Split RC's "noticeable"
interpolation artefacts [I]. The 3D analogue of the bilinear fix would trace from each child to
`parent_pos + dir · t_start(i+1)` for each of the K parents. That costs K× rays but is also an exact visibility test, so
it removes parent-behind-wall leaks as a side effect [I]. The cheaper option is a GIBS/DDGI Chebyshev test against the
parent's radial depth moments (`followup_gi_world_caches.md` §1, §3) [I].

**The pixel gather reads the 4 nearest cascade-0 surfels.** `composite.slang` rebuilds the world position, searches the
cascade-0 hash with the same position-plus-normal metric, sums `merged.rgb · (1/π) · max(0, n_pixel · dir)` over all 16
directions, scales by 4π/16 and multiplies by albedo ([V],
[composite.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/composite.slang)). A TODO notes the
cosine could move into the merge, since the surfel normal is known there ([V], same file). The gather has no depth or
visibility check, so it can pick surfels across a thin wall when their normals match [I].

### What the older hierarchical surfel methods already solved

Point-based GI solved hierarchy building long before RC, but on the **sender** side. Bunnell (GPU Gems 2, 2005) merges
mesh-neighbour discs into parents with averaged position and normal and summed area, and uses a parent when "the
receiver element is far enough away from the emitter—say, four times the radius" ([V],
[GPU Gems 2 ch. 14](https://developer.nvidia.com/gpugems/gpugems2/part-ii-shading-lighting-and-shadows/chapter-14-dynamic-ambient-occlusion-and)).
Micro-rendering (2009) stores a bounding sphere and "cone of normals" per node and refits deforming geometry bottom-up
in "O(n) operations" ([V], [Ritschel et al.](https://www.jankautz.com/publications/microrenderingSIGAsia09.pdf)).
Lehtinen et al. (2008) build independent Poisson-disk levels where "for each remaining level we halve R", with a kernel
that squashes distance along the normal and is "zero for points backfacing" ([V],
[Lehtinen et al.](https://research.nvidia.com/sites/default/files/pubs/2008-08_A-Meshless-Hierarchical/lehtinen2008siggraph_paper.pdf)).
These far-field rules are the penumbra condition in sender form [I]. Bunnell's d > 4r is a parent that subtends less
than about 0.5 rad. RC turns the hierarchy around to the **receiver** side, so a far interval is shared by every
receiver under one parent and no per-receiver tree walk is needed [I]. Two practical options follow for EV [I]. Option A
is SRC-DGI's (and Lehtinen's): independent sets per level, simple to spawn and recycle, but parents must be searched.
Option B is nested clustering: cascade i+1 entries are hash cells of size `2^{i+1}·h0` that aggregate cascade-0 surfels
(area-weighted mean position and normal, plus a normal cone). Parents then come for free and the build is O(n) per
frame. Lehtinen's normal-aware kernel is the best ready-made parent weight for either.

## Twenty-five million rays and 384 MiB: what surfel RC costs and where it breaks

**The only measurements are profiler screenshots.** The SRC-DGI README timeline shows a 16.27 ms frame with a 10.84 ms
GPU command buffer, of which "Surfel Gathering (5.35ms)" and "Surfel Merging (2.04ms)". GPU, resolution and scene are
not stated ([V], [pipeline.png](https://github.com/mxcop/src-dgi/blob/main/.github/pipeline.png)). The blog gives
maintenance timings for all six cascades together ([V], read from
[890M figure](https://m4xc.dev/img/articles/surfel-maintenance/surfel-performance-890m.png) and
[4070 figure](https://m4xc.dev/img/articles/surfel-maintenance/surfel-performance-4070.png)):

| Maintenance stage (6 cascades) | AMD Radeon 890M iGPU | RTX 4070 Mobile |
|---|---|---|
| Spawning | 0.6 ms | 0.18 ms |
| Hash counting | 0.25 ms | 0.10 ms |
| Prefix sum | 0.2 ms | 0.15 ms |
| Hash insertion | 1.0 ms | 0.19 ms |
| Recycling | 0.4 ms | 0.20 ms |
| **Sum** [I] | **≈ 2.45 ms** | **≈ 0.82 ms** |

On the 890M, insertion dominates "because it waits on an atomic"; on the 4070, recycling does ([V],
[blog](https://m4xc.dev/articles/surfel-maintenance/)). Maintenance of six sets is therefore cheap on a discrete GPU.
The gather and merge are the real cost.

**The ray and memory load follows from the constant-cost property** [I]. Each cascade at full capacity has 4,194,304
intervals, so six cascades trace about **25.2 M rays per frame**. Two fp16 atlases of 2048² per cascade are 64 MiB, or
**about 384 MiB** for radiance alone. Per-surfel geometry adds 32 B per surfel (two `float4` buffers) ([V] layout,
[spawn.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/spawn.slang)). For comparison, GIBS
2024 traces at most 200k rays per frame, DDGI with 8k probes × 64 rays about 0.52 M, and Split RC one ray per pixel,
about 2.1 M at 1080p (`followup_gi_world_caches.md` §1, §3; `followup_radiance_cascades.md` §4) [I]. The levers are
known. Amortising 1/16 of intervals per frame (SRC-DGI's own `TEMPORAL` mode) brings 25 M down to about 1.6 M. Skipping
directions below the surfel's tangent plane halves that again. Lowering c0 to 131k surfels and 5 cascades gives about
**330k rays per frame and 160 MiB** [I]. Pre-averaged storage for cascades 1 and up cuts bin memory further, by about
75 % per cascade ([V] via `followup_radiance_cascades.md` §2). Rays get longer in the upper cascades, so equal ray
counts do not mean equal ms; the top cascades are the expensive ones per ray [I]. With the bilinear fix at K = 4 parents
the full-capacity case rises to about 88 M rays, which is impractical except for the c0→c1 step [I].

**The artefact list is short but serious.** Split RC's authors write that "interpolation artifacts are noticeable
(although the painterly look may be a feature for some aesthetics)" ([V],
[arXiv 2607.20384](https://arxiv.org/pdf/2607.20384)). The author left the cosine-term artefacts unresolved (cosine set
to 1) and hard-coded the top cascade index ("TODO: Don't hardcode highest cascade!") ([V],
[merge.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/merge.slang)). The only leak guards are
the normal term in the metrics, small normal offsets and the 5-radius cutoff ([V], same file). Upper-cascade surfels
double their radius per level, so a cascade-4 or cascade-5 parent can sit near both sides of a thin wall and pass its
far light to the dark side [I]. EV's Cornell box edges and the leak box (5/10/20 cm walls) would expose this. Holes after
camera cuts and re-convergence after turning around are inherited from all surfel caches, and the scene must be static
[V/I]. No source publishes a quality metric (relMSE, FLIP) for surfel RC, and no source measured it against GIBS, DDGI,
SPWI or Split RC.

## Surfel GI fundamentals EV needs whichever surfel milestone it builds

Surfel RC is surfel GI maintenance plus RC on top. The maintenance half is mature, and three open implementations
beyond W298/SurfelGI show the design space. GIBS itself is in `followup_gi_world_caches.md` §1.

**Wicked Engine is the closest production-style reference for EV.** It is a C++ DX12 + Vulkan engine with surfel GI
since 2021-09-05 and a large rework in PR #1671 (2026-07-04) ([V],
[commits](https://github.com/turanszkij/WickedEngine/commits/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h),
[PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)). Its constants header documents every choice:
capacity 100,000 with a live target of 80,000, an 8-level cascaded grid of 128×64×128 cells per level, a 512-surfel cell
limit, a spawn budget of 8,192 per frame, 8–64 rays per surfel, and 4×4 depth moments per surfel ([V],
[ShaderInterop_SurfelGI.h](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)).
It ships both a compute ray tracer and an "rtapi" one, Morton-sorts surfel rays "for BVH-coherent tracing", lowers ray
counts per cascade level, and re-traces distant surfels "on a cadence that grows with distance" ([V],
[PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)). **SurfelPlus** (UPenn, SIGGRAPH 2025 poster) stores
a "6x6 texel quad" of directional radiance per surfel and gained 15 % fps from a non-uniform grid, but "does not yet
support indirect illumination for dynamically moving objects" ([V], [project page](http://wangruipeng.com/SurfelPlus),
[ACM DL](https://dl.acm.org/doi/10.1145/3721250.3742969)). Two MSc theses add measured failure modes. Ekberg (Chalmers
2022, DX12) re-implemented GIBS on a GTX 1660 Super at 1080p. Dellson (Lund 2023, DX12 + DXR, RTX 2070 SUPER) placed
surfels from DDGI-style probes and cut probe-update time by 85–86 % with surfel caching ([V],
[Chalmers](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download),
[Lund](https://lup.lub.lu.se/student-papers/record/9131265/file/9131266.pdf)). kajiya tried PICA PICA surfels only in a
2021 branch and called them "quite splotchy"; its shipped design is the irradiance cache ([V],
[gist](https://gist.github.com/h3r2tic/ba39300c2b2ca4d9ca5f6ff22350a037)).

**Spawning and coverage follow one recipe everywhere.** One candidate per screen tile, the least-covered pixel, chosen
by a groupshared atomic on a packed `(coverage << k) | lane` key, then a coverage threshold and a random gate. Ekberg
found that "a coverage threshold of one resulted in adequately spaced out surfels"; above one spawned duplicates, below
one left gaps. The thesis also notes surfels arrive one frame late by design ([V],
[Chalmers](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)). Wicked adds a
Poisson-style spacing gate, a per-frame budget, a radius from a 32-pixel screen footprint grown "SUPER-linearly with
distance", level hysteresis with per-surfel dither, and refusal of transparent, fully metallic, strongly emissive and NaN-normal
surfaces ([V],
[header](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h),
[PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)). GIBS 2024 and the Wicked NaN fix both point to the
geometric (vertex) normal as the spawn normal (`followup_gi_world_caches.md` §1).

**Lookup is a counting-sort grid rebuilt every frame.** Clear counts, atomically increment every overlapped cell,
prefix-sum, then scatter IDs. Ekberg describes a hierarchical `WaveActivePrefixSum` for the scan ([V],
[Chalmers](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)). Wicked warns that a cell
limit set "too low starves cells via neighbour-bleed", leaving "grid-aligned empty squares", and that hashing "supports
infinite world trivially, but slower due to hash collisions" ([V],
[header](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)).
The per-pixel gather is the known bottleneck. After a fly-through Ekberg saw cells with "70 or more" surfels and a
**12.2 ms apply pass** (15.55 ms total), and GIBS's "first N" cap "resulted in a lot of flickering as the acceleration
structure sort is inherently unstable" ([V],
[Chalmers](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)). The flicker comes from
atomic scatter order; sorting IDs per cell or picking the N highest weights fixes it [I]. Two EV-specific cautions
follow [I]. RDNA 4 compute runs wave32 or wave64, so a scan hard-coded for 32 lanes is a bug risk; query
`WaveGetLaneCount()` or use a reduce-then-scan. And a key check per hash cell (as in SHaRC) lets a lookup skip
colliding cells that SRC-DGI must test one surfel at a time.

**Lifetime is a free-ID stack plus stochastic recycling.** Everyone pre-allocates a pool with a GPU stack of free IDs
and recycles at random, driven by over-coverage, time unseen, distance and pool pressure. Ekberg explains the
randomness: with a deterministic metric "all the surfels in that area would be recycled" ([V],
[Chalmers](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)). Wicked's rules are
the most refined: a surfel must go unseen for 32 frames before it is eligible, far surfels are 3× likelier to go,
off-screen surfels are kept while the pool is below 75 % of the live target, and "a surfel seen this frame is never
recycled" ([V],
[header](https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/shaders/ShaderInterop_SurfelGI.h)).
SurfelPlus confirms the cost of not keeping them: unseen areas must re-converge when the camera returns ([V],
[project page](http://wangruipeng.com/SurfelPlus)). Keep pops (spawn) and pushes (recycle) in separate dispatches with
a UAV barrier, because SRC-DGI's `atomic_dec` followed by a separate store can race with a pop in the same pass [I].

**Moving geometry has three anchoring schemes.** GIBS and Ekberg store an object ID with object-space position and
normal and re-transform every frame; lighting lags briefly when an object moves into new light, but "the light converges
very fast thanks to the mean estimator" ([V],
[Chalmers](https://odr.chalmers.se/bitstreams/4195a05f-6ddd-4694-a7ba-58b06c9ecab5/download)). Wicked anchors surfels
to a `primitiveID` plus barycentrics, which handles skinning for free, but "an LOD swap discards all surfels on that
mesh" ([V], [PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)). SRC-DGI and SurfelPlus do not anchor at
all. For EV, the primitive-plus-barycentric scheme fits RayQuery, which returns `CommittedPrimitiveIndex()` and
`CommittedTriangleBarycentrics()`, and it gives an exact surface point for the ray origin instead of a
depth-reconstructed one [I].

**Irradiance storage ranges from RGB to directional tiles.** GIBS, W298 and Ekberg store RGB irradiance with MSME.
Wicked moved to L1 SH with MSME and SH-guided bounce sampling, and clamps SH "to `max(0, ...)`" so negative ringing never
"feeds back into the cache"; it also clamps ray radiance so a sun hit cannot become `Inf` and turn the estimator into
NaN ([V], [PR #1671](https://github.com/turanszkij/WickedEngine/pull/1671)). SurfelPlus stores 6×6 directional radiance
and SRC-DGI stores RC interval bins ([V], sources above). For a surfel RC the split is clear [I]. Keep RGBA16F interval
bins (radiance + transmittance) per cascade for the merge, then project the merged cascade-0 hemisphere to SH L1 (24 B
per surfel at fp16) or H4/H6 for shading. Any cache that reads itself at ray hits needs NaN/Inf guards before the
temporal update, or one bad sample spreads through the feedback loop. Spectral data must be converted to linear RGB/XYZ
at the cache boundary, as `followup_gi_world_caches.md` §7 already sets; the RC merge is linear, so it is safe there.

## Persistence is the only property surfel RC adds over Split RC

Surfel RC sits between two families EV already plans to build. It shares the surfel strengths of GIBS (no probes inside
walls, a projected size that follows the screen, a world-fixed cache that needs no reprojection) and the directional
detail of RC (penumbrae and AO at probe spacing). It also inherits the weaknesses of both: holes after cuts, a static
scene unless anchored, and RC's interpolation problems made worse by irregular parents.

| | Surfel RC (SRC-DGI) | GIBS / M9c | DDGI / M9b | SPWI RC / M8d | Split RC / M9r |
|---|---|---|---|---|---|
| Probes | Surfels on surfaces, 6 sets | Surfels on surfaces | World grid | Screen pixels | Sparse world hash, rebuilt per frame |
| Persistent across frames | Yes | Yes | Yes | No | No (optional temporal blend) |
| Rays per frame (published config) | ≈ 25 M short [I] | ≤ 200k [V] | ≈ 0.52 M (8k × 64) [I] | ≈ 12 M short at 4 px [I] | ≈ 2.1 M (1 per pixel) [I] |
| Published cost | gather 5.35 + merge 2.04 ms, GPU unknown [V] | 2.5 ms, Xbox Series X, 1440p [V] | 2.6 ms, RTX 2080 Ti [V] | 2.36 ms, RTX 3080, 1080p, 4 px / 16 rays [V] | 8.6–11.5 ms, RTX 3080 Laptop, unoptimised [V] |
| Penumbra / contact AO | Medium–high [I] | Low–medium (no direction) [I] | Low: "fails to resolve the penumbra" [V] | High [I] | High: "soft penumbrae particularly well" [V] |
| Leaks | Medium, no visibility term [I] | Low with radial depth [V] | Medium at thin walls [V] | Medium [I] | Medium: "light leaking… from interpolation" [V] |
| Flicker under camera motion | Low [I] | Low [I] | Low [I] | High [V] | Low–medium [I] |
| Moving objects | No [V] | Yes (transform IDs) [V] | Yes (re-trace) [I] | Yes (no cache) [I] | "future work" [V] |
| Code | MIT, Vulkan/Slang, archived [V] | W298 MIT, Wicked [V] | RTXGI SDK [V] | ClaikoCode MIT, DXR [V] | Paper + chandra (read only) [V] |

*Sources: GIBS 2024 ([Apers](https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf)),
DDGI ([JCGT 2019](http://jcgt.org/published/0008/02/01/)), SPWI ([BTH thesis](https://www.diva-portal.org/smash/get/diva2:2007296/FULLTEXT01.pdf)),
Split RC and the DDGI penumbra quote ([arXiv 2607.20384](https://arxiv.org/pdf/2607.20384)), SPWI flicker
([Gavras 2025](https://odr.chalmers.se/bitstreams/256da4eb-990c-4e51-aae1-c7878609e314/download)). Full tables in
`followup_gi_world_caches.md` §1, §3 and `followup_radiance_cascades.md` §4, §8. None of these numbers was measured on
an RX 9070 XT or an RTX 3070-class laptop GPU.*

Against **GIBS**, surfel RC trades a ray budget about 100× larger for directional detail. GIBS stores irradiance only, so
it cannot resolve a penumbra smaller than a surfel; cascades can [I]. Against **DDGI**, both persist, but surfel probes
never sit in walls and need no relocation [I]. Against **SPWI**, the gain is stability. Both trace world-space rays, so
both see off-screen emitters, but SPWI probes are re-made every frame from the depth buffer and flicker during camera
motion, while surfel probes stay fixed in the world [I]. Against **Split RC**, the comparison is the sharpest. Split RC
already is "RC probes near surfaces, sparse, LOD by distance", with a 4× interval growth, pre-averaging, one ray per
pixel split across cascades, and a secondary cache for multiple bounces ([V],
[arXiv 2607.20384](https://arxiv.org/pdf/2607.20384); details in `followup_radiance_cascades.md` §4). It lacks only
persistence. Its authors, including Sannikov, saw surfel RC and chose a per-frame world hash instead. The open question
is therefore narrow and measurable: does persistence buy enough stability or lower cost to beat a per-frame hash at
equal milliseconds? Nobody has measured it [I].

Two hybrids are worth noting for EV's later work. GIBS 2024 shipped surfels with DDGI-like probes as a fallback when
coverage is low ([V], [Apers 2024](https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf)).
And a second reading of "RC on surfels" exists that no source has tried [I]: keep GIBS-style irradiance surfels, but
**split their rays** into cascade intervals the Split RC way, with persistent surfels as the probe set instead of a
per-frame hash. That keeps the ray budget near GIBS's and adds RC merging. It is the most original experiment in this
space and the natural v1 of the milestone below.

## Recommended milestone: M9c-rc, an optional surfel RC experiment after M9c

**Name and place.** *M9c-rc (optional) Surfel radiance cascades experiment.* In `plan.md` "### Milestones of the track"
it goes **after M9c**, in the optional group with M9r-b, M9d and M9e, and **before M9x**, so it enters the bake-off as
one more row. The proposed order becomes `… M9 · M9b · M9r · M9c · (optional M9c-rc, M9r-b, M9d, M9e) · M9x …` [I].
It must not replace M9c: that would build the hard part (maintenance) without the shipped baseline to compare against
[I]. Like every GI-track milestone, it has no tutor entry in `knowledge.md` §10 yet; one should be written when it comes
up.

**Why this place, relative to each neighbour** [I]. **M8d** (SPWI) teaches interval tracing with RayQuery TMin/TMax,
the merge rule, pre-averaging and the cosine composite on a regular screen grid; M9c-rc reuses all of it, so M8d is a
hard prerequisite. **M9b** (DDGI) is not a code prerequisite, but it gives the Chebyshev visibility pattern and the
probe baseline for the leak box. **M9r** (Split RC) gives per-cascade hashing, the 4× interval rule, pre-averaging in 3D
and ray splitting; v0 only needs its merge, v1 needs its ray splitting. **M9c** (GIBS-lite) is the hard prerequisite:
its steps 1 (spawn and grid), 3 (4×4 radial depth + Chebyshev) and 5 (recycling + free-ID stack) are cascade 0 of this
milestone. **M9x** consumes the result, positive or negative.

**Prerequisites.** M8b G-buffer with depth, geometric normal, instance ID and motion vectors, plus its reprojection
texture. The M8c harness (reference mode, `--benchmark`, relMSE/FLIP, tSMAPE, lag90). M8d. M9c steps 1, 3 and 5, with
their prefix-sum, indirect dispatch (`ExecuteIndirect`) and persistent buffers (the queued "persistent render-graph
textures" task in `CLAUDE.md`). M9r's merge with pre-averaging (v0) and ray splitting (v1). EV already has inline
RayQuery from compute, the TLAS with `InstanceID` into the instance table, and NEE + MIS for shading hits.

**Build steps, in order.** Each step ends in something the developer can see in a debug view or a number.

| # | Build | Key choices (from the research) | Done when |
|---|---|---|---|
| 1 | Cascade table + per-cascade surfel sets | Run M9c's spawn / grid / recycle kernels once per cascade with a cascade index: capacity `N0/4^i`, radius ×2, spawn chance `/2^i` (SRC-DGI rule). Start at N0 = 131k, 4–5 cascades. Option B (nested hash-cell clusters) as a later A/B | Surfel overlay per cascade; counts stable over 300 still frames; ratio ≈ 4 per level |
| 2 | Interval storage | Per cascade, RGBA16F atlas of world-aligned octahedral tiles, `16·4^i` directions, rgb = radiance, a = transmittance; pre-averaged storage for c1+ as a toggle | Memory readout per cascade in the panel; matches `N0·Q0·8 B` per atlas |
| 3 | Interval trace | One indirect compute dispatch per cascade, inline RayQuery with `TMin = t_i`, `TMax = t_{i+1}`, `t_i = t0·4^i` (M8d rule); skip directions below the surfel tangent plane; hit = emission + NEE direct light × albedo; miss = transmittance 1, sky only in the top cascade | Raw per-cascade radiance view; rays/frame counter; ≈ half the naive ray count |
| 4 | Top-down merge | K = 4 parents from the parent cascade's hash, with a key check; Lehtinen-style normal-aware kernel, normalised; 2×2 pre-averaged parent bins; `near + β·far`. Visibility toggle: none (SRC-DGI) / tangent-plane test / Chebyshev on M9c radial depth | Merged-c0 view; leak box dark room per toggle |
| 5 | Per-surfel irradiance + pixel gather | Cosine-convolve merged c0 into SH L1 per surfel (clamp ≥ 0, as Wicked), then reuse M9c's apply pass unchanged at half resolution + upsample; add "Surfel RC" to the `RadianceCache_Query` toggle | Image vs M9c on the same surfels, one toggle apart |
| 6 | Multi-bounce + temporal | At interval hits, read last frame's c0 surfel SH (infinite bounce, as GIBS); trace 1/16 of intervals per frame, rotating, with an EMA per bin; NaN/Inf clamps before the EMA | Converges in a still view; lag90 after a light switch measured |
| 7 | Measure and decide | Full M8c row set on both PCs (below) | Row written for M9x; go/no-go recorded in `build-log.md` |
| 8 | v1 (research, optional) | Replace "trace every interval" with Split RC ray splitting onto the persistent surfels (one ray per pixel cut into cascade intervals, integer-atomic deposits), or the bilinear-fix trace for c0→c1 only | Equal-time A/B against v0 and M9r |

The interval base `t0` needs one decision that SRC-DGI got wrong [I]. Surfel radius grows with camera distance, so a
fixed world `t0` breaks the penumbra condition for far surfels. The simplest fix is to tie `t0` to the c0 radius at a
reference distance and accept the far-field error, or to scale intervals per hash level. Measure both on the penumbra
test before choosing.

**Effort.** v0 (steps 1–7) is about **2–3 weeks** on top of finished M8d, M9c and M9r, because the maintenance, tracing,
merge and apply code already exist and the new parts are the per-cascade loop, the irregular-parent merge and the
per-surfel projection [I]. v1 adds **1–2 weeks** [I]. Built without M9c it would be about 6–10 weeks, since M9c alone is
planned at 4–8 weeks (`plan.md`) [I]. A secondary source puts surfels at "about 6-8 weeks to implement surfels, and 2-4
more weeks to build GI on top of them" ([S], [teamwisp](https://teamwisp.github.io/research/surfels.html)). SRC-DGI's
author built the whole system, without RayQuery, multi-bounce or a visibility test, in 8 weeks ([V],
[project page](https://github.com/mxcop/mxcop/blob/main/content/projects/src-dgi.md)).

**Budgets for the target GPUs** [I]. At N0 = 131k, 16 c0 directions, 5 cascades, lower hemisphere skipped and 1/16
amortisation: about **330k rays per frame**, in the DDGI range, and **about 160 MiB** for two fp16 atlases per cascade,
plus about 15–20 MiB of per-surfel state. That fits the RTX 3070 Ti Laptop's 8 GB next to ReSTIR GI's 0.3–0.5 GB. The
SRC-DGI full configuration (≈ 384 MiB, 25 M rays) should be a stress setting, not the default. No surfel or RC
technique has published numbers on RDNA 4 or an Ampere laptop GPU, so EV's will be the first.

**Verify and measure.** Per-pass GPU ms (p50/p95/p99), rays per frame and VRAM on both GPUs. HDR-FLIP and relMSE against
the path-traced 1-bounce diffuse reference, at equal time against M9c on the same surfels, and against M8d and M9r. The
penumbra test: penumbra width against occluder distance, which must beat M9c and DDGI (the claimed gain). The leak box:
light in the dark room for each visibility mode, which must not exceed M9c's. A slow pan: tSMAPE flicker against M8d
(the claimed stability gain). A camera cut: frames until no holes, no worse than M9c's K. lag90 after a light switch.
Split RC's Sponza view at equal ms against M9r (persistence against a per-frame hash).

**Go/no-go** [I]. If v0 is not visibly better than M9c on penumbrae and AO at ≤ 1.5× its GI ms, or not more stable
than M8d at equal ms, stop at v0 and record the result in M9x. These thresholds are judgement, since no published
quality data exist. A negative result is still a valid row: it is the first measured answer to Split RC's qualitative
remark.

## Conclusion

The research changes the framing of "surfel radiance cascades". It is not a third technique next to surfel GI and RC.
It is a **composition** of two that EV already plans, and its only public form has the weakest version of each half:
no hardware tracing, one bounce, no visibility in the merge, no temporal reuse and no moving objects. Each gap maps onto
a part EV will already have built by M9c. The developer would not be porting SRC-DGI. They would be assembling M8d's
intervals, M9r's merge and M9c's surfels and adding the two missing pieces, an irregular-parent merge with visibility and
a per-surfel projection that makes the pixel gather identical to M9c's. That keeps the milestone small and gives a
clean A/B, because the comparison with M9c differs by one toggle on the same surfels.

The one real research question is persistence against rebuilding. Split RC's authors rebuild probes every frame and
judge the surfel version visually worse; nobody has measured whether a persistent surfel probe set, with amortised
intervals, wins back that quality gap through stability or lower cost. EV is in an unusual position to answer it:
both techniques, the same harness, two GPU vendors and a student-scale reference from the same school. The ray-splitting
v1, GIBS-budget surfels whose rays are cut into cascade intervals, is untried anywhere and is the part most likely to
make the result worth writing up.
