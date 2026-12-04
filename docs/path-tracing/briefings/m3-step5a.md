# M3 step 5a briefing (given 2026-12-03, repeat at the start of the next EV session)

Skeleton for step 5 is in (DXC-checked, C++ not built yet; Patroni not touched, another session was using it).

## What I added for step 5
| File | What it does |
|---|---|
| `env_importance.hlsl` (new) | Fills mip 0 of the **importance map**: each texel = average of 4 × 4 sub-samples. **Your TODO(human) is here.** |
| `env_importance_mips.hlsl` (new) | Each mip texel = average of its 4 children, down to 1 × 1. |
| `pt_common.hlsli` | `Texture2D<float> EnvImportance : register(t5)` (all mips), ready for 5b/5c. |
| `ocean_scene.cpp/.h` | 512 × 512 R32_FLOAT texture with 10 mips; graph pass **"Env Importance"** (runs only when the sky changes or you save the shader); t5 bound in both PT passes; panel line `Env importance map: 512 x 512, built N x`. |
| vcxproj | Both new shaders as None items (like `path_tracer.hlsl`). |

The C++ binding is in now, so rounds 5b–5d are **shader-only, with hot reload**. Rebuild OceanRenderer once (VS asks to reload
the EV-Engine project first). Reading: `knowledge.md` §3.8 "Environment-map importance sampling".

Insight:
- The map is built **from the same cubemap the path tracer samples**, not from the `.hdr` panorama → the map and the radiance
  can't disagree about which direction is which (the "direction convention mismatch" pitfall can't happen).
- Mips are **averages** (not sums): ratios between texels stay the same (all sampling needs), and the 1 × 1 mip = the average
  weight `w̄`, which the pdf needs in 5b.

---

## Part 1 — The math you've built so far (steps 1–4)

**1. The rendering equation** (what every pixel tries to compute):
```
L_o(x, ω_o) = L_e(x, ω_o) + ∫_hemisphere  f(ω_i, ω_o) · L_i(x, ω_i) · cos θ_i  dω_i
```
Light leaving x toward the camera = what it emits (3d) + all incoming light, scaled by the BSDF `f` and the cosine (light at a
slant spreads over more area).

**2. Monte Carlo** (step 3): the integral can't be done exactly, so pick random directions and average:
```
∫ g(x) dx  ≈  (1/N) · Σ  g(X_k) / p(X_k)
```
- **Unbiased** (converges to the right answer) as long as `p > 0` wherever `g ≠ 0`.
- Noise falls like `1/√N`: 4× the samples = half the noise.
- The closer `p` is to the shape of `g`, the less noise. Every sampling step in this milestone is just a better `p`.

**3. Lambert + cosine sampling** (3a/3b): with `f = ρ/π` and `p = cos θ/π`:
```
f · cos θ / p  =  (ρ/π) · cos θ / (cos θ/π)  =  ρ
```
That's why your loop only does `throughput *= albedo`. The throughput = running product of `f·cos/p` over all bounces; the
recursion "L at this hit = emission + f·cos/p · L at the next hit" became a loop.

**4. White furnace** (3c): sky = 1 everywhere, ρ = 1 → the exact answer is `L = 1` at any bounce count. Darker = energy lost,
brighter = energy invented.

**5. NEE, area → solid angle** (4b/4c): you pick a lamp point **per m²** (`pdfArea`), but the rendering equation integrates
**per steradian**. A piece of lamp `dA` at distance `d`, tilted by `θ_L`, covers this solid angle seen from the surface:
```
dω = cos θ_L · dA / d²      →      p_ω = p_A · d² / cos θ_L
```
Hence your estimator `f · L_e · cos θ_s · cos θ_L / (d² · p_A)` × visibility (the shadow ray).

**6. MIS** (4d): two strategies can find the same path, each counts it with its own share:
```
w_a = p_a² / (p_a² + p_b²)        (power heuristic; w_a + w_b = 1)
```
The 4d rule: **both pdfs per solid angle, for the same direction**.

---

## Part 2 — The math for step 5 (the sky as a light)

**Why:** the sun is a 0.5° disk ≈ 1/50,000 of the hemisphere. A cosine-sampled bounce ray almost never hits it, but when it
does it carries a huge value = a firefly. Step 5 aims rays where the sky is bright.

**The map** — a direction ↔ map coordinates (u, v) ∈ [0,1]²:
```
φ = 2π·u   (angle around the up axis +y)        θ = π·v   (angle down from +y; v = 0 = straight up)
direction = (sin θ cos φ,  cos θ,  sin θ sin φ)
```

**The Jacobian — why sin θ appears.** A small patch `du × dv` of the map covers this much solid angle:
```
dω = sin θ · dθ · dφ = sin θ · (π dv) · (2π du) = 2π² · sin θ · du dv
```
Near the poles sin θ → 0: a whole row of texels covers almost no sky (like Greenland looking huge on a world map). So:
```
p_ω = p_uv / (2π² · sin θ)
```

**What the map stores:** you want `p_ω ∝ sky brightness`. Then `p_uv = p_ω · 2π² sin θ ∝ lum · sin θ`. **That `lum · sin θ`
is exactly your TODO.** Without sin θ, the many tiny polar texels would be oversampled.

**Luminance** = one number per colour, weighted by how bright the eye sees each channel (Rec. 709 = linear sRGB primaries):
```
Y = 0.2126·R + 0.7152·G + 0.0722·B
```

**From map to pdf** (used in 5b). N × N texels, weights `w_i`, average `w̄` (the 1 × 1 mip):
```
P(pick texel i) = w_i / Σw = w_i / (N² · w̄)
uniform inside the texel (area 1/N²):   p_uv = P_i · N² = w_i / w̄
→   p_ω = w_i / (w̄ · 2π² · sin θ)
```

**Picking a texel by walking the mips** (5b, "hierarchical sample warping"): start at the 1 × 1 mip; at each level the 4
children have weights `a b / c d`:
1. left or right column with probability `(a+c) / (a+b+c+d)`, then rescale the random number back to [0,1) and reuse it;
2. top or bottom inside that column the same way.

Ten levels later you're at one mip-0 texel. The probabilities multiply to exactly `w_i / Σw`. No CPU, no CDF table, ~10 loop
iterations per sample.

**Unbiasedness is cheap here:** if the map says 0 somewhere the sky isn't black, env NEE never samples there, but MIS gives the
BSDF ray weight 1 there → still correct. **A bad map only adds noise, never a wrong result.**

### The rounds still to come
| Round | Math | Pitfall |
|---|---|---|
| **5b** `SampleEnvironment` | mip walk → texel → uniform jitter → (u, v) → direction; `pdf = w_i / (w̄·2π² sin θ)` | forgetting sin θ in the pdf (the map has it, the pdf must divide it out) |
| **5c** env NEE + MIS | miss: `w = PH(p_bsdf, p_env)`; NEE: `f·cos·L_env / p_env · PH(p_env, p_bsdf)`, shadow ray to infinity; inverse `θ = acos(y)`, `φ = atan2(z, x)` wrapped to [0, 2π) | `SkyOff` is currently `true` in your copy → turn it off for this round |
| **5d** sun disk + point lights | cone of half-angle α: `Ω = 2π(1 − cos α)`, pdf `1/Ω`; point light `L = I/d²`, **no MIS** (a BSDF ray can never hit a point → NEE weight 1) | counting the sun twice (in the HDR + as a disk); check whether `sky4k.hdr` contains a sun; ask SKY milestone "now or skip?" here |
| 6 GGX VNDF | sample the normals the viewer actually sees; same MIS | `p` is per half-vector → × 1/(4·cos) to get it per direction |
| 7 Russian roulette | keep the path with probability q, `throughput /= q` | dividing by q is what keeps it unbiased |

**Reading for 5a/5b** (minimum): knowledge.md §3.8, then pbr-book 4ed §12.5 "Infinite Area Lights" (the image-light sampling
part; the same chapter as your 4c+ card). Optional: Clarberg et al. 2005 "Wavelet Importance Sampling" (the mip-walk idea).

---

## Learn by Doing — round 5a

**Context:** The "Env Importance" pass runs `env_importance.hlsl` once per sky change. `main` already loops over a 4 × 4 grid
inside each texel and averages your function's results into mip 0; the mips shader averages that down to 1 × 1. Right now your
function returns 0, so the map is black (panel still says `built 1 x`).

**Your task:** in `EV-Engine/shaders/raytracing/env_importance.hlsl`, write the body of `ImportanceWeight(float2 uv)` (look for
`TODO(human)`). For ONE direction: uv → θ, φ → a direction (+y up) → the sky's radiance there → luminance → × sin θ. Use
`Environment.SampleLevel(LinearClampSampler, direction, ImportanceCubeMip)` (from `pt_common.hlsli`) and `Pi`.

**Guidance:**
- Mapping + Jacobian from Part 2. The sin θ is the whole point of this round: check it's the sin of the angle **from +y**.
- Think about (no code): what happens later if a black region of the sky gets weight 0? (Last paragraph of Part 2.)
- Why `SampleLevel` with a fixed mip, not `Sample`? (Same reason as your `SkyRadiance` in step 1.)
- **Checkpoint:** rebuild OceanRenderer (reload the project first), run, tick Enable Path Tracing → Render Graph → Texture Viewer
  → **"Env Importance"**: black. Save your change → hot reload → panel `built 2 x` → the sky in grey: row 0 = straight up, the
  horizon = the middle row, top and bottom edges fading to black (that's sin θ). **Predict first:** where is the brightest spot,
  and is the lower half (below the horizon) dark?
