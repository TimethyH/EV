# Volumetric fog in The Last of Us Part II (Naughty Dog, 2020, PS4)

Date: **2026-12-08**. Status: **research only** (web sources, no code). Purpose: background for bringing fog into
EV. The developer already built a fog system based on this talk in a private engine; another agent reads that code.
This file only covers what is **public**.

How the facts were checked: the 2-page talk abstract (PDF) was read in full, and the full slide deck (1.2 GB .pptx,
165 slides) was downloaded and its slide text, tables and a few diagrams were extracted. Slide numbers below are the
slide's position in the deck (the order PowerPoint shows). A .pptx cannot be deep linked, so those cite "slide N".
Anything not found is marked **not found in public sources**.

---

## 1. Which talk

- **Talk:** Artem Kovalovs (Naughty Dog), *Volumetric Effects of The Last of Us: Part Two*, SIGGRAPH 2020 Talks
  (virtual), session "The Last of Us 2", 17 August 2020. The deck's own title slide says *Volumetric Fog of Last of Us
  Part II* (deck slide 1).
  - 2-page abstract PDF: [abstract p.1](https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf#page=1).
  - Slides (.pptx, 1.2 GB, mostly embedded videos), linked from
    [Naughty Dog at SIGGRAPH 2020](https://www.naughtydog.com/blog/naughty_dog_at_siggraph_2020#:~:text=view%20space%20frustum%20voxel%20grid):
    <https://s3.amazonaws.com/nd.images/research/2020_siggraph/Volumetrics.pptx>.
  - Archive entry: [ACM SIGGRAPH History Archives](https://history.siggraph.org/learning/volumetric-effects-of-the-last-of-us-part-two-by-kovalovs).
    DOI 10.1145/3388767.3407393 (Crossref resolves it to this talk). The PDF itself prints 10.1145/3388767.3407349, a
    typo in one of the two.
  - Video recording: **not found in public sources** (it was a virtual SIGGRAPH 2020 talk).
- **Interview** with Kovalovs, SIGGRAPH blog, 11 Feb 2021:
  [Creating the Highly Anticipated "The Last of Us Part II"](https://blog.siggraph.org/2021/02/creating-the-highly-anticipated-the-last-of-us-part-ii.html/#:~:text=sometimes%20as%20high%20as%20over%205%20million%20froxels).
- **Companion talk** with the ambient probe data the fog reads: Hawar Doghramachi, *Lighting Technology of The Last of
  Us Part II*, SIGGRAPH 2020, slide 15 ([LightingTechTlou2.pptx](https://s3.amazonaws.com/nd.images/research/2020_siggraph/LightingTechTlou2.pptx)).
- **Searched, nothing found:** a GDC 2021 or Digital Dragons fog talk by Naughty Dog; a fog talk for The Last of Us
  Part I (2022 remake). The TLOU2 Tech Art talk (Brinck, Tang) has no fog content (checked its slide text).
- **What came before at Naughty Dog (Uncharted 4):** "mip fog", an artist painted fog color texture matched to the
  sky, sampled at a mip level that depends on distance (blurry near the camera, sharp at the horizon), with density from
  height falloff and distance falloff, plus separate "sun volumetrics" and "runtime light volumetrics"
  ([U4 Tech Art p.23](https://advances.realtimerendering.com/other/2016/naughty_dog/NaughtyDog_TechArt_Final.pdf#page=23),
  [p.26](https://advances.realtimerendering.com/other/2016/naughty_dog/NaughtyDog_TechArt_Final.pdf#page=26),
  [p.27](https://advances.realtimerendering.com/other/2016/naughty_dog/NaughtyDog_TechArt_Final.pdf#page=27)).

## 2. Why they changed it

- The old fog raymarched per pixel at half resolution and produced a **2D overlay** composited over opaque geometry
  (deck slide 15). It "looked good and produced sharp rays" but was limited "because of its final storage in a 2D
  texture" ([interview](https://blog.siggraph.org/2021/02/creating-the-highly-anticipated-the-last-of-us-part-ii.html/#:~:text=final%20storage%20in%20a%202D%20texture)).
- Alpha objects could not be fogged correctly: drawing them after the fog hides fog in front of them, drawing the fog
  after them misses fog behind them (deck slide 16). Fog lighting could not be reused for particles (deck slide 3).
- Goals (deck slide 4): fog integrated with particles and alpha objects; lit by sun, runtime lights (point, spot,
  ortho) and **ambient light** ("very important specifically for this game"); reuse the lit fog to light particles.
- A 3D lookup lets a particle read the fog up to its own depth, so it is fogged by exactly the fog in front of it
  (deck slide 18; [abstract p.1](https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf#page=1)).

## 3. The froxel grid

- **Layout:** a view space frustum grid (froxels), "standard approach" after Wronski and Hillaire (deck slides 2, 19).
- **Depth slices:** always **64** (deck slide 22;
  [abstract p.2](https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf#page=2)).
- **Depth distribution** (deck slide 19, verbatim):
  `Dist = 2^((Slice + Q*C) / C) - 2^Q;  C = 8;  Q = 1`
  - The slide's diagram labels slice 32 = 30 m, 48 = 126 m, 61 = 393 m, 62 = 429 m, 63 = 468 m. These match the formula
    (my check: slice 0 gives 0 m, slice 8 gives 2 m, slice 16 gives 6 m, slice 32 gives 2^5 minus 2 = 30 m).
  - So the distance doubles every C = 8 slices, and the minus 2^Q term makes slice 0 start at the camera. Q shifts how
    much resolution sits near the camera.
  - The abstract gives the range as fog lookup "up to object depth within a **480 meter** range"
    ([abstract p.1](https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf#page=1)).
  - Far slices are long: the deck says "ours are pretty big" when explaining why sun sampling needs temporal
    filtering (deck slide 60). My calculation: slice 62 to 63 is about 39 m deep.
- **XY resolution at 1080p** (deck slide 22): default **240x135x64** (about 2 million froxels, 8x8 pixels each). Also
  160x90 (12x12 px), 192x108 (10x10 px), 320x180 (6x6 px), 384x216 (5x5 px, about 5.3 million). 480x270 (4x4 px,
  8.3 million) was supported but "did not use this one". The resolution could change per scene and dynamically
  (deck slide 21). The interview says "sometimes as high as over 5 million froxels"
  ([interview](https://blog.siggraph.org/2021/02/creating-the-highly-anticipated-the-last-of-us-part-ii.html/#:~:text=sometimes%20as%20high%20as%20over%205%20million%20froxels)).
- **Textures** (deck slides 23, 24; sizes for 160x90 / 240x135 / 384x216):
  - Final accumulated fog: WxHx64 RGBA fp16, one frame. RGB = premultiplied in-scattered light, A = transmittance.
    7 / 15.8 / 40.5 MB.
  - Runtime light result: WxHx64 RGBA u8, one frame. RGB = in-scattered light, A = shadow value.
  - Temporal shadow: WxHx64 RG u8, kept across frames. R = temporal sun shadow, G = temporal runtime light shadow.
  - Density: WxHx64 R u8, kept across frames.
  - Ambient light: AWxAHx64 RGBA fp16, kept across frames, much smaller XY (RGB = ambient color, A = plus or minus
    density from fog regions). 0.23 MB.

## 4. Density (participating media)

Ways to add density (deck slide 25):
- **Fog layers** with height and falloff, start and end distance.
- **Sky fog layer** with its own tint.
- **Fog regions** (deck slides 34 to 36): each region is a set of convex shapes. Per froxel: add or remove density,
  tint the ambient color, and optionally **cull probes** (only use probes inside the region). Evaluated in the ambient
  pass at the low ambient resolution, stored in the A channel of the ambient texture. Uses: a spore filled room, or
  "cutting fog out of the building in the middle of blizzard".
- **Volumetric particles** (deck slides 26, 27): particles (spheres) write density. Particle versus screen tile
  intersections are precomputed; per tile, per particle, for each slice the sphere touches, read-modify-write density
  through L2. No race, because one tile is processed by one group.
- **Heightmap fog** (deck slides 28 to 32): a heightmap of tagged geometry is captured at runtime; a froxel below the
  height gets density. Plain height tests alias at low resolution, so they store an **exponential height map** (like an
  exponential shadow map) so it can be bilinearly filtered: `e^(C*Height) * e^(-C*TestHeight)` goes from 1 to 0 above
  the surface (deck slide 31).
- **Tint volumes** (listed on deck slide 25, no further detail).
- Noise in the density: **not found in public sources** (no noise slide in the deck text).
- Density is temporally filtered (the density texture is a "temporal resource", deck slide 23).

## 5. Lighting

### 5.1 Ambient (probes), "extremely important for our game" (deck slide 38)
- Uses the game's existing **ambient probes**, stored in a **kd-tree** (deck slide 39). Per the lighting talk:
  probes are artist or tool placed, up to 64k per playable area, 40 bytes each: 9x3 SH coefficients at 1 byte each plus
  a 4 byte scale, 1 byte baked sun shadow, 8 bytes occlusion data (Doghramachi, lighting deck slide 15).
- The simple approach (per froxel, search the kd-tree within about 6 m, keep a short list) was too slow: divergence
  made some wavefronts take **up to 5 ms**, and a capped list flickered with jitter (deck slides 39, 41).
- **Optimized** (deck slides 42 to 44): one wavefront = 64 froxels. Take a bounding sphere around a **4x4x4 froxel
  block**, walk the kd-tree once per wavefront on the **scalar unit** (SALU, integer fixed point math), store **up to
  192 probes in 3 VGPRs**, then each thread sums the contributions for its own froxel. Low VGPR count suits async
  compute. Higher grid resolution was faster (smaller boxes, fewer probes).
- Resolution at 1080p: **20x12x64** (96x90 pixel froxels), temporally filtered with jitter (deck slide 49).
- Beyond probe range a **sky / dome texture** lights the fog, starting at an artist set distance (deck slide 49;
  [abstract p.2](https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf#page=2)).
- Light leaking through walls (deck slides 145 to 149): fix 1 = region probe culling; fix 2 = give **darker probes a
  higher weight** so bright outdoor probes get pushed away from interior walls. Depth variance and probe occlusion
  tests were tried and dropped.

### 5.2 Sun
- **Sun shadow cache** (deck slides 52 to 55): sampling the cascades per froxel is too costly, so they build a 2D
  texture over a cone that fits the view frustum projected onto a plane perpendicular to the sun. Cascades and the sun
  snapshot are merged into it. Two channels: current frame shadow depth, and a 2 frame combined **exponential depth**.
  Sampling position jitters between two positions per frame plus a half angle step; using the max depth of the last two
  frames "stabilizes thin rays".
- **Sun shadow snapshot** (deck slide 57): a shadow map captured around a big box around the player (usually about
  **250 m**), refreshed on a timeout or on movement. This lets the game keep small cascades for geometry while fog is
  lit far away.
- Per froxel the sun cache is sampled **up to 4 times**, plus temporal filtering (deck slide 60).

### 5.3 Runtime lights (point, spot, ortho)
- No temporal filtering for the light itself (moving flashlights would ghost), so the result must look good in one
  frame (deck slide 67). They use **precomputed integration textures**, building on Hoobler 2016 (deck slide 67).
  - **Point light** (deck slides 70 to 73, 84): any chord through a sphere lies in a disc through the center, so one
    pre-integrated disc texture is enough (and only half of it, by symmetry). Map the entry and exit points to texture
    UVs; the integral over a froxel's piece of the chord = difference of two lookups.
  - **Spot light** (deck slides 74 to 80, 86): chords lie in a triangle through the apex; pre-integrated for all
    directions and entry points in a **3D texture 64x64x96 U8** (96 directions, "came from testing"). Cross-sections
    through other planes give more textures (slice coordinate 0 to 8); two textures are sampled and blended by the slice
    fraction.
  - **Ortho light** (box) (deck slides 69, 88): purely analytic; intensity 1 inside, linear falloff near the sides
    (a quadratic integral).
  - Gamma (power of 2) compression on the integration textures (deck slide 90).
- **Per light precompute** (deck slides 81 to 83): per screen space froxel, store intersection depth start and end,
  UV at depth 0 and UV change rate (and spot direction and slice coordinates); per volumetric froxel group and slice, a
  bitmask of intersecting lights and light types. A wavefront reads its group mask on the scalar unit and loops only
  over those lights.
- **Shadows** (deck slides 92 to 97): light shadow maps are downsampled (regular or exponential), multisampled by
  footprint. The result texture stores RGB = combined scattered light (normalized by max intensity) and A = how much is
  occluded; the final value is `RGB * (1 - A)`. Only the shadow value A is temporally filtered, which looked much
  better.
  - Side effect: **color cross-talk** between lights in one froxel (a fully shadowed light still tints). Fix: a low
    resolution blurred **variance shadow map**; if a froxel is in shadow with high probability and the variance is low,
    the light writes 0 color and 0 shadow there (deck slides 101 to 104).
  - With U8 storage, all runtime lighting for a froxel must be done in one shader (multiple passes round too much)
    (deck slide 105).

### 5.4 Phase function
- "Use custom artist driven scattering function" (deck slide 20). The scattering uses the light-to-froxel and
  froxel-to-camera directions (deck slide 20). The exact function (Henyey-Greenstein or other) is **not found in public
  sources**.

## 6. Integration (accumulation along the view)

- Light each froxel, then accumulate scattered light and transmittance **slice by slice** front to back; the final
  texture stores visible fog and transmittance (deck slide 20).
- Per froxel of depth D, the scattered light is integrated with Hillaire's energy conserving formula (deck slide 20,
  cites [Hillaire]):
  `integral from 0 to D of e^(-sigma_t * x) * S dx = (S - S * e^(-sigma_t * D)) / sigma_t`
  where S = scattered light, sigma_t = extinction, D = froxel depth.
- Applying it: RGB is premultiplied in-scattered light and A is transmittance (deck slide 23), so a surface becomes
  `surface * A + RGB` (the usual premultiplied form; the deck does not print this line).

## 7. Temporal filtering

- Reproject each froxel into the previous frame's grid, sample, and blend
  `previous * 0.95 + current * 0.05`, with a jittered position for the current frame, after Karis 2014 (deck slide 62).
- Filtered: sun lighting, ambient, density, runtime light **shadows** (not the runtime light color) (deck slides 23, 49,
  60, 95).
- **Screen edge smearing** on camera rotation: only reuse history if the reprojected coordinate is at least half a
  froxel inside the texture, otherwise take 100 % of the current value (deck slide 135).

## 8. Optimization: "pay for what you see"

- Async compute, low VGPR shaders, specialised shader variants instead of static branches, work split into passes
  that overlap the G-buffer and other geometry passes (deck slides 108, 110).
- **Pass order** (deck slide 110 diagram): ambient probe cache and fog regions; geometry depth only; geometry sun and
  runtime light shadow passes; then (async, overlapping the G-buffer) runtime light shadow preprocess, sun shadow
  preprocess, density fill in, runtime lighting, sun lighting and temporal, fog accumulate; then fog composite; then
  the alpha pass.
- **Visible froxels only** (deck slides 111 to 120): per 2D froxel take the max depth from HTILE, store the last
  visible slice in a u8 texture, **dilate** it (trilinear sampling at composite can touch neighbors), then classify
  8x8 froxel groups per slice into indirect dispatch buckets (sun / no sun, several runtime light variants). Invisible
  froxels are never touched, cleared or updated ("keep those invisible froxels garbage").
  - Example: about 10,870 groups = about 695k froxels processed (deck slides 118, 119).
  - This let them move from 10x10 to 8x8 pixel froxels at the same or lower cost (deck slide 120).
- **Prediction:** last frame's froxel visibility is reprojected so density fill, unshadowed runtime lighting and some
  temporal work can start before the depth pass ends; mispredictions are patched in the main pass (deck slide 121).
- **Temporal with garbage history** (deck slides 124, 125): the reprojected froxel is checked against the previous
  visibility texture: visible (sample anywhere), dilated-visible (sample the XY center only), or not visible. For the
  last depth froxel, z sampling is clamped to at most 0.5.
- **Newly revealed froxels** (deck slides 126 to 134): no history, so 100 % new value, but that looks different from
  the blurred, many sample history. Fix: multisample the current shadow, reconstruct the previous frame's shadow from
  the kept previous shadow cache and multisample it too, write a list of newly revealed froxels, and run an indirect
  **blur** over that list (including the right neighboring slice).

## 9. Artifacts specific to froxels

- **Froxel versus light aliasing / Moiré** (deck slides 137 to 141): long froxels and thin god rays alias; a froxel
  hit directly gets 0.75, one split over two froxels gets 0.375 and 0.375. Fix: **expanded froxel sampling**, each
  froxel samples a space two froxels deep (all ways it can intersect the light), which is "not the same as blur"; with
  temporal this is just jittering the sample over the expanded bounds; in a single frame the samples need proper
  weights.
- **Leaks from behind geometry** because froxels are long along the view:
  "We implemented multiple techniques" ([abstract p.2](https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf#page=2)).
  The specific techniques beyond the z clamp of deck slide 125 are **not found in public sources**.
- Dithering or banding fixes when applying the fog: **not found in public sources**.

## 10. Transparents, particles, water, sky

- **Alpha objects and particles** read the 3D fog texture at their own depth (deck slide 18). Per vertex or per pixel:
  **not found in public sources**.
- **Particle lighting** reuses the lit fog, "drastically reducing particle rendering costs"
  ([abstract p.2](https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf#page=2);
  deck slide 150). The exact lookup is not in this deck (maybe in the GPU particles talk, not checked: 1.5 GB).
- **Underwater / double fog environments** (deck slides 156, 157;
  [abstract p.2](https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf#page=2)):
  two fog environments in one grid; fog accumulated and composited before and after water (water refraction copies
  the buffer, so the fog must be in it but must not contain fog from the other side); under water test by region or
  height; absorption and extinction under water. God rays are visible across the surface both ways.
- **Sky:** a sky fog layer with a special tint adds density (deck slide 25), and a dome / sky texture lights distant
  fog (section 5.1). How the sky pixels themselves are fogged: **not found in public sources**.

## 11. Performance (PS4)

- Usually **2 to 3 ms**, spikes to **4 ms** of frame cost, and the results also replace particle lighting work
  (deck slide 150).
- Example (deck slide 151): 6x6 pixel froxels, grid 3.6 million, 1.66 million visible with sun, 0.3 million visible
  without sun, 0.11 million blurred; **frame cost 2.1 ms, raw cost 3.35 ms** (the difference is async overlap).
- Async tuning raised ALU use from 0.39 to 0.61 per cycle, "56% performance increase" (deck slide 153).
- Bad case (deck slide 154): 8x8 pixels, 2.1 million froxels, many shadowed mixed runtime lights near the camera
  (1 point + shadow, 4 spot + shadow, 3 point without shadow): **3.5 ms**.
- Which PS4 model the numbers are from: not stated per example. The interview says "making it all perform well on
  PlayStation 4" ([interview](https://blog.siggraph.org/2021/02/creating-the-highly-anticipated-the-last-of-us-part-ii.html/#:~:text=perform%20well%20on%20PlayStation%204)).

## 12. Baselines it builds on

### Wronski 2014, AC4 (SIGGRAPH Advances)
- Passes: downsampled shadow (ESM), density + lighting per cell, march through depth slices, apply in forward or
  deferred ([p.24](https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf#page=24)).
- Grid **160x90x64 or 160x90x128**, exponential depth concentrated near the camera, range **50 to 128 m**
  ([p.25](https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf#page=25)).
- Sun shadows: cascades downsampled to a 1024x256 **ESM** plus box blur
  ([p.33](https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf#page=33)).
- Density: one octave of wind animated Perlin noise plus exponential height falloff; sun + constant ambient + artist
  marked point lights ([p.37](https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf#page=37)).
- Phase: art driven, two colors (towards and away from the sun), no physical phase function in AC4
  ([p.38](https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf#page=38)).
- Cost about 1.1 ms (1.6 ms at double resolution)
  ([p.47](https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf#page=47)).
- Proposed later: SH ambient with an HG phase, temporal jitter + reprojection, early out behind HiZ, indirect
  dispatch for lights ([p.49](https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf#page=49),
  [p.55](https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf#page=55),
  [p.56](https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf#page=56)).

### Hillaire 2015, Frostbite (SIGGRAPH Advances)
- Slides: [Frostbite PB and unified volumetrics.pptx](https://advances.realtimerendering.com/s2015/Frostbite%20PB%20and%20unified%20volumetrics.pptx)
  (158 MB; slide numbers below). The same formula with derivation is in Hillaire's 2016 course notes
  ([p.38](https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/s2016_pbs_frostbite_sky_clouds.pdf#page=38)).
- Default **8x8 pixel tiles, 64 slices**, aligned with Frostbite's 16x16 light tiles to reuse culled light lists
  (slide 12).
- Material "V-buffer": scattering, extinction, emissive, phase g; sources = depth fog, height fog, local fog volumes
  with optional density textures (slides 15, 16). Single lobe **Henyey-Greenstein** phase (slide 15 notes).
- Ambient: one SH probe per local fog volume; sun from the cascades (no ESM, temporal is enough) (slide 19).
- Temporal: Halton jitter along the view ray, **5 % blend** with reprojected history, skip history out of frustum
  (slide 23). Moving lights and volumes leave trails (slide 26).
- **Energy conserving integration** `(S - S * e^(-sigma_t * D)) / sigma_t` per slice, replacing "add scattering, then
  multiply transmittance" (slides 28, 29); it also fixes light leaks for large slices (slide 30).
- Applied as premultiplied color and alpha: per pixel on opaques, **per vertex** on transparents (slide 31).
- PS4 900p: 2.95 ms at 8x8 tiles, 0.83 ms at 16x16 (slide 36).

### Hoobler 2016 (NVIDIA, GDC)
- Point lights use a look-up texture with a numerically integrated solution; spot lights with fixed falloff reduce
  to three 2D lookups ([notes p.42](https://developer.download.nvidia.com/gameworks/events/GDC2016/Fast%20Flexible%20Physically-Based%20Volumetric%20Light%20Scattering%20-%20Notes.pdf#page=42),
  [p.44](https://developer.download.nvidia.com/gameworks/events/GDC2016/Fast%20Flexible%20Physically-Based%20Volumetric%20Light%20Scattering%20-%20Notes.pdf#page=44)).
  TLOU2 took this "precomputed integral, subtract two lookups" idea into the froxel grid.

## 13. What TLOU2 changed versus Wronski and Hillaire

| Topic | Wronski 2014 | Hillaire 2015 | TLOU2 2020 |
|---|---|---|---|
| Grid | 160x90x64/128 | 8x8 px x 64 | 12x12 to 5x5 px x 64, default 8x8 (2M froxels), up to 5.3M |
| Range | 50 to 128 m | not stated in the slides read | about 468 to 480 m, `2^((s+8)/8) - 2` |
| Work | whole grid | whole grid | **visible froxels only**, HTILE + dilation, indirect buckets |
| Integration | simple sum | energy conserving | same as Hillaire |
| Temporal | proposed | 5 % blend | 5 % blend, plus garbage history handling, revealed froxel blur, edge rule |
| Ambient | constant (AC4) | 1 SH probe per volume | **kd-tree probe gather, up to 192 probes per 4x4x4 block**, dome texture far away |
| Sun shadow | downsampled ESM | cascades | 2D sun shadow cache (exp depth, 2 frame max) + 250 m snapshot |
| Local lights | loop + shadow | tiled light lists | **precomputed integral textures**, single frame, temporal on the shadow only, VSM against cross-talk |
| Phase | two art colors | HG single lobe | custom artist driven |
| Density | Perlin + height | volumes + textures | layers, regions (+/- density, tint, probe culling), particles, exponential heightmap fog |
| Extras | | particle volumetric shadows | expanded froxel sampling (Moiré), two fog environments (water), fog lights particles |

In short: the math is Hillaire's (same integral, same 5 % temporal blend). The new work is (1) a much denser and longer
grid made affordable by never touching invisible froxels, (2) making that culling survive temporal reuse, (3) gathering
a large baked probe set into the fog, (4) one frame quality for moving lights via precomputed integrals, and (5) artist
tools (regions, heightmap fog, volumetric particles).

## 14. Notes for EV (short)

- EV already has a 32³ froxel volume for aerial perspective (`sky_aerial_perspective.hlsl`, SKY-5a). The TLOU2 depth
  formula and Hillaire's per slice integral drop straight into that kind of pass.
- Much of TLOU2 exists because of PS4 limits (visible only culling, SALU probe walks, U8 textures, precomputed light
  integrals). In a path tracer the "reference" for the fog is a ray marched or delta tracked medium. The froxel grid
  is then the real time path, and it can be checked against the path traced fog (as Hillaire did with Mitsuba,
  slide 32 of his deck).
- EV has no baked probe set, so TLOU2's ambient part has no direct equivalent; the dome / sky texture fallback does
  (EV's physical sky panorama).

## Sources

- Kovalovs, *Volumetric Effects of The Last of Us: Part Two*, SIGGRAPH 2020 Talks, abstract:
  [p.1](https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf#page=1),
  [p.2](https://history.siggraph.org/wp-content/uploads/2022/08/2020-Talks-Kovalovs_Volumetric-Effects-of-The-Last-of-Us-Part-Two.pdf#page=2).
- Kovalovs, slide deck *Volumetric Fog of Last of Us Part II* (.pptx, 1.2 GB):
  <https://s3.amazonaws.com/nd.images/research/2020_siggraph/Volumetrics.pptx>.
- Naughty Dog, [Naughty Dog at SIGGRAPH 2020](https://www.naughtydog.com/blog/naughty_dog_at_siggraph_2020#:~:text=view%20space%20frustum%20voxel%20grid).
- ACM SIGGRAPH History Archives entry:
  [Volumetric Effects of The Last of Us: Part Two](https://history.siggraph.org/learning/volumetric-effects-of-the-last-of-us-part-two-by-kovalovs).
- SIGGRAPH blog interview (2021):
  [Creating the Highly Anticipated "The Last of Us Part II"](https://blog.siggraph.org/2021/02/creating-the-highly-anticipated-the-last-of-us-part-ii.html/#:~:text=We%20started%20out%20with%20a%20standard%20approach).
- Doghramachi, *Lighting Technology of The Last of Us Part II*, SIGGRAPH 2020, slide 15:
  <https://s3.amazonaws.com/nd.images/research/2020_siggraph/LightingTechTlou2.pptx>.
- Brinck, Maximov, *The Technical Art of Uncharted 4*, SIGGRAPH 2016 (mip fog):
  [p.23](https://advances.realtimerendering.com/other/2016/naughty_dog/NaughtyDog_TechArt_Final.pdf#page=23).
- Wronski, *Volumetric Fog: Unified Compute Shader Based Solution to Atmospheric Scattering*, SIGGRAPH 2014 Advances:
  [p.25](https://advances.realtimerendering.com/s2014/wronski/bwronski_volumetric_fog_siggraph2014.pdf#page=25).
- Hillaire, *Physically Based and Unified Volumetric Rendering in Frostbite*, SIGGRAPH 2015 Advances (.pptx):
  <https://advances.realtimerendering.com/s2015/Frostbite%20PB%20and%20unified%20volumetrics.pptx>.
- Hillaire, *Physically Based Sky, Atmosphere and Cloud Rendering in Frostbite*, SIGGRAPH 2016 course notes, §5.6.3:
  [p.38](https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/s2016_pbs_frostbite_sky_clouds.pdf#page=38).
- Hoobler, *Fast, Flexible, Physically-Based Volumetric Light Scattering*, GDC 2016, notes:
  [p.42](https://developer.download.nvidia.com/gameworks/events/GDC2016/Fast%20Flexible%20Physically-Based%20Volumetric%20Light%20Scattering%20-%20Notes.pdf#page=42).
