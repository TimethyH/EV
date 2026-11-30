# Test scenes for the EV path tracer (research 2026-11-30)

For milestone **S0 · Test scenes + loader fixes** (plan.md). URLs were checked on 2026-11-30 (HTTP 200 or the zip
contents listed); anything not checked is marked [unverified]. EV constraints at the time: Assimp import (glTF /
OBJ / FBX), no `.glb` embedded textures, no EXR, file lights ignored, no alpha cutoff, no emissive strength.
San Miguel as used by TinyBVH and Activision's Caldera: see "Follow-up" at the end.

## Recommendation: first scenes, in order

1. **McGuire `CornellBox-Original.obj`** (36 tris, OBJ + MTL). Lambert + one area light. The light is emissive
   geometry (`Ke 17 12 4`), which Assimp's OBJ loader reads as the emissive colour, so the "file lights ignored" gap
   doesn't apply. Albedos and light radiance match Bitterli's reference scene; the geometry differs slightly.
2. **Bitterli `cornell-box`** = the reference image: the zip has `TungstenRender.png` / `.exr` and a Mitsuba 3 XML
   (rectangles + cubes with transforms, no mesh files). For a pixel-exact comparison, rebuild that geometry from the
   XML, or render the McGuire OBJ in Mitsuba 3 (`pip install mitsuba`) with EV's camera.
3. **Mitsuba 3 tutorial `cbox.xml`**: box parts are separate OBJs (`cbox_*.obj`, Assimp loads them); the mirror and
   glass spheres are analytic shapes in the XML. Rendering the XML gives an own EXR reference at any spp / depth
   (compare offline until EV reads EXR).
4. **White furnace** (build it): a sphere (e.g. from `MetalRoughSpheresNoTextures`) in a constant radiance-1
   environment. Lambert albedo 1 must vanish into the background; GGX metal F0 = 1 loses energy at high roughness
   (expected without multiple scattering).
5. **Khronos `MetalRoughSpheresNoTextures`**, then **Bitterli `veach-mis`** for GGX + MIS. `veach-mis` must be rebuilt by
   hand: 4 plates + 4 sphere lights at radiance 3039.64 / 30.40 / 7.60 / 7.60. Mitsuba GGX alpha 0.01 / 0.05 / 0.1 /
   0.25 = glTF roughness √α ≈ 0.10 / 0.22 / 0.32 / 0.50. Conductors use complex IOR → convert to an F0 colour.
6. **Khronos glTF Sponza** (52.7 MB) for textures + normal maps: metal-rough, MikkTSpace tangents, `.gltf` with
   separate images. No lights (add a sun, an emissive quad or an HDR environment). 3 materials are `alphaMode: MASK`
   → plants are opaque quads until S0 task 2 (alpha cutout). Blender Cycles render on the Khronos Render Fidelity site.

## 1. Path-tracer validation scenes

| Name | URL | Format / size | Licence | Tests | EV caveats | Reference |
|---|---|---|---|---|---|---|
| McGuire Cornell Box (10 variants: Original, Sphere, Glossy, Glossy-Floor, Mirror, Water, Empty-CO/RG/White/Squashed) | https://casual-effects.com/g3d/data10/common/model/CornellBox/CornellBox.zip | OBJ + MTL, 225 KB, Original 36 tris | CC BY 3.0 (MTL header: public domain) | indirect light, colour bleeding, emissive area light | Phong `Ns`/`Ks` → roughness for Glossy/Mirror; real-box geometry slightly irregular | none; render in Mitsuba 3 |
| Bitterli Cornell Box | https://benedikt-bitterli.me/resources/mitsuba/cornell-box.zip (also `/tungsten/`, `/pbrt-v4/`) | Mitsuba XML (inline shapes), 3.4 MB | CC0 | same | no meshes: recreate geometry | `TungstenRender.png/.exr` in the zip; https://benedikt-bitterli.me/resources/images/cornell-box.png |
| Mitsuba 3 tutorial scenes (`cbox.xml`) | https://d38rqfq1h7iukm.cloudfront.net/scenes/tutorials/scenes.zip | XML + OBJ, 8 MB (+ bunny, teapot, `.exr` env maps) | [unverified] | diffuse box + mirror + glass sphere | analytic spheres; luminaire mesh radiance (18.39, 13.99, 6.75) | render with Mitsuba 3 |
| Original Cornell measured data | https://www.graphics.cornell.edu/online/box/data.html | coordinates + spectral reflectance | — | spectral ground truth (M4/M5) | — | **page failed** (redirect; mirror refused) |
| Bitterli Veach MIS | https://benedikt-bitterli.me/resources/mitsuba/veach-mis.zip (pbrt-v4 version too) | XML (cubes, rectangles, spheres), 2.0 MB | CC0 | MIS, glossy vs light size | recreate by hand; sphere lights → emissive meshes | TungstenRender in the zip |
| Bitterli Veach Ajar / Bidir | https://benedikt-bitterli.me/resources/ (`veach-ajar`, `veach-bidir`) | Tungsten / Mitsuba 3 / pbrt-v4 | CC0 | hard indirect (light through a door gap) | same | yes |
| Bitterli Material Test Ball | https://benedikt-bitterli.me/resources/mitsuba/material-testball.zip | 7.6 MB | CC0 | single-object BRDF check | map Mitsuba materials | yes |

## 2. Material / feature test models (Khronos glTF-Sample-Assets)

Base: `https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/<Name>`, use the `glTF/` folder (separate
files, not `.glb`). All `.gltf` files below verified.

| Model | Licence | Tests | EV caveat |
|---|---|---|---|
| MetalRoughSpheresNoTextures | CC0 | metallic × roughness grid, no textures: first GGX test | — |
| MetalRoughSpheres | CC BY 4.0 | the same grid from textures | — |
| CompareRoughness / CompareMetallic / CompareBaseColor / CompareNormal | CC0 | factor vs texture side by side | — |
| EnvironmentTest | Adobe Stock licence | metal + dielectric spheres, roughness 0→1, under an env map | needs an HDR environment |
| NormalTangentTest | CC0 | engine-generated tangents (MikkTSpace) | — |
| NormalTangentMirrorTest | CC BY 4.0 | supplied tangents incl. mirrored UVs | — |
| TextureCoordinateTest | CC0 | UV orientation / flip | — |
| TextureSettingsTest | CC BY 4.0 | single/double-sided, sampler modes | — |
| TextureEncodingTest | CC0 | sRGB vs linear decoding | catches a common format bug |
| TwoSidedPlane | CC0 | `doubleSided` | — |
| EmissiveStrengthTest | CC BY 4.0 | `KHR_materials_emissive_strength` | all emitters look equal until S0 task 1 — regression test |
| AlphaBlendModeTest | CC BY 4.0 | OPAQUE / MASK / BLEND + cutoff | fails until S0 task 2 — intended |
| TransmissionTest, CompareTransmission (CC0); ABeautifulGame (CC BY 4.0) | — | transmission / volume | later (glass, water) |
| DamagedHelmet (CC BY 4.0; base model CC BY-NC), FlightHelmet (CC0), WaterBottle (CC0) | — | full PBR texture sets, emissive, normals | — |

Visual reference: https://github.khronos.org/glTF-Render-Fidelity/ (three.js, Babylon, Filament, Sample Viewer,
Blender Cycles, V-Ray on these models; view only).

## 3. Bigger scenes (later)

| Scene | URL | Format / size | Tris | Licence | Notes |
|---|---|---|---|---|---|
| **Khronos glTF Sponza** (recommended copy) | https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/Sponza | glTF + bin + 65 JPG / 4 PNG, 52.7 MB | ~262k | "Cryengine Limited License Agreement" | metal-rough, tangents, 3 MASK materials, no lights |
| McGuire Crytek Sponza | https://casual-effects.com/g3d/data10/common/model/crytek_sponza/sponza.zip | OBJ + MTL + PNG, 80 MB | 262,267 | CC BY 3.0 | height bump maps (not normal maps), alpha in diffuse alpha, no PBR — worse fit |
| Intel Sponza (2022) | base: https://cdrdv2.intel.com/v1/dl/getContent/830833 (`main_sponza.zip`); add-ons curtains 726650 (750 MB), ivy 726656 (1.29 GB), trees 726662 (907 MB), candles 726676 (2.97 GB) | glTF / FBX / USD / Max, base zip 3.99 GB | [unverified] | CC BY (Intel's page) | high-res textures, likely over the laptop's ~6 GB [unverified]; candles = emissive |
| Bistro (NVIDIA ORCA) | https://developer.nvidia.com/bistro (→ `Bistro_v5_2.zip`) | FBX, 894 MB | interior 1.05M, exterior 2.83M | CC BY 4.0 | textures probably DDS [unverified]; McGuire OBJ remaster (5 zips, 2.4 GB, e.g. https://casual-effects.com/g3d/data10/research/model/bistro/Exterior.zip) |
| Zero-Day (Beeple, ORCA) | https://developer.nvidia.com/beeple (→ `ZeroDay_v1.zip`) | FBX + DDS, 1.14 GB | ~1.3M per measure | CC BY 4.0 | ~10k emissive tris: many-lights test |
| San Miguel 2.0 (McGuire) | https://casual-effects.com/g3d/data10/research/model/San_Miguel/San_Miguel.zip | OBJ, 536 MB (+ low-poly version) | not listed | CC BY 3.0 | alpha-matted foliage (needs cutoff); pbrt-v4 version in https://github.com/mmp/pbrt-v4-scenes (licence not stated) |
| Kitchen (Bitterli) | https://benedikt-bitterli.me/resources/mitsuba/kitchen.zip | Mitsuba XML + 295 OBJ + textures, 26.6 MB | — | CC BY 3.0 | materials in XML → map; **reference render** |
| Kitchen / Bistro / living_room (RTXPT-Assets) | https://github.com/NVIDIA-RTX/RTXPT-Assets | glTF + DDS | — | Kitchen CC BY, living room CC BY 3.0 | **Git LFS**; has a `ConvergenceTest` model |
| Breakfast Room (McGuire) | https://casual-effects.com/g3d/data10/research/model/breakfast_room/breakfast_room.zip | OBJ, 6.4 MB | 808,622 | CC BY 3.0 | = Bitterli `dining-room` (has a reference) |
| Other Bitterli interiors | https://benedikt-bitterli.me/resources/ | Tungsten / Mitsuba 3 / pbrt-v4 | — | bathroom, bedroom CC0; living rooms, staircase CC BY 3.0 | all with reference renders; meshes in the Mitsuba zips, materials in XML |

## 4. Other sources

- **McGuire Computer Graphics Archive** (https://casual-effects.com/data): ~40 OBJ + PNG models; pattern
  `https://casual-effects.com/g3d/data10/<common|research>/model/<name>/<file>.zip`. Useful: Mori knob (244 KB,
  11,970 tris, CC BY 3.0, material test orb), conference, fireplace_room, sibenik, living_room.
- **Bitterli Rendering Resources** (https://benedikt-bitterli.me/resources/): 35 scenes, each with a reference render;
  pattern `/resources/{tungsten|mitsuba|pbrt-v4}/<name>.zip`, images `/resources/images/<name>.png`. Best ground truth.
- **pbrt-v4-scenes** (https://github.com/mmp/pbrt-v4-scenes): bistro, zero-day, sanmiguel, kroken,
  barcelona-pavilion, …; no Cornell / Veach; one preview image per scene in the README.
- **NVIDIA ORCA** (https://developer.nvidia.com/orca): Bistro, Emerald Square, Sun Temple, SpeedTree, Zero-Day; FBX;
  "legacy, no longer supported".
- **Poly Haven** (https://polyhaven.com): CC0 HDRIs (`.hdr` loads in EV; `.exr` offered [unverified]) — needed to
  light Sponza and the env tests; models with glTF export [unverified].
- **Sketchfab CC0**: not researched.

## 5. Follow-up: San Miguel as used by TinyBVH, and Activision Caldera

### 5a. San Miguel in TinyBVH (https://github.com/jbikker/tinybvh)

- `benchmark/primitive_set.cpp` loads `./testdata/sanmiguel.bin` ("load 30 million triangles for San Miguel"), but the
  file is **not in the repo** (`.gitignore` excludes `*.bin`; only force-added files ship) and has no documented
  download: you make it with `tools/obj2bin.cpp`. Likely source: **McGuire's San Miguel OBJ** [unverified] — the
  shipped `cryteksponza.bin` is exactly 262,267 tris (= McGuire's Sponza) and `bistro_ext_part1+2.bin` 2,837,209 tris
  (≈ McGuire's Bistro exterior 2,837,181). `testdata/*rays_sm.bin` (32 MB each) are probably San Miguel ray sets
  [unverified].
- `.bin` format: `uint32 triangleCount`, then per triangle 3 × {float x, y, z; uint32 0x00RRGGBB} (48 B/tri) — a raw
  triangle soup, no normals / UVs / materials. **Assimp can't load it**; an EV loader would be ~10 lines but only good
  for BVH / traversal performance, not shading.
- **For EV use the OBJ**: https://casual-effects.com/g3d/data10/research/model/San_Miguel/San_Miguel.zip (536 MB, CC BY
  3.0, verified, incl. a low-poly version): OBJ + MTL + PNG, alpha-matted leaves (needs S0 task 2), no light geometry
  [unverified].
- Other TinyBVH `testdata/` (verified; licences not stated): `cryteksponza.bin` 12.6 MB, `bistro_ext_part1/2.bin` 68 MB
  each, `conference.bin`, `dragon.bin`, `living.bin`, `corridor.bin`, `happybuddha.bin`, `xyzrgb_dragon.bin`,
  `armadillo.bin`, `lucy.bin`, `bunny.bin`, `suzanne.bin`, `head.bin`, `hairball.zip`, `victorianhouse.zip`;
  `legocar.obj/.mtl` (the only one Assimp loads directly); **`sky_15.hdr` (44 MB) and `nightsky.hdr` (26 MB) load in EV
  as environment maps**. Avoid `toadharbor.bin` / `mariocircuit.bin` (probably ripped Nintendo content). Not shipped:
  `legoporsche.bin`, `bunny10k.bin`, `hairball.bin`. The `.bin` scenes are useful for M1b (own BVH vs TinyBVH).

### 5b. Activision Call of Duty: Warzone "Caldera" (https://github.com/Activision/caldera, verified)

- Download: clone the repo (~3.1 GB per the GitHub API; press says ~4 GB); releases have no attached files.
- Content: OpenUSD (`caldera.usda` → `map_source/mp_wz_island.usd`, prefabs, terrain), "many thousands of USD files"
  composed together; render geometry + invisible helpers (lighting volumes, collision); grass etc. via point
  instancing; "district LOD" variants (proxy / full detail); player-position point clouds. ~17.5M prims, > 2 billion
  points after instancing, ~2 × 2 miles. **"We have also chosen not to include textures and materials in this
  release."** → geometry only, no lights.
- Licence: Activision Non-Commercial Use License Agreement — papers, blog posts, presentations, benchmarking allowed;
  include LICENSE + NOTICE, mark modified files, no Activision trademarks. Screenshots / renders in a portfolio not
  explicitly covered (grey area) [unverified].
- Assimp: 5.4 / 6.0 have a tinyusdz-based USD importer, maturity unclear; with cross-file composition (references,
  payloads, variants) and point instancers, **loading via Assimp is very unlikely** [unverified, not tested].
  Conversion: `usdcat --flatten` with the proxy LOD variant + a cropped region → Blender (USD import → glTF export), or
  Blender's USD import directly (point-instancer support [unverified]). Expect to crop to one district.
- GPU fit: no textures = no texture memory, but fully expanded it is far too big for 16 GB (let alone 8 GB) unless EV
  instances BLASes; one district's proxy LOD probably fits [unverified]. → **a BVH / instancing / scale test, not a
  shading reference.**

### 5c. NVIDIA "Zorah" (CES 2025 RTX Kit demo)

- UE5 tech demo: ReSTIR path tracing, RTX Mega Geometry (cluster BVH builds), RTX Hair, DLSS 4; listed on
  https://developer.nvidia.com/rtx-kit (verified).
- Download (verified, live): https://dlss.download.nvidia.com/demos/zorah/ZorahSample_UE5_Source_1.1.0.7z —
  **~102 GB 7z** (101,907,925,282 bytes, 15 Aug 2025). The v1.0.0 link broke in July 2025
  (https://forums.developer.nvidia.com/t/zorah-sample-download-link-broken/339157).
- **Unreal project only** (`.uasset`, Nanite meshes, Unreal materials): no exported meshes / glTF / FBX / USD; likely
  needs NVIDIA's NvRTX Unreal branch [unverified]. No triangle count published (Nanite: hundreds of millions+
  [unverified]). Licence not stated on the page [unverified].
- For EV: only via the matching NvRTX Unreal build → glTF/FBX export of a cropped region at a non-Nanite LOD
  [unverified feasibility]; materials don't map cleanly to metal-roughness, lights must be recreated; > 200 GB disk
  for download + unpack. Full scene unrealistic for 8 GB / very likely 16 GB. Reference = trailer / press shots only.
- Similar: **RTX Bonsai Diorama** (UE NvRTX 5.6, guide:
  https://dlss.download.nvidia.com/demos/bonsaidiorama/NVIDIA%20RTX%20Bonsai%20Diorama%20-%20Developer%20Guide.pdf;
  packages `BonsaiDioramaDemo_NvRTX_5.6_ProjectFiles.zip` / `…_NvRTX_5.6.zip`, URLs + licence [unverified]) — same
  Unreal-export problem.
- **Verdict: skip for EV for now**; dense-geometry tests → ORCA Zero-Day / Bistro or Caldera's proxy LOD. Revisit only
  as an Unreal-export side project.
