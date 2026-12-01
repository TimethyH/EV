# Hierarchical surfel theory for "surfel radiance cascades" (research notes, 2026-12-01)

Scope: theory and design space only. Extends `followup_radiance_cascades.md` (RC basics, bilinear fix, SPWI, Split RC,
SRC-DGI repo pointer) and `followup_gi_world_caches.md` (GIBS, DDGI, Chebyshev / radial-depth visibility, MSME). Those
are not repeated here; they are referenced as "RC note §x" and "world-caches note §x".

Labels: **[V]** verified in a primary source this session (URL + quote/paraphrase with location), **[I]** my own inference
or arithmetic, **[U]** from memory / secondary, not verified this session.

Source dates: Pfister et al. *Surfels* (SIGGRAPH 2000, MERL TR2000-10, 2000-03-29); Bunnell, GPU Gems 2 ch. 14 (2005);
Walter et al. *Lightcuts* (SIGGRAPH 2005); Christensen, Pixar Tech Memo #08-01 (July 2008); Lehtinen et al. *Meshless
Hierarchical Representation for Light Transport* (SIGGRAPH 2008, ACM TOG 27(3)); Ritschel et al. *Micro-Rendering*
(SIGGRAPH Asia 2009, ACM TOG 28(5)); Habel & Wimmer *Efficient Irradiance Normal Mapping* / H-basis (I3D, Feb 2010);
mxcop (Max) *Surfel Maintenance* blog (2025-01-22) and `src-dgi` repo (2025); Sannikov RC paper (2023, unpublished WIP);
Split RC (arXiv 2607.20384, v2 2026-10-11).

---

## Q1. Radiance cascades in 3D and what changes when probes live on surfaces (surfels)

### Takeaway
The penumbra condition (spacing Δp ≲ D, angular step Δω ≲ 1/D) is a statement about the *3D* field, but a surfel set only
samples the 2D surface manifold, so probe count per cascade falls by 4× (not 8×) when spacing doubles. With angular ×4
per cascade, every surfel cascade costs the same (Sannikov's "surface radiance field", `M_i = M_0`), so a surfel RC
costs ≈ N × cascade 0 in rays and memory, not 2× as in a dense grid. Surfel probes are naturally hemispherical and
irregular, which breaks three RC conveniences: grid interval doubling, lattice bilinear/trilinear parents, and
"probe = point in free space" (surfel probes sit on geometry, coarse ones may sit "inside" corners).

### Cited Findings
- [V] Sannikov's memory analysis: for a "surface radiance field in 3D" (2D surface/screen + 2D direction) `M_i = M_0`
  for every cascade and total `N·M_0`; "storing M_0 for a surface is usually perfectly acceptable"; example layout c0
  16×16 probes × 8×8 directions, c1 8×8 probes × 16×16 directions — i.e. spatial ×¼ (2D), angular ×4 —
  [RadianceCascades.tex](https://github.com/Raikiri/RadianceCascadesPaper/blob/main/RadianceCascades.tex) (summarised in RC note §1).
- [V] Interval extension by self-merging ("raymarch a tiny path and then keep iteratively doubling it") works only on
  rectilinear grids and is "not possible for 3d screenspace cascades where every probe has its own depth value" — same
  source. [I] Irregular surfels are in the same class as screen probes: every interval must be traced.
- [V] Merge rule `L_{a,c} = L_{a,b} + β_{a,b}·L_{b,c}`, `β_{a,c} = β_{a,b}·β_{b,c}` — same source. Implemented
  verbatim in SRC-DGI: `radiance = near.xyz + (near.w * far.xyz)`, `visibility = near.w * far.w` —
  [src-dgi cascade.slang](https://raw.githubusercontent.com/mxcop/src-dgi/main/assets/shaders/surfels/cascade.slang).
- [V] SRC-DGI (Max/mxcop, BUAS student project, 2025, MIT, archived) uses `SPATIAL_FACTOR = 4` and `ANGULAR_FACTOR = 4`;
  probe capacity `c0_probe_capacity / spatial_scale(i)`; interval count `c0_interval_count * angular_scale(i)`; intervals
  `[4^i, 4^{i+1}] × base` with `base_interval_length = max_solid_angle * c0_count / PI4` (4π = full sphere, so the
  directions are counted over the sphere, not a hemisphere) — [cascade.slang](https://raw.githubusercontent.com/mxcop/src-dgi/main/assets/shaders/surfels/cascade.slang).
  The parent lookup for merging is not in that file (only hash-grid sizing helpers) — same source.
- [V] SRC-DGI surfel budget: "Each Surfel Cascade has `1/4` the Surfel count of the previous one, with the first having
  `262.144` Surfels at most", 6 cascades; acceleration structure = multi-level hash grid where "The grid level is
  determined using a logarithm of the distance squared to the camera", 9 bits per axis + 5 bits level; build =
  count → prefix sum → insert; spawning per 16×16 screen tile at the least-covered pixel, ¼ of pixels tested per frame
  (6 ms → 1 ms on a Radeon 890M); recycling heuristic on time-since-sampled, coverage and live count —
  [m4xc.dev Surfel Maintenance, 2025-01-22](https://m4xc.dev/articles/surfel-maintenance/). The pipeline is gather
  (trace probe rays) → merge "from top to bottom in typical RC fashion" → composite "the flux passing through each
  on-screen pixel using Cascade 0" — [src-dgi README](https://github.com/mxcop/src-dgi).
- [V] Split RC lists "Surfel RC [Coppen 2025] uses surfels… however interpolation artifacts are noticeable"; argues for
  interval growth l = 4 with angular branching 4 so angular and spatial error match ("ε_ω = ε_p for all cascades"); with
  l = 4 "typically only 4 or 5 cascades" span the scene; probe-centred rays from probes "recessed into surfaces" give
  ≈25 % over-occlusion; fix = spawn rays from visible surfaces ("ray splitting") —
  [arXiv 2607.20384](https://arxiv.org/pdf/2607.20384) (details in RC note §4).
- [V] Ringing comes from parallax between a c_i probe and its c_{i+1} interpolation neighbours; the bilinear fix traces
  each c_i interval to the start of each neighbour's interval (4× rays in 2D, 8 neighbours trilinear in 3D) —
  [Osborne & Sannikov, arXiv 2408.14425](https://arxiv.org/html/2408.14425v1) (RC note §2).
- [V] The page `m4xc.dev/articles/surfel-radiance-cascades/` returns HTTP 404 (checked 2026-12-01); no written
  description of SRC-DGI's merge/parent search was found.

### Inferences
- [I] **Penumbra condition on a surface.** Let surfel spacing at cascade i be Δp_i = 2^i·Δp_0 (measured along the
  surface). Surface area A needs N_i ≈ A/Δp_i² surfels, so N_i = N_0/4^i — this is where SPATIAL_FACTOR = 4 comes
  from. The condition Δp_i ≲ t_i (spacing ≤ interval start) is unchanged. Angular: with Q_i = Q_0·4^i directions on a
  hemisphere (2π sr), Δω_i ≈ sqrt(2π/Q_i) halves per cascade.
  - With l = 2 (t_i ∝ 2^i) angular error at the interval end stays constant; with l = 4 (t_i ∝ 4^i, SRC-DGI and Split RC)
    angular error grows like 2^i, matching spatial error — Split RC's recommendation.
  - Rays per cascade = N_i·Q_i = N_0·Q_0 (constant). Memory per cascade constant. Total ≈ C·N_0·Q_0 for C cascades.
- [I] **Hemisphere vs sphere.** A c0 surfel only needs the hemisphere around its normal (halves Q vs sphere probes at equal
  Δω). For coarse cascades the "surfel" is a cluster of several surfaces (a corner, both sides of a thin wall, a
  pillar). Options: (a) keep a hemisphere about the cluster's average normal and *split* clusters whose normal cone
  exceeds a threshold (micro-rendering/Lightcuts keep normal cones per node, Q2); (b) switch to full-sphere probes above
  some cascade (then the probe is a free-space probe offset from the surface, like Split RC's world-space probes);
  (c) bucket by normal (per hash cell keep up to K normal clusters). SRC-DGI's 4π base suggests sphere-counted directions.
- [I] **Probe position.** Upper-cascade cluster centroids lie off the surface (inside convex corners, in front of
  concave ones). Split RC's "recessed probes over-occlude" result says: never start a cascade's interval exactly at a
  centroid that may be inside geometry; offset along the average normal by ~cluster radius, or use ray splitting /
  start intervals at t_i ≥ cluster radius.
- [I] **No interval doubling** on irregular surfels ⇒ every interval is a real RayQuery with TMin = t_i, TMax = t_{i+1}.
  Cost per ray grows with interval length (more BVH nodes traversed), so equal ray *counts* do not mean equal cost.
- [I] **Bilinear fix on irregular parents.** With K parents per child surfel (K = 3–4 nearest is natural on a surface;
  K = 8 is the grid trilinear case) the fix costs K rays per child interval instead of 1. A useful side effect: the
  child→parent segment ray *is* a visibility test of that parent, so the fix also removes "parent behind a wall"
  leaks (Q4).

### Gaps
- No primary write-up of Coppen 2025 / SRC-DGI's merge (blog post on RC part is 404). Its parent-search code was not
  located in the fetched shader file.
- "Love and Deepspace" (GDC 2026) surfel + 3D RC details remain unavailable (RC note §4).
- No paper derives the penumbra condition for hemispherical / normal-oriented probes explicitly; the surface version
  above is my derivation from Sannikov's scaling rules.

---

## Q2. What point-based GI / hierarchical surfel methods already solved (hierarchy, node payload, near/far choice)

### Takeaway
Every classic method builds a **sender-side** hierarchy (clusters of emitting surfels) and chooses, *per receiver*, a cut
through it: a cluster is used when it looks small enough from the receiver (distance > k·radius, solid angle < pixel
solid angle, or error bound < 2 %). RC turns that around: it builds a **receiver-side** hierarchy (cascades) whose far
intervals are *shared* by many receivers, so no per-receiver tree traversal. The node payloads, parent construction and
update rules from these papers carry over directly to building surfel cascades: average position/normal + summed area
(Bunnell), bounding sphere + normal cone (micro-rendering, Lightcuts), SH of emitted power (PBGI), multilevel Poisson
sets with normal-aware kernels (Lehtinen).

### Cited Findings
**Pfister et al., "Surfels: Surface Elements as Rendering Primitives" (SIGGRAPH 2000)**
- [V] "surfels are point primitives without explicit connectivity. Surfel attributes comprise depth, texture color,
  normal, and others. As a pre-process, an octree-based surfel representation of a geometric object is computed…
  different levels of texture colors are prefiltered and stored per surfel. During rendering, a hierarchical forward
  warping algorithm projects surfels to a z-buffer. A novel method called visibility splatting determines visible
  surfels and holes" — [MERL TR2000-10 abstract](https://www.merl.com/publications/docs/TR2000-10.pdf).
- [U] The octree is a "LDC tree" of layered depth cubes with per-block LOD chosen by projected size; body text could not
  be extracted (LZW-compressed PDF).

**Bunnell, "Dynamic Ambient Occlusion and Indirect Lighting", GPU Gems 2 ch. 14 (2005)**
- [V] Element = "an oriented disk with a position, normal, and area"; one element per vertex; area = ⅓ of each adjacent
  triangle; stored in textures — [GPU Gems 2 ch. 14](https://developer.nvidia.com/gpugems/gpugems2/part-ii-shading-lighting-and-shadows/chapter-14-dynamic-ambient-occlusion-and).
- [V] Hierarchy: "We simply group elements whose vertices are neighbors in the original mesh and represent them with a
  single, larger element"; parent position/normal = average of children, parent area = sum. Far-field rule: "If the
  receiver element is far enough away from the emitter—say, four times the radius of the emitter—we use it"; the code
  tests `d2 < -4 * emitterArea` (area pre-divided by π, negative = has children) to descend — same source.
- [V] Shadow term `(1 - rsqrt(emitterArea/rSquared + 1)) * saturate(dot(emitterNormal, v)) * saturate(4*dot(receiverNormal, v))`;
  indirect form factor `emitterArea * saturate(dot(eN, v)) * saturate(dot(rN, v)) / (d2 + emitterArea)` — same source.
- [V] Visibility without rays: pass 1 = 1 − Σ shadows; pass 2 weights each shadow by the emitter's pass-1 accessibility
  (removes double shadowing; triple shadowing ends up too light; average of passes suggested). Hierarchy brings cost
  "from O(n²) to O(n log n) in practice"; a GeForce 6800 did "150 million of these calculations per second" — same source.

**Lightcuts (Walter et al., SIGGRAPH 2005)** — many-lights clustering
- [V] "A light tree is a binary tree where the leaves are individual lights and the interior nodes are light clusters";
  "Each cluster records its two children, its representative light, its total intensity I_C, an axis-aligned bounding
  box, and an orientation bounding cone"; clustering metric `I_C (a_C² + c²(1 − cos b_C)²)` (a = box diagonal, b = cone
  half-angle, c = scene diagonal for oriented lights) — [Lightcuts PDF](https://www.cs.cornell.edu/~kb/publications/SIG05lightcuts.pdf).
- [V] Representative chosen randomly ∝ child intensity, "unbiased in a Monte Carlo sense"; error = upper bound of
  material × geometric × visibility (visibility bounded by 1); refine the cut node with the largest bound until error
  < "2%" (Weber's law), max cut 1000. Kitchen: 59,672 point lights, average cut 643, 478 shadow rays/pixel at 640×480 —
  same source.

**Christensen, "Point-Based Approximate Color Bleeding" (Pixar memo #08-01, July 2008; SIGGRAPH 2010 course)**
- [V] Surfels are clustered in an octree, the power of each cluster is approximated with spherical harmonics; at a
  shading point distant clusters are evaluated from their SH, sorted and rasterized onto a coarse cube; nearby surfels
  are handled by ray tracing or single-disk approximation (three accuracy levels: ray tracing, disk, cluster); "4–10
  times faster than ray tracing", less memory; huge clouds via on-demand octree/surfel caching —
  [Pixar library page](https://graphics.pixar.com/library/PointBasedColorBleeding), [abstract mirror](https://www.seanet.com/~myandper/abstract/memo0801.htm)
  (verified via search-result extracts only; the PDF redirected / exceeded fetch limits).
- [U] Node SH = order-2 (9 coefficients per colour), raster ≈ 12×12 per cube face, `maxsolidangle` ≈ 0.03–0.1 sr in
  RenderMan; over-occlusion and leaks from coverage-based rasterization. Not verified this session.
- [V] DreamWorks' out-of-core PBGI stores per-node SH and builds the octree from Morton-sorted points in one pass —
  per search extract of [Kontkanen et al. 2011](https://research.dreamworks.com/wp-content/uploads/2018/07/64-kontkanen-Edited.pdf)
  (PDF redirected; not read).

**Lehtinen et al., "A Meshless Hierarchical Representation for Light Transport" (SIGGRAPH 2008)**
- [V] "Our hierarchy is defined using multiple levels of point distributions with increasing density"; "each level
  stores the difference to the next level"; basis = Shepard (normalised weights, "always sum to one"); points
  p_j = (x_j, n_j) ∈ R³×S² with radius r_j, "the higher the level, the smaller the radius" —
  [paper PDF (NVIDIA)](https://research.nvidia.com/sites/default/files/pubs/2008-08_A-Meshless-Hierarchical/lehtinen2008siggraph_paper.pdf) §2.
- [V] Weight kernel uses a Mahalanobis-style distance `‖x − x_j + F_squash⟨x − x_j, n_j⟩n_j‖` with F_squash = 2 and a
  normal factor so "the weight is zero for points backfacing w.r.t p_j"; a basis function "contributes to all surfaces
  that intersect its support… However, finer levels correct leaks from coarser levels" — same, §2.2.
- [V] Point placement: hierarchical Poisson-disk dart throwing; start at R_coarse, "for each remaining level we halve R";
  levels "are independent, the points on previous levels are not included in the test"; add points until "the dart
  thrower fails 2000 times in a row"; support r_i = C·R with C from 1.5 (coarse) to 2.5 (fine); coarse points
  preferred where "harmonic mean distance to nearby geometry" is large — same, §2.3. Each level stored in its own R-tree.
- [V] Parents/children are defined by overlapping support across adjacent levels ("hierarchy levels are not nested");
  pull-push: each coarser coefficient = weighted average of its children's values — same, §2.
- [V] Transport links computed by one "hemispherical gathering integral" per receiver (ray casts shared by all senders);
  link kept if magnitude > ε, and for finer senders only if it differs enough from neighbouring senders' links; fewer
  levels for senders than receivers — same, §3–4.

**Ritschel et al., "Micro-Rendering for Scalable, Parallel Final Gathering" (SIGGRAPH Asia 2009)**
- [V] QSplat-like hierarchy of bounding spheres stored as a complete binary tree over sorted leaf disks; interior nodes
  store "the minimum bounding sphere enclosing all child nodes, as well as the cone of normals (stored as direction plus
  cone angle)"; deforming geometry: recompute leaves then interiors bottom-up, "O(n) operations"; moving objects get
  separate hierarchies — [paper PDF](https://www.jankautz.com/publications/microrenderingSIGAsia09.pdf) §2.1.
- [V] Cut criterion: QSplat's screen-size test replaced by solid angle: "If Ω_i > Ω(F⁻¹(ω_i)), then the node is larger
  than 1 pixel… we will proceed with the child-nodes"; otherwise depth-test and write node index. Leaf nodes that cover
  several pixels go to a post-traversal list and are ray-cast per micro-pixel, needed in "10% to 30% of the
  micro-renderings" — same, §2.2, §3.
- [V] Micro-buffers "ranging from 8×8 to 24×24 pixels", 32 bits/pixel (8-bit depth + 24-bit node index); BRDF
  importance-warped mapping so the convolution is "a simple sum"; node = 128 bits (position+radius 4×16 bit,
  normal+albedo 2×15 bit, cone angle 8 bit) with reflected radiance in a separate half-float array — same, §2.3, §3.1.
- [V] Multi-bounce: gather at "hierarchy level 12 (4k nodes)" then push-pull to the whole hierarchy; GTX 280, 512×512,
  24×24 buffers; 1M points at 0.7–1.1 Hz; ¼-res gathering + bilateral upsampling 4–10 Hz — same, Fig. 1, 7, §2.4, §5.

### Inferences
- [I] **The far-field rules are the penumbra condition in sender form.** A cluster of radius r at distance d subtends
  angle ≈ 2r/d. Bunnell's "use the parent when d > 4r" ⇔ 2r/d < 0.5 rad; micro-rendering's "node solid angle ≤ pixel
  solid angle" ⇔ r/d ≲ Δω; PBGI's maxsolidangle the same. RC's "cascade i probe spacing Δp_i ≲ t_i and Δω_i ≲ 1/t_i"
  is the receiver-side twin: a receiver may borrow its parent's interval when the parent is no farther than ~the
  interval start. So a sensible surfel-RC rule is t_i ≈ k·Δp_i with k ≈ 1–2 (Bunnell's 4 × radius ≈ 2 × spacing).
- [I] **Mapping of old hierarchies onto cascades.**

  | Method | Hierarchy | Node payload | Near/far | Cascade analogue |
  |---|---|---|---|---|
  | Bunnell 2005 | mesh-neighbour merge | avg pos/normal, Σ area, (radiance) | d > 4r | parent element = c_{i+1} surfel |
  | Lightcuts 2005 | binary tree, proximity + orientation | Σ intensity, AABB, normal cone, representative | 2 % error bound | per-receiver cut, no shared intervals |
  | PBGI 2008 | octree | SH power, area, bounds | solid angle | octree level ≈ cascade level; c0 = near disks/ray traced |
  | Lehtinen 2008 | Poisson levels, R halves per level, non-nested | Shepard coefficients (differences) | link magnitude / variation | the cleanest model of "irregular surfel cascades" with normal-aware kernels |
  | Micro-rendering 2009 | complete binary tree | bounding sphere, normal cone, albedo, radiance | node solid angle ≤ pixel | per-receiver 8²–24² buffer ≈ c0 angular resolution |

- [I] **Two ways to build surfel cascades.** (A) *Independent sets per level* (Lehtinen; SRC-DGI's separate surfel
  cascades with ¼ count each): simplest to spawn/recycle per level with GIBS-style coverage tests, but parents must be
  *found* (spatial hash search). (B) *Nested clustering* (Bunnell, PBGI octree, micro-rendering tree): parents come
  for free (cell at level i+1 of a hash grid with cell size 2^{i+1}·Δp_0), node = Σ area, area-weighted mean
  position/normal + normal cone, rebuilt bottom-up in O(n) per frame (micro-rendering). (B) maps one-to-one onto a
  Split-RC-style hash per cascade keyed by surfel cluster cell, and lets a cell hold up to K normal sub-clusters.
- [I] **What RC adds over PBGI.** PBGI/micro-rendering pay a full tree traversal + raster per receiver (cost ∝
  receivers × cut size); RC shares each far interval among all receivers under a parent, so per-receiver cost is
  constant. RC does not need SH power per node (it traces real rays per interval), but it needs per-direction
  transmittance, which point-cluster methods approximate badly (Bunnell's multi-pass, PBGI's raster coverage).

### Gaps
- PBGI memo body (SH order, raster resolution, maxsolidangle values, error discussion) not read: PDF moved/too large.
- Hierarchical radiosity (Hanrahan–Salzman–Aupperle 1991) and clustering (Smits et al. 1994, Sillion 1995) were not
  fetched; [U] they introduced the link/refinement oracle (BF-refinement) and clusters-as-isotropic/volumetric
  emitters that Lehtinen's link criterion generalises.
- VPL clustering (e.g. Matrix Row-Column Sampling, Hašan 2007; Lightslice) not fetched.

---

## Q3. Directional radiance storage per surfel

### Takeaway
Two different storage problems: (1) the **cascade intervals** need per-direction radiance + transmittance bins because
the merge `L_near + β_near·L_far` is evaluated per direction — projection bases (SH, H-basis) cannot carry β correctly,
so use discrete hemi-octahedral bins (4×4 at c0 is typical); (2) the **final c0 irradiance** used for shading is
low-frequency and can be compressed to SH L1/L2, H-basis (4 or 6 coeff.), HL2 (3) or a small octahedral map (Split RC
uses 6×6). For a hemisphere signal the H-basis with 6 coefficients matches the accuracy class of 9-coefficient SH.

### Cited Findings
- [V] H-basis: "a novel polynomial, hemispherically orthonormal basis"; "6 coefficients are sufficient to accurately
  represent an irradiance signal on the hemisphere"; H4 = constant + linear, H6 adds two quadratic functions; the
  "perceptual difference between H4 and H6 is marginal… which makes H4 the most efficient choice"; H6 delivers
  "numerical accuracy comparable to quadratic" SH; obtained from SH by a sparse matrix; "a linear interpolation of the
  coefficients results in a linear interpolation of the evaluation of the basis, which is especially important if the
  irradiance is stored sparsely" — [Habel & Wimmer 2010 PDF](https://www.cg.tuwien.ac.at/research/publications/2010/Habel-2010-EIN/Habel-2010-EIN-paper.pdf), §1, §4, §5.
- [V] Same paper: SH needs "3 bands (9 coefficients) to achieve an average error below 3%" for irradiance (citing
  Ramamoorthi & Hanrahan); HL2 basis = three cosine lobes, orthonormal over the hemisphere, coefficients mostly positive
  (good for 8-bit); hemispherical harmonics / Makhotkin give "severe errors localized at the border" at low band counts —
  same, §2–3.
- [V] Micro-rendering stores per node only albedo + reflected radiance (no directional data), i.e. diffuse-emitter
  assumption — [Ritschel 2009](https://www.jankautz.com/publications/microrenderingSIGAsia09.pdf) §3.1.
- [V] Split RC shades from a "6x6 octahedral-mapped irradiance field" + 1-texel border; found octahedral/Clarberg
  direction layouts worse than equal-area lat-long for interval storage; GIBS uses 4×4 radial depth per surfel
  hemisphere; DDGI 8×8 irradiance + 16×16 depth moments — RC note §4, world-caches note §1, §3.

### Inferences
- [I] **Memory per surfel (RGB, fp16 = 2 B per channel unless noted):**

  | Representation | Coefficients | Bytes / surfel |
  |---|---|---|
  | HL2 (3 lobes) | 3×RGB | 18 |
  | SH L1 / H4 | 4×RGB | 24 |
  | H6 | 6×RGB | 36 |
  | SH L2 | 9×RGB | 54 |
  | hemi-octahedral 4×4, R11G11B10 | 16 texels | 64 |
  | octahedral 6×6 (+border 8×8), R11G11B10 | 64 texels | 256 |
  | RC interval bins, 4×4 hemi, RGBA16F (radiance + β) | 16 | 128 |

- [I] Recommended split for a surfel RC: interval bins per cascade (RGBA16F), and after the top-down merge, project c0's
  merged hemisphere (Q_0 bins, cosine-weighted) to H4/H6 or SH L1 per surfel for shading. H-basis is natural because
  the surfel frame already gives the tangent space and linear interpolation of coefficients is exact.
- [I] Spectral note for EV: storing hero-wavelength samples needs RGB conversion before projection; the basis choice is
  independent of that.
- [I] Spherical Gaussians (a few lobes per surfel) would suit glossy reads but are fitted, not projected; not needed for
  diffuse c0. Not researched further.

### Gaps
- Spherical Gaussian lighting papers (e.g. Wang et al. 2009; Ninja Theory/MJP blog posts) not fetched — no verified
  numbers on SG lobe counts.

---

## Q4. Merging between levels on an irregular surfel set (parent search, weights, visibility, leaks)

### Takeaway
On irregular surfels the c_{i+1} "bilinear neighbours" become "the K nearest parents in a spatial hash at the parent's
cell size", weighted by a normal-aware distance kernel (Lehtinen's Mahalanobis kernel with zero weight for backfacing,
normalised Shepard-style so weights sum to one). Leaks come from parents that are close in 3D but not mutually visible;
the cleanest fix is the bilinear-fix trace (child → parent segment), which is both the ringing fix and an exact
visibility test; the cheaper fix is a GIBS/DDGI-style Chebyshev test against the parent's radial depth moments.

### Cited Findings
- [V] Lehtinen's weights: spatial fall-off kernel ramping 1→0 at r_j, distance squashed along the normal (F_squash = 2),
  factor that "gives more weight to points oriented similarly" and is "zero for points backfacing"; normalised among
  basis functions of the same level; leaks of coarse levels are corrected by finer levels —
  [Lehtinen 2008](https://research.nvidia.com/sites/default/files/pubs/2008-08_A-Meshless-Hierarchical/lehtinen2008siggraph_paper.pdf) §2.2.
- [V] Split RC: sparse trilinear interpolation over existing probes only, renormalised; not all trilinear neighbours are
  initialised ("halves the amount of probes for little quality loss"); remaining artefacts include "light leaking
  artifacts from interpolation during merging" — [arXiv 2607.20384](https://arxiv.org/pdf/2607.20384) (RC note §4).
- [V] SRC-DGI's hash grid: cells hashed from position + level; "Hash collisions can return distant Surfels" —
  [m4xc.dev](https://m4xc.dev/articles/surfel-maintenance/).
- [V] Depth-aware merging for screen probes (bilateral 1/|Δdepth| weights when depth range > 10 %, Sannikov's
  "Bilinear 3D") — RC note §2 ([Gavras 2025](https://odr.chalmers.se/bitstreams/256da4eb-990c-4e51-aae1-c7878609e314/download)).
- [V] GIBS radial depth (4×4 per surfel hemisphere, moving average of depth and depth²) and DDGI Chebyshev weights —
  world-caches note §1, §3.
- [V] Micro-rendering / Lightcuts carry a normal cone per node and use it for back-face culling / bounding cosines —
  [Ritschel 2009](https://www.jankautz.com/publications/microrenderingSIGAsia09.pdf) §2.1,
  [Lightcuts](https://www.cs.cornell.edu/~kb/publications/SIG05lightcuts.pdf) §4.1.

### Inferences
- [I] **Parent search.** Hash grid per cascade, cell size h_{i+1} = 2^{i+1}·h_0. For child surfel s at cascade i:
  look up the 2×2×2 cells around s.pos at level i+1 (or the 27 neighbours if parent radius > ½ cell), collect parents
  with weight
  `w = K(|x − x_p|_squash / r_p) · max(0, n·n_p)^α · V(s, p)` and renormalise; keep the best K = 3–4. Validate hash hits
  by stored cell key (collision → distant surfel, per SRC-DGI's warning).
- [I] **Nested alternative.** If cascades are built by clustering (Q2 option B), each child has one *structural* parent;
  still blend 2–4 neighbouring parents to avoid blocky cell edges (the same reason RC uses bilinear rather than nearest).
- [I] **Visibility V(s,p) options, in cost order:**
  1. normal + plane test (parent in front of the child's tangent plane and vice versa) — free, kills through-floor
     leaks between surfaces with opposite normals;
  2. Chebyshev against the parent's radial depth moments in direction (s − p) — one texture read, GIBS/DDGI proven;
  3. bilinear-fix trace: ray from the child's interval end toward each parent's interval start — exact, K× rays, and it
     also removes ringing. Because a blocked segment yields β = 0, the "over" merge naturally discards an occluded
     parent's far radiance.
- [I] **Merge order.** Top-down from cascade N−1, child bins merged with pre-averaged parent bins (4 parent directions →
  1 child direction for angular factor 4), as in planar RC; the only new parts are the irregular weights and the
  hemisphere frame change (parent bins in the parent's frame must be rotated into the child's frame; with clusters that
  have different normals, sample the parent's octahedral map by world direction, not by bin index).
- [I] **Leak budget.** Lehtinen's "finer levels correct coarser leaks" only holds for additive (difference) bases; in RC
  a leak in c_{i+1} is attenuated by c_i's β only if c_i's interval actually hits the occluder, so occluders thinner than
  Δp_i between child and parent are the failure case — the reason a visibility term is required, not optional.

### Gaps
- No published measurement of leak rates or costs for surfel-RC parent visibility variants.

---

## Q5. Theoretical cost model (100k–300k level-0 surfels at 1080p)

### Takeaway
With spatial ¼ and angular ×4, every cascade costs N_0·Q_0 rays and N_0·Q_0 bins. For N_0 = 262k (SRC-DGI's cap),
Q_0 = 16 hemisphere directions and 6 cascades that is ≈ 25M interval rays and ≈ 200 MB of RGBA16F bins per full
refresh — too much per frame, so either amortise (¼ of surfels per frame) or lower Q_0 / N_0; pre-averaging cuts bin
memory 4×. These are arithmetic estimates, not measurements.

### Cited Findings
- [V] SRC-DGI c0 cap 262,144 surfels, 6 cascades, ¼ per cascade — [m4xc.dev](https://m4xc.dev/articles/surfel-maintenance/).
- [V] Pre-averaging stores one value per 4 child rays, memory −75 % — GM Shaders via RC note §2.
- [V] Surface RC memory constant per cascade, total N·M_0 — [Sannikov](https://github.com/Raikiri/RadianceCascadesPaper/blob/main/RadianceCascades.tex).
- [V] Measured comparison points: BTH 2025 SPWI DX12 RTX 3080 1080p 4 px spacing 16 rays 2.36 ms / 34 MB up to 2 px 64
  rays 33.8 ms / 499 MB; Split RC 8.6–11.5 ms (RTX 3080 Laptop, single frame) — RC note §4.
- [V] Bilinear fix: 4× rays in 2D per cascade except the last — [arXiv 2408.14425](https://arxiv.org/html/2408.14425v1).

### Inferences
- [I] **Formulas.** N_i = N_0/4^i, Q_i = Q_0·4^i, rays_i = N_0·Q_0, bins_i = N_0·Q_0 (or N_0·Q_0/4 stored pre-averaged
  for i ≥ 1), interval t_i = t_0·4^i (l = 4). 1080p = 2.07M pixels, so N_0 = 262k ≈ one surfel per 8 pixels on screen
  (≈ 2.8 px spacing), but surfels also exist off-screen.
- [I] **Table (6 cascades, 8 B per bin RGBA16F, no bilinear fix):**

  | N_0 | Q_0 | rays / cascade | rays / full refresh | rays / frame at ¼ refresh | bins memory (raw) | pre-averaged (c1+ ¼) |
  |---|---|---|---|---|---|---|
  | 100k | 8 | 0.8M | 4.8M (2.3 rpp) | 1.2M | 38 MB | ≈ 14 MB |
  | 100k | 16 | 1.6M | 9.6M (4.6 rpp) | 2.4M | 77 MB | ≈ 29 MB |
  | 262k | 16 | 4.2M | 25.2M (12 rpp) | 6.3M | 201 MB | ≈ 76 MB |
  | 300k | 16 | 4.8M | 28.8M (14 rpp) | 7.2M | 230 MB | ≈ 86 MB |

  (rpp = rays per 1080p pixel equivalent; pre-averaged = c0 full + 5 cascades at ¼.)
- [I] With the bilinear fix (K = 4 parents) rays ×4 for cascades 0..N−2: the 262k/16 case becomes ≈ 88M rays per full
  refresh — impractical; use a cheap visibility (Chebyshev) instead, or apply the fix only to c0→c1 where ringing is
  most visible.
- [I] Per-surfel overhead besides bins: position, normal, radius, cell key, MSME-style state if temporally
  accumulated, radial depth 4×4×RG16F (64 B) per surfel per cascade if Chebyshev is used — ≈ 100–150 B × Σ N_i ≈
  1.33 × N_0, i.e. ≈ 35–50 MB at N_0 = 262k.
- [I] Cascade count: with t_0 ≈ c0 spacing (say 5 cm world) and l = 4, t_5 = 1024 t_0 ≈ 51 m, so 5–6 cascades plus
  an environment-map miss cover an EV-sized scene; the ocean horizon is reached by the env/sky term, not by cascades.
- [I] Cost per ray rises with interval length (upper cascades traverse more BVH), so the top cascades are the
  expensive ones even at equal counts; ray splitting (Split RC) or amortising upper cascades over more frames (their
  content changes slowly for static far geometry) are the levers.

### Gaps
- No ray-throughput figure for the target GPUs (RX 9070 XT, RTX 3070 Ti Laptop) for short, incoherent DXR rays was
  researched; the ms cost of the table rows is therefore unknown and must be measured.
- No published memory/timing for SRC-DGI or Love and Deepspace to validate the model against.
