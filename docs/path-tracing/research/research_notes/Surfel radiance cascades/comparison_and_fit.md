# Surfel GI and surfel radiance cascades vs the other GI-track techniques, and what EV needs to build them (research, 2026-12-01)

Scope: surfel GI (GIBS family) and **surfel radiance cascades (surfel RC)** compared with DDGI, GIBS, SPWI screen-probe
RC (ClaikoCode/DX12RadianceCascades), Split RC (2026), world-space 3D RC variants (dense grids, "Spatium", HRC,
Sannikov's 3D follow-ups), SHaRC and ReSTIR GI. Then the fit for EV's GI track (`plan.md` "### Milestones of the track":
M8d SPWI RC, M9b DDGI, M9r Split RC, M9c surfel GI / GIBS-lite).

This note **builds on** `followup_gi_world_caches.md` §1 (GIBS 2021/2024 in detail, W298/SurfelGI),
`followup_radiance_cascades.md` §4 (3D variants, Split RC Table 2, BTH SPWI table) and `followup_restir.md` §7 (ReSTIR GI
numbers). Those facts are cited again here only where needed, so the comparison stands on its own.

Markers: **[I]** inference, **[E]** estimate/arithmetic by this note, **[U]** unverified (search snippet or page not
readable). Everything without a marker has an inline source. Source dates are given where known.

---

## 1. Published or community-measured numbers per technique (ms, GPU, resolution, memory, rays)

### Takeaway
**No millisecond number for any surfel RC implementation is published in text.** The only surfel RC code
(mxcop/src-dgi, BUAS student project, 2025) shows per-pass timings only as figures, on a Radeon 890M iGPU and an
RTX 4070 Mobile. Surfel GI (GIBS) has console numbers only: 2.5–3.2 ms on Xbox Series X at 1440p. Every other technique
has at least one PC number, but **none was measured on RDNA 4 (RX 9070 XT) or on an RTX 3070-class laptop GPU.** The
closest are an RTX 3080 (SPWI RC, DX12), an RTX 3080 Laptop (Split RC), an RTX 2080 Ti (DDGI) and an RX 6800 XT /
6900 XT (kajiya, GI-1.0). EV's own numbers will be the first on both target GPUs.

### Cited Findings

**Surfel RC (mxcop/src-dgi; the paper citation "Coppen 2025")**
- Split RC cites it as "Max Coppen. 2025. Surfel Radiance Cascades. https://github.com/mxcop/src-dgi". So "Coppen 2025" is
  this repo, not a paper — [Split RC arXiv 2607.20384, references (PDF read 2026-12-01)](https://arxiv.org/pdf/2607.20384)
- The repo is "an experimental implementation of diffuse global illumination", "Radiance Cascades consisting of Surfel
  probes". It is MIT licensed and was "written while studying at BUAS". It was created 2025-03-11 and archived
  (read-only) 2026-08-10, with 222 stars. The README gives **no performance numbers, surfel counts or artefact
  list** — [repo](https://github.com/mxcop/src-dgi), GitHub API 2026-12-01
- The author's blog post (2025-01-22) gives the configuration in text: "6 cascades, each with 1/4 the Surfel count of
  the previous one; the first has at most 262,144 Surfels".
  - On an **AMD Radeon 890M iGPU** the most expensive maintenance pass is surfel insertion into the hash grid, which
    waits on an atomic. On an **NVIDIA RTX 4070 Mobile** recycling is the most expensive.
  - The per-pass ms and the render resolution appear **only in figures**, not in the text.
  - Spawning checks 1/4 of the pixels per frame (a 2×2 pattern over 4 frames). That cut spawn cost on the 890M "from
    about 6 ms to about 1 ms" with no significant quality loss.
  - [m4xc.dev "Surfel Maintenance for Global Illumination", 2025-01-22](https://m4xc.dev/articles/surfel-maintenance/)
- What the source code does (read 2026-12-01, `assets/shaders/surfels/*.slang`) — [repo](https://github.com/mxcop/src-dgi):
  - `cascade.slang`: `SPATIAL_FACTOR = 4`, `ANGULAR_FACTOR = 4`. Probe capacity is `c0_probe_capacity / 4^i`, and
    intervals per probe are `c0_interval_count · 4^i`, stored as a `memory_width²` square per surfel in a 2D texture.
    The surfel radius in screen space grows by 2^(i+1). Intervals are `[4^i, 4^{i+1}] · base`, with
    `base = max_solid_angle · c0_count / 4π`. The merge is `near.rgb + near.w · far.rgb`, visibility `near.w · far.w`.
  - **Every cascade is its own surfel set** with its own stack and hash grid, and the cascades are merged top-down.
  - `gather.slang`: **one ray per interval per surfel per frame**, traced with a **software BVH in compute**
    (`trace_bvh` over `scene_bvh` / `scene_prims`), not hardware RT. A hit returns only the triangle's **emissive
    colour**, and the top cascade (index 5) returns the sky on a miss. There is **no direct-light shading at hits and
    no previous-frame feedback**, so it is one bounce from emitters and sky only. `TEMPORAL` (1:16 rays per frame) and
    `JITTER` are compiled **off** by default.
  - The cosine term is set to 1 in gather. Its comment says: "doing it in the composite pass causes artifacts…
    applying it here also results in artifacts…".
  - `merge.slang` and `composite.slang`: the parent probes (or the c0 surfels for a pixel) are the **4 nearest surfels
    from a hash-grid cell**, weighted by `1 / (dist² + (1 − n·n')²)`. This is not a trilinear/bilinear probe
    interpolation.
  - Debug views exist (`heatmap.slang`, `direct_draw.slang`), and `ground_truth.slang` provides a reference. The demo
    scene is Sponza (66k triangles) from `examples/basic/main.cpp`.
- [E] Ray count if every interval is traced every frame (src-dgi default): c0 has ≤ 262,144 surfels × 16 intervals ≈
  4.2 M rays. Each higher cascade has ¼ the surfels × 4× the intervals, so it is also ≈ 4.2 M. Six cascades come to
  ≈ 25 M interval rays per frame. The interval count per c0 surfel (16 = 4×4) is an assumption from the "16 intervals =
  4x4 square" comment in `cascade.slang`; the value actually set in the example was not read [U].
- [E] Storage: same arithmetic, 4.2 M texels per cascade × 6 = 25 M texels. At RGBA16F (8 B) that is ≈ 200 MB per
  texture. src-dgi keeps two textures per cascade (`surfel_rad`, `surfel_merge`), so ≈ 400 MB at fp16 and ≈ 800 MB at
  fp32. The texture format was not read [U].

**Love and Deepspace (Infold / Papergames, GDC 2026, Tianlong Ruan, presented by Arm)**
- Session "The Evolution of Real-Time Global Illumination in 'Love and Deepspace'". According to the search summary,
  the GI is "based on Surfel and 3D Radiance Cascade". Its takeaways include pre-generating surfels per asset, software
  ray tracing on them, and resolving gaps between surfels. It claims performance "comparable to mainstream PC
  algorithms", with **no numbers in the summary**. The page itself returned HTTP 403 [U] — [GDC schedule](https://schedule.gdconf.com/session/the-evolution-of-real-time-global-illumination-in-love-and-deepspace-presented-by-arm/917336), [Arm newsroom](https://newsroom.arm.com/blog/gdc-festival-of-gaming-2026-mobile-gaming-trends)
- Split RC's summary: "Love and Deepspace utilizes Radiance Cascades in 3D [Ruan 2026] to increase the efficiency of
  standard irradiance probes for use on mobile devices" — [Split RC](https://arxiv.org/pdf/2607.20384)

**Surfel GI (GIBS and student/academic versions)**
- GIBS 2021 (PS5, 4K output, 1080p screen-space passes, empty-start worst case): "roughly 7ms total" — [SIGGRAPH Advances 2021](https://www.advances.realtimerendering.com/s2021/SIGGRAPH%20Advances%202021%20-%20Surfel%20GI.pdf)
- GIBS 2024 (Skate, **Xbox Series X, 1440p**, ~100k surfels, ≤ 200k rays/frame, ~25k probes in 3 clips):
  - "about 3.2ms on average" → **2.5 ms** after optimisations;
  - split: surfels 1.64, probes 0.7, apply 0.5, misc 0.5 ms;
  - **< 500 MB on XBSS** for all of GIBS including RT resources.

  — [SIGGRAPH Advances 2024, Apers](https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf)
- SurfelPlus (UPenn CIS 565 student project, accepted as a SIGGRAPH 2025 poster; Vulkan, vk_raytrace):
  - "over 120 FPS" after going from 1080×720 to 2560×1440; GPU not stated on the project page;
  - up to 64 rays per surfel per frame in 4 packs, and a 6×6 directional irradiance grid per surfel in a 4K atlas;
  - a non-uniform acceleration structure gave +15 % FPS over a uniform grid.

  — [SurfelPlus project page](http://wangruipeng.com/SurfelPlus). A search snippet of the ACM abstract says "≈13 %
  lower overhead than earlier surfel methods" on an **RTX 2070 at 2560×1440**; the ACM page returned 403 [U] — [ACM DL](https://dl.acm.org/doi/10.1145/3721250.3742969)
- W298/SurfelGI (Falcor, MIT) has limits of 150k surfels and a 150k × 64 ray budget. **No timings** are published —
  [repo](https://github.com/W298/SurfelGI)

**Screen-probe RC (SPWI)**
- Dell'Ova (BTH 2025, the thesis behind ClaikoCode/DX12RadianceCascades): **RTX 3080, DX12 + DXR, 1080p, Sponza**.
  RC passes only, by probe spacing and rays per probe:
  - 4 px: 2.36 ms / 34 MB (16 rays), 8.59 ms / 125 MB (64 rays);
  - 2 px: 8.66 ms / 133 MB (16 rays);
  - 1 px: 34.04 ms / 519 MB (16 rays).

  The ray-tracing pass is 87–96 % of the time. **No image-quality evaluation** — [BTH thesis](https://www.diva-portal.org/smash/get/diva2:2007296/FULLTEXT01.pdf)
- Gavras (Chalmers 2025, M1 MacBook Air, 1080p, 6 cascades): 143.7 ms Sponza, 147–408.5 MiB — [thesis](https://odr.chalmers.se/bitstreams/256da4eb-990c-4e51-aae1-c7878609e314/download)
- Anecdotal: "about 0.8 ms" for a 4K screen-space (PoE2-style, fixed camera) RC on an RTX 4090 at "High" quality (Hacker
  News comment, not a measurement protocol) [U] — [HN thread on "Fundamentals of Radiance Cascades"](https://news.ycombinator.com/item?id=41957008)

**Split RC (Freeman, Sannikov, Pitt-Francis; arXiv 2607.20384, v2 2026-10-11)**
- **RTX 3080 Laptop**, single frame, excluding the G-buffer and shadow rays: **8.6 ms Sponza / 11.5 ms San Miguel**.
  San Miguel splits into probes 1.3, rays 0.6, trace 4.5, deposit 1.9, merge 0.8, shade 2.4 ms. It is unoptimised
  ("32-bit floats to store radiance").
- Settings: l = 4, b = 4, |Ω0| = 32 directions (n0 = 4), t0 ≈ 1.60, 4 cascades, **one ray per pixel**.
- DDGI comparison grid: 32×16×32 probes, accumulated until noise-free. **No memory footprint is stated.**

  — [arXiv PDF](https://arxiv.org/pdf/2607.20384)

**Other world-space RC variants**
- "Spatium" (Black Engine): Bistro at 7.4–9.9 ms on a Radeon Pro 5500M, with 7 cascades and 4–5 bounces. It is a
  YouTube claim only, with no paper or code — `followup_radiance_cascades.md` §6 (sources there).
- HRC (holographic RC) is **2D only**: "noiseless and does not need any temporal caching" — [arXiv 2505.02041](https://arxiv.org/pdf/2505.02041).
  In 3D "it would require O(n⁴) memory" — [Split RC](https://arxiv.org/pdf/2607.20384)
- Dense 3D grids (tmpvar, jumeder/dx12-radiance-cascades): no published timings (repos in
  `followup_radiance_cascades.md` §4).

**DDGI, SHaRC, ReSTIR GI, other caches**
- DDGI 2019: 32×8×32 probes × 64 rays on an **RTX 2080 Ti**, ≈ 2.6 ms total (ray cast 0.8, probe update 0.7, sample 0.5).
  [E] ≈ 30 MiB for 8k probes — [Majercik et al. 2019, JCGT 8(2)](http://jcgt.org/published/0008/02/01/), table copied in `followup_gi_world_caches.md` §3
- SHaRC: **no official ms figures found**. The integration guide recommends updating from "random pixel selection for
  each 5x5 block to process only 4% of the original paths per frame". Memory is ≈ 160 MiB at 2²² entries
  (`followup_gi_world_caches.md` §8) — [SHaRC Integration.md](https://github.com/NVIDIAGameWorks/Spatial-Hash-Radiance-Cache/blob/main/docs/Integration.md)
- ReSTIR GI (Ouyang 2021), **RTX 3090, 1080p**:
  - +8–18 ms per frame; e.g. 8.9 ms biased vs 8.0 ms for 1-spp PT, with 9.3–166× lower MSE;
  - ≈ 475 MB for 5 reservoir buffers at 1080p.

  — [ReSTIR GI paper](https://d1qx31qr3h6wln.cloudfront.net/publications/ReSTIR%20GI.pdf) (via `followup_restir.md` §7)
- kajiya: irradiance cache ≈ 0.55 ms and indirect diffuse ≈ 2.3 ms on an **RX 6800 XT** at 1080p — [kajiya gi-overview](https://github.com/EmbarkStudios/kajiya/blob/main/docs/gi-overview.md)
- GI-1.0 (AMD, two-level hash cache). Search snippet of the paper: "3.5ms and 4.2ms" (direct and indirect) at 1080p on
  an **RX 6900 XT** [U]. The repo's earlier note lists 1.9–3.4 ms for the GI part on RX 6900 XT / RTX 3080. Different
  splits of the same paper; check before quoting — [arXiv 2310.19855](https://ar5iv.labs.arxiv.org/html/2310.19855)

### Inferences
- [I] **Ray budgets per frame** at about 1080p (published settings, [E] arithmetic):

  | Technique | Rays per frame |
  |---|---|
  | GIBS | ≤ 200k |
  | DDGI 8k probes × 64 | ≈ 0.52 M |
  | SHaRC update (4 % of pixels × path length) | ≈ 80k paths |
  | Split RC (one ray per pixel) | ≈ 2.1 M |
  | SPWI at 4 px, 16 rays × ~6 cascades | ≈ 130k probes × 16 × 6 ≈ 12 M short rays [E] |
  | src-dgi surfel RC at full capacity, no temporal | ≈ 25 M short rays |

  Surfel RC as implemented traces **one ray per interval per probe per cascade**. Its ray count is ~10× Split RC's and
  ~100× GIBS's, unless it uses src-dgi's temporal 1:16 mode or Split RC's ray splitting. This is the main cost risk on
  the 8 GB 3070 laptop.
- [I] Interval rays are short (bounded TMax), and short RayQuery rays are cheaper than full rays. The BTH thesis shows
  SPWI cost tracks total rays almost linearly (R16-S1 ≈ R64-S2). So the [E] counts above should predict the trace cost
  ordering on EV's GPUs.
- [I] Expected EV ranges (scaling the published GPUs, not a measurement): GIBS-lite at 100k surfels ≈ 2–4 ms on both
  GPUs; a naive surfel RC like src-dgi ≈ the SPWI 2-px row (8–9 ms) or worse on the 3070 laptop; Split RC ≈ 8–12 ms
  unoptimised on the 3070 laptop. The RX 9070 XT should be faster than the 3070 laptop in all of them, but by how much is
  unknown for these short-ray workloads [U].

### Gaps
- No surfel RC timings in text, from any source; src-dgi's numbers exist only in blog figures (890M, 4070 Mobile).
- No numbers from Love and Deepspace (GDC page and slides not readable; no GDC Vault access).
- No SHaRC ms figures anywhere public. No DDGI/GIBS/RC numbers on RDNA 3/4 or Ampere laptop GPUs.
- Split RC memory and resolution are not given in the paper text.

---

## 2. Known artefacts per technique, and where a surfel hierarchy wins and loses

### Takeaway
Surfel RC and surfel GI share the surfel strengths: probes on surfaces, so no probes inside walls; constant projected
size; persistence without reprojection, so stable under camera motion. They also share the surfel weaknesses: holes
until coverage forms after a cut, over-spawn on detailed or noisy geometry, recycling of unseen areas, a cache that has
to follow moving instances. Surfel RC adds RC's directional detail (penumbrae, AO at probe spacing). In its only public
form, though, it has **noticeable interpolation artefacts**, a "painterly" look in the Split RC authors' words, and
unresolved cosine-term artefacts. Split RC fixes the interpolation and ray-cost problems with world-hash probes, and is
written by the RC inventor's group.

### Cited Findings

**Surfel RC**
- "Surfel RC [Coppen 2025] uses surfels to initialize probes on surfaces, however interpolation artifacts are noticeable
  (although the painterly look may be a feature for some aesthetics)" — [Split RC related work](https://arxiv.org/pdf/2607.20384)
- The src-dgi gather comment on the cosine term: "doing it in the composite pass causes artifacts… applying it here also
  results in artifacts…". The shipped code uses cos θ = 1 — [gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang)
- Hash collisions "can return distant Surfels", which must be handled. The transform pass for moving objects was "skipped
  due to time constraints", so the cache is **static-scene only** — [m4xc.dev surfel maintenance](https://m4xc.dev/articles/surfel-maintenance/)

**Surfel GI (GIBS family)**
- Leaks through walls without the radial depth (4×4 per hemisphere + Chebyshev). Light leaked out of a garage ceiling
  from a wrong ray offset, fixed by storing the depth-reconstruction error.
- Over-spawning from noisy shading normals, fixed by exporting the vertex normal into the G-buffer.
- Procedural geometry "will continuously spawn and recycle surfels".
- Low coverage after cuts is covered by "rely on the probes to give us an initial estimate".

  — [GIBS 2021](https://www.advances.realtimerendering.com/s2021/SIGGRAPH%20Advances%202021%20-%20Surfel%20GI.pdf), [GIBS 2024](https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf)
- SurfelPlus: recycling removes surfels in unseen areas, so "GI must re-converge when the camera looks back". The
  earlier versions had "low-frequency noise" — [SurfelPlus](http://wangruipeng.com/SurfelPlus)

**Screen-probe RC (SPWI)**
- "screen-space placement of probes introduces temporal instability during camera movement, creating flickering
  artifacts" — [Gavras 2025](https://odr.chalmers.se/bitstreams/256da4eb-990c-4e51-aae1-c7878609e314/download)
- Screen-space RC game use: "background over-brightening", upscaling artefacts, flicker during small movements, no
  off-screen contribution in the pure screen-space variant — [Abou Dan & Jensen 2025](https://odr.chalmers.se/items/9e42007a-bb60-440f-ba28-04410822758f/full)
- Ringing around small bright lights without the bilinear fix — `followup_radiance_cascades.md` §2 (Osborne & Sannikov
  2024 and fix Shadertoys)

**Split RC**
- It "misses details smaller than the base probe spacing", has "light leaking artifacts from interpolation during
  merging, which results in brightening of shadows", and "overblurring when trying to resolve hard shadows". On the
  other hand, it "can capture soft penumbrae particularly well" and gives "medium-scale ambient occlusion", where "DDGI
  does not show any ambient occlusion". Probes recessed into surfaces gave ≈ 25 % over-occlusion before ray splitting.
  Moving objects are left "to future work" — [Split RC](https://arxiv.org/pdf/2607.20384)

**DDGI**
- "DDGI fails to resolve the penumbra due to it being smaller than the probe spacing", and "the shadows cast by the
  foliage are missed by DDGI" in San Miguel — [Split RC Figs. 11, 13](https://arxiv.org/pdf/2607.20384)
- Leaks at thin walls and corners remain despite Chebyshev visibility and relocation. Hysteresis (0.85–0.98) gives lag
  and ghosting with moving lights — `followup_gi_world_caches.md` §3 ([JCGT 2019](http://jcgt.org/published/0008/02/01/), [JCGT 2021](http://jcgt.org/published/0010/02/01/))

**HRC**
- Noiseless with no temporal cache, but 2D; the 3D form is O(n⁴) memory — [HRC](https://arxiv.org/pdf/2505.02041), [Split RC](https://arxiv.org/pdf/2607.20384)

**ReSTIR GI, SHaRC, kajiya**
- ReSTIR GI: temporal-reuse lag and correlation artefacts without validation; disocclusion needs fresh samples —
  `followup_restir.md`.
- SHaRC: voxel-size blur and leaks at the cell scale — `followup_gi_world_caches.md` §8 table.
- kajiya: the screen-space ReSTIR GI is "laggy without validation"; the cache looks blocky in reflections — [kajiya gi-overview](https://github.com/EmbarkStudios/kajiya/blob/main/docs/gi-overview.md)

### Inferences
- [I] **Artefact matrix** (L = low, M = medium, H = high risk; from the findings above plus RC/DDGI structure):

  | | Leaks | Lag after light change | Flicker under motion | Ringing | Holes after camera cut | Penumbra / contact detail | Near field | Far field / off-screen |
  |---|---|---|---|---|---|---|---|---|
  | DDGI | M (thin walls) | M–H (hysteresis) | L | L | L (volume always there) | L (sub-probe lost) | L–M | **H** (all world) |
  | GIBS surfels | L (radial depth) | L–M (MSME) | L | none | **H** until coverage (probe fallback) | L–M (irradiance per surfel, no direction) | M | M (recently seen only) |
  | Surfel RC (src-dgi-style) | M (interpolation, no radial depth) | 0 single-frame, M with temporal | L (world-fixed) | M (no bilinear fix) | **H** | **M–H** (cascades resolve penumbrae) | M (painterly blur) | M |
  | SPWI RC | M (depth-aware merge) | 0 (no history) | **H** | M (needs fix) | L (no cache) | **H** | **H** | M (rays world-space; probes only on screen) |
  | Split RC | M (merge interpolation) | 0 / L | L–M (world hash, per-frame rebuild) | L (l = 4) | L (rebuilt every frame) | **H** | M–H (misses < c0 spacing) | M–H |
  | SHaRC | M | L–M | L | none | L | L | L | M–H |
  | ReSTIR GI | L (true visibility) | M (temporal) | M (boiling) | none | M (disocclusion) | **H** | **H** | M (needs cache for far bounces) |

- [I] **Where a surfel hierarchy plausibly beats SPWI RC**: stability. The probes are fixed in the world, so their
  history needs no reprojection and does not flicker under camera motion. Lighting on recently seen off-screen surfaces
  also stays cached. Both SPWI and surfel RC trace world-space rays, so off-screen *emitters* reach both. The difference
  is persistence and stability, not visibility of off-screen light.
- [I] **Where it beats world-grid probes (DDGI, dense RC grids)**: no probes in walls, no relocation logic, and
  resolution that follows the screen (constant projected size, as GIBS and src-dgi both scale the radius). Probes sit on
  the surface they light, so leaks across thin walls are structurally rarer. Surfel GI still needs radial depth;
  src-dgi has none.
- [I] **Where it loses**:
  1. Holes and re-convergence after camera cuts or turning around (no surfels yet). DDGI and Split RC rebuild or always
     cover.
  2. The interpolation between irregular surfel sets across cascades: there is no regular grid, so no clean
     trilinear/bilinear fix. This is the likely root of the "painterly" artefact [I].
  3. Ray count, which scales with cascades × intervals × probes unless rays are split.
  4. Moving objects need per-surfel transform IDs (GIBS did this; src-dgi did not).
  5. Engineering size: GIBS 2024 ran "over 50 compute shaders each frame".
- [I] Split RC already is, in effect, "RC probes near surfaces, sparse, LOD by distance". It only lacks persistence:
  its hash maps are rebuilt every frame. The real open question is whether **persistent** surfel probes plus RC beat a
  **per-frame** sparse hash plus RC. Nobody has measured that.

### Gaps
- No published image comparison (FLIP/MSE) of surfel RC vs anything. Split RC's remark is qualitative.
- No measured lag or flicker for surfel GI or surfel RC. GIBS gives none in numbers either.

---

## 3. Hybrids: surfels with RC, DDGI or ReSTIR GI

### Takeaway
Two of the four hybrids exist in shipping or published form:
- **surfels + probe fallback**: GIBS 2024 uses DDGI-like octahedral probes as the fallback and the far field;
- **cache + ReSTIR GI**: kajiya feeds its irradiance cache to ReSTIR GI.

The other two are open:
- **RC cascades on surfels**: src-dgi, and Love and Deepspace in an unspecified form;
- **surfels as the far-field cache for screen-space RC**: no source found.

Two practical warnings: GIBS found ReSTIR-based surfel *application* slower than a naive loop, and Split RC's
"secondary cache" is the closest published version of "RC with a world cache for extra bounces".

### Cited Findings
- **Surfels + DDGI-style probes (shipping)**:
  - GIBS 2024 uses octahedral probes "very similar to DDGI" in up to 3 clips (~100k probes, 100 MB);
  - "rely on the probes to give us an initial estimate when surfel coverage is low";
  - screen tiles are classified as surfel-lit or probe-lit;
  - ray length is shortened to 20 m with a probe-clipmap fallback: "biased… but we actually get a significant
    improvement to our convergence rate".

  — [GIBS 2024](https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf)
- **Surfels + ReSTIR**: "ReSTIR-based surfel application was slower than the naive loop at half resolution" (GIBS
  2024, summarised in `followup_gi_world_caches.md` §1). GIBS 2021 used reservoir sampling for **many-light** selection
  at surfel ray hits ("randomly sample four to eight lights, and choose one winner") — [GIBS 2021](https://www.advances.realtimerendering.com/s2021/SIGGRAPH%20Advances%202021%20-%20Surfel%20GI.pdf)
- **Cache feeding ReSTIR GI**: kajiya's irradiance cache supplies the multi-bounce radiance for ReSTIR GI samples. The
  shipped "RTXDI → 1–2 bounces (sometimes ReSTIR GI) → SHaRC/NRC" recipe has the same shape — [kajiya](https://github.com/EmbarkStudios/kajiya/blob/main/docs/gi-overview.md); `followup_restir.md` §7
- **RC + world cache for bounces**: Split RC spawns probes at previous-frame ray hit points into a "secondary cache" that
  samples itself for infinite bounces, at two LODs coarser — [Split RC](https://arxiv.org/pdf/2607.20384)
- **RC + surfels**: src-dgi (surfels as RC probes, all cascades surfel sets) — [repo](https://github.com/mxcop/src-dgi).
  Love and Deepspace (surfels pre-generated per asset, software RT, "Surfel and 3D Radiance Cascade", details unknown)
  [U] — [GDC schedule](https://schedule.gdconf.com/session/the-evolution-of-real-time-global-illumination-in-love-and-deepspace-presented-by-arm/917336)
- **RC upgrading irradiance probes**: Love and Deepspace uses RC "to increase the efficiency of standard irradiance
  probes" — [Split RC](https://arxiv.org/pdf/2607.20384). The plan's M9r-b (dense RC cascades under the DDGI spacing) is
  the grid version of the same idea (`plan.md`).
- SurfelPlus uses surfels as the terminator for reflection rays: rays that reach max depth "borrow from nearby
  surfels". Reflections went from 6 bounces without surfel lighting to 1 bounce with it — [SurfelPlus](http://wangruipeng.com/SurfelPlus)

### Inferences
- [I] **Hybrid options ranked for EV** (value / effort):
  1. **Surfels + DDGI fallback**: shipping-proven, and EV builds both (M9b, M9c). Already M9c step 7.
  2. **Surfel cache as the ReSTIR GI sample radiance source** (M8e): the same pattern as SHaRC/NRC behind
     `RadianceCache_Query`. No new research; it follows from the shared interface.
  3. **RC cascades on surfels (surfel RC)**: needs M9c's maintenance and M9r's merge. Open research, see §5.
  4. **Surfels as the far field for SPWI RC** (top cascades read the surfel cache instead of tracing long intervals):
     no source found. It is a plausible cheap far-field (long intervals are the expensive, low-frequency part), but it
     is novel [I].
- [I] "RC cascades used for surfel irradiance" has two meanings:
  1. Every surfel gets its own cascade hierarchy (src-dgi). This is expensive.
  2. Surfels stay GIBS-style irradiance carriers, and their rays are **split** into cascade intervals, as in Split RC
     ray splitting with surfels as the probe set instead of a per-frame hash.

  The second keeps the GIBS ray budget (≤ 200k rays) and adds RC merging. It is EV's most interesting original
  experiment, but it is untested anywhere [I].

### Gaps
- No source on surfels as the far field for screen-space RC, or on surfel radiance as the ReSTIR GI reconnection cache
  (kajiya uses a clipmap, not surfels).
- Love and Deepspace's actual surfel–RC coupling is unknown without the slides.

---

## 4. Requirements in EV's DX12 engine

### Takeaway
Surfel RC needs everything GIBS-lite (M9c) needs. That is: a G-buffer with the depth, **vertex/geometric normal**,
instance (transform) ID and motion vectors of M8b; inline RayQuery from compute (EV has it); atomics, prefix sums and
indirect dispatch for variable surfel and ray counts; and debug views. On top of that it needs per-cascade surfel sets
or a per-cascade hash, interval tracing with RayQuery TMin/TMax (as M8d plans), a top-down merge pass, and an
interpolation scheme across irregular surfels. EV already has RayQuery from compute, a TLAS with `InstanceID` as the
index into a per-instance table, NEE + MIS emitter sampling, and a render-graph `IndirectArgument` state. It still lacks
the G-buffer and motion vectors (M8b), a GPU prefix-sum/compaction library, and actual ExecuteIndirect use.

### Cited Findings
- **G-buffer content**:
  - GIBS: transform ID per pixel (one bone for skinned meshes), "export the vertex-interpolated normal during G-buffer
    laydown", and depth with a stored reconstruction error for ray offsets;
  - surfels store position local to their transform and are re-positioned each frame.

  — [GIBS 2021](https://www.advances.realtimerendering.com/s2021/SIGGRAPH%20Advances%202021%20-%20Surfel%20GI.pdf), [GIBS 2024](https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf)
- src-dgi's G-buffer is only albedo plus normal/depth (`g_albedo`, `g_normal_depth` in `composite.slang`), with no
  transform IDs — [repo](https://github.com/mxcop/src-dgi)
- **Ray tracing**:
  - GIBS 2024 "moved our ray tracing calls to compute and use inline tracing much like dxr 1.1", with indirect
    arguments; only opaque, non-alpha-tested geometry; one albedo per mesh-material subset — [GIBS 2024](https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf)
  - W298/SurfelGI requires SM 6.5 and RT tier 1.1 — `followup_gi_world_caches.md` §1
  - src-dgi uses a software BVH in compute — [gather.slang](https://github.com/mxcop/src-dgi/blob/main/assets/shaders/surfels/gather.slang)
- **GPU primitives**:
  - Maintenance needs a free-ID stack with atomics, hash-grid fill in three passes (count → prefix sum → insert with
    atomic decrements), and a tile-wise min-coverage pick with a group-shared atomic min on a packed value (16-bit
    coverage | 16-bit pixel index) — [m4xc.dev](https://m4xc.dev/articles/surfel-maintenance/)
  - src-dgi ships `prefix_sum`, `prefix_segments` and `prefix_merge` shaders — [repo](https://github.com/mxcop/src-dgi)
  - GIBS bins surfels twice per frame and enforces the global ray budget in two passes (request → proportional
    allocation) — [GIBS 2021](https://www.advances.realtimerendering.com/s2021/SIGGRAPH%20Advances%202021%20-%20Surfel%20GI.pdf)
  - Split RC uses a hierarchical prefix sum for ray generation and integer-atomic deposits — [Split RC](https://arxiv.org/pdf/2607.20384)
- **Shading ray hits** (infinite bounce): GIBS evaluates direct light plus "the existing surfel lighting at those
  locations. This gives us effectively infinite bounce over time" — [GIBS 2021](https://www.advances.realtimerendering.com/s2021/SIGGRAPH%20Advances%202021%20-%20Surfel%20GI.pdf).
  src-dgi does not do this (emissive and sky only).
- **Debug views** seen in the implementations:
  - src-dgi: `heatmap.slang` (coverage/cell heat map), `direct_draw.slang` (surfel overlay), `ground_truth.slang`
    (reference) — [repo](https://github.com/mxcop/src-dgi)
  - GIBS: tile classification surfel-lit / probe-lit — [GIBS 2024](https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf)
- **EV today** (source read 2026-12-01):
  - the RayQuery path tracer runs in compute (`shaders/raytracing/path_tracer.hlsl`, `pt_common.hlsli`);
  - `RaytracingSceneVisitor` sets `InstanceID` = index into the instance table;
  - the render graph has `IndirectArgument` ("Buffers: arguments of ExecuteIndirect") and `AccelerationStructureRead`
    states (`header/DX12/render_graph.h`);
  - `QueryRenderCaps` requires DXR 1.1 and SM 6.6 (`source/core/application.cpp`);
  - the last commits added NEE + MIS with per-instance emissive triangle data (git log `4cb5ee5`).
  - Not found in the source: a G-buffer, motion vectors, a prefix-sum utility, an ExecuteIndirect call site.

### Inferences
- [I] **Requirement checklist for surfel RC in EV** (⊂ = shared with M9c GIBS-lite):

  | Need | Status in EV | Comes from |
  |---|---|---|
  | Depth, geometric (vertex) normal, instance ID, motion vectors in a G-buffer | missing | M8b ⊂ |
  | Inline RayQuery from compute, TLAS with InstanceID table | **present** | M2/M3 |
  | Hit shading: NEE direct light + previous-frame cache read | NEE present; cache read new | M3 + M9c ⊂ |
  | Atomics (InterlockedAdd/Min), wave ops, prefix sum, compaction | atomics in HLSL; prefix sum missing | M9c ⊂ (also Split RC M9r) |
  | Indirect dispatch (ExecuteIndirect + command signature) for live surfel / ray counts | state exists, no call site | M9c ⊂ |
  | Persistent GPU buffers across frames (surfel pool, free stack, hash) | queued task "persistent render-graph textures" (`CLAUDE.md`) | infra |
  | Per-cascade surfel sets or a cascade index per surfel, per-cascade hash grid | new | surfel RC only |
  | Interval tracing with TMin/TMax per cascade | new, the same code as M8d | M8d |
  | Top-down merge with pre-averaging, cosine integration at composite | new, shared logic with M8d/M9r | M8d/M9r |
  | Radial depth or Chebyshev visibility per surfel (src-dgi has none) | new | M9c step 3 ⊂ |
  | Debug views: surfel overlay (per cascade), coverage heat map, per-cascade radiance view, ray-count heat map, merged vs raw c0 toggle, memory occupancy | new | shared groundwork in `plan.md` |

- [I] **Memory for the 8 GB 3070 laptop**: a full src-dgi-scale config (262k c0 surfels, 16 intervals, 6 cascades, two
  RGBA16F textures) is ≈ 400 MB [E]. That fits, but it competes with ReSTIR GI's ~0.5 GB and the scene. Halving c0
  surfels or using 4 cascades (Split RC finds 4–5 enough with l = 4) brings it to ≈ 130–270 MB [E].
- [I] **Spectral**: as for all caches in the plan, store linear RGB/XYZ at the cache boundary. RC merging is linear
  (`near + T·far`), so it is safe in RGB/XYZ.

### Gaps
- Whether src-dgi's example sets c0 = 16 intervals per surfel (the texture comment suggests it) was not confirmed in the
  C++ config.
- No public DX12 surfel RC code; src-dgi is Vulkan + Slang with its own BVH.

---

## 5. Maturity: milestone or open research? Smallest credible first version

### Takeaway
**Surfel RC is open research, not a mature technique.**
- There is one archived student implementation (static scene, one bounce, no temporal, known interpolation and cosine
  artefacts, no published numbers).
- There is one mobile production talk with no public details.
- There is no paper.
- The RC inventor's own 2026 3D paper treats surfel RC as prior art with visible artefacts and chose sparse world-hash
  probes instead.

Building it in EV would be **novel work**: in particular a DX12/RayQuery version, an infinite-bounce version, a version
with surfel radial-depth visibility, or a measured comparison against GIBS-lite, DDGI and Split RC. It fits best as an
**optional experiment after M9c and M9r**, reusing their code, and not as a core milestone.

### Cited Findings
- The maturity evidence:
  - src-dgi is "experimental", archived 2026-08-10, and its transform pass is not implemented — [repo](https://github.com/mxcop/src-dgi), [m4xc.dev](https://m4xc.dev/articles/surfel-maintenance/)
  - Split RC (Sannikov co-author) lists "three fully-3D variants of RC for global illumination": Mathis 2024 texture
    space, Surfel RC with "noticeable" interpolation artefacts, and Love and Deepspace — [Split RC](https://arxiv.org/pdf/2607.20384)
  - Love and Deepspace: GDC 2026 talk only [U] — [GDC schedule](https://schedule.gdconf.com/session/the-evolution-of-real-time-global-illumination-in-love-and-deepspace-presented-by-arm/917336)
- By contrast, the surfel GI foundation **is** mature: shipped in College Football 25 (2024), several open
  implementations (W298/SurfelGI MIT, SurfelPlus, kajiya's surfel GI history) — [GIBS 2024](https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf), [SurfelPlus](http://wangruipeng.com/SurfelPlus)
- Effort references:
  - "about 6-8 weeks to implement surfels, and 2-4 more weeks to build GI on top of them" (secondary source) — [teamwisp](https://teamwisp.github.io/research/surfels.html)
  - plan.md estimates M9c at 4–8 weeks, M9r at 5–8 weeks, M8d at 2–4 weeks (`plan.md`).

### Inferences
- [I] **Placement on the track**:
  - **After M9c step 5** (surfel maintenance, recycling, free-ID stack and the grid exist) **and after M9r** (merge,
    pre-averaging and ray splitting exist).
  - Proposed name: **M9c-rc (optional) "Surfel radiance cascades experiment"**, 2–4 weeks on top of M9c + M9r, before
    M9x so it joins the bake-off.
  - M8d (SPWI) is the natural conceptual prerequisite: the same interval tracing with TMin/TMax, the same merge rule,
    and the same composite/cosine integration, just with screen probes. So the order M8d → M9b → M9r → M9c → M9c-rc
    teaches each piece once.
  - Putting surfel RC *instead of* M9c would build the hard part (maintenance) without the shipped baseline to compare
    against.
- [I] **Smallest credible version (v0, ~2 weeks after M9c+M9r)**, designed as an A/B on the *same* surfels:
  1. **Static scene**, opaque only. Reuse M9c's c0 surfel set (GIBS spawn in 16×16 tiles, constant projected radius,
     recycling) as cascade 0.
  2. **3–4 cascades**: cascade i = a coarser surfel set with ¼ the count and 2× the radius (src-dgi rule), or simply
     every 4th c0 surfel, which keeps one maintenance system [I].
  3. c0 = **4×4 octahedral directions (16)** over the hemisphere, with ×4 directions per cascade. Intervals follow the
     Split RC l = 4 rule (`t_i = t0·4^i`). The last cascade samples the sky on a miss.
  4. Trace intervals with **RayQuery TMin/TMax from compute** (M8d code). Shade hits with EV's **NEE + previous-frame
     c0 surfel irradiance** (infinite bounce, which src-dgi lacked).
  5. **Temporal amortisation from day one**: trace 1/16 of the intervals per frame (src-dgi's `TEMPORAL` mode) plus the
     M9c MSME/EMA per interval. This keeps rays near the GIBS budget: 262k × 16 / 16 ≈ 262k per cascade [E].
  6. Merge top-down with `near + T·far` and pre-averaging. The parent lookup uses **k-nearest surfels with normal-aware
     weights** (src-dgi) as the baseline, and **M9c's radial-depth/Chebyshev weight** as the improvement under test.
  7. Composite: cosine-weighted integration of the merged c0 per pixel from the k nearest c0 surfels, half resolution
     plus upsample.
  8. Debug views: surfel overlay per cascade, coverage heat map, per-cascade radiance, merged-c0 view, rays per frame.
- [I] **Verify v0 against**:
  - M9c GIBS-lite on the same surfels: equal time, FLIP vs path-traced 1-bounce diffuse;
  - the penumbra test (the claimed gain);
  - the leak box (interpolation leaks);
  - a slow pan, flicker vs M8d SPWI (the claimed stability gain);
  - a camera cut (holes, same as M9c);
  - Split RC's Sponza view (whether persistent surfels beat a per-frame hash at equal ms).
- [I] **v1 research extension (novel)**: replace "trace every interval of every surfel" with **Split RC ray splitting
  onto surfels**. One ray per pixel (or per GIBS ray budget) is cut by hit distance into the cascade intervals of the
  surfels it starts near, deposited with integer atomics. This keeps persistence and cuts rays by the cascade count.
  No source has tried it.
- [I] **Go/no-go criterion**: if v0 is not visibly better than GIBS-lite on penumbrae/AO at ≤ 1.5× its ms, or not more
  stable than SPWI at equal ms, stop at v0 and document it in M9x. A negative result is still a valid comparison row.

### Gaps
- No evidence on how Love and Deepspace solved "gaps between surfels" (named as a takeaway), which is exactly
  src-dgi's interpolation weakness.
- No published quality data for any surfel RC, so the go/no-go thresholds above are judgement, not literature.
