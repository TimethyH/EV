# Task: split `ocean_scene.cpp` into reusable systems (three layers)

Status: **IN PROGRESS** (planned 2026-12-15 by Claude, laptop; v2 after the developer's review). Steps 0–11 done
(table in §11; step 9 written by the developer, guided step by step). Step 11 decisions (developer, 2026-12-16): the
§10 shared helpers and the §5 rule 3 `Settings` structs are skipped (they would rewrite bodies, against rule 2), the
Tonemap pass stays in `OceanApp`. Step 12 (2026-12-16): the Patroni course "EV systems · how the engine fits
together 📍 START HERE" under the practice board (hub board `01a27e6b-0f3d-7477-a980-3eb10ab6c4fd`; SYS-1 layers +
contract, SYS-2 one frame, SYS-3 the systems, SYS-4 where did my code go + checklists). Open: decision 7 (Root enums
nested in the class) was not applied in steps 5–7: the enums are `namespace XRoot` in each system's `.cpp`
(file-local). Deferred to a later session (developer, 2026-12-16); the way to do it: a `struct XRoot { enum {…}; };`
in each class's private part (a plain nested enum clashes: PhysicalSky has four `Output` and five `Count`), so the
94 use sites stay unchanged. Claude does the refactor in the next sessions; the developer reviews each step's diff.
FOG-1a is paused until this lands, so `VolumetricFog` is built in the new shape from the start.

**The developer's three rules for this task (2026-12-15):**
1. **Reusable:** a new project next to the ocean must be able to use the systems (sky, environment, path tracer,
   fog, sun, camera) without copying code out of the ocean app.
2. **Close to the origin:** move code, don't rewrite it. Clean up only what's needed. It must still feel like the
   developer's own engine afterwards, not a stranger's (see §7).
3. **A Patroni board at the end** explaining how the systems are structured (step 12, §12).

## 1. Why

`OceanRenderer/source/ocean_scene.cpp` is 3631 lines and `ocean_scene.h` 566. The class `Ocean` is at the same time
the application (a `Game`: window, swap chain, editor host, frame loop, input), the ocean, the physical sky, the
environment / image based lighting, the sun and time of day, the ray tracing scene, the path tracer, the presets and
the camera controller. Every milestone added its part to the same class: nothing can be read on its own, the
frame's order is buried in a 590-line `RecordRenderGraph`, and no other project can use any of it.

**Rule for every step: behaviour stays identical.** No shader logic changes, same pass names, same pass order in the
Render Graph window, same panel contents (until step 10's panel split, which the developer approves first).

## 2. What the file does today (map, line numbers of 2026-12-14)

| Lines | What | Goes to |
|---|---|---|
| 1–38 | includes, IBL sizes (`g_brdfTextureSize`, `g_skyboxCubemapSize`, `g_specularSampleCount`) | Environment |
| 45–248 | Root enums + constants structs: `PtDebugRoot`, texture slots, `EnvImportanceRoot`, 6 sky roots + structs, `g_maxRtInstances`, `PtInstanceData`, `PtEmissiveLight`, `RawBufferSrvDesc`, `PtDebugConstants`, `SceneView` names | PathTracer, Environment, PhysicalSky, App |
| 250–557 | Preset file format, JSON read/write, `ColorFromHex`, 8 built-in presets (~300 lines of data) | OceanPresets (app) |
| 559–593 | static `m_camera`, `LookAtMatrix` (**unused**), `FloatToHalf` | App / `helpers.h` |
| 596–673 | constructor (window events), destructor, DPI, resize, `ResizeViewport` | App |
| 675–870 | `CreateBRDFLUT`, `UpdateImageBasedLighting`, `SetEnvironment`, `UpdatePhysicalSkyEnvironment`, `BuildEnvironment`, `StartEnvironmentBuild`, `ApplyEnvironment` | Environment (+ PhysicalSky's bake hand-off) |
| 872–938 | `GetModulePath`, `LoadingProgress`, `LoadScene` (**never called**) | dead |
| 940–1378 | `LoadContent`, 440 lines: swap chain + GUI + editor + panels (945–975); meshes + textures + the built-in "Ocean" object (989–1020); ocean cascades + H0 (1024–1035); ocean root signatures + PSOs (1037–1089); PT root signature + PSOs + null views + samplers (1091–1143); env importance (1145–1158); 4 sky LUT passes (1159–1191); raster sky (1192–1213); aerial perspective (1214–1243); IBL PSOs (1245–1252); BRDF LUT, ocean render params, foam params (1261–1292); 8 textures (1294–1331); environment + editor callbacks (1337–1342); lights, PC clock, presets, `--preset` (1344–1372) | each system's `Initialize`; the rest stays in the App |
| 1380–1503 | `OnUpdate`: FPS, swap chain wait, sun, IBL reload, physical sky environment, camera move, 3 directional lights (2 unused leftovers), skybox PSO matrices, foam delta time, a hard-coded raster point light, then `OnRender` | App + Sun + CameraController + OceanSimulation |
| 1505–1567 | `OnRender`: full screen toggle, viewport resize, BLAS/TLAS preparation, `RecordRenderGraph`, GUI, present | App + RaytracingScene |
| 1569–1820 | `PathTracerSceneChanged`, `BindPathTracingResources`, `GetPtPointLights`, `GetPtSunConstants` | PathTracer (+ Sun) |
| 1827–1866 | `UpdateSunFromTimeOfDay` | Sun |
| 1870–1948 | `CreateSkyRasterPipelineState`, `CreateSkyAerialApplyPipelineState` | PhysicalSky |
| 1950–2540 | `RecordRenderGraph`: BLAS + TLAS builds (1955–2005), ocean simulation (2007–2079), environment imports (2081–2085), env importance (2087–2124), sky transmittance + multiple scattering (2126–2166), sky view + panorama bake + aerial volume (2167–2292), HDR color + depth (2296–2300), raster sky or skybox (2302–2357), ocean surface (2359–2401), objects (2403–2416), aerial apply (2418–2450), PT Debug (2452–2479), path tracer (2481–2514), tonemap (2516–2534), RC-0 (2537) | each system's `Add…Passes`; the App keeps the order (§8) |
| 2542–2594 | `OnGUI` (loading window = dead with `LoadScene`), `DrawMenu` | App |
| 2597–2962 | Ocean Parameters panel, presets panel, `RegenerateSpectrum`, preset capture / apply / load / save | OceanSimulation + OceanPresets (app) |
| 2964–3079 | Light Parameters panel: directional light, time of day, the path tracer's point lights | Sun + PathTracer |
| 3082–3182 | "Path Tracing" panel: PT toggle + views, **plus** physical sky, aerial perspective, fog, sun disk, BLAS/TLAS stats | PathTracer, PhysicalSky, VolumetricFog, Sun, RaytracingScene |
| 3184–3237 | `UnloadContent` (resets ~40 members, half of them never created) | each system's `Release` |
| 3239–3485 | `InitPhillipsSpectrum` (**unused**), JONSWAP + direction spectrum, `GenerateH0` (CPU, uses `FloatToHalf`), `UpdateSpectrumParameters` | OceanSimulation (`ocean_spectrum.cpp`, app) |
| 3486–3631 | keyboard, mouse move, mouse wheel | App + CameraController |

**Callers:** only `main.cpp:40` creates the class. The engine calls it through `Game` (`Window::RegisterCallbacks`:
`OnUpdate`, keys, mouse); `OnUpdate` calls `OnRender`. The editor knows nothing about `Ocean`: it calls back through
`AddPanel`, `AddMenuCallback`, `SetEnvironmentCallback`, `SetCameraChangedCallback`, `RegisterBuiltInObject("Ocean")`.

## 3. Who reads what (the couplings the split must keep)

- **The sun** (`m_directionalLights[0]` + the PT sun settings) is read by the raster lights (`EffectPSO`, `OceanPSO`),
  the sky view LUT, the panorama bake key, the raster sky disk, the aerial volume, the path tracer
  (`GetPtSunConstants`, also its reset snapshot) and soon the fog. Written by the Light Parameters panel, time of
  day and presets.
- **The environment** (skybox cube + IBL + BRDF LUT + importance map) is read by the skybox pass, the ocean surface,
  the objects (via `SetIBLTextures` on two PSOs), PT Debug, the path tracer, the env importance pass. Written by an
  HDR file (start-up, editor drop, preset) or the physical sky's bake (async build on the compute queue, fix B).
- **The sky's transmittance LUT** is read by multiple scattering, sky view, the raster sky, the aerial volume, the
  path tracer (t7) and soon the fog. The sky view LUT feeds the raster sky and the panorama bake.
- **HDR Color + depth** (graph textures made in the frame) are written by sky/skybox, ocean, objects; read by the
  aerial apply, PT Debug, the path tracer (t1), the tonemap, soon the fog.
- **The camera** (static `Ocean::m_camera`) is read by nearly everything; `EffectPSO` / `OceanPSO` keep a reference.
- **The ray tracing scene** is filled from the editor's spawned scenes in `OnRender` and read by the BLAS/TLAS
  passes, `BindPathTracingResources`, the snapshot and the PT panel.
- **Presets** write the ocean (spectrum, render params, foam), the environment (skybox path) and the sun, and turn
  time of day off.

## 4. The three layers

| Layer | Project / folder | What's in it | Depends on |
|---|---|---|---|
| **1 · Engine core** | `EV-Engine` (as now: `core/`, `DX12/`, `resources/`, `editor/`, `raytracing/`, `UI/`, `utility/`) | device, queues, render graph, textures, loaders, editor, BLAS cache + TLAS, `EffectPSO`, `SkyboxPSO`, `SDRPSO` | nothing above it |
| **2 · Rendering systems** | `EV-Engine`, new folders `header/systems/` + `source/systems/`, shaders in `EV-Engine/shaders/` (`sky/`, `raytracing/` already there; new `ibl/`, `raster/`, `post/`, `fog/`) | `CameraController`, `Sun` (+ the time-of-day math), `Environment`, `PhysicalSky`, `RaytracingScene`, `PathTracer`, `VolumetricFog`, `Tonemap`, and the shared pieces: `FrameContext`, small helpers (§10). (`ComputePSO` = the generic part of `OceanCompute`, and `ConvolutionCompute` went to layer 1, `DX12/`, next to the other PSO classes: step 1) | layer 1 only |
| **3 · App** | `OceanRenderer` (or a new project next to it) | `OceanApp` (the `Game`: window, swap chain, editor, its own frame recipe), `OceanSimulation` + `OceanPSO` + the spectrum + `OceanPresets`, `RcToy` | layers 1 + 2 |

**Why layer 2 lives inside the EV-Engine library** and not in a new library: the engine already holds the sky and
path tracer shaders and the `raytracing/` code; a second static library would add a project, include paths and a
link step for no gain now. The folder boundary + the contract (§5) keep it separable later.

**What a new project looks like** (the test for rule 1): a new `Game` subclass that owns, say, `CameraController`,
`Sun`, `Environment`, `PhysicalSky` and `PathTracer`, calls their `Initialize` in `LoadContent`, their `Update` in
`OnUpdate`, and their `Add…Passes` in its own frame recipe. About 100 lines for a lit, path traced scene with a
physical sky. No "standard frame" class that wires everything automatically: wait for a second project to show
what really repeats.

## 5. The contract every system follows (checked at each step)

1. **Includes nothing from OceanRenderer** (grep the system's files for `ocean_` / `OceanRenderer`).
2. **Never reaches into another system or the editor.** Inputs come through `FrameContext` (camera, viewport, sun,
   HDR color, depth) and the explicit outputs of the system before it (`SkyFrame`, `EnvironmentFrame`, the TLAS
   handle). The ray tracing scene gets a list of scenes, not the editor.
3. **Settings are a plain struct** (`PhysicalSky::Settings`, …) that an app or a preset can set; `DrawPanel` is
   optional and only edits that struct.
4. **No hard-coded asset paths:** the app passes them (`Environment::Initialize(defaultSkyPath)`).
5. **Its shaders live in `EV-Engine/shaders/` and load with `LoadSource`** (runtime DXC, hot reload, no build step
   in the app). Six shaders move for that: `ibl_convolution`, `ibl_specular`, `brdf_lut` (Environment),
   `skybox_VS/PS` (Environment's skybox pass), `HDR_to_SDR_VS/PS` (Tonemap), `vertex`/`pixel` (`EffectPSO`, the raster
   objects). They're SM 6.0 already (DXC), so `cs_6_6` / `ps_6_6` is a small step; checked one by one in step 1.
6. **Shape:** `Initialize(...)`, `Update(...)` when it has per-frame CPU work, `Add…Passes(rg, frame, …)` returning
   its handles, `DrawPanel()`, `Release()`. The same shape RcToy already has.

## 6. The systems

| System (files) | Moved from (`Ocean::` functions + members of today) | Per frame | Panel |
|---|---|---|---|
| `CameraController` (`systems/camera_controller.*`) | WASD / pitch / yaw / speed members, the camera part of `OnUpdate`, `OnKeyPress/Release`'s movement keys, `OnMouseMove`, `OnMouseWheel` speed, `m_pAlignedCameraData` reset, the editor's camera-changed lambda | `Update(dt)` moves the camera | (the speed tooltip) |
| `Sun` (`systems/sun.*`; `sun_position.*` moves next to it) | `m_directionalLights[0]`, `m_ptSun*`, all time-of-day members, `UpdateSunFromTimeOfDay`, `GetPtSunConstants` (becomes `SunState`), Light panel's Directional + Time of day + the Sun disk lines | `Update(dt, camera)` → `SunState` | Light |
| `Environment` (`systems/environment.*`) | `CreateBRDFLUT`, `UpdateImageBasedLighting`, `SetEnvironment`, `BuildEnvironment`, `StartEnvironmentBuild`, `ApplyEnvironment`, `EnvironmentMaps`, the IBL + skybox + importance members, the Env Importance pass, the Skybox pass | `Update()` swaps a finished build; `AddPasses(rg)` → `EnvironmentFrame` | (counter lines) |
| `PhysicalSky` (`systems/physical_sky.*`) | the 4 sky LUT passes, panorama bake + key, `m_physicalSkyMaps`, `UpdatePhysicalSkyEnvironment`'s bake hand-off, raster sky + aerial PSOs/passes, `m_physicalSky`, aerial settings | `AddLutPasses(rg, frame)` → `SkyFrame`; `AddBackgroundPass`; `AddAerialApplyPass` | Sky |
| `RaytracingScene` (`systems/raytracing_scene.*`) | `m_blasCache`, `m_rtInstances`, `m_rtInstanceTable`, `m_rtInstancesFound`, `m_tlas`, `m_tlasBuild`, `m_blasBuilds`, the gather in `OnRender`, the BLAS/TLAS passes, the BLAS/TLAS panel lines | `Gather(scenes)`; `AddBuildPasses(rg)` → TLAS handle | stats |
| `PathTracer` (`systems/path_tracer.*`) | `PtDebugRoot`, texture slots, `PtInstanceData`, `PtEmissiveLight`, `PtDebugConstants`, `RawBufferSrvDesc`, PT PSOs + null views, `m_ptAccumulation` + counters, `PtSceneSnapshot` + `PathTracerSceneChanged`, `BindPathTracingResources`, PT point lights + `GetPtPointLights`, the PT Debug + Path Tracer passes | `AddPasses(rg, frame, tlas, env, sky)` → PT Debug + accumulation handles | Path Tracing + point lights |
| `VolumetricFog` (`systems/fog.*`, the developer's) | `m_fog*` settings + the Fog panel lines (Claude's, uncommitted), `g_fogFroxelGridSize` (the developer's) | `AddPasses(rg, frame, sky)` | Fog |
| `Tonemap` (`systems/tonemap.*`) | `m_sdrPSO`, the Tonemap pass, `m_viewportTexture` stays the App's | `AddPass(rg, shown, target)` | none |
| *(app)* `OceanSimulation` (`ocean_simulation.*` + `ocean_spectrum.cpp`) | cascades, H0, JONSWAP, ocean PSOs, foam, `m_jonswapParams`, the plane mesh + the built-in "Ocean" object, the ocean passes, Ocean Parameters panel | `Update(dt)`; `AddSimulationPasses(rg)`; `AddSurfacePass(rg, frame, env)` | Ocean Parameters |
| *(app)* `OceanPresets` (`ocean_presets.*`) | `OceanPreset`, the built-ins, JSON IO, the presets block | none (`OceanApp::ApplyPreset` hands each part to OceanSimulation / Environment / Sun) | inside Ocean Parameters |
| *(app)* `OceanApp` (`ocean_app.*`, today's `ocean_scene.*`) | window, swap chain, GUI, editor, render graph, the camera, viewport, `OnUpdate` / `OnRender` / `OnGUI` / `DrawMenu`, the Objects pass, the frame recipe | the frame recipe (§8) | menu, Scene view combo |

## 7. Close to the origin (how the code is moved, rule 2)

- **Move, don't rewrite.** A function moves with its body as it is: same statements, same order, same local
  names, same comments (milestone tags like SKY-4 / M3 5d stay). The diff of a step should read as "this block
  moved from ocean_scene.cpp to physical_sky.cpp" plus the few lines that connect it.
- **Names stay.** Members keep their names (`m_skyTransmittanceLut` stays `m_skyTransmittanceLut` inside
  `PhysicalSky`), functions keep theirs (`StartEnvironmentBuild` stays `StartEnvironmentBuild` inside `Environment`).
  Only class names are new. Two renames are exceptions, and only with the developer's yes (§13): `Ocean` (the app)
  and `OceanCompute` (used by every system, says "ocean").
- **What may change:** how a function gets its input (`m_camera` becomes `frame.camera`, `m_directionalLights[0]`
  becomes `sun`), who owns a member, splitting `LoadContent` / `RecordRenderGraph` into the per-system functions
  they already consist of (each block becomes the body of `Initialize` / `Add…Pass`, in the same order), deleting
  §9's dead code, the §10 helpers where the same 10+ lines repeat 3+ times.
- **What doesn't change:** shader code (only file location + how it's loaded), pass names, resource names, panel
  texts, the frame's pass order, behaviour.
- **"Where did it go" (Appendix A):** every old function and member block with its new file + function. Filled in
  during each step and put on the Patroni board, so nothing has to be searched for.

## 8. Frame context + the frame recipe

```cpp
// What every system's Add…Passes gets this frame (filled by OceanApp::RecordRenderGraph).
struct FrameContext
{
    const EV::Camera& camera;
    uint32_t viewportWidth = 1, viewportHeight = 1;
    float deltaSeconds = 0.0f;
    const SunState& sun;
    EV::RGTexture hdrColor, depth;   // valid from the background pass on
};
// Outputs one system hands to the next (graph handles, valid this frame only).
struct EnvironmentFrame { EV::RGTexture cubemap, diffuseIrradiance, specularIrradiance, brdfLut, importance; };
struct SkyFrame { EV::RGTexture transmittance, multiScattering, skyView, aerialVolume; }; // invalid while off
```

Environment changes reach the raster PSOs through ONE callback the App sets (`Environment::SetChangedCallback`), so
`Environment` never knows `EffectPSO` / `OceanPSO`.

`OceanApp::RecordRenderGraph` (~60 lines), in today's declaration order, so the Render Graph window shows
the same passes in the same order:

```text
tlas        = rtScene.AddBuildPasses(rg)                    // Build BLASes, Build TLAS
              oceanSimulation.AddSimulationPasses(rg)       // Spectrum, FFT ×4, Permute, Mips per cascade
env         = environment.AddPasses(rg)                     // imports + Env Importance
sky         = physicalSky.AddLutPasses(rg, frame)           // Transmittance, Multi Scattering, Sky View, Panorama, Aerial volume
frame.hdrColor, frame.depth = rg.Create(...)
              physicalSky.AddBackgroundPass(...) or environment.AddSkyboxPass(...)
              oceanSimulation.AddSurfacePass(rg, frame, env)
              AddObjectsPass(rg, frame, env)                // App: the editor's spawned scenes
              physicalSky.AddAerialApplyPass(rg, frame, sky)
              fog.AddPasses(rg, frame, sky)                 // FOG-1a, the developer's
pt          = pathTracer.AddPasses(rg, frame, tlas, env, sky)
              tonemap.AddPass(rg, shown, viewport)
              rcToy.AddPasses(rg)
rg.Execute(commandList)
```

## 9. Dead code to delete (step 0; each checked with a whole-repo grep, 2026-12-14)

- Members never created, only reset: `m_cubeMesh`, `m_defaultTexture`, `m_rootSignature`, `m_pipelineState`,
  `m_skyboxSignature`, `m_HDRRootSignature`, `m_SDRRootSignature`, `m_HDRPSO`, `m_SDRPipelineState`,
  `m_skyboxTextureMip1`, `m_vertexBuffer(View)`, `m_indexBuffer(View)`, `m_depthBuffer`, `m_depthDescriptorHeap`,
  `m_fenceValues`, `OceanH0Values`, the commented-out member blocks.
- **Loaded at start-up but never drawn:** `m_chessboard` (`ABeautifulGame.gltf`) and `m_boat` (`ship-large.obj`).
  Removing them also makes start-up faster.
- `LoadScene`, `LoadingProgress`, `m_loadingTask`, `m_scene`, and the loading window in `OnGUI` (`m_isLoading` is
  only set inside `LoadScene`, which nothing calls). Scene loading is the editor's job now.
- `LookAtMatrix`, `InitPhillipsSpectrum` (its comment says it was kept on purpose: **ask** before deleting),
  `#define PI` (use `XM_PI`), the duplicate `#include "DX12/skybox_pso.h"`.
- Constructor: `m_pWindow->Update += …OnUpdate` appears twice, and the `Update` / `KeyPressed` / `MouseMoved`
  delegates are never fired by `Window` (it calls the game through `RegisterCallbacks`), so those subscriptions are
  dead. `Resize` and `DPIScaleChanged` stay (those delegates do fire).
- `OnUpdate`: directional lights 1 and 2 + `lightAnimTime` (demo leftovers), and the raster point light rebuilt
  every frame with test values ("White light for testing" is actually blue): **ask** whether the raster keeps it.
- Out of scope, mention only: `EV-Engine/source/demo.cpp` + `header/demo.h` (an older copy of the app inside the
  engine) and the ShaderArt project.

## 10. Formatting and code shape (new files only)

- **One layout per `.cpp`:** file header comment (what the system does, who owns it, when each function runs) ·
  includes (std, engine, app) · anonymous namespace: sizes → Root enums → constants structs (each with a
  `static_assert` on its size, as RcToy does) → small helpers · `Initialize` (one `Create…Pass()` per pass) ·
  `Update` · `Add…Pass` functions · `DrawPanel` · `Release`.
- **Headers:** public API first; private members grouped under section banners: settings (panel) · resources ·
  pipelines · per-frame state.
- **Section banners:** the divider style `DrawOceanParameters` already uses (`// ── Ocean Parameters ──…`, line
  2596), on every section of every new file, to column 120, so the file's outline shows when scrolling.
- **Indentation:** today the `.cpp` uses spaces with 41 tab-indented lines mixed in, the header uses tabs. One style
  (question §13), written into `.editorconfig` (`indent_style` / `indent_size`), applied to the new files.
- **Small helpers, only where the same lines repeat 3+ times today** (in `systems/system_helpers.h`):
  - `RebuildOnReload` (dirty flag + shader reload serial + "built" bookkeeping): transmittance, multiple
    scattering, panorama, env importance, IBL.
  - `CreateFullscreenPipeline(rootSignature, vs, ps, blend, depth)`: raster sky, aerial apply, fog apply.
  - `StaticSamplers::LinearClamp(register)` / `LinearWrap`: `ptLinearClamp` is built inline in `LoadContent` and
    passed to 8 pipelines.
  - `CreateUavTexture(desc, name)`: 8 copies of CreateTexture + SetName.
- **Comments:** stay as they are (rule 2); new comments only on the connecting lines and the file headers. EV's rule
  still holds: comments minimal, the explanations live on the boards and in `knowledge.md`.
- `FloatToHalf` moves to `EV-Engine/header/utility/helpers.h` (`inline`).

## 11. Order of work (each step builds, runs and is checked before the next)

**Branch + commits (developer, 2026-12-15):** the refactor runs on its own branch `refactor/systems`, made from
`path-tracing`, so `path-tracing` stays safe. **One commit per step** (step 0, 1, 2 … each its own commit, message
`Refactor step N: <what moved>` + what was checked, no co-author line), so the developer can review the process
commit by commit. **Commits stay local: Claude never pushes** (developer, 2026-12-15, after step 0 was pushed); the
developer reviews the commits and pushes. Never `imgui.ini`. Before branching, ask
what happens to `path-tracing`'s uncommitted work (this plan + the FOG docs: commit them on `path-tracing` first;
the FOG-1a WIP bits `g_fogFroxelGridSize` + the Fog panel lines: commit, or carry them over as they are). Merging
back into `path-tracing` only when the developer asks.

**Performance (developer: "can you ensure this?"):** the GPU work doesn't change (same passes, same shaders, same
order, same resources), and the CPU only gains a few function calls per frame, so no regression is expected. Two
real risks, both checked: (1) step 1 compiles six shaders with runtime DXC (`LoadSource`, SM 6.6) instead of the
VS-built SM 6.0 `.cso`, which can change code generation; (2) a moved function that starts copying per frame
(vectors, the scene list, a snapshot) where it used to read a member. Measured, not assumed:
- **Baseline before step 0** (Release, laptop, Follow PC clock off, fixed cameras, app warmed up 10 s): frame time
  (ms, average over 10 s) + the per-pass GPU times from the Render Graph window on 3 scenes: the default ocean
  scene, `scenes/showcase/atrium.evscene` (raster, many meshes), `scenes/checks/check_cornell_2026.evscene` with the
  path tracer on (ms per frame, as in the step 7 RR numbers). Also start-up time (launch to first frame).
- **After every step:** the same numbers into the table below. Tolerance: within ±3 % (run-to-run noise on the
  laptop) for frame and pass times. Outside it: find the cause before committing (pass timings show where).
- Start-up time is expected to DROP at step 0 (the chess set and boat no longer load) and may rise slightly at step 1
  (shaders compiled at start-up instead of at build time); both recorded.

**How it is measured (Claude, 2026-12-15):** Release, default window layout (viewport 1843 × 1065), the scene opened
with `--scene`, **Default preset applied** (fixed sun 280 / 5 / 341, "Sun from time of day" off), Render Graph tab
open, 30 s warm-up (10 s for the "before" row), then 6 readings 2 s apart of the Stats "Frame" line + the Render
Graph "GPU" total, each with the Stats "Viewport" line (must read 1843 × 1065); only then the panel is dragged up for
the pass list (sorted by `#`), because a smaller viewport gives more fps. **Two gates:** the per-pass GPU times
(GPU work; stable to ~0.002 ms) and the frame time in its steady state. The laptop's CPU flips between a ~2.6 ms and
a ~3.05 ms state in the CPU-bound ocean scene (one build, step 0: 2.61, then 2.64 → 3.03 within a run, then 3.08) and
settles in the warm state after ~20 s; a run that looks off gets 2 more runs and the median. The GPU total moves
±8 % with the GPU clock, so it's only a hint. Start-up = launch to window (± 1 s between runs). Screenshots:
`C:\Projects\DX12\Resources\Screenshots\Refactor\<step>\` (outside the repo). Scripts: Claude's scratchpad
`measure.ps1` / `sample.ps1` / `evcap.ps1`.

| Step | Ocean ms (GPU) | Atrium ms (GPU) | Cornell 2026 PT ms (GPU) | Start-up s | Passes (ocean / atrium / Cornell) | Notes |
|---|---|---|---|---|---|---|
| before (08ade08) | 3.04 (2.1–2.6) | 2.81 (1.1–1.2) | 7.31 (6.8–8.0) | 5–7.5 | 35 / 8 / 9 (1 skipped) | |
| 0 | 3.08 steady (runs 2.61 / 2.64→3.03 / 3.08; per-pass GPU = before) | 2.79 (1.2) | 7.21 (6.8–7.0) | 1.4–1.8 | same, same order | chess + boat no longer loaded (live textures 79 → 46); the atrium's cyan glow on the plinth was the deleted test light at (0, 1, 0); Debug silent (ocean 30 s, atrium 45 s) |
| 1 | 2.56 (fast state; GPU 1.6–1.9) | 2.76–3.06 (1.2–1.3) | 7.30 median of 3 runs (7.26 / 7.30 / 7.08–7.67) | 1.7–1.9 | same, same order; Objects 0.404 (0.428), Tonemap 0.011 / 0.019 (same), Physical Sky 0.017 (0.018) | atrium picture = step 0 bit for bit (max diff 0 over 1.86 M pixels): the SM 6.6 runtime compile changes nothing visible; hot reload of a moved shader works (`pixel` ps_6_6 "Reloaded"); Debug silent (ocean 30 s, Cornell 45 s); start-up unchanged despite 10 more runtime compiles |
| 2 | 3.03 (warm state; GPU 2.3–2.4) | 2.85–3.02 (1.2–1.3) | 7.05 (one reading 7.56; GPU 6.8–7.5) | 1.7–1.8 | same, same order | CPU-only move, no GPU change. Presets: "Gloomy Ocean" loads from `presets/ocean_presets.json`, applies, Overwrite rewrites the file identically except `skybox` (its HDR isn't on the laptop, so the editor keeps `sky4k` and Capture saves that: same as before the move); Save Current As + Delete give back the same bytes; `--preset Storm` applies Storm; file restored after the test. `cl /Zs` Release + Debug defines clean; Debug run done with step 3's build |
| 3 | 2.48–2.71 (fast state; GPU 1.5–1.9) | 2.53–2.72 (1.1) | 6.65 (one reading 7.52; GPU 6.3–7.3) | 1.6–1.8 | same, same order | atrium picture = steps 1 + 2 bit for bit (the `--scene` camera survives: `SyncFromCamera` works); right-drag look, W (stops on release: 2 shots 1 s apart identical), Shift + E, Ctrl + scroll tooltip "25.0 m/s" (16 × 1.25²), scroll FoV, R to (0, 5, −20); Debug silent (ocean 30 s, atrium 45 s; covers step 2 too) |
| 4 | 2.46–2.64 (fast state; GPU 1.63–1.90) | 2.58–2.79 (1.10–1.13) | 6.68–6.73 (GPU 6.19–7.11) | 1.3–1.8 | same, same order; per-pass = step 3 within ~0.003 ms except one Ocean Surface reading 0.309 (0.289) while the GPU total read +5 % (GPU clock) | atrium picture = step 3 bit for bit (run 2; run 1 had 4 helmet glint pixels off = run-to-run noise, run 2 vs run 1 shows the same 4). Time of day at start-up: Position (−120.6, 100.7, −412.3) = elevation 13.2° / azimuth 196.3° = the panel's readouts, distance 441 kept; Play 3 s at 600× = 13:49 to 14:19, Follow PC clock unticks, sun 11.6° / 203.3°; `--preset Storm`: clock off, Position 259 / 94 / 356, grey color. Debug silent (ocean 30 s, atrium 45 s) |
| 5 | 2.48–2.61 (GPU 1.57–1.95) | 2.65–2.87 (1.13–1.18) | 7.29 median of 3 runs (7.27–7.40 / 6.28–6.61 / 7.28–7.34; GPU 6.0–7.2) | 1.4–1.8 | same, same order; per-pass = step 4 within 0.002 ms except Path Tracer 0.366 (0.336), which follows the GPU's two speed states (run 2 of the same build was the fast one) | atrium picture = step 4 bit for bit. `--preset "Harbour Lights"` (bay2k.hdr, remembered while the physical sky is the environment); Physical sky off: bay2k back as background + reflections, importance map rebuilt (3 to 4); `ibl_specular.hlsl` touched: IBL hot reload rebuilds from bay2k (5); Physical sky on: physical sky back (6). Debug silent (ocean 30 s, atrium 45 s). Found while checking, NOT from this step: the first frames show the ocean too bright (start-up burst: bright until "Physical sky bakes" reads 1, ~0.1 s in Debug) because the start-up environment is the HDR file until the first bake is swapped in (since SKY-6a + fix B). Fix A (the first bake skips the 8-frame wait) = its own commit, LATER (developer, 2026-12-15) |
| 6 | 2.56–2.69 (GPU 1.64–1.99) | 2.43–2.54 after a 2 min cool-down (GPU 1.13–1.18); hot: 2.81–2.96 (1.27–1.37) | 6.80–6.92 after the cool-down (GPU 6.2–6.7); hot runs 7.40 / 7.92 / 7.92 | 1.4–1.8 | same, same order; the moved sky passes cost the same (Sky View LUT 0.000, Sky Aerial Perspective 0.000–0.001, Physical Sky 0.016–0.017); in the hot runs untouched passes slowed by the same share (Build TLAS 0.213 to 0.216, Objects 0.399 to 0.406) = GPU clock after ~40 min of back-to-back tests, confirmed by the cool-down run | atrium picture = step 5 bit for bit. Aerial perspective in the static atrium: off differs (max 14), on again = the first shot bit for bit, distance scale 1 changes the haze (diffs taken outside the panel tooltips, which overlap the viewport's right edge). Time of day Play: bakes 1 to 114 in 5 s. Environment hand-off as in step 5 (preset HDR remembered, Physical sky off brings it back, IBL hot reload, on again: importance map 3/4/5/6). Debug silent (ocean 30 s, atrium 45 s) |
| 7 | 2.52–2.61 (GPU 1.60–2.05) | 2.55–2.87 (GPU 1.12–1.20) | 7.09–7.20 (GPU 6.71–6.90) | 1.3–1.8 | same, same order; per-pass = step 6 (atrium Build TLAS 0.195 / 0.194, Objects 0.384 / 0.382, PT Debug 0.022 / 0.019; Cornell Build TLAS 0.095 / 0.094, Objects 0.118 / 0.114; Path Tracer 0.324 / 0.402 in the shrunk viewport follows the GPU's speed state) | atrium picture = step 6 bit for bit. Path tracer on `check_glass_cornell` (90 s each): UseNee on 23,535 spp = off 25,045 spp within 0.20 / 255 in 9 regions (walls, balls, caustics, shadow); the hot reload restarted the average (shader reload count in the snapshot works). White furnace: balls 171.4–171.8 vs walls 171.6–174.0, open sky 180 = M3 step 7's values. PT Debug views Normal, Instance, Barycentrics, Depth difference (all green: PT depth = raster depth, t1), Sky, Env pdf check + round trip (green: t5). "Enable Path Tracing" off switches the Scene panel to Raster, on to the path tracer. Point light: Add restarts the average (29,940 to 581 spp) and lights the box at its default position; Remove restarts it and the image comes back within 0.10 / 255. Debug silent (ocean 30 s, atrium 45 s, Cornell 2026 with the path tracer on 20 s) |
| 8 | 2.54–2.62 (GPU 1.62–1.98) | not measured (quick run: image only) | not measured (no PT code touched) | ~1.5 | same 35 passes, same order (ocean); ocean passes = step 7 within ~0.002 ms; one snapshot read Sky View LUT 0.323 ms (a timer attribution blip: the second run read 0.017, as before); Ocean Surface 0.386 / 0.390 (moves with the random waves on screen, 0.29–0.61 in earlier steps) | Quick checks (developer had to leave): atrium picture = step 7 bit for bit; `--preset Storm` applies its wind / fetch / scale / swell + overcast sky; Debug silent (ocean 30 s). Wind slider regenerates the waves (checked by the developer). Not run this time: New Scene without ocean, user preset round trip |
| 9 | 3.03 / 3.32–3.36 hot, 3.02–3.12 after a 2 min cool-down (GPU 2.09–2.56) | 2.65 (GPU 1.12) | 7.75–7.80, then 9.5 as the GPU heated within the run (GPU 7.3 to 10.5) | ~1.5–2.4 (loaded) | same, same order: ocean 35 / 30 resources / 3.5 MB, atrium 8 / 15 / 5.9 MB, Cornell 9 (1 skipped) / 16; untouched passes slowed by the same share in the hot runs (ocean FFTs 0.035–0.036 vs 0.026, back to 0.030–0.033 after the cool-down; Cornell Build TLAS 0.102 vs 0.095, Objects 0.128 vs 0.118) = the laptop's GPU clock after ~4 h of work, not the step (it adds no GPU work: same passes and constants, the inputs only travel in one struct) | Written by the developer (FrameContext, the new signatures, the recipe, OceanApp rename), guided one step per message; Claude did the 9.2 aerial pass + 9.3 + 9.4 + 9.5 renames + 9.6 file/class rename on the developer's "do it", and the tidy pass. Atrium picture = step 8 bit for bit (max diff 0). Path tracer accumulates on Cornell 2026. Debug silent (ocean 30 s, atrium 45 s, Cornell with the path tracer on 20 s). Step 8's leftovers: File > New Scene = 6 passes, no ocean / BLAS / TLAS passes; dragging "Ocean" back = 35 passes; user preset Save Current As + Apply + Delete gives the file back byte for byte (hash). A cool-laptop perf row is worth repeating at the start of the next session |
| 10 | 2.52–2.60 (GPU 1.58–1.94), through a scene file with the OLD camera (0, 5, −20; the default start pose changed in the same session) | 2.69–2.79 (GPU 1.20–1.23) | 7.41–7.49 (GPU 7.02–7.34) | not timed | same: ocean 35 / 30 resources, atrium 8 / 15, Cornell 9 (1 skipped) / 16; compute passes = earlier rows (FFT 0.026, Ocean Mips 0.033–0.047). **Measured after the commit (developer's choice), frame times from the Stats FPS (1000 / FPS), viewport 1850 × 1065 (the developer's layout; earlier rows 1843 × 1065).** The per-pass list was read at the full viewport this time, so raster passes read ~2× the earlier rows (Ocean Surface 0.77, Objects 0.76, Physical Sky 0.046–0.056, Tonemap 0.033–0.118), which were read after dragging the Render Graph panel up (a smaller viewport); frame + GPU totals at the full viewport match. GPU state logged with nvidia-smi: after 15 min idle the laptop GPU stays at 64 °C; under load it reaches 87 °C and thermal-throttles within ~1 min (atrium end 1290 MHz, Cornell end 915 MHz of 1635), so atrium Build TLAS 0.245 (0.195 cool) and Cornell are at a throttled clock. A first attempt right after the step 10 checks was thrown away (87 °C, 1140 MHz) | UI only, no GPU change. Sky + Fog tabs: with no saved entry in `imgui.ini` they join Path Tracing's tab bar (Inspector, Path Tracing, Sky, Fog); Window > Reset Layout puts all six right-slot panels in one tab bar; the Window menu lists Sky + Fog. Path Tracing panel: no sky / fog / sun disk lines left; Sky tab: Physical sky (off = the sky4k HDR back, on = the physical sky again), bake counter, Aerial perspective, Distance scale; Fog tab: Fog, density, range, albedo; Light Parameters: Sun disk lines under Time of day. Debug silent (ocean 30 s). Same session, own commit: the start camera = the developer's `camera.evscene` pose (pitch −3.6°, yaw 29.5°, 1.65 m), R goes back to it (HDR clouds identical after turning + R) |

Before step 0 also screenshot the Render Graph window's pass list, the default scene, `check_cornell_2026` (PT) and
each panel. Every step compares against these.

| Step | What | Check |
|---|---|---|
| 0 | Delete §9's dead code (after the two questions) | builds; start-up faster; scene identical |
| 1 | Shaders to `EV-Engine/shaders/` + `LoadSource` (IBL, skybox, tonemap, `vertex`/`pixel`); `OceanCompute` + `ConvolutionCompute` move into the engine (renamed or not, §13) | hot reload works for each; image identical |
| 2 | `OceanPresets` (app) + `FloatToHalf` to `helpers.h` | presets load / apply / save (`presets/ocean_presets.json` round trip) |
| 3 | `CameraController` (+ the camera becomes a normal App member, not static) | WASD, mouse look, Ctrl + scroll, R reset, editor camera sync |
| 4 | `Sun` + `SunState` | time of day, Play, preset sun; PT image unchanged |
| 5 | `Environment` (IBL, async build, importance, skybox pass) | HDR drop in the editor, IBL hot reload, physical sky on/off |
| 6 | `PhysicalSky` | sky passes in the Render Graph window, sun drag rebakes, aerial perspective |
| 7 | `RaytracingScene` + `PathTracer` | PT check scenes: UseNee A/B + white furnace as before; PT Debug views |
| 8 | `OceanSimulation` + `ocean_spectrum.cpp` (app) | presets look the same; spectrum regenerates; no ocean placed = no ocean passes |
| 9 | `OceanApp` + `FrameContext` + the frame recipe; `ocean_scene.*` renamed | Render Graph pass list identical to the "before" screenshot |
| 10 | Panels: split "Path Tracing" into Path Tracing / Sky / Fog (+ Sun into Light) **after the developer approves** | docking: new panels at `DockSlot::Right`; `imgui.ini` never committed |
| 11 | Contract check (§5) per system; formatting pass (§10); docs: EV `CLAUDE.md` code map, `knowledge.md` §2.1 hook points, build log, Appendix A complete; shader comments that still say "must match … in ocean_scene.cpp" (the sky shaders + `sky_common.hlsli` since step 6, `pt_common.hlsli`'s `g_envImportanceSize` since step 5: comments only, found at step 7) | grep: no system includes an OceanRenderer header; grep `ocean_scene` in `EV-Engine/` finds nothing. **Done 2026-12-16:** no system includes an app or editor header, no asset paths, all shaders via `LoadSource`; `ocean_scene` is left only in "moved from ocean_scene.cpp in step N" history lines of file headers (kept on purpose); helpers + `Settings` skipped, Tonemap stays in the app (developer) |
| 12 | The Patroni board (§12) | the developer can find every old function from the board |

Per step: Debug + Release build (the developer builds in VS; Claude compile-checks with `cl /Zs`), debug layer
silent, the "before" screenshots compared, the performance row filled in, a ClaudeHighlights step per refactor
step (cleared at its commit), then the step's commit on `refactor/systems`, local only (no push; never `imgui.ini`).

## 12. The Patroni board (step 12, after the refactor)

Course format (EV `CLAUDE.md`, "Visualizing a concept"): a hub "EV systems · how the engine fits together 📍 START
HERE" under the practice board, with:
- **The three layers** as one diagram (nodes per system, arrows = "depends on"), the contract (§5) beside it.
- **One card per system:** what it owns, what it reads (`FrameContext`, `SkyFrame`, …), what it hands on, its panel,
  its files, and "moved from" (its rows of Appendix A, with the old line ranges).
- **The frame recipe** as a flow, pass by pass, with which system adds each pass (matches the Render Graph window).
- **Where did my code go:** Appendix A as a searchable table.
- **Add a system / start a new project:** two checklists, linked to the 🔧 P0 plumbing board.
- Practice (⑤): "which system owns X", "trace the sun from the panel to the path tracer", "what would a new
  project need for a physical sky".

## 13. Questions for the developer before step 0

1. The app class's name: `OceanApp` (my pick), or another?
2. Indentation for the new files: 4 spaces (most of today's `.cpp`) or tabs (the header)?
3. Delete `InitPhillipsSpectrum` and the raster test point light, or keep them?
4. Panel split (step 10): Path Tracing / Sky / Fog / Light, OK?
5. Rename `OceanCompute` to `ComputePipeline` when it moves into the engine (step 1), or keep the name?
6. Do you want one step yourself, in the FOG plumbing style (e.g. step 4 `Sun` or step 9's frame recipe)?
7. Root-parameter enums: today's `namespace SkyViewRoot { enum { … }; }` or nested in the class like `OceanCompute::RootParameters`?

**Answers (developer, 2026-12-15, laptop):**
1. **`OceanApp`** (files `ocean_app.h/.cpp`).
2. **Tabs, size 4** for the new files, written into `.editorconfig` (the developer's own typing: `fog.h`, `main.cpp`, the headers).
3. **Delete both** `InitPhillipsSpectrum` and the raster test point light (step 0).
4. **Split the panels** into Path Tracing / Sky / Fog / Light (step 10).
5. **`ComputePSO`** (matches `EffectPSO` / `SkyboxPSO` / `SDRPSO`), files `compute_pso.h/.cpp` in the engine.
6. **The developer writes step 9** (`OceanApp` + `FrameContext` + the frame recipe), guided one step per chat
   message like the FOG plumbing. Claude prepares the systems' `Add…Passes` so step 9 is only the wiring.
7. **Nested in the class:** each system declares its Root enums in its header's private part
   (`class PhysicalSky { enum SkyViewRoot { … }; }`), like the developer's `OceanCompute::RootParameters`. The
   namespaces were only there to keep bare names apart in one big file. The enum's name and values stay.

## Appendix A: where did it go (planned; filled in per step)

| Today (`ocean_scene.*`) | After |
|---|---|
| `Ocean` (class), `LoadContent`, `OnUpdate`, `OnRender`, `OnGUI`, `DrawMenu`, `ResizeViewport`, input handlers | `OceanApp` (`ocean_app.*`) |
| WASD / pitch / yaw / speed, camera part of `OnUpdate`, `m_pAlignedCameraData` | `CameraController` |
| `UpdateSunFromTimeOfDay`, `GetPtSunConstants`, time-of-day members, `m_ptSun*`, `DrawLightParameters` (sun + time) | `Sun` (`SunState`): done in step 4, see its row below |
| `CreateBRDFLUT`, `UpdateImageBasedLighting`, `SetEnvironment`, `BuildEnvironment`, `StartEnvironmentBuild`, `ApplyEnvironment`, `EnvironmentMaps`, Env Importance pass, Skybox pass | `Environment`: done in step 5, see its row below |
| `UpdatePhysicalSkyEnvironment` (bake hand-off), sky LUT passes, panorama, `CreateSkyRasterPipelineState`, `CreateSkyAerialApplyPipelineState`, raster sky + aerial passes | `PhysicalSky`: done in step 6, see its row below |
| BLAS / TLAS members, the gather in `OnRender`, Build BLASes / Build TLAS passes | `RaytracingScene`: done in step 7, see its row below |
| `PathTracerSceneChanged`, `BindPathTracingResources`, `GetPtPointLights`, PT Debug + Path Tracer passes, `DrawPathTracingPanel` (PT part) | `PathTracer`: done in step 7, see its row below |
| Tonemap pass, `m_sdrPSO` | **stays in `OceanApp`** (developer, 2026-12-16, step 11): ~15 lines, its shader already in `EV-Engine/shaders/post` |
| spectrum functions, `GenerateH0`, cascades, ocean passes, `DrawOceanParameters`, `RegenerateSpectrum` | `OceanSimulation` (app): done in step 8, see its row below |
| `OceanPreset`, built-ins, JSON IO, `CaptureOceanPreset` / `ApplyOceanPreset` / `Load…` / `Save…`, `DrawOceanPresets` | `OceanPresets` (app); `ApplyPreset` in the App |
| `FloatToHalf` | `utility/helpers.h` |
| **Step 1:** `OceanCompute` (constructors, `SetPipelineState`, `CreatePipelineState`, members) | `EV::ComputePSO` (`EV-Engine/header/DX12/compute_pso.h`, `source/DX12/compute_pso.cpp`, next to `EffectPSO` / `SkyboxPSO`); used by the sky, PT, env importance and RcToy |
| **Step 1:** `OceanCompute`'s 4 ocean `Dispatch` helpers + `RootParameters` + `MipChainLevels` | `OceanCompute : EV::ComputePSO` (app, `ocean_compute.h/.cpp`), into `OceanSimulation` at step 8; the unused env-cubemap `Dispatch` overload (a copy of `ConvolutionCompute::Dispatch`) and the unused `m_phasePSO` / `m_fftPSO` members deleted |
| **Step 1:** `ConvolutionCompute` | `EV::ConvolutionCompute` (`EV-Engine/header/DX12/convolution_pso.h`), constructor takes a loaded shader |
| **Step 1:** 10 shaders from `OceanRenderer/shaders` | `EV-Engine/shaders/ibl/` (ibl_convolution, ibl_specular, brdf_lut, pano_to_cubemap_CS), `raster/` (vertex, pixel, skybox_VS/PS), `post/` (HDR_to_SDR_VS/PS); loaded with `LoadSource` at `cs/vs/ps_6_6`; `ShaderLibrary` now searches every subfolder of `EV-Engine/shaders`; `EffectPSO` / `SkyboxPSO` / `SDRPSO` take loaded shaders (`BasePSO::SetShaders`); `PanoToCubemapPSO` (engine) no longer reads the app's `.cso` |
| **Step 2:** `OceanPreset` (struct), `g_oceanPreset*` file format, `WriteOceanPreset` / `ReadOceanPreset`, `ColorFromHex`, `BuiltInOceanPresets`, `LoadOceanPresets`, `SaveOceanPresets`, `DrawOceanPresets`, `m_oceanPresets` / `m_selectedOceanPreset` / `m_oceanPresetName` / `m_oceanPresetStatus` | `OceanPresets` (app, `OceanRenderer/include/ocean_presets.h`, `source/ocean_presets.cpp`), same names; `Ocean` owns it as `m_presets`. `CaptureOceanPreset` / `ApplyOceanPreset` stay in `Ocean` (they touch the ocean, sky and sun) and reach `OceanPresets` as two callbacks given to `Initialize`; the `--preset` inner loop became `OceanPresets::SelectOceanPreset(name)` |
| **Step 3:** WASD / arrows / Q / E / Shift + R cases of `OnKeyPress` / `OnKeyRelease`, the right-drag part of `OnMouseMove`, `OnMouseWheel` (speed + FoV), the "Update Camera" block of `OnUpdate`, the speed tooltip of `OnGUI`, the editor's camera-changed lambda, `m_forward` … `m_down`, `m_pitch` / `m_yaw`, `m_shift`, `m_cameraSpeed` / `m_cameraSpeedChangedTime`, `CameraData` + `m_pAlignedCameraData` | `EV::CameraController` (`EV-Engine/header/systems/camera_controller.h`, `source/systems/camera_controller.cpp`): `OnKeyPress`, `OnKeyRelease`, `OnMouseMove`, `OnMouseWheel`, `Update(deltaTime)`, `DrawSpeedTooltip`, `SyncFromCamera` (the lambda's body), `Initialize` (the start pose for R, was in the constructor); same member names. The viewport-focus checks stay in `Ocean`'s handlers. `Ocean::m_camera` is a normal member now (was `static`), owner of `m_cameraController` |
| **Step 4:** `m_directionalLights`, `m_ptSunEnabled` / `m_ptSunRadiusDegrees` / `m_ptSunIrradiance`, `m_sunFromTimeOfDay`, `m_timeOfDay*`, `m_northDegrees`, `UpdateSunFromTimeOfDay`, the directional light block of `OnUpdate`, the sun lines of `LoadContent` (`resize(1)` + `ReadPcClock`), the "Directional Light" + "Time of day" sections of `DrawLightParameters`, the sun disk lines of `DrawPathTracingPanel`, the sun half of `GetPtSunConstants`, the preset's sun lines of `ApplyOceanPreset` | `EV::Sun` (`EV-Engine/header/systems/sun.h`, `source/systems/sun.cpp`): same member names; `Initialize`, `Update(deltaTime, camera)` (time of day, then the light's directions; runs after the camera moved), `UpdateSunFromTimeOfDay` (private), `GetState()` → `SunState` (direction, cos θ_max, disk radiance, illuminance = color × irradiance, playing), `GetDirectionalLights`, `GetPosition` / `GetColor` / `ApplyPreset` (presets), `DrawPanel` (Light panel sections), `DrawSunDiskPanel` (Path Tracing panel, same spot until step 10). `GetPtSunConstants` stays in `Ocean` (packs `SunState` + the camera's height for the path tracer, moves with `PathTracer` at step 7); the Sky View LUT, panorama key and raster sky read `m_sun.GetState()` |
| **Step 5:** `CreateBRDFLUT`, `UpdateImageBasedLighting`, `SetEnvironment`, `BuildEnvironment`, `StartEnvironmentBuild`, `ApplyEnvironment`, `EnvironmentMaps`; the IBL constants (`g_brdfTextureSize`, `g_specularMipLevels`, `g_skyboxCubemapSize`, `g_specularSampleCount`), `EnvImportanceRoot` + `g_envImportanceSize/Mips`; members `m_skybox`, `m_skyboxPSO`, `m_skyboxTexture`, `m_skyboxCubemap`, the irradiance maps + BRDF LUT and their SRVs, `m_iblShaderVersion`, the 3 convolution PSOs + `m_convolutionPlaneSize/SampleCount`, `m_envImportance*`, `m_hdrPanorama`, `m_physicalSkyEnvironmentActive`, `m_pendingEnvironment(Fence)`; from `LoadContent`: the skybox cube, the convolution + BRDF root parameters, the importance PSOs, the 4 IBL/skybox PSOs, the importance texture; from `OnUpdate`: the skybox PSO lines; from `RecordRenderGraph`: the 4 imports + "Env Importance" + "Skybox" passes; the importance map's panel line; from `UpdatePhysicalSkyEnvironment`: the pending-build swap, the release list + compute wait + build start, the HDR fallback | `EV::Environment` (`EV-Engine/header/systems/environment.h`, `source/systems/environment.cpp`): same names for all moved functions and members; new connecting functions `Initialize(copyCommandList)`, `Release`, `SetChangedCallback` (the two `SetIBLTextures` calls are the app's callback now), `Update(camera)` (skybox PSO lines), `AddPasses(rg)` → `EnvironmentFrame`, `AddSkyboxPass(rg, env, hdrColor, depth, camera)`, `DrawPanel` (importance line), `StartPendingBuild` / `UpdatePendingBuild(keep)` / `RestoreHdrEnvironment` (the three blocks of `UpdatePhysicalSkyEnvironment`, bodies unchanged), getters `GetCubemap` / `GetCubemapSRV` / `GetImportance` / `IsBuildPending` / `IsPhysicalSkyEnvironmentActive`. `EnvironmentMaps` is `EV::EnvironmentMaps`. `UpdatePhysicalSkyEnvironment` stays in `Ocean` (PhysicalSky's at step 6), now 20 lines of calls. Environment builds its own linear clamp sampler for the importance PSOs (same desc as the app's `ptLinearClamp`; `StaticSamplers` helper at step 11). Dropped as dead: `viewProjMatrix` + a commented-out line in `OnUpdate`, the app's now-unused `convolution_pso.h` / `skybox_pso.h` includes |
| **Step 6:** the sky constants + Root enums (`SkyLutRoot`, `SkyMultiScatRoot`, `SkyViewRoot` + `SkyViewConstants`, `SkyRasterRoot` + `SkyRasterVs/PsConstants`, `SkyPanoramaRoot` + `SkyPanoramaConstants`, `SkyAerialPerspectiveRoot` + constants, `SkyAerialApplyRoot` + constants, the `g_sky*` sizes); members `m_skyTransmittance*`, `m_skyMultiScat*`, `m_skyView*`, `m_skyPanorama*` + `SkyPanoramaKey` + the bake bookkeeping, `m_physicalSkyMaps`, `m_skyRaster*`, `m_skyAerial*`, `m_physicalSky`; `UpdatePhysicalSkyEnvironment`, `CreateSkyRasterPipelineState`, `CreateSkyAerialApplyPipelineState`; from `LoadContent`: the SKY-1…5 root parameters, pipelines and the 5 textures; from `RecordRenderGraph`: the 4 LUT passes + panorama bake + aerial volume, "Physical Sky", "Aerial Perspective"; the 4 sky lines of the Path Tracing panel | `EV::PhysicalSky` (`EV-Engine/header/systems/physical_sky.h`, `source/systems/physical_sky.cpp`): same names for all of it; connecting functions `Initialize`, `Release` (the two map sets), `UpdatePhysicalSkyEnvironment(environment)`, `AddLutPasses(rg, camera, sun, environment)` → `SkyFrame` (transmittance, multiScattering, skyView, aerialPerspective), `AddBackgroundPass(rg, sky, hdrColor, depth, camera, sun)`, `AddAerialApplyPass(rg, sky, hdrColor, depth, camera, w, h)` (returns at once when the volume is invalid; recomputes the same inverse view-projection the volume used), `DrawPanel(environment)`, `IsEnabled()`, `GetTransmittanceLut()` (the path tracer's t7). Its own linear clamp sampler (same desc as `ptLinearClamp`). `GetPtSunConstants` reads `m_physicalSky.IsEnabled()`; the PT passes read `sky.transmittance` |
| **Step 7:** `m_blasCache`, `m_rtInstances`, `m_rtInstanceTable`, `m_rtInstancesFound`, `m_tlas`, `m_tlasBuild`, `m_blasBuilds`; the gather block of `OnRender` (CollectGarbage, the visitor, the instance cap, TakePendingBuilds, PrepareTlas); the "Build BLASes" + "Build TLAS" passes of `RecordRenderGraph`; the "BLAS cache" / "Instances" / "TLAS" lines of `DrawPathTracingPanel` | `EV::RaytracingScene` (`EV-Engine/header/systems/raytracing_scene.h`, `source/systems/raytracing_scene.cpp`): same member names; `Gather(commandList, scenes, maxInstances)` (the app passes the editor's spawned scenes and `g_maxRtInstances`, so the system never sees the editor), `AddBuildPasses(rg)` → the TLAS handle, `DrawPanel`, getters `GetInstances` / `GetInstanceTable` / `GetInstancesFound` / `GetTlas` |
| **Step 7:** `PtDebugRoot`, `g_ptTextureSlot*`, `g_maxRtInstances`, `PtInstanceData`, `PtEmissiveLight`, `RawBufferSrvDesc`, `PtDebugConstants`, `g_ptDebugViews`; members `m_pathTracingEnabled`, `m_ptDebugView`, `m_ptDebugPSO`, `m_pathTracerPSO`, `m_ptNullBufferSrv` / `m_ptNullTextureSrv`, `m_ptAccumulation` + `m_ptSampleCount` / `m_ptFrameIndex` / `m_ptEmissive*Count` / `m_ptResetRequested`, `PtPointLightSettings` + `m_ptPointLights` + `PtPointLight`, `PtMaterialKey`, `PtSceneSnapshot` + `m_ptLastSnapshot`; functions `PathTracerSceneChanged`, `BindPathTracingResources`, `GetPtPointLights`, `GetPtSunConstants`; from `LoadContent`: the PT root signature, both PSOs, the null views, the two samplers, the accumulation texture; from `ResizeViewport`: the accumulation resize; from `RecordRenderGraph`: `++m_ptFrameIndex`, "PT Debug", "Path Tracer"; from the panels: the device lines + "Enable Path Tracing", "PT Debug" view, "Path tracer" counts, "Reset accumulation", "Point Lights (path tracer only)" | `EV::PathTracer` (`EV-Engine/header/systems/path_tracer.h`, `source/systems/path_tracer.cpp`): same names for all of it (`g_maxRtInstances` is an `inline constexpr` in the header, also read by the app's `Gather` call). Connecting pieces: `PathTracerInputs` (scene, TLAS handle, environment + `EnvironmentFrame`, physical sky + `SkyFrame`, depth, camera, `SunState`, viewport size; filled by the app, copied into the pass lambdas; step 9's `FrameContext` can take over its camera / sun / depth / viewport part), `PathTracerFrame` (`ptDebug`, `ptAccumulation`: the Tonemap's choices), `Initialize(width, height)`, `Release`, `Resize`, `AddPasses(rg, inputs)`, `DrawEnablePanel` (returns "toggled": the app switches its Scene panel view, `SceneView` stays the app's), `DrawPanel(scene)`, `DrawResetButton`, `DrawPointLightsPanel`, `IsEnabled`. The bodies read `inputs.camera` / `inputs.scene.GetInstances()` / `inputs.environment` / `inputs.physicalSky` / `inputs.sun` / `inputs.viewportWidth` where they read Ocean's members. `pt_common.hlsli`'s "must match … in ocean_scene.cpp" comments point at `systems/path_tracer.*` now (comments only) |
| **Step 8:** members `m_oceanPlane`, `m_spectrumDirty`, `m_oceanTime`, `m_displacementPSO`, `m_oceanPSO` / `m_fftPSO` / `m_permutePSO` / `m_mipChainPSO`, `m_mipChainCounters`, `JonswapParameters` + `m_jonswapParams`, `m_foamDetailTexture`, `OceanData` + `m_oceanCascades` + `m_oceanCascadesNumber`, `m_oceanPatchSizes`, `m_foamParameters`; `OCEAN_SUBRES` / `OCEAN_PLANE_SIZE` / `OCEAN_DEPTH`; from `LoadContent`: the plane, the foam texture, the built-in "Ocean" object, patch sizes + `UpdateSpectrumParameters` + `GenerateH0`, the 4 compute root parameters + PSOs, the surface PSO, the mip chain counters, the Default render + foam parameters; from `OnUpdate`: the ocean clock (was a `static`), foam time step + thresholds; from `RecordRenderGraph`: the spectrum rebuild check, the per-cascade passes, "Ocean Surface"; `DrawOceanParameters`' Wind / Spectrum / Lighting / Foam; the ocean half of `CaptureOceanPreset` / `ApplyOceanPreset`; `DispersionRelation`, `DispersionDerivative`, `NormalizationFactor`, `Cosine2s`, `SpreadPower`, `TMACorrection`, `DirectionSpectrum`, `ShortWavesFade`, `GenerateH0`, `GaussianRandom`, `JONSWAP`, `JonswapAlpha`, `JonswapPeakFequency`, `UpdateSpectrumParameters`, `RegenerateSpectrum` | `EV::OceanSimulation` (app: `OceanRenderer/include/ocean_simulation.h`, `source/ocean_simulation.cpp`, spectrum maths in `source/ocean_spectrum.cpp`): same names and bodies. Connecting functions: `Initialize(copyCommandList, editor, camera)` (keeps an `Editor*` for the built-in "Ocean" objects, so the four `m_editor->GetBuiltInObjects("Ocean")` lines stay as they were), `Release`, `Update(deltaTime)`, `AddSimulationPasses(rg)` → `SimulationFrame` (the cascade handles + `placed`), `AddSurfacePass(rg, simulation, env, hdrColor, depth, camera)`, `DrawPanel(drawObjectLighting)` (the app's "Object IBL" slider is a callback inside the Lighting section), `CapturePreset` / `ApplyPreset` (like `Sun::ApplyPreset`), `IsPlaced`, `GetDisplacementPSO` (lights + image based lighting). Stay in the app: the "No ocean in the scene" lines + the presets block of `DrawOceanParameters`, the preset's skybox + sun, the camera planes. Not changed: the free spectrum functions stay global, as they were |
| **Step 9 (the developer's):** `Ocean` (class), `ocean_scene.h/.cpp`; the loose per-frame arguments of the systems' `Add…` functions (`camera`, `sun`, `hdrColor`, `depth`, `viewportWidth/Height`), the two `const RGTexture hdrColor / depth` locals of `RecordRenderGraph`, `PathTracerInputs`' `depth` / `camera` / `sun` / `viewportWidth` / `viewportHeight` | `OceanApp` (`OceanRenderer/include/ocean_app.h`, `source/ocean_app.cpp`, git mv; the file switched to tabs, `.editorconfig` section). `EV::FrameContext` (`EV-Engine/header/systems/frame_context.h`): `camera` (the only reference), `sunState`, `viewportW` / `viewportH`, `hdrColor`, `depth`, one `const frameData` at the top of `RecordRenderGraph` (it creates the two targets). New signatures: `PhysicalSky::AddLutPasses(rg, frame, environment)`, `AddBackgroundPass(rg, frame, sky)`, `AddAerialApplyPass(rg, frame, sky)`, `Environment::AddSkyboxPass(rg, frame, env)`, `OceanSimulation::AddSurfacePass(rg, frame, simulation, env)`; `PathTracerInputs.frame` (a copy, first member: the path tracer's lambdas and helpers copy `inputs`), bodies read `inputs.frame.…`. Lambdas that drew with the camera capture `&camera = frame.camera` (the app's camera, not the local `frameData`). The fog keeps `AddPasses(rg)` until FOG-1a P2 |
| **Step 10:** the "Path Tracing" panel's sky lines, fog lines and sun disk lines (`DrawPathTracingPanel`) | New panel **"Sky"** = `m_physicalSky.DrawPanel(m_environment)`, new panel **"Fog"** = `m_volumetricFog->DrawPanel()` (both `AddPanel` lambdas in `LoadContent`, `DockSlot::Right`, open flags `m_showSkyPanel` / `m_showFogPanel`); `m_sun.DrawSunDiskPanel()` moved to "Light Parameters" (`DrawLightParameters`, after the sun's own sections). "Path Tracing" keeps: Enable, "Scene panel shows", PT Debug + counts, the importance line, Reset accumulation, BLAS/TLAS. Engine: `Editor::DrawEditorPanels` docks a panel that `imgui.ini` doesn't know yet into the tab bar of the panel added before it in the same slot (`SetNextWindowDockID`, `ImGuiCond_FirstUseEver`), so Sky + Fog join Path Tracing's tabs in an existing layout instead of floating |
| **Step 4:** `sun_position.h/.cpp` (the developer's SKY-6a functions) | `EV-Engine/header/systems/` + `source/systems/` (git mv), unchanged except the include path and the header's "who calls it" line; still 4-space indentation (formatting pass = step 11) |
| **Step 2:** `FloatToHalf` | `inline` in `EV-Engine/header/utility/helpers.h`, body unchanged |
| `m_fog*`, the Fog panel lines, `g_fogFroxelGridSize` | `VolumetricFog` |
| **Deleted in step 0:** never-created members (`m_cubeMesh`, `m_defaultTexture`, `m_rootSignature`, `m_pipelineState`, `m_skyboxSignature`, `m_HDR/SDRRootSignature`, `m_HDRPSO`, `m_SDRPipelineState`, `m_skyboxTextureMip1`, vertex/index/depth buffers, `m_fenceValues`, `OceanH0Values`), `m_chessboard` + `m_boat`, `LoadScene` / `LoadingProgress` / `GetModulePath` / `m_loadingTask` / `m_scene` + the loading window, `LookAtMatrix`, `InitPhillipsSpectrum`, `#define PI` (now `XM_PI`), the 4 dead window subscriptions, directional lights 1 + 2, the raster test point light (one black light stays bound: `pixel.hlsl` reads `PointLights[0]` through a root SRV) | gone |
