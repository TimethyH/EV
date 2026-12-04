# Unified two-phase (water + air) fluid simulation, and whether EV could use it

Date: **2026-12-03**. Status: **parked**. The developer read this analysis and chose to focus on the path tracer.
Nothing here is in `plan.md`. Pick it up again only when the developer asks for it, after M5 (spectral water) at the
earliest.

Paper: Joel Wretborn, Alexey Stomakhin (both Wētā FX), Christopher Batty (University of Waterloo), *A unified
multi-scale method for simulating two-phase immiscible flows*, ACM TOG 45(6), Article 247, December 2026 (SIGGRAPH
Asia 2026). DOI 10.1145/3842566. PDF (21 MB, too big for WebFetch; download it):
<https://alexey.stomakhin.com/research/siggraphasia2026_unifluids.pdf>. Licence CC BY-NC-ND 4.0.

---

## 1. What the paper does (short)

**Problem.** VFX water at large scale goes from a smooth sheet (e.g. water flowing over a waterfall ledge) to spray
and fine mist as air tears it apart. The usual pipeline is a sharp interface solver (FLIP + level set) for the water
body, with *separate* spray, whitewater or bubble passes on top. These use different equations, which causes
"pops" at state changes, mass/momentum loss and inconsistent motion where solvers overlap.

**Idea.** One solver, one representation, for both regimes:

- **Two-fluid model.** Water ("submerged" phase *s*) and air ("ambient" phase *a*) each have their **own velocity
  field** on one shared staggered sparse grid. They share a single pressure *p* and exchange a coupling force
  (Eq. 1–4: two momentum equations, ∇·(φˢuˢ + φᵃuᵃ) = 0, φˢ + φᵃ = 1).
- **Only water is particles.** Particles carry real volume. The water fraction φˢ per cell is rasterized from them,
  and air is just the complement 1 − φˢ (no air particles, nothing to render for air).
- **Particle size is decoupled from the grid.** Instead of the usual trilinear PIC kernels + level set, they use
  **GIMP** (Generalized Interpolation Material Point, Bardenhagen 2004) box kernels: a particle's weight per cell is
  the *volume overlap* (Eq. 5–10). A particle can be smaller than a cell (spray) or larger, without over-filling cells.
- **Drag terms pick the behaviour per cell.** The coupling force is f = D·(uᵃ − uˢ) (Eq. 21). D blends:
  - **linear drag D^L** (Štrubelj & Tiselj 2011): very strong in resolved ("stratified") regions → water and air are
    locked together → clean sheet / surface (Eq. 22, 28, 29, relaxation time γ = 10⁻⁴ Δt);
  - **quadratic drag D^NL** (Wretborn et al. 2022): in dispersed regions → phases slip → spray, mist (Eq. 30);
  - **virtual mass D^VM**: limits relative acceleration, essential for stability at 1:1000 density ratio (and for
    light bubbles in water); split into implicit + explicit part (Eq. 31–34, ψ^VM = 0.5).
  - The regime indicator comes from two isocontours of φˢ: φ^R (fraction correction) and φ^UR (dispersed threshold,
    Eq. 25–27). Particles with φˢ(x_q) < φ^UR are "dispersed".
- **Strongly coupled pressure solve.** Because the coupling is linear in Δu, it goes *inside* the pressure
  projection. The 3×3 block system (Eq. 35) is block-diagonalized (Eq. 36–39, derivation App. B) and the velocities
  are eliminated (a **Schur complement**). That leaves **one SPD variable-coefficient Poisson system** for p
  (Eq. 40), solved with PCG + algebraic multigrid. Velocities are then recovered from Eq. 41–42.
- **Fraction correction (§6.2).** Raw φˢ has noise near 1 (clumping/gaps) that would drive fake flows at high density
  ratio ("spurious bubbling", Fig. 15). Fix: φˢ → distance field Φ = φ^R − φ̄ˢ, extend into solids (Eq. 18),
  morphological closing (Eq. 19), smooth remap (Eq. 20), redistance after each step. φ^R = 0.5.
- **Particle velocity update** = FLIP with ν = 0.95 (Eq. 45). Air: semi-Lagrangian advection (§6.7).
- **Extras:** particle **splitting** in dispersed regions (§7.1, Fig. 12, up to 50× particle count), spatially
  **adaptive** sparse grid (§7.2, App. A, OpenVDB-like buckets), distributed over machines (Wretborn et al. 2026
  partitioner).

**Algorithm 1 (per step):** advect → project particles out of solids → rasterize (φˢ, ρˢ, uˢ; Eq. 13–15, reflected
particles near solids Eq. 16–17) → fraction correction → classify dispersed → closure terms → explicit forces
(gravity, surface tension, explicit VM; Eq. 43–44) → coupled pressure projection → FLIP update.

**Rendering in the paper (§7).** No extra spray/bubble particles are ever added. Mostly they render particles or the
φˢ field directly. Geyser and barrel wave: particles above φ^UR → surface (ellipsoid surfacing of Lesser et al. 2022,
or a level set via Stomakhin et al. 2023) with a liquid shader; particles below → rasterized density volume rendered
as fog/smoke.

## 2. Numbers (Table 3, p. 21)

All on CPU: nodes with 32 physical cores and 256 GB RAM (some on 8–12 core machines).

| Scene | Particles | Cells | Voxel | Frames | Runtime | ≈ per frame |
|---|---|---|---|---|---|---|
| Waterfall (Fig. 1, 3 machines) | 277 M | 390 M | 25 cm | 445 | 18 h 41 m | ~2.5 min |
| Coastal cliffs (Fig. 2) | 56.9 M | 48.3 M | 30 cm | 600 | 34 h 21 m | ~3.4 min |
| Barrel wave (Fig. 11) | 200 M | 49.1 M | 15 cm | 400 | 21 h 21 m | ~3.2 min |
| Simple waterfall (Fig. 9b) | ~0.8–1 M | 2–12 M | 5 cm | 192 | 14 m – 2 h | 4–40 s |
| Bubble column (Fig. 14) | 592 k | 1.6 M | 0.25 cm | 481 | ~30 m | ~3.6 s |

Authors' claim: performance is comparable to a sharp-interface two-phase FLIP solver (Boyd & Bridson 2012). The
variable-coefficient pressure solve is no slower than the constant-coefficient one. Extra cost comes from
rasterizing more fields and the extra dispersed-indicator rasterization pass.

**Limitations they list.** Stratified interfaces are less accurate than sharp-interface (ghost fluid) methods, with
grid artifacts that higher-order interpolants or a 2× fraction grid fix (Fig. 10). Mild cell-crossing jitter near
non-axis-aligned boundaries for sheets thinner than h (Λ⁰ + N⁰ combo). Particle size is a *physical* parameter in
dispersed regions (changes drag). The splitting heuristics have no firm physical basis. Particle merging is unsolved
(existing methods lose mass). Adaptivity levels are prescribed by hand. Fraction correction is heuristic.

## 3. EV today vs what this needs

EV has a **Tessendorf FFT heightfield ocean** (JONSWAP spectrum, cascades, foam textures, rasterized clipmap,
`OceanRenderer/source/ocean_scene.cpp`) and the **DXR path tracer** (branch `path-tracing`). M5 (spectral water:
dielectric, absorbing + scattering medium, foam layer) is planned.

Missing for this paper: any particle or grid fluid simulation, GPU particle→grid transfers, a GPU linear solver
(PCG + a real preconditioner), sparse volumes, distance-field tools (redistancing, closing), and path tracing of
*heterogeneous* volumes (density grids).

**The FFT ocean can't join in directly.** A heightfield can't break or make spray. A sim box would have to be embedded
in the ocean with FFT velocities as boundary conditions. This is an open research problem; the paper's barrel wave
uses an analytic Stokes wave inflow instead.

## 4. What an implementation in EV would look like

**Not reachable:** the 400 m waterfall in real time.

**Realistic real-time "hero tank":** a dense grid of about 128³ (or 128×64×128), roughly 5 m box with ~4 cm voxels,
0.5–1 M uniform-size particles, all compute shaders. Scenes: dam break, a wave or jet hitting a rock, a jet breaking
into spray, a splash.

**In the path tracer:** resolved water (φˢ ≥ φ^UR) → surface (particles → SDF / level set, ray marched or meshed) with
the M5 water dielectric (refraction, Pope & Fry absorption). Dispersed particles → density grid → heterogeneous
participating medium (delta / ratio tracking) → white mist with sky light scattering through it. The sheet-to-mist
transition comes out of the sim, with no separate spray system.

**Safer variant:** bake the sim offline (CPU, own code; the paper's code is not public) and only *render* the cached
frames in the EV path tracer. This reuses M5 directly and makes a good portfolio piece.

## 5. Feasibility per part (1 = easy, 5 = very hard)

| Part | Score | Notes |
|---|---|---|
| 2D CPU FLIP prototype (one phase) | 1–2 | Textbook (Bridson 2015) |
| 3D GPU FLIP on a dense grid | 3 | P2G needs atomics: scatter as fixed-point `InterlockedAdd` or sort particles by cell and gather |
| Second (air) velocity field + semi-Lagrangian advection | 2 | Standard grid advection |
| GIMP box-kernel transfers (Λ⁰ / clamped Λ̃⁰ + N⁰) | 2 | Box–box overlap weights; GPU friendly |
| Closure terms D^L, D^NL, D^VM (Eq. 29–33) | 1 | Per-face formulas |
| Coupled pressure solve (Eq. 40) on the GPU | **4** | Core difficulty: variable-coefficient SPD Poisson; PCG + Jacobi works but converges slowly at 128³. GPU multigrid (geometric MG on a dense grid is easier than AMG) is a project in itself |
| Fraction correction (distance field, closing, redistancing) | 3 | Jump flooding or fast sweeping + morphology passes |
| Sparse adaptive grid, particle splitting, distribution | **5** | Production scale; skip |
| Rendering: surface + heterogeneous volume in the path tracer | 3–4 | Depends on M5's medium code; needs delta tracking + a density-grid majorant |
| Coupling with the FFT ocean | **5** | Open problem |

**Overall:**
- Full paper in real time: **1/10** feasible.
- GPU hero tank on a dense grid, path traced: **~5/10**. Months, not weeks; the pressure solver is the wall.
- Offline bake (CPU) + render in the EV path tracer: **~7/10**. Safest route, builds on M5.

Recommended order *if* it is ever picked up: after M5, as its own side track (like the Zorah track):
(1) 2D CPU single-phase FLIP → (2) 2D two-fluid with the closure terms + Eq. 40 → (3) 3D dense GPU single phase →
(4) two-fluid on GPU → (5) render surface + volume in the path tracer.

## 6. Why it is interesting for the math focus

- The **drag coefficient D** is a continuous dial: D → ∞ gives one shared velocity (ordinary variable-density
  FLIP), D small gives free slip. One number replaces a whole spray pipeline.
- **Eq. 35 → 36 → 40** is a Schur complement: eliminate the velocity blocks and one pressure system is left. Good
  F-exercise material (block matrices, SPD, why PCG applies).
- The render split (resolved → dielectric surface, dispersed → volume, decided by φ^UR) maps one-to-one onto M5's two
  parts (dielectric BSDF + participating medium).

## 7. Reading list (prerequisites first)

1. Robert Bridson, *Fluid Simulation for Computer Graphics*, 2nd ed. (2015): MAC grid, advection, pressure projection,
   PIC/FLIP chapters.
2. Zhu & Bridson 2005, *Animating sand as a fluid* (FLIP in graphics).
3. Boyd & Bridson 2012, *MultiFLIP for energetic two-phase fluid simulation* (the sharp-interface two-phase baseline).
4. Gao et al. 2017, *An adaptive generalized interpolation material point method* (GIMP weights, §3.3 interpolant
   requirements).
5. Wretborn, Flynn, Stomakhin 2022, *Guided bubbles and wet foam for realistic whitewater simulation* (quadratic drag).
6. Wretborn, Stomakhin, Batty 2025, *A unified multi-scale method for simulating immersed bubbles* (direct
   predecessor; same particle representation, weakly coupled Newton loop that this paper replaces).
7. Štrubelj & Tiselj 2011, *Two-field model with interface sharpening* (linear stratified drag).
8. This paper: §3–§6 for the method, Fig. 15–16 for why each part matters, Table 3 for scale.

## 8. Practical note

The PDF is 21 MB, over WebFetch's 10 MB limit. What worked on 2026-12-03: `curl` it to the scratchpad, then render
the pages to PNG with the Windows `Windows.Data.Pdf` WinRT API from PowerShell (no poppler/Python on this PC), then
read the PNGs.
