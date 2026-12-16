# EV – notes for Claude

EV is a DX12 C++ engine (static lib `EV-Engine`) with apps on top (`OceanRenderer` = the main app; `ShaderArt` and
`DadsBirthday` are not used for current work). Active work: the **path tracer** on branch `path-tracing`.

## Path tracer: how we work
- **The developer writes all the code.** Claude tutors: knowledge first, then a skeleton with one `TODO(human)` marker
  per open blank (`TODO(human) <step> · <letter>: <title>`, clickable in the ClaudeHighlights VS window; a passed
  blank's marker becomes its short final comment; developer's request 2026-12-10), then reviews the developer's
  change (`git diff`). Exception: tasks the developer explicitly hands to Claude.
- Every step is issued in three parts: (1) what we build + why, (2) the knowledge, with concrete reading pointers
  (section / page / paragraph + what to look for), (3) the `TODO(human)` task.
- **Round format v1 (developer's questionnaire, 2026-12-07; full profile in Claude's memory `ev-teaching-profile`):**
  big-picture diagram first (where the function sits, what each blank adds); a "What I added for you" card + header
  comment listing every helper/variable the skeleton gives (signature, return value, units); math derived by the
  developer in guided steps, then a math-to-code bridge; at most 4 blanks (~45 min), each with its meaning, why, picture,
  tools and a deep link shown beside it (board + 1–3 line code comment); rule, formula and code folded as ONE card in a
  "🔒 When stuck · <letter>" node per blank (v1.2, 2026-12-07). Stuck: one guiding question, then the line + why. Review: the
  line + why it's wrong, the developer fixes it. After each review: 3 check-in questions to keep tuning the format.
  v1.5 (2026-12-08): rounds side by side, interleaved: ③ 4a math, ④ 4a task, ③ 4b math, ④ 4b task, …; card n of
  each round on the same row; finished rounds stay; ⑤ ⑥ move right of the last round.
  v1.7 (2026-12-08): the developer's checkpoints are quick visual checks; no TEMP debug views or tables of numbers to
  compare (Claude checks numbers itself during verification).
- After a review passes, Claude removes the `TODO(human)` line and instruction-only comments (explanations stay).
- **Before every commit/push**: comments of finished tasks are cut to a minimum (short headers, one-liners for
  non-obvious lines; the explanations live on the Patroni boards + `knowledge.md`), and temp checkpoint lines, debug
  returns, commented-out experiments and scratch files are removed.
- After every step: `docs/path-tracing/build-log.md` entry, the step's Patroni topic board (its ④ column holds the
  current round: task, steps, ticks, "My mistakes vs how it should be"; no separate stepper board, no per-round
  Resources / milestone-board cards: developer's choice 2026-12-07), and `plan.md` / `knowledge.md` if the plan changed.
  Roadmap + milestone boards stay a general path, updated only when a milestone starts or ends.
- **Paper tracking** (developer's request, 2026-12-02): the work ends in a paper (`plan.md` row PAPER). After every
  step, add what is paper-worthy to `docs/path-tracing/paper-notes.md` (finding + number + build-log pointer,
  decision + why, lesson, figure path). When a milestone ends, copy its "Where I struggled" cards in as lessons.
- Commit + push only when the developer asks; never commit `EV-Engine/imgui.ini`. No co-author line.

## Patroni boards (MCP server `patroni`)
Configured per PC in that PC's `~/.claude.json`. Laptop: sessions started in `C:\Projects` or in this repo
(`C:\Projects\DX12\EV`, also `EV-Engine\`) have the tools. Main PC: sessions started in `T:\Projects` have the tools.
Without Patroni tools, you should queue the update below instead. Ids (from `get_outline`, 2026-12-01; `get_outline` is
~54k characters, so use these or `search`):
| Board | Id |
|---|---|
| path-tracing (top) | `01a204b0-f060-73b7-8333-8c053ab7df68` |
| Roadmap (one node per milestone, "YOU ARE HERE" note) | `01a204b0-f06b-7519-9915-a13c8f7d188d` |
| GI techniques track | `01a204b0-f06c-7366-9763-667797e62100` |
| Decisions · Architecture · Profiling | `01a204b0-f06c-7366-9763-66759efb9202` · `01a204b0-f06b-7519-9915-a13e2dd10ff5` · `01a204b0-f06d-7537-94e8-78c88cbf7508` |
| M8d · M9x · M10 · M11 milestone boards | `01a204b1-459c-77ee-80dd-a0cf5ca79587` · `01a204b1-45a0-718d-a676-d15b9232c622` · `01a204b1-45a1-73ed-b2ab-76c156231b56` · `01a204b1-45a2-7489-8e8f-2d88d00750e2` |
| Practice board "Understanding EV's path tracer" | `01a22910-f161-701d-ab6c-2fe2b3a7d0a0` |
| PAPER · Write-up board | `01a23698-2c5b-7645-b115-2347b5b4a2e1` |

Routine that worked (2026-12-01): first `get_guide` once, then `get_board` on the target (and on a recent milestone board as
the layout template, e.g. M9c-rc), then `add_items` (a milestone = a node on the Roadmap with nested sections
"1 · What we build + why", "2 · Knowledge + reading", visual, "3 · Tasks", "4 · Verify / pitfalls"), then
`look_at_board` until `overlapping` and `cut_off` are empty, then `move_items` / `update_items` to fix. Rules from
`plan.md` "Patroni board": no overlapping items, notes = a title line + bullets, never a text blob.

Layout gotchas (2026-12-02): notes and tasks render taller than the `h` that `add_items` reports, so the check can say
"no overlap" while they touch, so give long notes an explicit `h` and leave ~40 px gaps; a `flow` section with two
separate link chains mixes them up, so place the lanes by hand with `move_items`.

## Work in progress (pushed unfinished on purpose)
- 2026-12-07: **SKY-1 done** (pushed d8e8dc7). **SKY-2a + 2b done**: `shaders/sky/sky_multiscattering.hlsl`
  writes the finished Ψ_ms. **SKY-2 done** (2c: ground bounce + Ψ_ms, `GroundAlbedo` in sky_common.hlsli).
  **SKY-3a + 3b done** (2026-12-08, pushed): `shaders/sky/sky_view.hlsl` (texel to direction + the march, the sky's
  radiance per texel) + C++ pass "Sky View LUT" (every frame) in `ocean_scene.cpp`. **SKY-3c done** (2026-12-08, pushed): `sky_raster_vs.hlsl` + `sky_raster.hlsl` + pass "Physical Sky" (Path
  Tracing panel checkbox "Physical sky (raster)"). **SKY-4a + 4b done** (2026-12-08, pushed): pass "Physical Sky
  Panorama" + `BuildEnvironment` split (C++), the developer's `shaders/sky/sky_panorama.hlsl`; transmittance LUT bound
  to the PT (t7, `CameraAltitude`), the developer's `SunTransmittance` + `transmittedSun` in
  `shaders/raytracing/path_tracer.hlsl`. **SKY-4c resolved** (2026-12-08): the "NaN" pixels at a low sun were
  finite, very dark pixels that round to 0 in 8 bits (marker tests in the build log); probes removed, no fix needed.
  **SKY-5a done** (2026-12-08, uncommitted): aerial perspective, a 32³ froxel volume + a full-screen apply pass,
  panel "Aerial perspective" + "Distance scale" (developer's choice: EV's ocean ends at ~1 km). Files: `sky_march.hlsli`
  (the march moved out of sky_view.hlsl), `sky_aerial_perspective.hlsl`, `sky_aerial_apply.hlsl`, `ocean_scene.cpp/.h`,
  plus an engine fix in `texture.cpp` (3D textures got a 2D-array UAV). Verified by Claude (texel readback, 0 NaN,
  screenshots). FOG skipped for now: ask again when SKY ends. Committed 48912d2. Next: SKY-6.
  **Far plane 3 km + panorama bake key 500 m** (2026-12-08, Claude, uncommitted, needs a VS build):
  `CAMERA_NEAR/FAR_PLANE` in `ocean_scene.h`, bake key in `ocean_scene.cpp`. The 2048 m plane was tried and reverted
  (more artifacts); camera-following ocean rings (clipmap) + reversed Z = the developer's own future round (build log
  "Ocean: 2048 m plane"). Note: an ocean-only scene has no TLAS, so the PT pass is skipped (black accumulation).
  **Fix B phase 1** (2026-12-08, Claude, uncommitted, needs a VS build): the physical sky's environment build runs
  on the compute queue without CPU waits (`StartEnvironmentBuild` / `ApplyEnvironment`, pending build swapped in when
  its fence completes); TEMP "Env update CPU" timer in the Path Tracing panel until measured. Build log "Fix B phase 1".
  Tested (build log "Fix B phase 1: tests"): spike remains = phase 3 next session. Engine fix by Claude, uncommitted:
  `resource_state_tracker.cpp` (untouched subresources were assumed COMMON; Debug broke with #527); Debug rerun
  passed 2026-12-08 (debug layer silent). **Fix B phase 3** (Claude, uncommitted, needs a VS build): specular
  prefilter mip 0 = 1 sample, mips 1–4 = 1024 (`g_specularSampleCount`), 16× less GPU work (build log "Fix B phase
  3"); developer rebuilt: "indeed better". Pushed as work in progress 2026-12-08. **Fix B DONE** (2026-12-08,
  Claude, uncommitted): phase 2 = two persistent physical sky sets (`m_physicalSkyMaps`) + a direct-queue COMMON
  release before the compute rewrite; tested (worst frame after a sun change ~5–12 ms, build start 0.2–0.6 ms CPU,
  Debug silent), TEMP timer removed; build log "Fix B phase 2: tests". Pushed 4bcb894.
  **SKY-6a done** (2026-12-09, developer built it + played a day; pushed): time of day. Claude's plumbing:
  `sun_position.h/.cpp` (new, in the vcxproj; `ReadPcClock` done), Light Parameters "Time of day" panel, PC clock at
  startup, Play/Speed/North, `UpdateSunFromTimeOfDay` (0.1° step), bake while playing, Physical sky ON at startup,
  presets turn the clock off. The developer wrote `SunDeclinationDegrees`, `SolarHourAngleDegrees`,
  `SunDirectionFromTimeOfDay` in `sun_position.cpp` (D's code lines given on request at the end). Board: SKY-6 under
  the SKY course hub. **S0 task 1a done** (2026-12-10, laptop, in chat while Patroni was down; uncommitted): emissive
  strength + double-sided emitters (developer: `ImportMaterial`, the instance loop, the hit branch + NEE in
  `path_tracer.hlsl`); Claude's plumbing: MaterialProperties fields, Material panel, .evscene, material edits reset
  the accumulation. UseNee A/B passed. Build log "S0 task 1a DONE". **S0 task 1b done** (2026-12-10, laptop, chat;
  pushed 08b4007): emissive texture in the PT (developer: `TriangleUV`, hit + NEE emission × texture, the bind in the
  instance loop; Claude: the `MaterialTextures` table t0 space3, root signature now 64/64 DWORDs, null view, s1 wrap
  sampler). Helmet A/B passed. **S0 task 1 done.** **M3 step 6a done** (2026-12-11, laptop; uncommitted): GGX BSDF
  evaluation, A (Smith Λ + G2) in `shaders/raytracing/pt_bsdf.hlsli`, B (wiring) in `path_tracer.hlsl`; checkpoint 1,
  white furnace + UseNee A/B by Claude passed (build log "M3 step 6a DONE"). **M3 step 6b issued** (2026-12-11,
  uncommitted, shader only): GGX sampling, blanks A–C in `pt_bsdf.hlsli`, D in `path_tracer.hlsl` (build log "M3 step
  6b issued"); M3-ref folded into Claude's post-review checks. **M3 step 6b done** (2026-12-11, uncommitted):
  the developer's A–D passed review, Python pdf checks + UseNee A/B + white furnace in EV passed (build log "M3 step
  6b DONE"). Check scenes started: `EV-Engine/scenes/checks/` (gold + plastic, README with the unsaved settings);
  plan.md "Check + showcase scenes" (remind the developer at each trigger). Committed + pushed with 6a. **Atrium
  showcase scene, first version** (2026-12-11, Claude, uncommitted): `scenes/showcase/atrium.evscene` + README +
  `plinth.obj`; `.gitignore` now keeps `scenes/**/*.obj` and ignores `.assbin` (build log "Showcase: the atrium
  scene"). With it: PT instance limit 256 (`g_maxRtInstances` / `MaxRtInstances`, a TLAS cap + panel line) and
  CBV/SRV/UAV dynamic descriptor pages of 4096 (`command_list.cpp`). Pushed 29c33c5. **M3 step 6c issued**
  (2026-12-11 night, uncommitted, needs a VS build of OceanRenderer): 4 PT texture slots + has*Texture flags (C++),
  blanks A/B in `path_tracer.hlsl`, C `NormalMappedNormal` + D1 in `pt_common.hlsli`, D2 in the bounce; board S11
  under the M3 hub; `scenes/checks/check_helmet.evscene` (build log "M3 step 6c issued"). **M3 step 6c done**
  (2026-12-12, pushed with the 6c plumbing): A–D passed review; UseNee A/B, white furnace (note: smooth-normal edges), 0 NaN, D2
  2–4 % faster (build log "M3 step 6c DONE"). Next: the glass step. **Glass round 6d issued** (2026-12-12,
  uncommitted, needs a VS build of EV-Engine + OceanRenderer): loader IOR fix + transmission, Material panel sliders,
  `InstanceInfo.transmission/ior`, the glass coin, MaxBounces 16; blanks A–C in `pt_bsdf.hlsli`, D1/D2 in
  `path_tracer.hlsl`; board S12 under the M3 hub (build log "M3 glass step, round 6d issued"). **6d done** (2026-12-13,
  uncommitted): A–D2 passed review, checkpoints 1 + 2 passed; Claude's Python port, UseNee A/B and white furnace
  passed on the new `scenes/checks/check_glass_cornell.evscene` (build log "6d verified by Claude"). MNEE added to
  plan.md as an optional row. Pushed ebef8b4. **Round 6e issued** (2026-12-13, uncommitted, needs a VS build
  of EV-Engine + OceanRenderer): tinted glass, glTF volume attenuation in MaterialProperties / loader / panel /
  .evscene / `InstanceInfo` (144 B; distance 0 = no absorption); blanks A `BeerLambertTransmittance` in
  `pt_bsdf.hlsli`, B the back-face absorption in `path_tracer.hlsl`; check scene `scenes/checks/check_glass_tint.evscene`;
  board S12 ③/④ 6e (build log "round 6e issued"). **6e done** (2026-12-13, uncommitted): the developer's A + B
  (+ their own `transmission > 0` guard) passed review; checkpoint, Python port, UseNee A/B and furnace passed
  (build log "Round 6e DONE"). Pushed 1937481. **Round 6f issued** (2026-12-14, uncommitted, shader only: no VS
  build): rough glass (Walter 2007) = smooth glass on one VNDF facet, weight × G2/G1; Claude's `SampleVisibleNormal`
  + the frame of `SampleRoughGlass` in `pt_bsdf.hlsli` (blanks A–C), lost-sample `break` + blank D (smooth or rough)
  in `path_tracer.hlsl`; check scene `scenes/checks/check_glass_rough.evscene`; board S12 ③/④ 6f (build log
  "round 6f issued"). **6f done** (2026-12-14, uncommitted): the developer's A–D passed review (walked through step
  by step), checkpoint passed; Claude's Python port (unbiased vs a sphere integral), UseNee A/B and white furnace
  passed; new check scenes `check_emitters` (Walter Globe) + `check_cornell_2026` (build log "Round 6f DONE").
  Pushed 0aad563. **Round 7 issued** (2026-12-14, uncommitted, shader only: no VS build): Russian roulette in
  `path_tracer.hlsl` (MaxBounces 64, `UseRussianRoulette`, `RussianRouletteStartBounce`, stub
  `RussianRouletteSurvival`; blanks A1/A2 etaScale, B survival chance, C the coin at the loop top); board S13 under
  the M3 hub (build log "round 7 issued"). **Step 7 done** (2026-12-14, uncommitted): A–C passed review (3 points),
  checkpoint + Claude's checks passed (RR on = off, 1.7–1.8× faster per frame; build log "M3 step 7 DONE"); open
  finding: furnace box interior 172 vs sky 180 also at 256 bounces (not the cap). Then FOG-r (developer's choice).
  **FOG-r started** (2026-12-14, no code yet): rounds FOG-1a … FOG-4 in `plan.md` (shadow map + temporal + sky
  light). **New split: the developer writes the GPU plumbing too** (shader shells, structs, root signatures, PSOs,
  textures, graph passes), guided one step per chat message; Claude does panel lines, check scenes, docs,
  verification. Boards: FOG hub under the practice board, "🔧 P0 · Plumbing a pass in EV", FOG-1 (build log "FOG-r
  started"). **P1 done** (2026-12-15): the developer's `VolumetricFog` class (`fog.h/.cpp`, RcToy's shape) with its
  two 240 × 135 × 64 volumes, owned by `Ocean`; nothing drawn yet. Next: the `ocean_scene.cpp` split (queued task
  below), then P2 in the new structure. **Systems refactor** (2026-12-15/16, branch `refactor/systems`): steps 0–10
  done (step 9 = the developer's `OceanApp` + `FrameContext`; step 10 = panels Path Tracing / Sky / Fog / Light);
  the start camera is the developer's pose (1.65 m, pitch −3.6°, yaw 29.5°, `OceanApp` constructor), so ocean
  frame times are compared through a scene file with the old camera (0, 5, −20). Today's hook points:
  `knowledge.md` §2.0. Step 11 wrap-up done; step 12 = the Patroni course "EV systems · how the engine fits together"
  (hub board `01a27e6b-0f3d-7477-a980-3eb10ab6c4fd` under the practice board, topic boards SYS-1 to SYS-4). **SKY-6b done** (2026-12-10, Claude, laptop): Mitsuba `sunsky` vs a numpy port of EV's sky +
  a brute-force MC of EV's air (build log "SKY-6b"; Mitsuba venv deleted); GPU spot check passed (panorama texels =
  the port within 0.3 %). **SKY-6 done = SKY done.** FOG skipped again (ask when M3 ends). Next: back to M3, S0
  task 1.
  Resume point: last build-log entry + the SKY-5 board under the SKY course hub on Patroni
  (under the practice board).

## Pending Patroni updates (do these first; remove each item once it's done)
- S8 "Coming next": drop the Russian roulette cards (③ card 7 01a23910-6bb4, S8.7, the I-can line) now that S13
  holds step 7; update its plan-order note (next after step 7: FOG-r).

## Queued Claude tasks (run only when the developer says they're NOT developing)
- **Split `ocean_scene.cpp` into systems** (developer's request 2026-12-14; IN PROGRESS on branch
  `refactor/systems`, steps 0–10 committed + pushed, step 11 = the wrap-up, step 12 = the Patroni board; merge into
  `path-tracing` only when asked): `docs/tasks/ocean-scene-refactor.md` = THREE LAYERS: engine core / reusable
  rendering systems (EV-Engine `systems/`) / app (OceanRenderer: `OceanApp`, `OceanSimulation`, `OceanPresets`, RcToy,
  `VolumetricFog` until FOG-1a P2). Status line, per-step checks + performance (§11) and "where did it go"
  (Appendix A) are in the plan.
- **Persistent render-graph textures ("option C")**: `docs/tasks/persistent-render-graph-textures.md` – the graph
  owns textures that live across frames (`CreatePersistent`), flags derived from passes; migrate EV's own
  `CreateTexture` call sites. Handed to Claude by the developer 2026-11-23.

## Where things are (read these instead of searching)
| What | Where |
|---|---|
| Plan, decisions D1–D18 + G1–G6, roadmap M0–M11 + PAPER + GI track | `docs/path-tracing/plan.md` |
| Material for the final paper (findings, decisions, lessons, figures) | `docs/path-tracing/paper-notes.md` |
| What happened per step (newest at the end) | `docs/path-tracing/build-log.md` |
| Tutor reference (~2900 lines – jump by heading, don't read whole) | `docs/path-tracing/knowledge.md` |
| Per-milestone tutor entry (goal, teach first, files, order, verify, pitfalls, read) | `knowledge.md` §10 "### M0 …", "### M1 …" |
| Engine architecture for path tracing / hook points / gap table | `knowledge.md` §2.1, §2.5, §2.2 |
| DX12/DXR practicalities (Agility, DXC, RayQuery, AS, tools, WARP) | `knowledge.md` §6.1–6.10 |
| Theory (MC, NEE, MIS, GGX, spectral, water) | `knowledge.md` §3, §4, §5 |
| Profiling routine + measurements | `knowledge.md` §10.1, `docs/path-tracing/performance.md` |
| All raw research + the original report | `docs/path-tracing/research/` |
| Older editor/IBL notes | `docs/editor-handoff.md`, `docs/render-graph.md` |

GI-track milestones (RC-0, R0/R1, M8c–M8e, M9b/M9r/M9c, M9c-rc, M9x) and the Zorah track (Z0–Z10, `plan.md` "Zorah
track", research `research/followup_zorah_geometry_streaming.md`) are in `plan.md` but have **no tutor entry in
`knowledge.md` yet** – write one when the milestone comes up.

## Code map (by function – line numbers drift, search for the name)
- Device, adapter, caps, DRED, frame loop: `EV-Engine/EV-Engine/source/core/application.cpp`
  (`Application::Initialize`, `CreateAdapter`, `CreateDevice`, `CheckFeatureSupport` wrapper, `QueryRenderCaps`
  (fills `RenderCaps`, read via `GetRenderCaps()`), `LogLoadedD3D12Core`,
  `GetBreadcrumbOpName`, `GetDeviceRemovedReport`) + `header/core/application.h`
- Agility SDK exports macro: `header/core/agility_sdk.h`, expanded in `OceanRenderer/source/main.cpp`
- Command lists, queues, descriptors, render graph, PSOs: `header/DX12/` + `source/DX12/`
- Ocean app `OceanApp` (window, editor panels via `AddPanel`, the frame recipe `RecordRenderGraph`):
  `OceanRenderer/source/ocean_app.cpp` (was `ocean_scene.cpp` until refactor step 9). The rendering systems
  (camera controller, sun, environment, physical sky, ray tracing scene, path tracer) and `FrameContext` (what every
  system reads per frame) live in `EV-Engine/header/systems/` + `source/systems/`; the ocean itself in
  `OceanRenderer/source/ocean_simulation.cpp`. Map: `docs/tasks/ocean-scene-refactor.md` Appendix A
- Agility headers + DLLs: `EV-Engine/EV-Engine/thirdparty/agility/` (`include/` first on the include path).
  `<d3dx12.h>` resolves to `thirdparty/DirectXTex/d3dx12.h`; the split `thirdparty/d3dx12*.h` are unused.

## Build facts
- Solution `EV-Engine/EV-Engine.slnx`, x64 Debug/Release. CI (`.github/workflows/windows-build.yml`) builds Debug with
  `msbuild <project>.vcxproj /p:Configuration=Debug /p:Platform=x64 /p:SolutionDir=<repo>\EV-Engine\` and runs on WARP.
- Debug builds break on D3D12 debug-layer **warnings** (info queue in `CreateDevice`), so a run that reaches the
  scene means the debug layer stayed silent.
- The Agility runtime must load from `x64\<Config>\D3D12\D3D12Core.dll`; the Output window line
  `Loaded D3D12Core.dll from: …` is the proof.
- Hardware: main dev PC = AMD RX 9070 XT (no CUDA/OptiX); laptop = NVIDIA RTX 3070 Ti Laptop GPU (8 GB, cc 8.6;
  "the 3070" in the docs). Laptop Debug crash at swapchain creation (#989 from `dxgi.dll`) fixed 2026-11-23 by
  denying `D3D12_MESSAGE_ID_DEPRECATED_API` in `CreateDevice` (verified on the laptop, incl. resize).
