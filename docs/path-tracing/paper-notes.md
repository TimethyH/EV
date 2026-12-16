# Paper notes – material for the final write-up (PAPER milestone)

Started 2026-12-02. The developer's goal: at the end, write **a proper paper** about the findings, what was learned,
and how to implement some of the systems (`plan.md`, row PAPER). This file collects the material **as we go**, so that
at writing time Claude can help recall events, findings and decisions without digging through 1,600+ lines of build
log.

**How this file is kept (rule for Claude, also in `CLAUDE.md`)**
- After every step with something paper-worthy, add a line under the right milestone in "Findings" (number + one-line
  meaning + a pointer: build-log date and heading), and add to "Decisions", "Lessons" or "Figures" if they apply.
- Keep entries short: this is an index into `build-log.md`, `performance.md` and the Patroni boards, not a copy.
- Mark what the paper could claim as new with ★ (no published equivalent found).
- The developer's own words (predictions, surprises, opinions) are worth keeping: quote them.
- The Patroni "Where I struggled" cards per milestone are the main source for "Lessons": pull them in when a milestone
  ends.

---

## 1. Candidate contributions (decide in PAPER step 1)

| # | Candidate | Why it could matter | Depends on |
|---|---|---|---|
| C1 ★ | Fair equal-time comparison of several real-time GI techniques in **one engine, one harness**, on an **AMD RDNA 4 (RX 9070 XT)** and an **NVIDIA Ampere laptop (RTX 3070 Ti Laptop)** | No published numbers for any of these techniques exist on either GPU (`plan.md` GI track, "Expectations") | M8c, M9x |
| C2 | GI caches in a **spectral (hero wavelength) path tracer**: storing RGB/XYZ at the cache boundary, and the bias that causes | Most caches are described for RGB renderers only | M4, M9, M9x |
| C3 ★ | **Surfel radiance cascades** experiment | No paper exists; the only public code is a 2025 student project (SRC-DGI) | M9c-rc (optional) |
| C4 | Software material sorting (wavefront) vs megakernel on GPUs where **SER doesn't reorder** (RDNA 4, RTX 30) | Practical answer for hardware without SER reordering | M5c (+ M11) |
| C5 | An **own NRC** written once for HIP and CUDA, compared with tiny-cuda-nn / NRC SDK and with the classic caches | Few vendor-neutral NRC implementations; AMD WMMA path | M6, M10 |
| C6 | **Implementation guides** for selected systems (e.g. 3D radiance cascades, SHaRC integration, D3D12 ↔ HIP interop, the comparison harness) | The developer's explicit wish: "how to implement some of the systems" | as built |
| C7 | The learning path itself: building a path tracer step by step with tests (white furnace, NEE/MIS A/B, depth check) | Could be a section rather than the main claim | everything |

Format / venue: **open** (e.g. a BUAS report, an arXiv paper or a blog series). Ask the developer in PAPER step 1.

## 2. Findings (per milestone, with numbers)

### M0 – capabilities and plumbing
- Laptop Debug crash: `dxgi.dll` itself calls the deprecated `CheckFeatureSupport` during swapchain creation → warning
  #989 → break-on-warning crash. Fix: deny `D3D12_MESSAGE_ID_DEPRECATED_API` (`SetBreakOnID(989, FALSE)` isn't enough
  because the break fires on category OR severity OR ID). (build log 2026-11-23, "Laptop Debug crash fixed")
- Inbox WARP on the main PC reports RT tier 1.1 / SM 6.8, so it counts as "supported" (plan D16); the WARP NuGet
  package (1.0.8+) supports DXR 1.1 → a CI path tracer smoke test is possible.
- Raster baseline: GPU 0.35 ms (9070 XT) vs 0.9 ms (laptop) ≈ 2.6×, FFT passes ≈ 3.5×; the main PC is CPU-bound at
  this point. (2026-11-23, "M0 task 13, round 2")

### RC-0 – 2D radiance cascades toy (main PC)
- RC's cost **does not grow with the number of lights; it drops** (17.7 ms at 2 lights → 9.4 ms at 1,000), because
  rays stop at the first hit and marching costs the marched length. (2026-11-26, "RC-0 step 7.1")
- The bilinear fix costs **≈ 4× per cascade, independent of the scene** (4 marches per texel). (2026-11-26, "step 7.4")
- t0 rule: leaks appear exactly on the interval rings when t0 is too big; cause = angular undersampling (ray gap at an
  interval end ≈ tEnd · 2π / N, the same in every cascade). **Rule: t0 ≈ half the smallest feature.** The developer's
  intuition ("the cascade jumps get bigger") was right where Claude's first answer was incomplete. (2026-11-26,
  "step 6 round 6.3")
- Bias near walls: lit side 2 px (= c0 spacing), far side 4–5 px (= c1 spacing), caused by **probes inside geometry**
  blended into open pixels; same with the fix on or off. The 3D answer is probe relocation / zero weights (as DDGI).
  Screenshots `rc0_bias_fix_off.png` / `rc0_bias_fix_on.png`. (2026-11-26, "step 7.3")
- The last cascade is nearly free (starts outside the canvas) → fewer cascades would do; knowledge.md's "c5 costs
  most" prediction was wrong and was corrected.

### M1 – acceleration structures (main PC)
- TLAS build 0.023 ms for the normal scene, 0.35 ms for 40,000 instances; helmet BLAS 1.72 MB for 15,452 triangles
  ≈ 117 B per triangle. (2026-11-29, "M1 tasks 7–9 done")
- Radeon Raytracing Analyzer only dumps TLASes that rays actually traverse (capture empty until the first RayQuery);
  RRA 1.10 hangs on captures from a newer driver → use the matching suite. (2026-11-30, "M2 round 2c")

### M2 – RayQuery debug views
- Traced depth − raster depth < 1 mm over the whole helmet, including image edges. (2026-11-30, "M2 round 2c")

### M3 – RGB reference path tracer (Cornell box)
- White furnace: with a bounce cap, concave creases go dark (paths still bouncing add 0); at 1 bounce the furnace
  image is ambient occlusion; at 256 bounces the helmet is essentially invisible. (2026-11-30, "M3 round 3c")
- NEE vs BSDF-only: same image (region means within 0.34 %), **4–10× lower noise** (std 4.7–9.0 vs 22.7–47.6 at ~70
  spp). One-sided emitters remove the firefly halo, room 2–4 % darker. (2026-11-30, "Checkpoint 4c+")
- MIS (power heuristic) vs BSDF-only: means within 0.4 % at 24k/30k spp; noise std 4–10 vs 32–51 at ~85 spp.
  Screenshots `PathTracing/Cornell/cornell_mis_compare.png` etc. (2026-11-30, "M3 round 4d: pieces 2 + 3")

- Env NEE + MIS (laptop, RTX 3070 Ti Laptop): unbiased vs BSDF-only (converged means within 0.03/255 at 18k / 9.7k
  spp); white furnace vanishes with env NEE on and off (≤ 0.33 %, 64 bounces). Cost ≈ 1.9× per sample (405 vs 216
  spp/s, 1852×941, Cornell box), noise per sample only ≈ 13 % lower in the Cornell box (sky enters through the front
  only) → env IS pays off in open, sun-lit scenes, not in closed rooms. (2026-12-06, "M3 round 5c-2b DONE")
- Double-sided emitters (S0 1a, laptop): Walter Globe, sky off, overhead light ticked double-sided; NEE on (2460 spp)
  vs BSDF-only (616 spp), 32² block means of the 8-bit captures: whole panel 22.40 vs 22.01, back wall above the light
  (lit only by its back side) 191.9 vs 190.9. The small uniform offset is the noisier image's: the tonemap is concave,
  so noise lowers the mean of tonemapped pixels (Jensen); a side-rule mismatch would cost that wall tens of levels.
  Screenshots `PathTracing/S0/s0_1a_walter_doublesided_nee_{on_2460spp,off_616spp}.png`. (2026-12-10, "S0 task 1a DONE")
- Textured emitters (S0 1b, laptop): DamagedHelmet, sky off, emission = factor × texture(uv) at the hit AND at the NEE
  point; NEE on (27,503 spp) vs BSDF-only (22,380 spp) over the helmet: 6.19 vs 6.18 /255, max 32² block 0.15. An
  unequal-spp run (169 vs 22,380) showed a 0.31 offset: compare A/B at similar, high spp. Uniform-by-area light picking
  is noisy on a mostly black emissive texture (lamp dots): a reason for power-weighted light sampling later.
  (2026-12-10, "S0 task 1b DONE")

### SKY (Hillaire 2020 atmosphere)
- Reference check: Hillaire 2020 Table 1 (PDF p. 3) prints Mie absorption σma = 4.40·10⁻⁶ /m, but his reference code
  (`SetupEarthAtmosphere`: extinction 4.440, scattering 3.996) and Bruneton 2017's demo (β 5.328·10⁻³ / 1.2 km,
  albedo 0.9) both give 0.444·10⁻⁶ /m. EV follows the code (two independent sources agree + the numbers add up).
  `SampleMedium` matches §4's formulas at 10 heights to 1.7·10⁻¹⁸. (2026-12-07, "SKY-1a DONE")
- Where Hillaire's Earth values come from (checked by hand against Bruneton 2017's `demo.cc`, 2026-12-07; moved here
  from the code comments): Rayleigh = kRayleigh / λ⁴ = 1.24062·10⁻⁶ / λ⁴ (λ in µm) at 680 / 550 / 440 nm gives
  5.802 / 13.558 / 33.100 ·10⁻⁶ /m; Mie σt = kMieAngstromBeta / kMieScaleHeight = 5.328·10⁻³ / 1.2 km = 0.00444 /km
  (Ångström α = 0, so grey), σs = 0.9 · σt (kMieSingleScatteringAlbedo); ozone = kOzoneCrossSection (233 K, Bremen IUP
  "o3spectra2011") × kMaxOzoneNumberDensity (300 Dobson units over the 15 km tent area); how Bruneton's spectrum became
  Hillaire's 3 RGB ozone numbers is not stated in either code. Tent 10–25–40 km: Bruneton's "approximate profile" from
  an atmospheric chemistry course PDF (demo.cc lines 242–245). Top of the atmosphere: Hillaire 6460 km ("contain 99.99%
  of the atmosphere medium", Kármán line), Bruneton 6420 km. LUT size 256×64: Bruneton `constants.h`. Bruneton &
  Neyret 2008 is named by Hillaire §4 as the model's origin; its own values are not checked.
- Transmittance LUT (256×64, 40 equal segments, midpoint): max |ΔT| = 0.0028 vs a 20 000-step integral at 9 texels.
  Sample position inside a segment matters for the fast-falling haze: zenith Rayleigh+Mie+ozone τ_R start +24 %,
  0.3 (Hillaire's constant, tuned for his non-linear t² segments) +7 %, midpoint −1.6 %. Zenith T from the ground
  (0.940, 0.866, 0.760), horizon (0.099, 0.0085, 2·10⁻⁵): the red sunset in one row. (2026-12-07, "SKY-1b DONE")
- Multiple scattering LUT directions (SKY-2a): 8 × 8 stratified cell centres, cos θ = 1 − 2v, φ = 2πu (pole +y; Hillaire
  uses +z and acos). Every cell = 4π/64 sr exactly; the check view (mean d.y²) gives 0.328 vs 1/3 for a perfect sphere,
  and 0.5 for the naive θ = πv (poles oversampled). Cheap, visible test for a sphere-sampling bug. (2026-12-07, "SKY-2a DONE")
- Multiple scattering per-ray march (SKY-2b): integrating each segment exactly, (1 − e^(−σt·dt)) / σt instead of dt,
  matters with 20 segments: f_ms at the ground blue 0.246 vs 0.297 (+21 %) with σs·dt, so the series factor
  1/(1 − f_ms) 1.33 vs 1.42 (+7 % multiple scattered blue). Hillaire recommends it (§5.5.3, after eq. 8; code "MSint").
  Also found: [H]'s LUT row 0 sits at 1 km (`saturate(uv.y + 0.01)` adds km to a 0 … 1 fraction) while §5.5.2 reads it
  as 0 km; EV uses max(v · 100 km, 0.01 km). Python reference, not a GPU measurement. (2026-12-07, "SKY-2b DONE")
- Ground bounce in Ψ_ms (SKY-2c): a grey ground of albedo 0.1 ([B17]; [H]'s Earth preset uses 0) makes Ψ_ms at the ground
  with the sun overhead (0.0218, 0.0275, 0.0385) instead of (0.0057, 0.0115, 0.0224): red ×3.8, blue ×1.7. So the
  albedo choice matters more than the order count. Only into L₂, as [H]. Python reference. (2026-12-07, "SKY-2c DONE")
- Sky view march (SKY-3b, planned values): at the horizon towards a sun 30° up, single scattering is ~73 % of the blue
  radiance and nearly all of it comes from the first ~100 km of the 1130 km ray (throughput). [H]'s Ψ_ms read
  (fromUnitToSubUvs) sits ≈ 0.03 texel off the exact inverse of its own LUT mapping; EV uses the exact inverse.
  Python reference + the board's JS port, not a GPU measurement. (2026-12-08, "SKY-3b issued")
- Aerial perspective (SKY-5a, planned values, sky5_ref.py): squared slices put slice 5 at 0.945 km, slice 10 at 3.445 km
  and slice 31 at 31.0 km (1 km per slice unit); 20 km of air from 200 m up has T = (0.828, 0.712, 0.486), mean 0.676,
  so the one-alpha blend lets blue from the surface through 1.4× too much at that distance. At scale 1 EV's farthest
  water (~1 km) gets a ≈ 0.02. GPU readback (froxel just above the horizon, scale 20): a = 0.0199 / 0.0698 / 0.326 /
  0.435 at slices 5 / 10 / 25 / 31 vs 0.0204 / 0.0720 / 0.342 / 0.462 for sea-level air (the ray rises into thinner
  air). The horizon artefact is the scene, not the AP: an ~8 px dark band where the 1 km ocean ends before the true
  horizon, plus specular aliasing; AP lowers the far-water pixel noise by ~25 %. (2026-12-08, "SKY-5a DONE")
- Rebaking the environment when the sun moves (fix B, laptop RTX 3070 Ti): worst frame after a sun change 339 ms
  (synchronous) to 60–95 ms (async compute, CPU waits gone) to ~16–19 ms (specular prefilter: 1 sample at roughness 0,
  1024 instead of 4096 elsewhere, 16× less work, max display error 0.018) to ~5–12 ms (two persistent texture sets,
  build start 9 ms to 0.2–0.6 ms CPU). Matters for a moving sun (SKY-6) and the PT's environment importance map,
  which is rebuilt in the same frame. (2026-12-08, build log "Fix B phase 1: tests" … "Fix B phase 2: tests")
- Sky vs references (SKY-6b, numpy port of EV's sky shaders; scale-free: L_sky / E_sun at the ground, 1/sr). (1) A
  brute-force Monte Carlo of EV's own medium (all orders, Lambert ground 0.1) agrees within 3 % at the zenith and away
  from the sun, 2–6 % low 10° up at the side, and 5–12 % low 45° up towards the sun (red most: 0.889 at 61.4°, 0.875
  at 30°): Hillaire's isotropic multiple scattering (§5.5) loses the Mie forward peak of the 2nd+ bounces. (2) Mitsuba
  3.9.1 `sunsky` (Hosek–Wilkie): EV's colors and sky shape sit at turbidity ≈ 2 (zenith blue/red at 61.4°: EV 6.16, T 1
  7.30, T 2 5.59), but EV's sky is ≈ 0.5× as bright relative to its sun (zenith green 0.0154 vs T 1 0.0262, T 2 0.0319;
  Mitsuba spectral at 550 nm gives the same 0.028, so not an RGB quirk). EV's air is very clean (Mie depth ≈ 0.005);
  single Rayleigh alone ≈ 0.011. Near the horizon EV is warmer (blue/red 2.3 vs 2.5–2.9). (3) The port = the GPU:
  4 panorama texels at the same sun agree within 0.3 % per channel (LUT interpolation included). (2026-12-10, build log
  "SKY-6b"; figures `Resources/Screenshots/PathTracing/Sky/sky6b/`)

### M3 step 6a (GGX BSDF evaluation)
- White furnace of EV's glTF BSDF (directional albedo, base color 1): GGX metal never exceeds 1 and loses energy with
  roughness (single scattering: 0.999 at r 0.2, 0.698 at r 0.7, 0.307 at r 1.0 at normal view). The glTF mix
  diffuse × (1 − F(ωo·h)) gains energy for smooth plastic at grazing views (r 0.2, cos θo 0.15: 1.349); the raster has
  the same mix. Candidate fix later: albedo scaling (Kulla & Conty 2017). (2026-12-11, build log "M3 step 6a DONE")
- Height-correlated Smith G2 vs the raster's separable Schlick-GGX (k = α/2): at α 0.5, cos θi 0.5 the raster is
  10–20 % darker at grazing views (cos θo 0.3: 0.505 vs 0.625). (2026-12-11, S10 board card 5b)

### M3 step 6b (GGX sampling: VNDF spherical caps + lobe pick)
- Same average, much less noise: in the gold Cornell scene (r 0.2 / 0.7) at equal time (90 s), NEE on vs off agree
  within 0.4 of 255 everywhere, and match 6a within 0.5. Patch std with NEE off: back wall 11.0 to 4.4, r 0.2 sphere
  19.1 to 3.1. 6a's sparks on the r 0.2 sphere (glossy f·π weights) clipped in 8 bits and pulled its mean down (22.5
  vs 32.1); with VNDF sampling the weights stay near 1 and that undershoot is gone. White furnace: the r 0.7 sphere
  158 in 6a and 6b. (2026-12-11, build log "M3 step 6b DONE")
- Sampler check without a GPU: the share of VNDF picks above the surface equals ∫PdfBsdf over the hemisphere within
  0.0005 in 5 cases (plastic / gold, r 0.1–1.0, θo 0–70°); a sharp lobe needs a fine integration grid (a coarse one
  read 0.857 for r 0.1). This is M3-ref (a) done in Python. (same entry)

### M3 step 6c (material textures + normal maps)
- Raster vs PT on the Damaged Helmet under one HDR sky: the raster looks bluer and flatter. Its irradiance map lets
  the whole sky reach every point (only baked AO); the PT traces the helmet blocking its own sky. A figure pair for
  "what a path tracer adds over IBL". (2026-12-12, build log "M3 step 6c DONE")
- Shading-normal energy gain: in the white furnace 0.25 % of the helmet's pixels are brighter than the sky (max 205
  vs 180 of 255), only on panel seams, and almost as many with the normal map off (4,545 vs 4,714). So smooth vertex
  normals at sharp edges cause it, not normal mapping (Veach 1997 ch. 5 on shading normals). Candidate fix later.
- The leak guard (D2: end a bounce below the geometric normal) is 2–4 % faster and changes nothing visible: helmet
  ~360 vs ~345 spp/s, Sponza atrium 18.7 vs 18.3 (wide) and 18.3 vs 17.9 (grazing view), images within 0.1–0.6 of 255.
- Decision: base color = factor × texture (glTF §3.9.2, MTL), where EV's raster replaces the factor; Sponza's
  Kd 0.588 then darkens its walls in the PT, by spec.

### M3 glass step, round 6d (smooth glass + delta lobes)
- The developer's Fresnel/refract/sampler match independent formulas to ~1e-14 (Python port, 100k random cases);
  a closed glass ball returns exactly 1 in a CPU furnace (the 1/η² and η² weights cancel per enter/exit pair).
- GPU furnace: the glass balls are ~2/255 darker than their surroundings at MaxBounces 16 and vanish at 64. Glass
  makes paths longer, so a fixed bounce cap loses energy first through glass: a measured argument for Russian roulette
  (step 7). UseNee on = off within 0.1/255 incl. the caustics, so the delta-lobe MIS rule (weight 1 after a specular
  bounce, flag reset at the next opaque bounce) is unbiased.
- Limitation: caustics behind glass come only from bounce rays (NEE is blocked; point lights never cast them), so
  they converge slowly under small lights. MNEE (Hanika et al. 2015) planned as an optional milestone; the biased
  "transparent shadows" shortcut was considered and rejected (it breaks the UseNee A/B equality). (2026-12-13)

### M3 glass step, round 6e (tinted glass, Beer–Lambert)
- Decision: the medium of a run is found from the surface side, not a medium stack: glass lies behind every front
  normal, so a back-face hit ends a run inside it and absorbs over `info.t` with that instance's tint. Enough for
  closed, non-nested glass (EV's scenes); pbrt's per-ray `MediumInterface` would be needed for glass in glass.
- Decision: glTF's default attenuationDistance (infinity) is stored as 0 = no absorption, so scene files (JSON) and
  the editor never carry an infinity; `thicknessFactor` (a raster hint) is ignored because the tracer measures the
  real path. Build log "round 6e issued". (2026-12-13)
- Decision (the developer's own catch at review): absorb only on instances with transmission > 0, as glTF's volume
  extension requires; otherwise an opaque single-sided back face with a stray distance would tint a run through air.
- Verified: A matches T = c^(t/d) to 7e-18 and runs multiply (T(a)·T(b) = T(a+b), so one factor per back-face hit is
  exact); UseNee on = off within 0.1/255 incl. the tinted caustics; the white furnace is unchanged from 6d. Lesson:
  both minus signs of Beer–Lambert were missed once (σa = −ln c / d, T = e^(−σa t)); an end-point check (t = d must
  give c) catches either. Build log "Round 6e DONE". (2026-12-13)

### M3 glass step, round 6f (rough glass, Walter 2007)
- Decision: rough glass is sampled only (VNDF facet, then the smooth-glass step on that facet), with no NEE at the
  glass vertex, so the next light keeps MIS weight 1 as after 6d. NEE + MIS through rough glass (needs f and pdf on
  their own, with the generalized half vector) stays a possible later improvement; the Walter Globe reference itself
  renders with NEE and MIS off.
- Finding: with VNDF sampling the full rough-dielectric f·|cos|/pdf (pbrt-v4 `DielectricBxDF`) reduces to the smooth
  weight × G2(ωo, ωi)/G1(ωo) for both lobes; checked numerically to 7e-16 over 20,000 random samples (scratchpad
  `check6f.py`). Single-scattering loss at one hit: < 0.1 % at roughness 0.1, up to ~7 % entering / ~20 % leaving at
  0.5, 11–59 % at 1.0 (table in build log "round 6f issued"): expect the white furnace to show it.
- Decision: smooth path when α < 1e-3 (pbrt-v4 `EffectivelySmooth`), so roughness-0 glass stays an exact delta;
  EvalBsdf's opaque clamp (roughness ≥ 0.04) must not apply to glass. Build log "round 6f issued". (2026-12-14)
- Verified: the developer's sampler's mean weight equals a brute-force sphere integral of Walter's f·|cos| to the
  third decimal in 4 cases (unbiased for the model); UseNee on = off within 0.1/255; the white furnace shows the
  single-scattering loss where predicted (0.5 ball ~8 % dark, ~18 % at the rim; 0.15 ball vanishes). Lesson: the
  side test must READ the coin's choice and compare it with the side of n (first tries overwrote the choice).
  Figures: `S12/s12_6f_rough_nee_on_29k.png` next to `s12_6d_glass_cornell_nee_on_14k.png`; Walter Globe + Cornell
  Box 2026 first looks. Build log "Round 6f DONE". (2026-12-14)
- Finding (M3 step 7, Russian roulette, q = min(1, max(β · etaScale)) from pass 2, pbrt-v4): same image, less time.
  Laptop 3070 Ti, Release: check_glass_cornell 6.31 vs 3.57 ms per frame (1.77×), 9 regions equal to 0.1/255;
  Cornell 2026 14.91 vs 8.95 ms (1.67×), within 0.5/255 (noise). MaxBounces raised 16 to 64 at no average cost.
  Correction: the white-furnace box interior (172 vs sky 180) is NOT the bounce cap (256 = 64): open question.
  Lesson: an on/off A/B can't catch a roulette that never fires (B returned the stub's 1.0); time per frame can.
  Figures `S13/s13_rr_{off,on}_glass_cornell_*`, `s13_rr_{off,on}_cornell_2026_*`. Build log "M3 step 7 DONE".
  (2026-12-14)

### GI track research
- Surfel radiance cascades: no paper exists; only SRC-DGI (BUAS student project 2025, Vulkan/Slang) → candidate C3.
  (2026-12-01, "GI track: surfel radiance cascades researched")
- No published RC, DDGI, surfel, ReSTIR or NRC numbers on an RX 9070 XT or RTX 3070 → candidate C1.

## 3. Decisions worth explaining in the paper (with the reason)

| When | Decision | Why |
|---|---|---|
| 2026-11-18 | D2: inline RayQuery in compute first, DXR pipeline later | Simpler to learn; shared `.hlsli` code keeps a later DXR/SER port open |
| 2026-11-18 | D9/D10: hero wavelength sampling, 4 wavelengths in a float4; Jakob–Hanika RGB → spectrum | Spectral water (dispersion, absorption) is the original motivation |
| 2026-11-18 | D14: one CUDA-style source built as HIP (AMD) and CUDA (NVIDIA) DLLs | Main dev PC is AMD; vendor-only SDKs stay optional |
| 2026-11-18 | D15: SHaRC first, then an own NRC | Learn the update/resolve/query shape on a simple cache before the neural one |
| 2026-11-22 | Scope change: from "ocean renderer" to "learn + fairly compare real-time GI" | The developer's new goal; ocean items kept but off the critical path |
| 2026-11-22 | G5: counter-based, replayable RNG from M3 | Reproducible runs; ReSTIR PT random replay needs it |
| 2026-11-22 | Reprojection texture shared by all temporal passes | Same history decisions for every technique → fair comparison |
| 2026-11-30 | Ocean postponed until before M5; test scenes (Cornell, Sponza) first | The developer wanted rendered, checkable output first |
| 2026-12-02 | Two GI swap slots (bounce-1 source + path terminator), proposed | Screen-space RC and ReSTIR GI aren't queryable caches |
| 2026-12-08 | SKY-4a: the Hillaire sky baked into an equirect panorama, then the HDR path (cube, IBL, importance map); no sun disk in the bake; debounced (8 still frames) | One environment path for both skies, so they can't drift apart; the sun is its own light with NEE + MIS, so a baked disk would count it twice; the specular convolution is too costly per frame |
| 2026-12-08 | SKY-4b: the PT's sun = E/Ω × T, ONE T per frame (camera height, sun's centre direction); pdfs + MIS weights unchanged; HDR sky keeps T = 1 | Scenes span metres, the air's scale height is 8 km, so T is the same for every hit (< 1 % at a 5° sun); T dims the light but not the disk's solid angle; earlier HDR A/Bs stay valid |
| 2026-12-08 | SKY-5: aerial perspective as [H]'s 32³ camera volume (squared slices, mean T in alpha, one blend), raster only; a "Distance scale" (1 … 32) reads the scene as N × bigger, camera height included; 1 km per slice (not [H]'s 4) | EV's visible ocean ends at ~1 km (far plane 1000 m), where real air dims blue by only ~4 %, so physical AP would be invisible (developer's choice: the knob, like Unreal's view distance scale); scaling the height too keeps the geometry similar (else the march hits the planet early); 32 km reach is enough at scale ≤ 32 |

## 4. Events and timeline (short)

- 2026-11-18 research report + 18 decisions; branch `path-tracing`.
- 2026-11-19 → 11-23 M0 done (Agility SDK, RenderCaps, panel, baselines).
- 2026-11-23 → 11-26 RC-0 (2D cascades) built and measured.
- 2026-11-26 → 11-29 M1 done (BLAS cache, TLAS per frame, AS in the render graph).
- 2026-11-29 → 11-30 M2 tasks 1–2 (runtime DXC, RayQuery debug views); ocean tasks postponed.
- 2026-11-30 M3 steps 1–4 (accumulation, bounces, white furnace, Cornell box, NEE, MIS).
- 2026-12-01 surfel RC researched, M9c-rc added. 2026-12-02 PAPER milestone + this file added.

## 5. Lessons learned (the developer's struggles and insights)

- HLSL is case-sensitive: `Albedo` (constant 0.7) vs `albedo` made the white furnace fail. The furnace caught it at
  once, which is why closed-form tests are worth writing. (M3 3c)
- MIS: swapping the two pdfs in `PowerHeuristic` gave ≈ 2× direct light; using `bsdfPdf == 1.0` as a "camera ray"
  marker was fragile; a NaN guard that returns 0 when EITHER pdf is 0 breaks the (1, 0) case. (M3 4d)
- RC-0 t0 experiment: predict first, then look; the prediction ("bigger jumps") pointed to angular undersampling.
- Env importance sampling (M3 5b + 5c-1): the same unit slip twice, `sin(v)` with v in uv units instead of
  sin(π·v), and the same precedence slip as 4d (`/ 2.0 * Pi`). An inverse mapping that "lands in [0, 1]" can still be
  half a turn off (`(atan2/π + 1)·0.5`). What caught them: **round-trip debug views** (sample → pdf → ratio to the
  inverse's pdf, coloured green/red/blue) that turn a silent pdf bug into a visible colour pattern. (build log
  2026-12-06, "M3 round 5c-1 DONE")
- MIS conditions: the "weight 1" side must be the exact negation of the NEE side's condition. `!a && b` instead of
  `!a || b` (De Morgan) passed the furnace with NEE on and would only fail in the NEE-off A/B. (M3 5c-2b)
- Participating media (SKY-1a): extinction = ALL scattering + ALL absorption; leaving out the aerosols' absorption is
  silent. The density check view could not show it, because the error came out as a NEGATIVE value that the texture viewer shows
  as black (same lesson as 4c+: right picture, wrong value). The first fix then mixed a ground coefficient with a
  height-scaled one (`MieExtinction − mieScatter`), right at h = 0 only: **check a second point**, and only add or
  subtract quantities at the same height. (build log 2026-12-07)
- Heights and units (SKY-2b/2c): a height is the distance from the planet's centre (`length(p)`), never one coordinate
  (`p.y`), and the up vector belongs to each point. A unit check per term would have caught `× rayLength` on the ground
  term (surface terms carry no length; air terms do): it made the 100 km row 1000× too bright. (build log 2026-12-07)
- Teaching format v1 (2026-12-07, after a questionnaire): the developer asked for the big picture first, a list of every
  helper the skeleton adds, and folded spoilers. First round in it (SKY-2c): 2 review rounds, no code asked for.
- LUT parameterization (SKY-3a): the piecewise latitude mapping hid two bugs that a full image would not show:
  swapped endpoints (rows packed at the zenith) and β for π − β (both ≈ 90° at sea level, 0.2° off). What caught them:
  **plug in both endpoints, and check that the two halves agree at the seam** (v = 0.5). The vector part: sin/cos
  swapped, cos of a length, sin² instead of sin; caught by the θ = 0 and θ = 60° checks. (build log 2026-12-08)
- Teaching format v1.4 (SKY-3a): text-only derivation steps lost the developer; a tool card with a worked example on
  other numbers + one interactive figure per derivation stage made it click ("a breakthrough"). (build log 2026-12-08)
- Splitting an angle into axes (SKY-4a, uv to direction): 5 tries; divided by cos instead of multiplying, sin and cos
  on the wrong axes (the textbook circle starts on +x, PanoToCubemap's starts on −z), minus signs lost. What fixed it:
  one rule, **the axis you start on gets the cos, the axis you turn towards gets the sin; negative axes get the minus**,
  plus an endpoint table (0°/90°/180°/270°). The φ = 90° check catches all three at once (the whole length lands on
  one axis). A round-trip error image (× 100) then confirmed it, with a bake counter to rule out "black = never ran".
  (build log 2026-12-08)
- Shader rules met in SKY-4b: cbuffer values are read-only (DXC "const-qualified type"), so a scaled light goes in a
  local; compute shaders have no derivatives, so `SampleLevel(…, 0)`. A test trap: an ocean-only scene has no TLAS and
  the path tracer pass is skipped without a message, so "black whatever I do" was the scene, not the code. A flat
  debug color (every pixel = T) compared with precomputed numbers checked the new term before it touched the lighting.
  The developer also caught a misleading name (`SunAltitude` held the camera's height). (build log 2026-12-08)
- A false NaN alarm (SKY-4c): exact (0, 0, 0) pixels in 8-bit screen captures at a −1° sun were read as NaN. Marker
  builds of the tonemapper (input NaN/∞, negative, output NaN, output rounds to 0, then +0.1 lift) showed finite,
  very dark values on the horizon row instead: a filmic curve with slope ≈ 0.33 near 0 sends ~10⁻⁵ inputs to 0 / 255.
  Lesson: black is not evidence of NaN; prove it with a marker that only a NaN can trigger, and probe the whole chain
  down to the display (the tonemapper was missing from the first list of stages). (build log 2026-12-08)
- Aerial perspective (SKY-5a): the slice mapping and its inverse failed on units and order, not on ideas: × 32 twice
  after a rename, the slice math pushed into the march (the march should only speak km), and in the near fade the
  read point computed before it was clamped (the fade counted twice). A blend with alpha 0 looked "a bit better" (haze
  added, nothing dimmed), so a plausible picture again hid a wrong value. The first 3D UAV also exposed an engine bug
  (`Texture::CreateViews` made a 2D-array view for every texture with depth > 1). And clear air at scale 20 (20 km,
  mean T ≈ 0.68) gives a soft fade, not a fog: the visible seam comes from the sky pixel behind the water holding
  hundreds of km of air. (build log 2026-12-08, "SKY-5a DONE")
- Time of day (SKY-6a): the hard part was orientation, not math. The frame (E, M, P) only clicked after layers from
  concrete to abstract (Earth, the sky ball, standing in NL, then the frame) and one end-point test per message; the
  mistakes were angle vs length (atan2, `sin(P)`), latitude/longitude used in the wrong blank, sin/cos swapped between
  the start and towards axes, and one variable holding a sine but named after the angle. Result checked at 5 points
  (June noon 52° N = 61.44° south). (build log 2026-12-09, "SKY-6a DONE")
- glTF emitters (S0 1a): a null check that guards one line doesn't guard the next. The strength multiply was added
  below the guarded color read and dereferenced a missing material twice; naming the condition once fixed it.
  The two emitter code paths use two normal conventions (the hit's normal is already turned towards the ray, NEE's
  light normal isn't), so only NEE needs |cos θ_light|. (build log 2026-12-10, "S0 task 1a DONE")
- Textured emitters (S0 1b): a rename-only cleanup dropped one barycentric term (b2 · t2); the uv-as-color view finds
  that in one look (per-triangle patchwork instead of smooth uv islands). Two barycentric conventions meet in NEE
  (the sampler's weight1..3 for P0..P2 vs RayQuery's (b1, b2) for corners 1 and 2); mapping them was the confusing
  part. (build log 2026-12-10, "S0 task 1b DONE")
- GGX sampling (M3 6b): the pdf to divide by is the pdf of the whole sampling process (lobe coin × each lobe's pdf,
  summed), because either lobe can produce the same direction. The developer's own words: "if only specular counts
  … it wont add up to 1 anymore". The hard part was not the code but finding the pieces: a formula shown only inside
  an interactive step card, and terms (VNDF, D(h), 1/sr) used before they were defined; context rated 2/5. That led
  to the teaching format v1.18 (formulas as text, a words card, links to where each piece is). Code slips: HLSL has
  no references (`&`), `RandomFloat(rng)` vs `rng`, multiplying by the pdf instead of dividing. (build log
  2026-12-11, "M3 step 6b DONE")
- Measuring on a laptop (systems refactor, 2026-12-16): per-pass raster times scale with the viewport (reading the
  pass list after dragging the panel up halves them), so per-pass comparisons need the same viewport; frame + GPU
  totals at a fixed viewport are the gate. The RTX 3070 Laptop GPU idles at 64 °C and thermal-throttles within ~1 min
  of load (1635 to 915–1365 MHz), so log `nvidia-smi` clocks + throttle reasons next to every number. The refactor
  itself (12 steps, code moved with the same names and bodies) kept the atrium image bit for bit at every step.
  (build log "Systems refactor", plan §11)
- To add when each milestone ends: the Patroni "Where I struggled" cards.

## 6. Figures already captured

| File | Shows | Milestone |
|---|---|---|
| `T:\Projects\DX12\Resources\Screenshots\rc0_bias_fix_off.png`, `rc0_bias_fix_on.png` | RC-0 bias vs reference, with and without the bilinear fix | RC-0 |
| `Resources/Screenshots/cornell_onesided_compare.png`, `cornell_ceiling_before_after.png` | NEE vs BSDF-only; one-sided vs two-sided emitters | M3 4c+ |
| `T:\Projects\DX12\Resources\Screenshots\PathTracing\Cornell\cornell_mis_compare.png` (+ `_85spp`, `_24kspp`, `_sky`) | MIS vs BSDF-only at low and high spp | M3 4d |
| `Resources/Screenshots/PathTracing/Sun/cornell_sun_nee_0.27deg`, `_5deg`, `cornell_sun_mis_20deg_nee_on`, `_bsdf_only` | Sun as a cone light: disk size changes shadow softness, not brightness (f·L·cos/p = f·E·cos); sun NEE + MIS vs BSDF-only agree within 0.15/255 at 20° (build log 2026-12-06 5d-2b) | M3 5d |
| `Resources/Screenshots/PathTracing/Sky/sky4b_pt_sunset_strip` (+ the five `sky4b_pt_sun*deg`; laptop) | The PT sun through the air: white at 30°, orange at 2°, skylight only below the horizon; blue falls first (SKY-4b, build log 2026-12-08) | SKY-4b |
| `Resources/Screenshots/PathTracing/Sky/sky5_sun30_scale20_ap_on` / `_off`, `sky5_sun5_scale20_ap_on` / `_off` (+ `_horizon_x4`; laptop) | Aerial perspective at Distance scale 20: far water pale blue at a 30° sun, warm at 5°; the ~8 px dark band at the ocean's far edge is the scene (build log 2026-12-08 "SKY-5a DONE") | SKY-5a |
| `Resources/Screenshots/PathTracing/Sky/sky6b/sky6b_sun{61_4,30}_{ev,t1,t2,t3}_{same,colors}.png` (+ `shot.png` = the whole sheet, scripts beside them; laptop) | Fisheye skies: EV (port) vs Mitsuba sunsky T 1/2/3 at one exposure and colors only, 61.4° and 30° sun (build log 2026-12-10 "SKY-6b") | SKY-6b |
| `Resources/Screenshots/PathTracing/S0/s0_1a_walter_doublesided_nee_on_2460spp` / `_nee_off_616spp` (laptop) | Walter Globe lit only by its overhead light made double-sided: the back wall above the light is lit by the back side; NEE on vs off agree (build log 2026-12-10 "S0 task 1a DONE") | S0 1a |
| `Resources/Screenshots/PathTracing/S0/s0_1b_helmet_visor_nee_on_27503spp` / `_nee_off_22380spp` (laptop) | DamagedHelmet's visor HUD from its emissive texture, sky off; NEE on vs off agree within 0.15/255 (build log 2026-12-10 "S0 task 1b DONE") | S0 1b |
| `Resources/Screenshots/PathTracing/S10/s10_6a_gold_metal_r02_r07_nee_{on,off}_90s`, `s10_6a_red_plastic_r05_r10`, `s10_6a_white_furnace_box` (laptop) | First GGX surfaces: gold metal at roughness 0.2 / 0.7, red plastic at 0.5 / 1.0, cosine-sampled (sparkly glossy lobe before 6b); NEE on vs off within ~1.5 % (build log 2026-12-11 "M3 step 6a DONE") | M3 6a |
| `Resources/Screenshots/PathTracing/S10/s10_6b_gold_metal_r02_r07_nee_{on,off}_90s`, `s10_6b_white_furnace_box`, `s10_6b_red_plastic_r05_r10` (laptop; scene `scenes/checks/check_ggx_gold.evscene`) | The same scenes with VNDF + lobe sampling: the sparkle gone at equal time, furnace smooth; pairs with the 6a files as before/after (build log 2026-12-11 "M3 step 6b DONE") | M3 6b |
| `Resources/Screenshots/PathTracing/Showcase/atrium_v1_evening_lamp` (~100 s), `atrium_v1_noon_sun_30s`, `atrium_v1b_evening_watch_mirror` (+ watch + mirror sphere, 213 instances) (laptop; scene `scenes/showcase/atrium.evscene`, settings in its README) | First showcase: Sponza + plinth with chess, globe, helmet; evening = the Walter area emitter as key light + skylight, noon = sun down the courtyard; all grey before 6c (build log 2026-12-11 "Showcase: the atrium scene") | after M3 6b |
| `Resources/Screenshots/PathTracing/S11/s11_6c_helmet_hdr_pt_36000spp` / `s11_6c_helmet_hdr_raster`, `s11_6c_helmet_white_furnace_40s` + `_furnace_above_sky_mask`, `s11_6c_atrium_{wide_night_90s,side_night_160s,chess_closeup_160s,helmet_front_160s,watch_helmet_mirror_160s}` (laptop; scenes `check_helmet`, `atrium`, night 00:30) | Textures + normal maps: raster vs PT helmet, the furnace with the shading-normal pixels marked, the atrium in color for the first time (build log 2026-12-12 "M3 step 6c DONE") | M3 6c |
| `Resources/Screenshots/PathTracing/S12/s12_6d_before_opaque_spheres_10k`, `s12_6d_glass_cornell_nee_on_14k` / `_nee_off_17k`, `s12_6d_furnace_16_bounces` / `_64_bounces` (laptop; scene `scenes/checks/check_glass_cornell.evscene`, night, Follow PC clock off) | Smooth glass: opaque vs glass spheres with caustics; UseNee A/B equal within 0.1/255 incl. the caustics; the furnace ball vanishes only once MaxBounces is high enough (glass paths are long: an argument for RR) (build log 2026-12-13 "6d verified by Claude") | M3 6d |
| `Resources/Screenshots/PathTracing/S12/s12_6d_chess_pawn_row_sunset_2015`, `_closeup_sunset_2015`, `_closeup_golden_1915` (laptop; scene `scenes/checks/check_sky_chess.evscene`, settings in the checks README) | Showcase: glass pawn heads under a golden-hour physical sky, the sunset refracted upside down, sun caustics on the board (still noisy: a figure for the MNEE limitation) | M3 6d |
| `Resources/Screenshots/PathTracing/S12/s12_6e_tint_nee_on` / `_nee_off` / `_furnace` (laptop; scene `scenes/checks/check_glass_tint.evscene`, night, Follow PC clock off) | Tinted glass (Beer–Lambert): amber + teal balls, darkest through the middle, tinted caustics; compare with `s12_6d_glass_cornell_nee_on_14k` (same camera, clear) (build log 2026-12-13 "Round 6e DONE") | M3 6e |
| `Resources/Screenshots/PathTracing/PointLights/cornell_point_I0.05_d0.25`, `_I0.2_d0.5` | Inverse square: same I/d² → same spot centre (136 vs 140 /255), the far light spreads wider (build log 2026-12-06 5d-3) | M3 5d-3 |

Tip for later figures: save the `.evscene` + seed next to each screenshot (or the EXR dump from M7 on), so the
final figures can be re-rendered at paper quality.

## 7. Open questions to answer before writing

- Format / venue and length (PAPER step 1).
- Which systems get a full implementation guide (C6).
- Laptop rows still missing for RC-0 and M1 (needed for C1's two-GPU story).
