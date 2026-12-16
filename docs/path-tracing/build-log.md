# Path tracing build log

One entry per step: date, milestone, what was built (and by whom), results/measurements, problems, next step.
Newest entry at the bottom. Decisions and roadmap: `plan.md`. Tutor reference: `knowledge.md`.

## 2026-11-18 – Research, decisions, branch setup (before M0)
- **Research**: industry real-time path tracing, offline/spectral rendering (hero wavelength sampling), OptiX denoiser
  and CUDA/D3D12 interop, Neural Radiance Cache, path tracing an FFT ocean, and a full read of EV's architecture.
  Report and notes in `research/`.
- **Follow-up research** on the uncertain points (AMD HIP compute + OIDN on Windows, RTX 3070 / OptiX specifics,
  spectral implementation details, DX12/DXR practicalities, EV architecture on this branch): `research/followup_*.md`.
- **Decisions D1–D18** made (see `plan.md`). Key changes against the report: development mainly on the AMD RX 9070 XT,
  so GPU compute is one CUDA-style source built for HIP and CUDA, OIDN is the first denoiser, the NRC is self-written
  (NVIDIA's SDK only as reference on the RTX 3070).
- **Branch** `path-tracing` created from `origin/scene-save-load`; the handoff note about the IBL bake fix
  (`e738ba0`, from `render-graph`) was cherry-picked so the TODO is not lost.
- **Plan additions** (same day): milestone **M5c** software coherence (wavefront + material sorting, benchmarked with
  1/4/16/64 materials), optimization phases **O1**/**O2**, profiling after every milestone on both GPUs plus A/B checks
  on hot-path changes, logged in `performance.md`; SER stays as a later milestone (raygen-only API). Research:
  `research/followup_performance_optimization.md`; `knowledge.md` §10.1 profiling routine, §10.2 strategy catalogue.
- **More research** (same day): gaps from an interrupted run closed (`research/followup_gaps_completion.md`: Laine 2013
  numbers, Blender sorting figures, Ampere and RDNA 4 RT hardware; correction: fp16 is not faster than fp32 on the
  RTX 3070) and Jacco Bikker / TinyBVH (`research/followup_bikker_tinybvh.md`). Chosen additions: **M1b** hand-built
  SAH BVH on the CPU (checked against TinyBVH) and **M3-ref** CPU reference bench (BSDF/pdf tests + tiny CPU tracer
  on TinyBVH). Not chosen: M5d compute traversal vs DXR.
- **Working agreement**: the developer writes all logic; Claude may provide skeletons (signatures, step comments,
  `TODO(human)` markers) and tutors with `knowledge.md`.
- **Next**: M0 – capabilities and plumbing (written by the developer).

## 2026-11-19 – M0 step 1: Agility SDK 1.620.2 loaded
- **Vendored** (Claude): trimmed NuGet `Microsoft.Direct3D.D3D12` 1.620.2 in `EV-Engine/EV-Engine/thirdparty/agility/`
  (`include/`, flat `redist/` – EV's `.gitignore` ignores `bin/` and `x64/` – plus licenses and README).
- **Developer**: Agility `include` first in `IncludePath` (EV-Engine + OceanRenderer, x64); post-build
  `xcopy /Y /I /D` of `redist\*.dll` to `$(OutDir)D3D12\`; `EV_AGILITY_SDK_EXPORTS(version)` macro in
  `header/core/agility_sdk.h` (skeleton by Claude), expanded in `OceanRenderer/source/main.cpp`;
  `LogLoadedD3D12Core()` in `application.cpp` (GetModuleHandleW + GetModuleFileNameW, warns when the path is not
  `\D3D12\`). ShaderArt skipped (unused project).
- **Problems hit**: dumped an old Debug exe (the earlier build was Release) → check timestamps; missing include of
  `agility_sdk.h`; `u8".\\D3D12\\"` is `const char8_t[]` in C++20 (C2440) → plain `".\\D3D12\\"`.
- **Verified** (RX 9070 XT, Debug): `dumpbin /exports` lists `D3D12SDKPath` + `D3D12SDKVersion`; at runtime
  `Loaded D3D12Core.dll from: T:\Projects\DX12\EV\EV-Engine\x64\Debug\D3D12\D3D12Core.dll`, no warning.
- **New issue**: the 620 runtime raises debug-layer warning **#989 DEPRECATED_API** ("`ID3D12Device::CheckFeatureSupport`
  is superseded by `ID3D12Device16::CheckFeatureSupport1`"); EV breaks on warnings → stops in `Initialize`.
  EV's own D3D12 calls: `application.cpp` root-signature check + MSAA quality loop, `resource.cpp` format support;
  third-party code is not involved: the split `thirdparty/d3dx12*.h` are on no include path (unused – EV's
  `<d3dx12.h>` resolves to `thirdparty/DirectXTex/d3dx12.h`), and the DirectXTex functions that call
  `CheckFeatureSupport` (`CaptureTexture`, `IsSupportedTexture`) are never called by EV.
- **Decision**: migrate (not deny-list): `Application::CheckFeatureSupport()` = `ID3D12Device16::CheckFeatureSupport1`
  clamped to the SDK version, classic call as fallback; EV's 3 call sites switch to it. Skeleton by Claude, logic by
  the developer.
- **Next**: finish #989, then M0 step 2 (device creation).

## 2026-11-22 – Planning: GI techniques track (no code)
- **Scope change (developer)**: the ocean is no longer the main target; proper test environments come later. New goal:
  learn and fairly compare real-time GI techniques on performance and visual fidelity.
- **Research** (Claude, 4 notes in `research/`): `followup_gi_world_caches.md` (surfels, kajiya, DDGI, GI-1.0, Lumen),
  `followup_restir.md` (RIS → ReSTIR DI/GI/PT, spectral ReSTIR), `followup_radiance_cascades.md` (2D/3D RC, Split RC,
  "Spatium" in Black Engine), `followup_gi_comparison_method.md` (metrics, protocol, test scenes, EV loader gaps).
- **Plan**: new section "GI techniques track" in `plan.md` with milestones RC-0, R0/R1, M8c (harness), M8d (SPWI RC),
  M8e (ReSTIR GI), M9b (DDGI), M9r (Split RC), M9c (surfels), M9x (bake-off) and optional M9r-b/M9d/M9e/R4–R5.
- **Decisions (developer)**: G1 core = DDGI, radiance cascades (SPWI + Split RC), ReSTIR GI, surfel GI; G2 temporal
  ReSTIR DI moves into M8b; G3 harness steps 1–3 in M7; G5 counter-based replayable RNG from M3. G4 (cache order) and
  G6 (loader fixes inside M8c) keep their defaults for now.
- **Still open**: #989 (M0), unchanged since 2026-11-19.

## 2026-11-22 – Patroni board of the plan (no code)
- **Built** (Claude): Patroni Home → `EV (Claude)` → `path-tracing`. Overview board with the "you are here" note;
  Roadmap with all 31 milestones / side tracks as nodes in four phase rows (dependencies as arrows); one board per
  milestone in the fixed order 1 what + why → 2 knowledge + reading links → visual → 3 tasks → 4 verify / pitfalls;
  Architecture (built = green, planned = blue, data-flow links); Decisions D1–D18 + G1–G6 (G4, G6 marked open);
  GI techniques track; Profiling & performance; Hardware & documents.
- **Visuals added** (interactive where useful): SAH split cost with sliders + expected refit curve (M1b), noise vs spp
  and MIS weights (M3), SampleVisible pdf with a draggable hero wavelength (M4), Fresnel/TIR + water transmittance
  (M5), divergence per wave vs material count (M5c), D3D12 ↔ HIP fence sequence (M6), occupancy vs registers + Amdahl
  (O1), log error vs log time with a bias floor (M8c), RC cascade ladder (RC-0) and reach (M8d), Chebyshev visibility
  + atlas memory (M9b), published GI costs (M9x, GI track), async-compute timeline (O2).
- **Status on the board**: M0 = current; task 1 (Agility) done, #989 parts A/B "doing", everything else todo.
- From now on the board is updated together with this log after every step, decision or plan change.

## 2026-11-22 – Plan change: reprojection texture in M8b (no code)
- **Decision (developer)**: M8b gets a step right after the motion vectors: a reprojection texture (previous uv +
  4-bit bilinear-tap validity + accuracy), shared by every temporal pass (R2, temporal denoiser, M8d, M8e, TAA).
- **Why**: EV will have 4–5 temporal consumers; one shared validity test avoids duplicated cost and inconsistent
  history decisions, and keeps the M9x GI comparison fair. Updated in `plan.md` (M8b row) and on the Patroni board.

## 2026-11-23 – M0: warning #989 code (CheckFeatureSupport wrapper)
- **Part A** (developer): `m_device.As(&m_device16)` right after `LogLoadedD3D12Core()` in `Application::Initialize`;
  HRESULT ignored on purpose (OS runtime → `m_device16` stays null, commented).
- **Part B** (developer): `Application::CheckFeatureSupport` → `m_device16->CheckFeatureSupport1(…, D3D12_SDK_VERSION)`
  when the Device16 view exists, else classic `m_device->CheckFeatureSupport`.
- **Call sites** (developer): root-signature check in `Initialize`, `GetMultisampleQualityLevels`, and
  `Resource::CheckFeatureSupport` now go through the wrapper (no direct device capability query left in EV; the two
  `IDXGIFactory5::CheckFeatureSupport` tearing checks are DXGI and not affected). Claude removed the unused
  `d3d12Device` local in `resource.cpp`.
- **Bumps on the way** (worth remembering): calling `CheckFeatureSupport1()` as a free function (it is a method of
  `ID3D12Device16`, needs `m_device16->`); hardcoding `620` instead of `D3D12_SDK_VERSION`; calling `m_device16`
  directly at a call site (crashes when Agility is not loaded – call sites must only know the wrapper).
- **Verified** (developer, Debug run): #989 is gone. Committed as `a0bdeda` (together with M0 step 1 and the docs).
- **Next**: M0 step 2 (device creation); task 4 (`EV_AGILITY_SDK_EXPORTS(D3D12_SDK_VERSION)`) optional. Claude's
  queued IBL bake fix is now unblocked.

## 2026-11-23 – IBL bake fix ported (Claude, at the developer's request)
- **What**: the sky-lighting fix from `Dads-Birthday` commit `11bf7d9` (see `docs/editor-handoff.md`, "TODO: sky lighting
  streaks and blocks"). Only `OceanRenderer/shaders/ibl_specular.hlsl` and `ibl_convolution.hlsl` were taken from that
  commit; both were byte-identical to its parent here, so nothing else from `Dads-Birthday` came along.
- **Why it matters for the path tracer**: rough objects had view-dependent streaks and blotches baked into the IBL
  cubemaps. That noise would have been in the raster reference every path-traced image is compared against.
- **Cause, in short**: both bakes read far too detailed a skybox mip. The specular prefilter computed the texel solid
  angle from the size of the cubemap being *written* instead of the one being *sampled*; the irradiance convolution
  always read mip 0 with samples ~0.025 rad apart, so whether a sample hit the sun was luck. Fix: pick the mip whose
  texels match the sample spacing (+1 mip for margin), clamped to the mip chain.
- **Checked**: both shaders compile with DXC `cs_6_0` (Windows SDK 10.0.26100), no warnings. Visual check by the
  developer: works (rough objects shade smoothly in front of the default sky).

## 2026-11-23 – M0 task 4 + step 2: SDK version macro, two-step device creation
- **Task 4** (developer): `OceanRenderer/source/main.cpp` exports `EV_AGILITY_SDK_EXPORTS(D3D12_SDK_VERSION)` instead of
  a hardcoded `620`, so the exported version always equals the Agility `d3d12.h` EV compiles against (works because
  `core/application.h` pulls in `d3d12.h` before the macro line).
- **Step 2** (developer): `Application::CreateDevice` creates a base `ID3D12Device` first (`ThrowIfFailed` = adapter /
  driver can't do FL 11_0), then `As<ID3D12Device13>` with its own `std::runtime_error` ("runtime too old, Agility SDK
  not loaded?") and `LogLoadedD3D12Core()` printed just before it. Both pointers are locals; `Initialize` stores the
  result in `m_device` (unchanged type: Device13).
- **Plan change**: no separate `As<ID3D12Device5>` – Device13 inherits it, so the DXR device methods are already on
  `m_device`. Whether DXR works is decided by `OPTIONS5.RaytracingTier` in step 3 (interface = runtime, tier = hardware).
- **Bumps on the way**: `IID_PPV_ARGS(&m_device)` still requested Device13 (the pointer's type picks the interface);
  the unchecked first `D3D12CreateDevice` (null `ComPtr` → access violation in `.As`); writing `m_device` inside
  `CreateDevice` (hidden side effect, would bite in M6 when probing other adapters); changing `m_device` to the base
  type broke `GetDevice()` (`ComPtr` only converts derived → base); `LogLoadedD3D12Core()` placed before the first
  device call (D3D12Core is loaded lazily) and logged twice → moved into the failure branch.
- **Verified** (developer): Debug run works (EV breaks on debug-layer warnings, so none fired). Not committed yet.
- **Next**: M0 step 3 – `RenderCaps` struct + one log line.

## 2026-11-23 – Plan change: optional milestones are considered, not skipped silently (no code)
- **Decision (developer)**: build **RC-0** (2D radiance cascades toy) after M0 and before M1, and **M1b** (hand-built
  SAH BVH) after M1 and before M2. Updated in `plan.md` (RC-0 row, M1b row, GI-track order).
- **Rule from now on**: every optional item (M3-ref, R0, R1, M5b, M9r-b/M9d/M9e, R4/R5, M11 extras, small optional
  tasks like M0's DXC) is offered to the developer at the right moment – do it now or skip for now – before the plan
  moves past the point where it fits. Nothing optional is passed without that question.

## 2026-11-23 – M0 step 3: RenderCaps + one log line
- **What** (developer): `Application::QueryRenderCaps()`, called at the end of `Initialize`, fills `m_renderCaps`
  (`struct RenderCaps` in `application.h`, getter `GetRenderCaps()`): adapter name / VendorId / LUID from
  `m_dxgiAdapter->GetDesc1`, then `OPTIONS5.RaytracingTier`, `OPTIONS.ResourceBindingTier`,
  `OPTIONS22.ShaderExecutionReorderingActuallyReorders` and `SHADER_MODEL` – all through the `CheckFeatureSupport`
  wrapper, each stored only on `SUCCEEDED`, so a failed query keeps the safe default from the struct (never throws).
  Shader model: asks `D3D_HIGHEST_SHADER_MODEL` (6.10 in this header) and steps down while `E_INVALIDARG`, floor 6.0
  (MS Learn `D3D12_FEATURE_DATA_SHADER_MODEL`, Remarks → Note). One `std::format` line via `OutputDebugStringW`.
- **Plan change**: adapter info is read inside `QueryRenderCaps`, not stored by `CreateAdapter` (no hidden side
  effects; `CreateAdapter` runs twice with the WARP fallback). knowledge.md §2.5 + M0 entry updated.
- **Result, main PC**:
  `RenderCaps: AMD Radeon RX 9070 XT | vendor: 0x1002 | LUID: 00000000:0000f5ec | RT: 1.1 | SM: 6.9 | binding tier: 3 | SER reorders: no | SDK: 620`
  – matches the expectation (RT ≥ 1.1, SM 6.9, tier 3, SER FALSE). The current AMD driver reports RT tier 1.1, not
  1.2 (DXR 1.2).
- **Result, laptop** (developer, Debug): `NVIDIA GeForce RTX 3070 Ti Laptop GPU | vendor: 0x10de | LUID:
  00000000:00013697 | RT: 1.1 | SM: 6.8 | binding tier: 3 | SER reorders: no | SDK: 620`. **SM 6.8, not 6.9**:
  the driver doesn't report SM 6.9 yet, so SM 6.9 shaders (D3) won't run there until a driver update – recheck then.
  SER "no" as expected on RTX 30.
- **Open (developer: not now)**: on the laptop the Debug run then **crashes at swapchain creation**: `dxgi.dll`
  itself calls the deprecated `ID3D12Device::CheckFeatureSupport` on EV's device → debug layer reports #989 → EV's
  info queue breaks on warnings. Not EV code, so the wrapper can't help. Not seen on the 9070 XT desktop (why the
  laptop's DXGI path differs is unconfirmed; hybrid-GPU presentation is a guess). Options when it's picked up: deny
  #989 in the info queue with a written reason (loses the check for EV's own calls), or don't break on that one ID;
  also check whether CI (WARP) hits it.
- **Hardware fix in the docs**: the NVIDIA machine is a laptop with an RTX 3070 Ti Laptop GPU, not a desktop RTX 3070
  (`plan.md` Hardware table + `CLAUDE.md` corrected; "the 3070" in the docs means that GPU).

## 2026-11-23 – M0 task 8: ID3D12GraphicsCommandList4
- **What** (developer): `CommandList::m_commandList` and `GetCommandList()` are now `ID3D12GraphicsCommandList4`
  (adds `BuildRaytracingAccelerationStructure`, `EmitRaytracingAccelerationStructurePostbuildInfo`,
  `CopyRaytracingAccelerationStructure`, `SetPipelineState1`, `DispatchRays`, render passes, meta commands).
- **Nothing else changed, on purpose**: `CreateCommandList(…, IID_PPV_ARGS(&m_commandList))` asks for the IID of the
  member's type, so it now requests List4 by itself; the 41 `GetCommandList()` callers (17 files) use `auto` / `->` /
  `.Get()`, and List4 → List2 / `ID3D12GraphicsCommandList*` converts automatically (derived → base). `demo.cpp`'s
  List2 parameters are not compiled (not in the project). No fallback needed: every runtime with Device13 has List4.
- **Predictions first** (developer): both right (creation line unchanged, callers compile); the reason for the first
  was "a general wrapper" → the real reason is `IID_PPV_ARGS` taking the IID from the pointer type.
- **Verified** (developer): Debug build + run on the 9070 XT, scene comes up (creation is wrapped in `ThrowIfFailed`).
- **Cleanup (Claude)**: `TODO(human)` replaced by an explanatory comment; the file-header doc comment still said List2.

## 2026-11-23 – M0 task 9: DRED names for DXR ops
- **What** (developer): `GetBreadcrumbOpName` names BuildRaytracingAccelerationStructure,
  EmitRaytracingAccelerationStructurePostbuildInfo, CopyRaytracingAccelerationStructure, DispatchRays,
  SetPipelineState1, Barrier, BeginCommandList, DispatchGraph, SetProgram (names spelled like the D3D12 methods, so
  they can be searched). Unknown ops return "Unknown Operation", and the breadcrumb line in
  `GetDeviceRemovedReport` now also prints the raw op number (option "format in the caller": the lookup keeps
  returning only string literals).
- **Key fact**: inline RayQuery has no breadcrumb op of its own – a path-tracing crash will point at **Dispatch**. The
  useful new names are the AS ops (M1). To tell dispatches apart, pass names would need DRED BreadcrumbContext
  (`ID3D12DeviceRemovedExtendedDataSettings1`, knowledge.md §6.7) – consider at the first M3 crash.
- **Bumps on the way**: `return "[{}] Unknown Operation", op;` (comma operator → returns the enum → C2440; `{}`
  only means something inside `std::format`; a formatted string can't be returned as `const char*` without
  dangling); then a `snprintf` whose `%d`/`%s` slots didn't match the argument order (`%s` would have read address
  31 → the crash reporter itself would crash; MSVC warning C4477 catches this).
- **Verified**: Debug build + run on the 9070 XT, unchanged behaviour. The names can't appear before M1 (no DXR
  commands yet); the optional forced `RemoveDevice()` test was offered, not taken.
- **Cleanup (Claude)**: `TODO(human)` → explanatory comment; removed extra empty lines.

## 2026-11-23 – M0 task 10: frame counter running again
- **What** (developer): `WndProc`'s `WM_PAINT` case (EV's once-per-frame tick: the window is never validated, so
  Windows keeps sending `WM_PAINT`) calls the private `Application::IncrementFrame()` **before** `OnUpdate` →
  the first frame sees `m_frameCount = 1`; 0 means "no frame has run yet". The unused per-window
  `Window::m_frameCounter` was deleted (one source of truth for M3's RNG seed). Also fixed: `WM_DPICHANGED` fell
  through into `WM_PAINT` (missing `break`), which ran an extra frame on every DPI change.
- **Checked first**: the only live reader, `DescriptorAllocation::Free`, stores the frame next to each stale
  descriptor, but `DescriptorAllocatorPage::ReleaseStaleDescriptors` ignores it and frees everything after each
  `Present` → enabling the counter changes no behaviour. Note for M3: the persistent bindless heap needs real
  frame-based deferred release (the original tutorial design EV dropped).
- **Found on the way**: the `friend WndProc` in `Application` had never worked – inside `namespace EV` an
  unqualified friend names `EV::WndProc`, but the real one is global. Fix (developer): declare the global `WndProc`
  before `namespace EV` and befriend `::WndProc` (same pattern as `window.h`).
- **Verified** (developer): Watch window `EV::Application::m_frameCount` grows between two pauses.
- **Cleanup (Claude)**: `TODO(human)` removed, comments put above their own lines, explanatory comments on the global
  `WndProc` declaration and `IncrementFrame`.

## 2026-11-23 – M0 task 11: "can we path trace here?" rule + Path Tracing panel
- **Part A** (developer): `RenderCaps::GetPathTracingUnsupportedReason()` (application.cpp) is the one place that
  decides; `SupportsPathTracing()` is derived from it (header). **Minimums (decision)**: RT tier ≥ 1.1 (inline
  RayQuery), **SM ≥ 6.6** (RayQuery needs 6.5, `ResourceDescriptorHeap` bindless 6.6), resource binding tier 3
  (bindless materials); checked in that order, each with its own reason text. SM 6.9 extras (SER, OMM) are optional
  and get checked where they're used, so the laptop (SM 6.8) stays supported.
- **Part B** (developer): `Ocean::DrawPathTracingPanel` (registered next to the Ocean/Light panels): "Enable Path
  Tracing" checkbox (`m_pathTracingEnabled`, read by nothing until M2/M3) inside `BeginDisabled(!supported)`, the
  reason as wrapped text outside the disabled block, and read-only adapter / RT tier / SM lines.
- **Bumps on the way**: `m_renderCaps.x` inside a `RenderCaps` method (the struct is `this`); SM minimum 6.0 and
  reason texts blaming "DXR 1.1" for every check; first panel version used a toggle `Button` (shows no state), an
  `if/else` duplicating the widget with an always-true inner check, a generic "not supported" text instead of the
  reason, `%s` for the `std::wstring` name (prints only "A"; ImGui gets no C4477 check), and a per-frame copy of
  `RenderCaps`.
- **Verified** (developer): panel shows on the 9070 XT with an active checkbox. WARP run (`EV_USE_WARP=1`, main PC,
  **inbox** WARP – no `D3D10Warp.dll` in the repo): `Microsoft Basic Render Driver | vendor: 0x1414 | RT: 1.1 |
  SM: 6.8 | binding tier: 3 | SER reorders: no | SDK: 620` → **supported**, not "unsupported" as planned. The rule is
  right; the plan's assumption "inbox WARP has no DXR" (knowledge.md §1 matrix, marked [I]) was wrong for this
  Windows build. The CI runner's WARP (windows-2025 image) may still differ – the manual CI run will show it.
  **Decision**: no override switch to force "unsupported" (no machine we use lacks the minimums); M0 verify changed to
  "CI green on WARP, panel shows what the runner reports".
- **Cleanup (Claude)**: `TODO(human)`s removed; `if (ImGui::Checkbox(...));` → plain call (the empty `if` did nothing,
  MSVC C4390).
- **Task 12 (optional, newer DXC next to the exe): skipped for now** (developer). The Windows SDK DXC covers SM 6.6,
  enough through M3; pick it up with the first SM 6.9 shader (knowledge.md §6.2: DXC v1.9.x).

- **Bumps on the way**: the OPTIONS5 struct used for all three queries (runtime only checks the size → silent
  `E_INVALIDARG`); the shader-model input started at 0 (`= {}`) and then at the 5.1 default, and the loop lowered
  `m_renderCaps` instead of the struct field the runtime reads; printing SM with `/ 10`, `% 10` ("10.5") instead of
  the hex digits `>> 4`, `& 0xF`.
- **Cleanup (Claude, after review)**: removed the `TODO(human)` + step comments, added a comment explaining the
  shader-model loop, added the missing trailing `\n` to the log line.

## 2026-11-23 – Laptop Debug crash fixed: #989 from dxgi.dll denied (Claude, at the developer's request)
- **Problem** (step-3 entry): on the laptop, `dxgi.dll` calls the deprecated `ID3D12Device::CheckFeatureSupport` on
  EV's device during swapchain creation → `D3D12_MESSAGE_ID_DEPRECATED_API` (#989) → break-on-warning → crash.
- **Fix**: `D3D12_MESSAGE_ID_DEPRECATED_API` added to the storage-filter `DenyIds` in `Application::CreateDevice`
  (denied messages are never stored, so they can't break), with the reason in a comment. Why not
  `SetBreakOnID(989, FALSE)`: the debug layer breaks if category OR severity OR ID is set, so break-on-WARNING still
  fires. Why the whole run and not only around swapchain creation: DXGI may make the same call on `ResizeBuffers` /
  fullscreen switches. Cost: a new deprecated call in EV's own code would go unnoticed (all capability queries go
  through the `CheckFeatureSupport` wrapper → `CheckFeatureSupport1`, so none today).
- **Checked**: EV-Engine Debug x64 builds (MSBuild, no new warnings). **Verified on the laptop** (developer, Debug):
  reaches the scene, no crash after resizing the window. Commit `5caa166`.

## 2026-11-23 – M0 task 13, round 1: VRAM line in the Stats window
- **What** (developer): `Editor::DrawStats` prints `VRAM: <usage> / <budget> MB` from
  `IDXGIAdapter3::QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, …)` via `Application::GetAdapter()`
  (Adapter4 inherits Adapter3, no `As<>`); printed only on `SUCCEEDED`, `UINT64` bytes → MB with `%llu`.
- **Why**: the `performance.md` baseline has a VRAM column; from M1 on it shows what acceleration structures cost,
  and on the 8 GB laptop usage close to Budget explains sudden frame-time jumps (paging).
- **Checked**: Claude review passed first time; EV-Engine Debug x64 compiles. `TODO(human)` removed, comment kept.
- **Next**: round 2 – measure the raster baseline on both PCs (Release, vsync off, normal clocks) → `performance.md`.

## 2026-11-23 – M0 task 13, round 2: raster baseline, main PC
- **Measured** (developer; Release, vsync off, normal clocks, 30 s warm-up, default ocean scene, viewport 1237×712):
  ~1200–1300 FPS, frame avg 0.8 ms / max 1.6 ms; Render Graph GPU total 0.35 ms (ocean surface 0.18, skybox 0.013,
  tonemap 0.012, simulation passes ≤ 0.008 each); VRAM 1351 / 15419 MB. RX 9070 XT, Adrenalin 26.11.2, Ryzen 5 3600.
- **Reading**: CPU-bound (frame 0.8 ms vs GPU 0.35 ms); numbers read by eye jump a lot at this frame rate (120-frame
  average = 0.1 s) – the `--benchmark` CSV (M1–M3) replaces this. Render Graph lists passes in run order, not by cost.
- **Note**: CPU upgrade planned on the main PC → re-measure this row afterwards (new machine line in performance.md).
- **Open**: laptop row (same procedure, similar viewport).

## 2026-11-23 – M0 task 13, round 2: raster baseline, laptop
- **Measured** (developer; Release, vsync off, on the charger, viewport 1212×681): ~620 FPS, frame avg 1.6 ms / max
  3.0 ms; Render Graph GPU total ≈ 0.9 ms (ocean surface 0.26, skybox 0.030, slope/displacement FFT passes ≈ 0.029
  each); VRAM 1366 / 7250 MB. Driver + CPU name still to add to the Machines table.
- **Reading**: the laptop GPU is ~2.6× slower than the 9070 XT on this scene (0.9 vs 0.35 ms) and the FFT passes
  are ~3.5× slower (0.029 vs 0.008 ms); frame time is less CPU-bound (GPU 0.9 of 1.6 ms).
- **Open**: main-PC row again after its CPU upgrade (new machine line).

## 2026-11-23 – RC-0 started: tutor entry + skeleton (Claude)
- **Decision (developer)**: start RC-0 now; M0 leftovers (manual CI run on WARP, laptop driver/CPU, main-PC baseline
  after the CPU upgrade) are done alongside. "Continue EV" = continue the path-tracing work.
- **Tutor entry**: `knowledge.md` "### RC-0" written (goal, where it lives in EV, fixed conventions – canvas rgb =
  emission / a = opacity, cascade texel rgb = radiance / a = transmittance β, c0 2 px × 4 directions, ×2 / ×4 / ×4,
  t0 = 2 px, 6 cascades, ping-pong – order in 7 steps, verify, pitfalls, reading with exact section headings checked
  on the live pages).
- **Where it lives (decision)**: OceanRenderer, class `RcToy` (`include/rc_toy.h`, `source/rc_toy.cpp`), panel "RC-0"
  in the Center dock (tab next to the Scene view), passes only while "Enable" is ticked. Skeleton by Claude: class
  declaration, wiring in `Ocean::LoadContent` / `RecordRenderGraph` / `UnloadContent`, project entries, and the panel
  showing the canvas with `ImGui::Image`. OceanRenderer Debug x64 compiles. First `TODO(human)`: step 1a, creating the
  canvas texture in `RcToy::Initialize`.

## 2026-11-23 – RC-0 step 1a: canvas texture
- **What** (developer): `RcToy::Initialize` creates `m_canvas` – 1024² `R16G16B16A16_FLOAT`, `ALLOW_UNORDERED_ACCESS`,
  via `Application::CreateTexture`, named "RC-0 Canvas".
- **Bumps on the way**: copied the BRDF LUT's `R16G16_FLOAT` (2 channels; the canvas needs 4: rgb light + a opacity)
  and its variable names; tried `std::make_shared<Texture>(w, h, format, name)` – no such constructor (only
  `Texture(desc, clearValue)`), and a direct `make_shared` would skip `Application::TrackLiveTexture` (editor texture
  browser). Factory functions are where the bookkeeping lives.
- **Checked**: Claude review; OceanRenderer Debug x64 compiles. Cleanup (Claude): removed the leftover `make_shared`
  line and the `TODO(human)`, added an explanatory comment.
- **Question (developer)**: a simpler texture-creation wrapper? → see the session answer: `CreateTexture2D(name, w, h,
  format, flags)` helper vs. letting the render graph own persistent textures (offered as optional).
- **Decision (developer)**: option C – the render graph will own persistent textures (`CreatePersistent`, flags
  derived from passes) and all EV texture creation moves to it. Handed to Claude as a queued task for a session when
  the developer is not developing: `docs/tasks/persistent-render-graph-textures.md` (listed in `CLAUDE.md`). RC-0
  continues with the current `CreateTexture` code until then.

## 2026-11-23 – RC-0 step 1b: mouse → canvas pixel
- **What** (developer): `RcToy::DrawPanel` reads `GetItemRectMin/Max` right after `ImGui::Image`, maps
  `(mouse − min) / (max − min) · CanvasSize` into `m_brushPixelX/Y` (float canvas pixels), `m_painting =
  IsItemHovered() && IsMouseDown(Left)`, and shows them as one text line.
- **Review**: correct first time. No clamp needed – the brush is only used while hovered and ImGui's hover test is
  `min ≤ mouse < max`, so 0 ≤ pixel < 1024 whenever it matters. Comments said "panel space" for the item rectangle; it
  is screen space like `GetMousePos` (that's why the subtraction works) – fixed in cleanup.
- **Checked**: OceanRenderer Debug x64 compiles; `TODO(human)` removed. Developer to confirm the corners read ≈ 0,0 and
  ≈ 1023,1023.
- **Fix (Claude, skeleton code)**: the canvas wasn't visible – it starts as (0,0,0,0) and ImGui alpha-blends images,
  so alpha = 0 ("empty") drew fully transparent. The panel now uses `ImGui::ImageWithBg` over dark grey: empty = grey,
  wall = black, light = its colour. Hover/coordinates were unaffected (the item rectangle existed all along).

## 2026-11-23 – RC-0 step 1c round 1: the brush shader (rc_paint.hlsl)
- **Skeleton (Claude)**: `shaders/rc_paint.hlsl` (cbuffer `PaintConstants` b0 + `RWTexture2D<float4> canvas` u0,
  `[numthreads(16,16,1)]`), FxCompile entry, `RcToy::BrushMode` + `RcToy::PaintConstants` (static_assert = 8 root
  constants, same field order as the cbuffer so HLSL's 16-byte register packing matches), brush UI in the panel.
- **What** (developer): one thread per pixel; pixel center `pixel + 0.5` vs `brushCenter`, scalar `length`, early
  return outside the radius; `switch (brushMode)` picks the whole value: light `(colour·intensity, 1)`, wall
  `(0,0,0,1)`, eraser `(0,0,0,0)`.
- **Bumps on the way** (3 rounds):
  1. Compile error `operands for short-circuiting logical binary operator must be scalar`: `pixel >= 1024 || pixel < 0`
     on `uint2` gives `bool2`s, and HLSL 2021 (DXC default) only allows `||`/`&&` on scalars (use `or()`/`any()`). The
     bounds check wasn't needed at all: `uint < 0` is always false, the dispatch covers exactly 1024², and
     out-of-bounds UAV writes are dropped.
  2. `float2 d = length(...)`: `length` returns one float, silently splatted into both components → the radius test
     became a `bool2` too. Missing `+ 0.5` (pixel center).
  3. One `float4(brushColor * brushIntensity, mode == 2 ? 0 : 1)` for all modes: walls glowed, the eraser left light
     in rgb (invisible in the panel because ImGui hides alpha 0). A per-mode scalar (`brushType` 1 / 0.5 / 0) can't
     fix it – modes differ in rgb AND alpha – so pick the whole float4 per case.
- **Checked**: `dxc -T cs_6_0` compiles; OceanRenderer Debug x64 builds. Cleanup (Claude): removed the unused
  `intensity` variable and the `TODO(human)`, added explanatory comments.
- **Next (round 2 skeleton, Claude)**: `m_paintPSO` (OceanCompute with root params [0] UAV table u0, [1] 8 constants
  b0) created in `Initialize`; `AddPasses` imports the canvas each frame and adds "RC-0 Paint" (`Write(canvas)`) while
  `m_painting`. `OceanCompute::SetPipelineState` made public so a pass can bind the PSO and set its own bindings.
  Developer: the pass's Execute body (constants, bind, dispatch).

## 2026-11-24 – RC-0 step 1c round 2: the paint pass – painting works
- **What** (developer): the "RC-0 Paint" Execute body – `m_paintPSO->SetPipelineState`, a stack `PaintConstants`
  filled from the brush members (`mode` cast to `uint32_t`), `SetCompute32BitConstants(PaintRoot::Brush, 8, &c)`,
  `SetUnorderedAccessView(PaintRoot::CanvasUAV, 0, canvas, 0)`, `Dispatch(CanvasSize / 16, CanvasSize / 16, 1)`.
- **Question (developer)**: "how do I pass the constant buffer data?" → Patroni board "Your own pass: constants,
  bind, dispatch (RC-0 Paint)" under Branch ③ render-graph: record-vs-execute sequence diagram, root slot ↔ register
  table, the constants' path (stack struct → copied into the command list → root slot → cbuffer b0), C++ vs HLSL
  cbuffer layout cards (+ a wrong field order: 48 B with padding), dispatch = group counts.
- **Review**: correct first time. Pointer form works (`sizeof / sizeof(float)` = 8); the template overload
  `SetCompute32BitConstants(slot, constants)` would count for you.
- **Checked**: developer ran it – lights, walls and eraser paint in the panel. Debug x64 builds; cleanup (Claude):
  `TODO(human)` + `(void)` lines removed, comments added, `static_cast<uint32_t>(_countof(...))` for the C4267 warning
  from the skeleton's `OceanCompute` construction.
- **Next**: step 2 – brute-force reference, accumulated over frames.
- **Committed**: `de62cb9` (steps 1a–1c + docs).
- **Decision (developer)**: the render graph wasn't written by them, so they set up at least ONE render-graph pass
  from scratch themselves (step 2a); after that Claude skeletons passes as before.

## 2026-11-24 – RC-0 step 2a: the "RC-0 Reference" pass, set up by the developer
- **Skeleton (Claude)**: `m_reference` (1024² `R32G32B32A32_FLOAT` + UAV – float32 because a running average moves
  by 1/n per frame and fp16 stalls after ~1000 frames), `m_referencePSO` (slots `ReferenceRoot`: [0] SRV table t0,
  [1] UAV table u0, [2] 2 root constants b0), `rc_reference.hlsl` stub (canvas rgb with alpha 1 → empty space black),
  `NextReferenceConstants()` (frameIndex, raysPerFrame; restart on paint / slider), panel Canvas/Reference toggle,
  rays slider, frame counter.
- **What** (developer, no pass shell given): `Import(m_reference)`, `AddPass("RC-0 Reference")
  .Read(canvas, NonPixelShaderRead).Write(reference)`, Execute: PSO, constants, SRV with the matching
  `NON_PIXEL_SHADER_RESOURCE` state, UAV, `Dispatch(64, 64, 1)`.
- **Bumps on the way** (2 rounds):
  1. `referenceTexture` (an `RGTexture` handle) used in the lambda without capturing it, and without
     `context.GetTexture` → compile error.
  2. `SetUnorderedAccessView(slot, 0, tex, D3D12_RESOURCE_STATE_UNORDERED_ACCESS)`: the 4th parameter is the MIP;
     the state (value 8) silently converted to mip 8. Old-style enums convert to integers without a warning.
  3. `NextReferenceConstants()` moved INTO the lambda and called twice (counter +2 per frame). Fixed by calling it once
     while recording and capturing the result by value: the lambda only reads what it captured, never changes state.
- **Checked**: developer ran it – Reference view shows black empty space, painting works in both views. Debug x64
  builds; cleanup (Claude): `TODO(human)` removed, comments added.
- **Next (2b skeleton, Claude)**: `rc_reference.hlsl` gets `Random01` (PCG hash, per pixel + frame) and `March`
  (1-px steps, first solid texel's rgb, 0 when leaving the canvas); developer writes `main`: inside-solid case,
  stratified directions with a random rotation, average, running-average blend.

## 2026-11-24 – RC-0 step 2b: the brute-force reference converges
- **What** (developer): `rc_reference.hlsl` `main` – solid pixel → its own rgb; else `raysPerFrame` rays at
  `angle = 2π (u + k/K)` (u = `Random01(pixel, frameIndex)`), each `March`ed from the pixel centre, averaged; old value
  = 0 on frame 0, else `reference[pixel].rgb`; blend `old + (x − old) / (n + 1)`, alpha 1.
- **Rotation**: the developer's `2π (u + k/K)` turns the even set by up to a full circle; the planned `2π (k + u)/K`
  turns it by up to one gap (2π/K). The set repeats every gap, so both give the same distribution – fine as written.
- **Bumps on the way** (3 rounds):
  1. Blend pieces in the wrong places: `x + (n0 − old)/(n+1)` instead of `old + (x − old)/(n+1)` → would never
     smooth out. `n0` only set when `frameIndex == 0` (uninitialised otherwise – HLSL compiles that silently) and
     `float3 = float4` truncation warning.
  2. `oldCol` set correctly in `if`/`else`, but the blend still read `reference[pixel]` (float4) → right numbers by
     accident (frame-0 zero write + same-thread UAV read-after-write), 2 truncation warnings.
  3. Blend uses `oldCol` – DXC clean.
- **Checked**: developer ran it – Reference view converges (grain fades, resets on paint / slider). DXC `cs_6_0`
  clean. Cleanup (Claude): `TODO(human)` removed, the now-dead frame-0 zero write removed (the blend already gives
  `color` when old = 0), comments on the start-over and the blend formula.
- **Committed**: `2c6811c` (steps 2a + 2b).
- **Next**: step 3 – gather one cascade (`rc_cascade.hlsl`, raw c0…c5, no merge yet). Read first: m4xc "Cascades"
  (Hierarchy, Memory, Gathering), GM Shaders RC part 1 "Cascade Hierarchies", "How many Cascades?", "Raymarching from
  Probes".

## 2026-11-24 – RC-0 step 3 skeleton (Claude)
- Split into two rounds: (1) `DecodeTexel` – texel → probe centre, direction, interval; (2) `MarchInterval` + the real
  output (radiance, β).
- **Skeleton**: `m_cascades[2]` (1024² fp16 + UAV; [1] waits for step 4's ping-pong), `m_cascadePSO` (slots
  `CascadeRoot`: SRV t0 canvas, UAV u0, 1 constant `cascadeIndex`), pass "RC-0 Cascade" (only while the Cascade view is
  on, computes the cascade picked by the panel slider c0…c5), `rc_cascade.hlsl` with `ProbeRay` + `DecodeTexel` stub
  and a round-1 checkpoint output (rg = direction, b = probe checkerboard from `origin`).
- **Viewer (Claude, tooling)**: `rc_view.hlsl` + pass "RC-0 View" → `m_viewTexture`, alpha forced to 1 (ImGui
  alpha-blends and β = 0 = "hit" would draw the lit texels transparent); "Show beta" shows β as grey.
  `CreateSrvUavConstantsPSO` helper for the shared root-signature shape. OceanRenderer Debug x64 builds.

## 2026-11-24 – RC-0 step 3 round 1: DecodeTexel
- **What** (developer): `DecodeTexel` – `probeSide = 1 << (k+1)`, N = side², `probeIndex = texel / side`,
  `localTexel = texel & (side − 1)`, origin `(probeIndex + 0.5) · 2 · 2^k`, n = `x + y · side`,
  angle `2π (n + 0.5) / N`, interval `T0 (4^k − 1)/3 … T0 (4^(k+1) − 1)/3` via `pow`.
- **Bumps on the way** (3 rounds):
  1. Step 1 of the TODO ("block side and N") was unclear → reworded as "the size of one probe's square".
  2. `localTexel = texel + (side−1) & ~(side−1)` – the round-up-to-a-multiple alignment trick (and `+` binds before
     `&`) → block start, not the offset. `4 ^ k` = XOR in HLSL (no power operator), and `4 ^ k - 1` = `4 ^ (k−1)`.
     Interval math explained on the Patroni board "Interval math (step 3)" (geometric sum, gap = t · 2π/N ≈ 4 px).
  3. `tStart = T0 * pow(4, k) - 1 / 3.0` – brackets missing (c0 started at 1.67). Fixed.
- **Checked**: DXC `cs_6_0` clean; developer ran it – colour wheel in every probe block, blue checkerboard over probes.
  Cleanup (Claude): `TODO(human)` + instruction comments removed, per-block explanations added.

## 2026-11-24 – RC-0 step 3 round 2 skeleton (Claude)
- Checkpoint output removed; `main` writes `MarchInterval(origin, direction, tStart, tEnd)` (stub returns a miss).
  `MarchInterval` = `TODO(human)`: 1-px steps over the half-open `[tStart, tEnd)`, hit = (emission, β 0), miss or
  outside the canvas = (0, 0, 0, β 1). DXC clean.

## 2026-11-24 – RC-0 step 3 round 2: MarchInterval – step 3 done
- **What** (developer): `for (float t = tStart; t < tEnd; t++)`, position = origin + direction · t, `any()` bounds test
  on the position → break (miss), solid (`a >= 0.5`) → `(rgb, 0)`; after the loop `(0, 0, 0, 1)`.
- **Bumps on the way** (2 rounds):
  1. Bounds test on `t` (`t >= 1024`) instead of the position; unconditional `return` on the first step (every texel =
     the canvas colour at its interval start); hit returned β = 1 instead of 0.
  2. All three fixed – DXC clean.
- **Checked**: developer ran it – c0 thin outlines around lights, c2 a lit ring 10–42 px out, Show beta dark bands at
  each cascade's wall distances. Hovering gave an ImGui "conflicting ID" warning: the panel's radio button and slider
  were both labelled "Cascade" (Claude's panel code) → slider renamed "Shown cascade". Cleanup (Claude): `TODO(human)` +
  instruction comments removed, explanations kept.
- **Next**: step 4 – merge top-down (c5 → c0, ping-pong A/B). Read first: m4xc "Merging" (Intervals, Cones, Spatially,
  Algorithm); GM Shaders 1 "Merging Cascades" + "Ray Visibility Term and when to Merge"; GM Shaders 2 "Merging with
  Cascade N+1".

## 2026-11-24 – RC-0 step 4 skeleton (Claude)
- Six "RC-0 Cascade c<k>" passes, c5 first, ping-pong via `CascadeSlot(k) = (5 − k) & 1` (c_k writes one texture as
  UAV u0, reads c_(k+1) from the other as SRV t1). Root constants `cascadeIndex` + `mergeWithUpper` (0 for c5 or when
  the panel's "Merge" checkbox is off). `ProbeRay` gained `.probe` + `.n`; `MergeWithUpper` = `TODO(human)`.
  Step 4 board: node "Step 4 · Merging cascades" on the RC-0 board (explorer ①②③ + "over" demo ④).

## 2026-11-24 – RC-0 step 4 round 1a: one upper probe, one child
- **What** (developer): `MergeWithUpper` – first child `m = 4n`, `upperSide = 1 << (k+2)`, local = `(m % side,
  m / side)`, upper probe = `probe >> 1`, `upperTexel = upperProbe · upperSide + local`, then
  `(L_near + β_near · L_far, β_near · β_far)`.
- **Bumps on the way**: the original round 1 (4 children at once) was too big → split into 1a (one child) and 1b
  (average of 4). Two extra board sections: "Stuck? Round 1a in 3 tiny pieces" and "C · step by step" (name glossary
  with units + a clickable upperCascade picture + forward/backward DecodeTexel). Review: `ray.probe / probeSide`
  (probe index ÷ texel size, right only at k = 0); float maths on indices (`* 4.0`, `* 0.5`) → `* 4u`, `>> 1`;
  `upperTexelX/Y` → `localX/Y`.
- **Checked**: DXC `cs_6_0` clean; developer ran it – light reaches far, blocky (expected with one upper probe).
  Cleanup (Claude): round-1a instructions replaced by explanations; round 1b `TODO(human)` added (average the 4 children).

## 2026-11-24 – RC-0 step 4 round 1b: the whole cone (4 children averaged)
- **What** (developer): `upperProbeId` + `upperSide` hoisted out of a loop over i = 0…3, child `4n + i`, same
  local/upperTexel maths, sum of the 4 float4s, `far = sum / 4` (L and β averaged together), merge line unchanged.
- **Checked**: DXC `cs_6_0` clean; first-time pass. Developer ran it – smoother than 1a, still 2×2-blocky, Show beta
  shows grey steps at shadow edges (partly blocked cones = penumbrae). Cleanup (Claude): comments that had drifted when
  the lines moved into the loop put back next to their lines.

## 2026-11-24 – RC-0 step 4 round 2a skeleton (Claude)
- The 1b loop moved unchanged into `ReadUpperCone(upperProbeId, n, upperSide)`; `MergeWithUpper` still reads one upper
  probe through it. Round 2a `TODO(human)`: gridPos / base (int2) / weight in the upper probe grid, checkpoint = weight as
  colour on c3. Step 4 board: section "Round 2 · bilinear" (1D number line explorer, worked numbers, 2D weights, edge
  clamp, checkpoint + traps). DXC clean.

## 2026-11-24 – RC-0 step 4 round 2a: position in the upper probe grid
- **What** (developer): in `MergeWithUpper`, `gridPos = ray.origin / upperSide − 0.5`, `base = int2(floor(gridPos))`,
  `weight = gridPos − base`; debug return `float4(weight, 0, 1)`.
- **Bumps on the way** (3 reviews): first written inside `ReadUpperCone`, which only gets `ray.probe >> 1` (the bit
  that decides the weight is already gone), with a centre built from the upper probe id × the c0 spacing 2. Then in
  the right place but `(ray.origin + 0.5) * 2` (index → px applied to a value already in px → one solid colour) and
  `floor(uint2(gridPos))` (cast before floor truncates; −0.25 can't be a uint). Third version correct.
- **Checked**: code review passed. First run showed the normal merged c3 (debug return already removed – the cascade
  view shows raw direction texels, so it looks striped); with the return put back, the developer saw the 2×2
  four-colour pattern of solid probe blocks ✓. Cleanup (Claude): instructions → explanations; round 2b `TODO(human)`
  added (4 clamped upper probes × bilinear weights, `upperCount = 1024 / upperSide` and `far = 0` prepared, round-1
  single read removed). DXC `cs_6_0` clean.

## 2026-11-24 – RC-0 step 4 round 2b: bilinear over the 4 nearest upper probes
- **What** (developer): `offsets[4]` (0,0) (1,0) (0,1) (1,1) + `weights[4]` = products of the per-axis (1 − w) / w; loop:
  `clamp(base + offset, 0, upperCount − 1)` on int2, then `far += ReadUpperCone(uint2(id), n, upperSide) * weight`.
  Considered `far /= 4` (left commented out) – not needed, the 4 weights already sum to 1.
- **Checked**: DXC `cs_6_0` clean; first-time pass. Cleanup (Claude): `TODO(human)` + the commented-out division
  removed, explanations added (weights sum to 1, clamp the probe not the weight).
- **Run**: merged c0 much closer to Reference, but still blocks and lines, changing with the render/panel size.
  Explained: the Cascade view shows raw direction texels (each c0 probe = a 2×2 block of 4 DIFFERENT directions),
  drawn into a panel smaller than 1024 px (downscaled → moiré that moves with the size); Reference is per-pixel light.
  Like-for-like comparison needs step 5 (fluence = average of a probe's directions). Remaining RC artefacts (rings,
  leaks) are step 6. Step 4 done.
- **Committed**: steps 3 + 4 together (gather + merge, plumbing, rc_view viewer) on `path-tracing`, pushed 2026-11-24
  (`8f575a7`).

## 2026-11-24 – RC-0 step 5 skeleton (Claude)
- New `rc_fluence.hlsl` (t0 merged c0, t1 canvas, u0 `m_fluence` 1024² fp16): one thread per canvas pixel; solid
  pixels show their own emission (same as the reference); `ProbeFluence(probe)` = round 5a `TODO(human)` (average the
  probe's 4 c0 texels); `main` uses the probe the pixel is in (`pixel / 2`) until round 5b (bilinear over 4 probes).
- Views "Fluence" and "Difference" (panel): both force the full merge c5 → c0 regardless of the Cascade-view settings,
  then the fluence pass. Every view except Canvas now goes through `rc_view.hlsl`, which gained t1 + 3 root constants:
  mode 2 = signed luminance difference fluence − reference × scale (red = RC brighter, blue = darker), and a
  Reinhard tonemap toggle applied to Reference and Fluence alike. `CreateSrvUavConstantsPSO` removed (its only user,
  the viewer, now has its own 4-parameter root signature).
- Step 5 board: node "Step 5 · Fluence" on the RC-0 board (explorer: pixel → probe(s), probe → 2×2 texels/4 cones;
  "Know this first"; task 5a + checkpoint + traps). DXC clean (rc_fluence, rc_view); OceanRenderer Release builds.

## 2026-11-24 – RC-0 step 5 round 5a: one probe's fluence
- **What** (developer): `ProbeFluence` loops i = 0…3, `offset = int2(i % 2, i / 2)`, texel = `probe * 2 + offset`,
  sums `.rgb`, divides by 4.
- **Checked**: DXC `cs_6_0` clean; first-time pass. Cleanup (Claude): `TODO(human)` → explanations (offset = direction
  n, rgb only, equal shares → / 4). Round 5b `TODO(human)` added in `main` (bilinear over the 4 nearest c0 probes; the
  5a single-probe line stays until the developer replaces it).

## 2026-11-24 – RC-0 step 5 round 5b: bilinear over the 4 nearest c0 probes
- **What** (developer): in `main`, `origin = pixel + 0.5`, `gridPos = origin / C0_PROBE_SIDE − 0.5`,
  `base = int2(floor(gridPos))`, `weight` = fraction; the 2b offsets/weights loop with
  `clamp(base + offset, 0, C0_PROBE_COUNT − 1)` and `light += ProbeFluence(probe) * weight`; 5a line removed.
- **Bumps on the way**: asked whether the divisor is still `upperSide` → divide by the spacing of the probes being
  read (c0: 2 px). First version stored `origin` and `gridPos` as `uint2` → fractions cut, weight always 0 (blocky,
  shifted by one probe); DXC gave no warning. Second version (`float2`) correct.
- **Checked**: DXC `cs_6_0` clean. Cleanup (Claude): `TODO(human)` → explanations; stale "upperCount" in the copied
  clamp comment → `C0_PROBE_COUNT`.
- **Run**: developer: Fluence is smooth now (2×2 blocks gone). Step 5 done.
- **Committed**: step 5 (fluence pass + Fluence/Difference views, tonemap toggle, rounds 5a + 5b) on `path-tracing`,
  pushed 2026-11-24 (`4e35a90`).

## 2026-11-24 – RC-0 panel: bigger canvas view (Claude, asked by the developer)
- Asked: could RC use the main (Scene) viewport? The RC-0 tab already shares the Center dock with Scene, so it would
  only gain the controls' height; the blur/lines come from drawing 1024² into a smaller panel. Chosen instead:
  `DrawPanel` = a 300-px controls column (child window, own scroll; sections Brush / View / Reference / Cascade /
  Display / Difference / Mouse) + the image in a second child window using the full height, and a "1:1 pixels
  (scroll)" checkbox (`m_pixelPerfect`): 1024 × 1024 screen pixels, one per texel, scrollbars when the panel is
  smaller. Mouse mapping unchanged (screen space, so it also works scrolled). Release builds.
- **Bump**: developer saw no image – imgui.ini had RC-0 docked at the RIGHT side, 353 px wide (not in Center), so the
  column left ~30 px (and the old 1024² → ~350 px squeeze explains the earlier blur). Fix: below 300 + 400 px width the
  controls go on top (AutoResizeY, capped at 40 % of the height, scrolling), image below. Best view: dock RC-0 next to
  Scene.

## 2026-11-24 – Plan: optional M2w (ray-traced water refraction in the raster ocean)
- Question: can the path tracer make the ocean transparent? Yes (M5), but only as the offline reference; the real-time
  ocean had nothing planned. Options compared on the Patroni board "Ocean look → ⑤ See-through water": A screen-space
  refraction, B one inline `RayQuery` refraction ray from `ocean_pixel.hlsl`, C path tracer (M5).
- Decided (developer): add **B as optional milestone M2w**, any time after M2 (needs M1's TLAS, M2's first RayQuery
  code + ocean BLAS to exclude). `plan.md` roadmap row + Roadmap board node. The developer brings implementation
  resources when we reach it – ask for them before writing a tutor entry.

## 2026-11-26 – RC-0 step 6: plumbing + round 6.1 (interval overlap)
- **Scope** (decided 2026-11-25): optional items skipped (pre-averaging, ×2 intervals, distance field); step 7 on the
  main PC now, laptop later. Board "Step 6 · Fixes + Step 7 · Verify" (node on the RC-0 board).
- **Plumbing** (Claude): `CascadeConstants` 2 → 5 root constants (`overlap`, `bilinearFix`, `intervalT0`); panel
  section "Fixes" (Overlap, Bilinear fix, t0 1/2/4/8 radio buttons) in the Cascade / Fluence / Difference views;
  `static const T0` → `intervalT0` in `DecodeTexel`; the developer's step-4 grid/weight/clamp code moved unchanged into
  `FindUpperProbes` → `UpperProbes` (ids, weights, side), used by `MergeWithUpper` and the new shell
  `MergeWithUpperFixed(ray, k)` (empty loop until round 6.2; `main` calls it early when Merge + Fix are on);
  `marchEnd` local copy in `main`. OceanRenderer Release builds.
- **Round 6.1** (developer): `if (overlap && cascadeIndex < 5) marchEnd += 1 << (cascadeIndex + 2)`. Chose
  `cascadeIndex < 5` over `mergeWithUpper` → the raw Cascade view (Merge off) shows the longer interval too.
- **Question on the way**: why `1 << (k + 2)` and not `+ 1`? c_k's own side/spacing is already `2^(k+1)` (c0 = 2 px,
  2×2 block for 4 directions), so c_(k+1)'s is `2^(k+2)`.
- **Checked**: first-time pass. Cleanup (Claude): `TODO(human)` → explanation.
- **"Clear canvas" button** (Claude, asked, for faster A/B iterating): Brush section; `m_clearRequested` makes the
  next frame's paint pass one eraser stroke (centre 512, radius 1024 > the 724-px centre-to-corner distance) and
  restarts the reference (`NextReferenceConstants`). No new shader. Release builds.

## 2026-11-26 – RC-0 step 6 round 6.2: the bilinear fix
- **What** (developer): loop body of `MergeWithUpperFixed`: `upCenter = id * side + side / 2`,
  `segStart = origin + d·tStart`, `segEnd = upCenter + d·tEnd`, `dir`/`dist` from `segEnd − segStart`,
  `near = MarchInterval(segStart, dir, 0, dist)`, `far = ReadUpperCone(id, n, side)`,
  `result += (near over far) · w`.
- **Bumps on the way** (4 attempts): (1) segment points in `uint2` and unused, marched Q's own interval
  (`MarchInterval(upCenter, d, tStart, tEnd)`), weight applied 3× (on near, on the composite, `/ 4`); (2) points
  right, but `MarchInterval(ray.origin, dir, ray.tStart, dist)` = ray parameters with a segment direction → starts at
  P, stops ≈ tStart short (right at c0 by luck); (3) end moved to Q's centre (dir/dist from `upCenter − segStart`),
  `segEnd` rebuilt from dir·dist, range still from tStart; (4) correct. Concept: ray = origin + d·t, t ∈ [tStart, tEnd)
  vs segment = start + dir·t, t ∈ [0, length); one call stays in one of them. Board "6.2 · Where does your march
  walk?" (explorer: goal vs attempts 2/3 per cascade, direction, upper probe).
- **Noted**: weighting near before "over" is equivalent to weighting the composite ("over" is linear in the front
  layer = premultiplied alpha).
- **Checked**: OceanRenderer Release builds. Cleanup (Claude): `TODO(human)` + step list → explanations.
- **Run** (developer, one small light, Fluence): Fix off = a dim ring at ~170 canvas px (the c3/c4 interval border);
  Fix on = ring gone, smooth falloff. Screenshots `T:\Projects\DX12\Resources\Screenshots\BilinearOff.png` /
  `bilinearOn.png` (also on the Step 6 board, "6.2 result").

## 2026-11-26 – RC-0 step 6 round 6.3: the t0 experiment (no code)
- **Q1, t0 = 1** (reach t0 · 1365 = 1365 px < 1448-px diagonal): developer predicted the far corner gets no light
  (refined: the texels ARE written, the rays just end before the light → (0,0,0, β = 1)). Confirmed: blue patch with a
  round edge in the opposite corner (big bright corner light, Difference ×64).
- **Q2, t0 = 4 / 8**: developer predicted light "jumping over the wall because the cascade jumps get bigger". Seen at
  t0 = 8: leaks exactly ON the interval rings (8, 40, 168, 680 px). Cause = angular undersampling: the gap between
  neighbouring rays at an interval end is tEnd · 2π / N ≈ 1.6–2.1 · t0 px, the same in every cascade (≈ 15 px at
  t0 = 8), so small lights / walls fall between rays. (Claude's first answer blamed only c0's 4 rays – incomplete;
  the developer's "bigger jumps" was right in the angular sense.) Check: wall blob radius 9 (> gap) → leaks gone.
  Rule: t0 ≈ half the smallest feature.
- **Q3, cost**: goes up with t0 (developer). c0–c3 intervals 4× longer at t0 = 8; c4 marches to the canvas edge;
  c5 starts outside the canvas (≈ free) → 5 cascades would do at t0 = 8.
- **Decided**: t0 stays 2 (passes both limits on this canvas). Step 6 done. Board explorer "6.3 · How far do
  6 cascades reach?" + updated t0 note on the Step 6 board.
- **Committed**: step 6 on `path-tracing`, pushed 2026-11-26 (`92a1997`).

## 2026-11-26 – RC-0 step 7 test tool: "Clear + scatter lights" (Claude, asked)
- For 7.1 (cost vs light count): Brush section, "Lights" slider (1…2000, logarithmic) + "Clear + scatter lights"
  button. While recording, N `PaintConstants` lights at random spots (`std::mt19937`, fixed seed 1234 → the same
  layout every time; the brush's colour / intensity / radius; margin radius + 2 px) are captured by value into the
  paint pass. The pass clears (existing eraser path), `UAVBarrier(canvas)`, then one brush dispatch per light (no
  barriers between lights: write-only, overlaps write the same value). Sets `m_clearRequested` too → the reference
  restarts. One-frame cost ≈ N full-canvas dispatches (a hitch at N = 2000 is expected, it's a one-shot). Release
  builds.

## 2026-11-26 – RC-0 step 7.1: cost vs number of lights (main PC, RX 9070 XT, Release)
- Setup: "Clear + scatter lights" (seed 1234), radius 2, intensity ~10, Bilinear fix on, Overlap off, t0 = 2,
  Fluence view. Render Graph GPU ms per cascade pass:

  | lights | c0 | c1 | c2 | c3 | c4 | c5 | sum c0–c5 |
  |---|---|---|---|---|---|---|---|
  | 2 | 0.075 | 0.175 | 0.91 | 4.9 | 11.6 | 0.0 | 17.7 |
  | 100 | 0.075 | 0.175 | 0.9 | 4.75 | 10.5 | 0.0 | 16.4 |
  | 1000 | 0.075 | 0.175 | 0.83 | 3.7 | 4.6 | 0.0 | 9.4 |

- **Result**: RC's cost does not grow with the light count; it DROPS with more lights, because rays stop at the first
  hit (1-px marching: cost = marched length). 1000 lights of ~4 px on 1024² → mean free path ≈ 260 px: c3 (128-px
  intervals) drops a little, c4 (up to 512 px) more than half, c0–c1 (≤ 10 px) not at all.
- Per cascade: ~×4–5 per cascade up to c3 (interval length ×4), c4 limited by the canvas edge, c5 ≈ 0 (its interval
  starts at 682 px = mostly off-canvas; at t0 = 1 it starts at 341 px → 0.3 ms). knowledge.md's "expect c5 to cost
  most" corrected.

## 2026-11-26 – RC-0 step 7.4: cost of the bilinear fix (main PC, 1000 lights)
- Same scene as 7.1 (1000 lights). Fix off: c0 0.02, c1 0.034, c2 0.22, c3 0.92, c4 1.1, c5 0.0 = 2.3 ms. Fix on:
  9.4 ms (7.1 table) → ≈ 4× per cascade (c1 5×: tiny numbers, overhead), as predicted from 4 marches per texel; the
  segments are about as long as the plain interval (± the upper-probe offset). c5 unchanged (no merge).
- 2 lights, Fix off: c0 0.02, c1 0.03, c2 0.24, c3 1.17, c4 2.9, c5 0.0 = 4.4 ms vs Fix on 17.7 ms → again ≈ 4.1×:
  the factor doesn't depend on the scene. Without the fix the light count lowers the cost the same way
  (4.4 → 2.3 ms, mostly c4: 2.9 → 1.1).
- `performance.md` A/B row added. Laptop numbers later.

## 2026-11-26 – RC-0 step 7.3: bias vs the reference (measured by Claude, asked)
- Developer saw "blue near the walls" and handed the measurement to Claude. Scripted run (mouse automation of the
  RC-0 panel, no code changes, `imgui.ini` restored after): 1:1 pixels, 3 lights (r 8, intensity 20), thin wall
  (r 1, x = 300) and thick wall (r 15, x ≈ 685–715), t0 = 2, Overlap off, Reference 387 frames × 64 rays ≈ 25k rays
  per pixel (64 rays/frame made the PC lag – use ≤ 16 next time), Difference ×16. Signed profile (R − B of the view,
  averaged over 100 rows) per canvas column.
- **Walls, Fix on**: lit side 2 px saturated blue (= c0 spacing); far side 4–5 px fading (−206 → −13, = c1 spacing);
  thin wall the same 2 px lit side. Identical with Fix off → caused by probes INSIDE the wall (they hit at t = 0 and
  return black, and the step-5 bilinear blend mixes them into open pixels; upper probes inside the wall block the
  segments into it).
- **Lights**: red (too bright) within ~30 px – the same mechanism mirrored: probes inside a light return its emission.
- **Shadow edges**: red/blue line pairs (penumbra slightly shifted). Faint concentric bands still visible at ×16
  (ringing reduced, not zero). Open area ≈ −0.003 (noise level).
- **Fix off adds**: the ~170-px rings around every light, leaks through the thin wall (red stripes behind it, up to
  saturation), a ~12-px dark band on the thick wall's lit side.
- Screenshots `T:\Projects\DX12\Resources\Screenshots\rc0_bias_fix_off.png` / `rc0_bias_fix_on.png` (also on the
  Step 6 board, "7.3 result"). Not fixed (known artefact; 3D answer = probe relocation / zero weight for probes in
  geometry, cf. DDGI). Optional 2D fix: skip solid-centre c0 probes in the fluence blend + renormalise.
- **Step 7 done on the main PC.** Laptop rows (7.1/7.4) later.
- **Committed**: step 7 (scatter tool + 7.1–7.4 docs) on `path-tracing`, pushed 2026-11-26 (`1f3fc68`). RC-0 done
  except the laptop rows.

## 2026-11-26 – M1 started: task 1 (AS buffer creation) issued
- Tutor entry: `knowledge.md` "### M1 – Acceleration structures" + §6.4. Optional M1b already decided (after M1,
  before M2). The developer was bored of measuring at the end of RC-0, so M1 rounds stay small and hands-on.
- Claude's plumbing: `MakeBuffer(ComPtr)` constructor (no tracker registration), declaration
  `Application::CreateAccelerationStructureBuffer(UINT64, const std::wstring&)` + empty body with the TODO, and a
  TEMPORARY checkpoint in `Ocean::LoadContent` (1000 B requested → expects width 1024, VA % 256 = 0; removed in
  task 2).
- Reading pointer verified on the DXR spec: "Acceleration structure memory restrictions" (under "System limits and
  fixed function behaviors") + its subsection "Synchronizing acceleration structure memory writes/reads".
  `D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT` = 256 (Agility `d3d12.h`).
- Board: M1 task 1 "doing", node "Task 1 · AS buffers" (visual: tracker-managed buffer vs AS buffer, 256-B rounding,
  the `Resource` constructor pattern, checkpoint), "Where I struggled · M1" section under the task list.

## 2026-11-26 – Comment cleanup of M0 + RC-0 (developer's request)
- New rule (CLAUDE.md): before every push, comments of finished tasks are cut to a minimum; the explanations live on
  the Patroni boards + `knowledge.md`.
- Cut to short headers / one-liners: the five `rc_*.hlsl`, `rc_toy.h/.cpp`, `agility_sdk.h`, `application.h/.cpp`
  (RenderCaps, CheckFeatureSupport, CreateDevice, #989 deny, DRED names), `command_list.h`, `compute_pso.h`,
  `ocean_scene.h/.cpp` (Path Tracing panel), `editor.cpp` (VRAM line), OceanRenderer `main.cpp`. Code lines unchanged
  (checked with a comment-stripping compare), Release builds.

## 2026-11-27 – M1 task 1 done: `CreateAccelerationStructureBuffer`
- **Developer** wrote the body of `Application::CreateAccelerationStructureBuffer`: size rounded up by hand
  (`(x + 255) & ~255` with the DXR constant = what `Math::AlignUp` does), `CD3DX12_RESOURCE_DESC::Buffer(size,
  ALLOW_UNORDERED_ACCESS)`, `CreateCommittedResource` on `m_device` (DEFAULT heap, born in
  `RAYTRACING_ACCELERATION_STRUCTURE`, no clear value), no tracker registration, wrapped in `MakeBuffer(ComPtr)` +
  `SetName`. Developer asked for a more concrete walkthrough first (long day) → step-by-step diff vs the `Resource`
  desc constructor.
- **Where it went wrong (3 rounds)**: (1) `Resource resource; make_shared<MakeBuffer>(resource)` before creating
  anything + `IID_PPV_ARGS(&m_resource)` + `CheckFeatureSupport()` copied from the pattern → EV wrapper vs raw D3D12
  object; (2) `Resource* resource` → `IID_PPV_ARGS` needs a COM interface (`__uuidof`); (3) `ID3D12Resource*` ran
  fine but leaked one reference (raw pointer never releases, the Buffer's ComPtr AddRefs) → `ComPtr<ID3D12Resource>`.
- **Checkpoint**: Debug run, debug layer silent, `M1 AS test: width 1024 | VA % 256 = 0`. TEMP checkpoint removed
  from `Ocean::LoadContent` before the push (pre-push rule) instead of in task 2; comments cut to one-liners.
  Debug builds (MSBuild).
- Next: task 2 – BLAS build (read Bikker part 2 first).

## 2026-11-28 – M1 task 2 issued: one BLAS for the helmet (round 2a skeleton, Claude)
- Split into rounds: 2a `DescribeTriangles(mesh)` (geometry desc), 2b `BuildBlas` (prebuild → result + scratch →
  build → UAV barrier), 2c run + inspect in PIX / RRA.
- Claude's plumbing: new `header/raytracing/acceleration_structure.h` + `source/raytracing/acceleration_structure.cpp`
  (in the vcxproj + filters, included from `core/EV.h`), empty `DescribeTriangles` with the TODO, and a TEMPORARY
  checkpoint in `Ocean::LoadContent` (finds the helmet's mesh, runs `GetRaytracingAccelerationStructurePrebuildInfo`
  with `PREFER_FAST_TRACE`, logs `M1 BLAS prebuild: … | counts match | addresses set | result | scratch`; removed in
  2b). Debug builds (MSBuild).
- Reading: Bikker part 2 (SAH = what `PREFER_FAST_TRACE` buys). The site was unreachable for Claude, so the exact
  headings are not verified. DXR spec: `D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC` under
  "BuildRaytracingAccelerationStructure Structures" (VB/IB in `NON_PIXEL_SHADER_RESOURCE` during the build).
- Board: task 2 "doing", node "Task 2 · BLAS" on the M1 board (60-B vertex layout, field → source map, checkpoint).

## 2026-11-28 – M1 task 2 round 2a done: `DescribeTriangles`
- **Developer** filled the geometry desc from the mesh's own buffers: TRIANGLES + OPAQUE, `Transform3x4 = 0`, index
  format / counts / addresses / stride from the getters, `VertexFormat = R32G32B32_FLOAT` by hand.
- **Where it went wrong (1 round)**: `Transform3x4` got the VB address (would make DXR read the first vertex as a 3×4
  matrix; prebuild can't catch it) and `vertexBuffer.format` (no such field, `.` on a `shared_ptr`).
- **Checkpoint** (Debug, 9070 XT): `M1 BLAS prebuild: 15452 tris | stride 60 | counts match: yes | addresses set: yes |
  result 1808764 B | scratch 2116316 B`.
- Task split refined: 2b = `BuildBlas` part 1 (prebuild + result + scratch), 2c = part 2 (record the build + UAV
  barrier), 2d = PIX / RRA.

## 2026-11-28 – M1 task 2 round 2b skeleton (Claude)
- `Blas { shared_ptr<Buffer> result; }` + `BuildBlas(CommandList&, Mesh&)` declared, empty body with the TODO; includes
  for application / command list / buffer added. `Ocean::m_helmetBlas` (TEMP until the task-3 cache).
- The 2a prebuild checkpoint was replaced: `LoadContent` now calls `BuildBlas` on a DIRECT list, executes + waits, and
  logs `M1 BLAS allocated: result <width> B | VA % 256 = …` (expects 1808896 / 0). The old prebuild code is on the
  Task 2 board as the pattern. Debug builds.

## 2026-11-29 – M1 task 2 round 2b done: `BuildBlas` part 1 (prebuild + allocate)
- **Developer** wrote the prebuild (geometry → BOTTOM_LEVEL inputs with `PREFER_FAST_TRACE` → prebuild info) and the
  two allocations: scratch via `CreateBuffer` + `ALLOW_UNORDERED_ACCESS`, result via the task-1 AS factory; both named.
- **Where it went wrong (2 rounds)**: first `blas.result = scratch` (copies the `shared_ptr` → ONE buffer under two
  names: wrong size, wrong state, and result/scratch would overlap); then the two prebuild sizes swapped (scratch
  1.8 MB, result 2.1 MB; scratch too small would corrupt memory during the 2c build).
- **Checkpoint** (Debug, 9070 XT): `M1 BLAS allocated: result 1808896 B | VA % 256 = 0`, debug layer silent.
- Round 2c issued (Claude): TODO for step (3) in `BuildBlas`: scratch → UAV, VB/IB → `NON_PIXEL_SHADER_RESOURCE`,
  build desc + `BuildRaytracingAccelerationStructure`, `UAVBarrier(result)`, `TrackResource(scratch)`. The raster
  path's `SetVertexBuffer` / `SetIndexBuffer` move VB/IB back to their own states, so the transition is safe.

## 2026-11-29 – M1 task 2 round 2c done: `BuildBlas` part 2 (record the build)
- **Developer** wrote it first time: scratch → UAV, VB/IB → `NON_PIXEL_SHADER_RESOURCE`, explicit flush, build desc
  (same `inputs` as the prebuild, result/scratch VAs, Source 0), `BuildRaytracingAccelerationStructure`,
  `UAVBarrier(result)`, `TrackResource(scratch)`. Debug runs reach the scene, debug layer silent.
- **Prebuild sizes are not constants**: the checkpoint printed `result 1808640 B` instead of the expected 1808896. A
  TEMP raw log (Claude, removed again) showed the driver now answers result 1808636 B / scratch 2116280 B (2a, on
  2026-11-28: 1808764 / 2116316), same 15452 tris, identical over 3 runs. The 2b checkpoint line was probably NOT a
  real run: the developer may have accepted Claude's pre-written expected line as the message. So the real change is
  between the 2a run (2026-11-28) and today; most likely the AMD driver install of 2026-11-28 (not verified). Stable
  since. Rule: paste checkpoint output from the Output window only. The code is right either way since it sizes from
  the live prebuild. Consequences: checkpoints check "≥ raw size, multiple of 256", never one fixed
  number; the task-3 cache must never reuse sizes from an earlier run.
- Next: round 2d = look at the BLAS in PIX / RRA (first: how to capture a BLAS that is built at load, outside a frame).

## 2026-11-29 – M1 task 2 round 2d issued: see the BLAS in PIX / RRA (Claude's plumbing)
- Research: the RRA manual (quickstart, RDP "Raytracing" capture, BLAS pages) and PIX's DXR post (1803.16) don't say
  whether a capture contains a BLAS built before the frame and not referenced by any TLAS. So no reliance on that:
  the build goes inside the frames.
- Plumbing (TEMP until task 3): `Ocean::m_helmetMesh` (kept from the LoadContent checkpoint), `m_rebuildHelmetBlas`
  + Path Tracing panel section "M1 · BLAS (temp)" with the checkbox "Rebuild helmet BLAS every frame" and the BLAS
  size; reset in `UnloadContent`. A checkbox instead of a one-shot button: the build frame would pass before a capture
  could start. Developer's TODO in `Ocean::OnRender` (rebuild on the frame's list). Debug builds.
- Board: Task 2 section "Round 2d" (PIX + RRA steps, checkpoint, pitfalls). PIX menu names are from the 2018 post +
  memory, to be confirmed by the developer.
- **Developer's TODO**: first try reset the flag after one build (`m_rebuildHelmetBlas = false` → one-shot again, the
  build frame passes before any capture); fixed to rebuild every frame while ticked.
- **RRA result (main PC, 9070 XT)**: RDP started first, Raytracing capture enabled, EV listed as connected, BLAS rebuilt
  every frame → RRA: "no acceleration structures captured". So **RRA only captures acceleration structures reached from
  a TLAS**; a lone BLAS is invisible to it. RRA check moved to task 5 (first TLAS). PIX is the 2d proof.

## 2026-11-29 – M1 task 2 done (visual check moved to task 5)
- **PIX attempt**: Attach failed ("no WinPixGpuCapturer.dll": Attach needs the app to load the capturer itself);
  Launch Win32 opened a white window that closed. Windows event log: `KERNELBASE.dll`, exception `0x0000087A` = the
  D3D12 debug layer's break-on-message (EV breaks on warnings; no debugger under PIX → process dies). Likely cause:
  PIX 2601.15 bundles Agility 1.618.5, EV ships 1.620.2 (2026-11-06). Not pursued (developer's call): **update PIX
  before using it**; if it still breaks, launch from VS with the capturer loaded to read the message.
- Decision: no PIX for now; the helmet BLAS is checked in **RRA at task 5** (15452 primitives, ≈ 1.8 MB, viewer).
  Task 2 ticked. The per-frame rebuild checkbox, `m_helmetMesh` and the load-time checkpoint stay TEMP until task 3.
- Think question (why dropping last frame's BLAS is safe) not answered by the developer; answer kept as a comment:
  `UAVBarrier(result)` also tracks `result` on that frame's list until the GPU finished it.

## 2026-11-29 – M1 task 3 issued: BLAS cache (round 3a skeleton, Claude)
- Rounds: 3a `GetOrBuild` (hit = key found AND weak_ptr alive; miss = build + store, a dead entry's BLAS goes to
  `Retire`), 3b `Retire` + `CollectGarbage` (free a dead mesh's BLAS `kFramesInFlight` = 3 frames later; same idea as
  `DescriptorAllocatorPage::Free` / `ReleaseStaleDescriptors` after `SwapChain::Present`'s fence wait), 3c wire it
  into the frame.
- Claude's plumbing: `BlasCache` in `acceleration_structure.h` (`Entry { weak_ptr<Mesh>, Blas }` keyed by
  `const Mesh*`, `Retired { Blas, retiredFrame }`, `Stats`), `GetStats` implemented, `Retire` / `CollectGarbage`
  empty (3b). Ocean: task-2 TEMP code removed (`m_helmetBlas`, per-frame rebuild checkbox); `m_blasCache`; load-time
  checkpoint calls `GetOrBuild` twice on one direct list and logs `entries | builds | hits | same BLAS | result`;
  Path Tracing panel section "BLAS cache" shows the stats. Debug builds (engine lib + app).
- Board: node "Task 3 · BLAS cache" on the M1 board (key choice, weak_ptr, address-reuse trap, 3-frames timeline,
  round 3a decision + checkpoint).

## 2026-11-29 – M1 task 3 round 3a done: `BlasCache::GetOrBuild`
- **Developer** wrote it: `find` + `!it->second.mesh.expired()` = hit; dead entry → `Retire` + rebuild; no entry →
  build + store. Both misses keep their own build code (works; a merged tail was suggested) + an unreachable
  `return {}`. Checkpoint confirmed by the developer (entries 1 | builds 1 | hits 1 | same BLAS: yes).
- **Where it went wrong (2 rounds)**: concept question "how to check a weak_ptr is alive" → first checked a NEW weak_ptr
  made from the caller's (always alive) mesh, compared with `nullptr` (doesn't compile); then the plain miss (key not
  in the map) fell through to `return {}`, so the cache would never fill.
- Round 3b issued (Claude's plumbing): `CollectGarbage()` at the start of every non-loading frame in `Ocean::OnRender`
  (round 3c "wire it into the frame" folded in here); `FindFirstMesh(scene)` helper replaces the inline node walk;
  TEMP checkpoint: panel button "Test: build + drop a cube BLAS" (frame F builds a `CreateCube` BLAS on the frame
  list, F+1 drops the scene) + a log line whenever entries / retired / freed change, with the frame number. Expect:
  retired at R = F+2, freed at R+3. Developer's TODO in `CollectGarbage` covers `Retire` too. Debug builds.

## 2026-11-29 – M1 task 3 done: BLAS cache (round 3b `Retire` + `CollectGarbage`)
- **Developer** wrote `Retire` (`m_retired.emplace_back(blas, frame)`) and `CollectGarbage` as two `std::erase_if`
  calls: entries (pairs) whose mesh expired → `Retire(e.second.blas)` + erase; retirees with
  `frame >= retiredFrame + kFramesInFlight` → erased, `m_freed += count`.
- **Checkpoint** (Debug, main PC, test button): `@ frame 1: entries 1` (helmet) → `2255: entries 2 | builds 2` (cube
  built) → `2257: entries 1 | retired 1` (R = F+2) → `2260: retired 0 | freed 1` (R+3). Exactly as predicted.
- **Where it went wrong (5 rounds)**: range-for by value (reset on a copy frees nothing, the item stayed → `m_freed`
  climbing every frame); `std::remove` inside a range-for (needs `==`, doesn't shrink, UB while iterating); `erase_if`
  on `m_entries` with a `Retired` lambda + `m_freed =` + `result->Reset()`; part (2) retired without erasing (would
  re-retire every frame); `erase_if` wrapped in a range-for + `const Entry&` for map items (they're pairs). Asked for
  a simpler explanation of the two erase-while-looping ways (iterator `it = erase(it)` vs `std::erase_if`).
- Cleanup (Claude): TODO + instruction comments removed; TEMP 3b test button / step logic / log and `m_helmetMesh`
  removed; load-time code reduced to one `GetOrBuild` for the helmet (TEMP until task 4's visitor). Panel section
  "BLAS cache" (stats) and the per-frame `CollectGarbage()` stay. Developer's unreachable `return {}` at the end of
  `GetOrBuild` left in (their call). Debug builds. Not committed.
- **Committed**: tasks 2 + 3 together on `path-tracing`, pushed 2026-11-29 (`2a8fd9a`). Before the push (developer's
  request) the unreachable `return {}` in `GetOrBuild` was removed.

## 2026-11-29 – M1 task 4 issued: instance descs (round 4a skeleton, Claude)
- Rounds: 4a `ToInstanceTransform` (XMMATRIX row-vector → DXR 3×4 column-vector = transpose), 4b
  `RaytracingSceneVisitor` (per mesh on a node: `BlasCache::GetOrBuild` → one `D3D12_RAYTRACING_INSTANCE_DESC` + one
  per-instance table entry). `Visitor::Visit(Mesh&)` only gets a reference, the cache needs the `shared_ptr` → 4b does
  the work in `Visit(SceneNode&)` over `node.GetMeshes()`.
- Verified in the installed SDK (10.0.26100): `XMStoreFloat3x4` writes `dest[i][j] = M.r[j][i]` (knowledge.md 6.4
  updated from [U] to [T]). Bikker's site unreachable again (part 5 headings unverified).
- Plumbing: `ToInstanceTransform` declared (+ `<DirectXMath.h>`), empty body with the TODO; TEMP checkpoint in
  `Ocean::LoadContent` compares it with `XMStoreFloat3x4` on scale 2 · rotY 90° · translate (1,2,3) and logs the rows +
  `matches`. Debug builds. Board: node "Task 4 · Instance descs" on the M1 board.

## 2026-11-29 – M1 task 4 round 4a done: `ToInstanceTransform`
- **Developer**: `XMStoreFloat4x4(&local, XMMatrixTranspose(world))`, then a straight 3×4 copy (the transpose moved
  into the math library instead of swapped indices). Checkpoint: `matches XMStoreFloat3x4: yes`.
- **Where it went wrong (1 round)**: first version transposed into a local and never wrote `transform` (out-param
  stayed zeros); warned not to also swap indices (double transpose = no transpose).
- Round 4b issued (Claude's plumbing): new `header/raytracing/raytracing_scene_visitor.h` + `.cpp` (vcxproj, filters,
  `EV.h`): `RaytracingInstanceInfo { const Mesh*, shared_ptr<Material> }`, `RaytracingSceneVisitor` (empty
  `Visit(Scene&)` / `Visit(Mesh&)`, developer's TODO in `Visit(SceneNode&)`). Ocean: `m_rtInstances` +
  `m_rtInstanceTable`, filled every frame after `CollectGarbage` by visiting `m_helmet` + `GetSpawnedScenes()` (same
  as the raster scene pass); the TEMP load-time helmet build, `FindFirstMesh` and the 4a checkpoint removed; panel
  "Instances" (count) + TEMP list of the first 8 instances (id, mask, pos from Transform[i][3], BLAS set). Debug builds.

## 2026-11-29 – M1 task 4 done: `RaytracingSceneVisitor` (round 4b)
- **Developer** wrote `Visit(SceneNode&)`: world transform once per node, per mesh `GetOrBuild` → desc (BLAS VA,
  `ToInstanceTransform`, mask 0xFF, contribution 0, flags NONE, `InstanceID = m_instanceTable.size()` before the push)
  + table entry `{ mesh.get(), mesh->GetMaterial() }`.
- **Where it went wrong / questions (2 rounds)**: first `InstanceID` from `m_instances.size()` (same value today, but
  the ID means "table index") and no table entry; transform computed per mesh. Concept question: "difference between
  `m_instances` and `m_instanceTable`" → desc = for the TLAS builder (where + which BLAS, fixed 64 B), table = for the
  shader (what it is); `InstanceID` = the cloakroom ticket between them.
- **Checkpoint** (Debug, main PC): panel `Instances this frame: 1`, pos follows the gizmo. Not tested yet: dropping /
  deleting an Assets model (instance count, cache retire/free) → check at task 5.
- Cleanup: TODO removed, TEMP instance list in the panel removed (count stays). Debug builds. Not committed.

## 2026-11-29 – M1 task 5 issued: TLAS every frame (round 5a skeleton, Claude)
- Rounds: 5a `BuildTlas` part 1 (upload instance descs → TOP_LEVEL inputs with `InstanceDescs` = GPU address →
  prebuild → result + scratch), 5b part 2 (build + UAV barrier + track scratch), 5c RRA capture (the check postponed
  from task 2d; also the untested Assets drop/delete from task 4).
- Plumbing: `CommandList::UploadData(data, size, alignment)` (public wrapper over the list's upload heap, one 2 MB
  page max; task 7 lifts that); `Tlas { result, numInstances }` + `BuildTlas(CommandList&, instances)` with an
  empty-list early return and the TODO; `Ocean::m_tlas = BuildTlas(...)` every frame after the visitor; panel
  section "TLAS" (instances | result B | VA % 256). Debug builds. Board: node "Task 5 · TLAS" on the M1 board.

## 2026-11-29 – M1 round 5a done: `BuildTlas` part 1 (upload + prebuild + allocate)
- **Developer** wrote it: TOP_LEVEL inputs (`PREFER_FAST_TRACE`, `ARRAY`, `NumDescs` = count, `InstanceDescs` =
  `UploadData(instances.data(), count * sizeof(desc), D3D12_RAYTRACING_INSTANCE_DESCS_BYTE_ALIGNMENT)`) → prebuild →
  scratch (`CreateBuffer` + UAV, "TLAS Scratch Buffer") → `tlas.result` (AS factory, "TLAS Result Buffer") →
  `numInstances`.
- **Where it went wrong / questions (3 rounds)**: passed the vector itself to `UploadData` (needs pointer + byte
  count); the result buffer created without `tlas.result =` (shared_ptr dies at the `;`) and `numInstances` unset.
  "Alignment value unknown" = **Claude's mistake**: the constant was given as `..._INSTANCE_DESC_BYTE_ALIGNMENT`; the
  real name has a plural S (`d3d12.h:1371`, 16). Fixed in the TODO, the Task 5 board and `knowledge.md` §6.4 (now [T]);
  the research note `followup_dx12_dxr_practical.md` has the wrong name too.
- Cleanup: TODO removed, two short step comments. Debug builds (lib + Ocean).
- **Checkpoint** (Debug, main PC): panel TLAS `1 instances`, small result, `VA % 256 = 0`; the result size grows as
  Assets objects are placed (more instances → bigger tree), debug layer silent.
- **Round 5b issued**: TODO after `numInstances` (scratch → UAV + flush, build desc, build, `UAVBarrier(tlas.result)`,
  `TrackResource(scratch)`); board section "Round 5b" on the Task 5 board (no VB/IB transitions: input = upload heap).

## 2026-11-29 – M1 round 5b done: TLAS build recorded every frame
- **Developer** wrote step (3) first try: scratch → UAV + flush, build desc (dest = `tlas.result`, scratch, source 0),
  `BuildRaytracingAccelerationStructure`, `UAVBarrier(tlas.result, true)`, `TrackResource(scratch)`. No struggles.
- **Checkpoint** (Debug, main PC): panel TLAS line unchanged; placing + deleting Assets objects for several seconds →
  no debug-layer break, no device removed.
- Cleanup: TODO → one comment (only scratch changes state). Note for task 9: two old C4267 warnings in
  `DescribeTriangles` (`IndexCount` / `VertexCount` size_t → UINT). Round 5c (RRA capture) issued.

## 2026-11-29 – M1 round 5c: RRA still captures nothing (Claude investigated)
- Developer: RDP said "no acceleration structures captured" again. RDP log (`%APPDATA%\RadeonDeveloperPanel\log.txt`):
  the trace IS requested + "collected and dumped" for Ocean, but `OneDrive\Documenten\rra_scenes\OceanRenderer` stays
  empty (= zero AS chunks). RDP 3.4.0 (tool suite 2025-10-29; no headless panel CLI, that's 3.5+).
- Claude reproduced it with a script (launch Ocean, focus, Ctrl+F8 twice): **Debug and Release both empty, also with
  every BLAS rebuilt every frame** (TEMP `BlasCache::RetireAll` + panel checkbox) → not the BLAS cache, not the debug
  layer. (RRA README: "acceleration structures rebuilt each frame" is necessary, not sufficient.)
- Likely cause (GPURT source, `dev` branch, archived): `Device::NotifyTlasBuild` records a TLAS at build time only when
  the driver supplies NO accel-struct tracker; with a tracker, the TLAS list comes from the tracker, which (inferred)
  is filled by ray traversal (DispatchRays / RayQuery). EV has no ray traversal yet → zero TLASes → empty dump. [I]:
  the Windows driver's tracker use is closed source; confirm at M2's first RayQuery dispatch.
- Task 5 verified without RRA: panel (instances, sizes, VA % 256), debug layer silent while placing/deleting. The RRA
  check (placement/transpose, 15452 tris, shared BLAS) moves to M2's first RayQuery dispatch.
- **Developer agreed** (both): task 5 closed, RRA check → M2 (written into knowledge.md M2 "Verify"). TEMP test code
  removed (`BlasCache::RetireAll`, `m_tempRraRebuildBlases` + its `if` + the panel checkbox). Debug + Release build.
  **M1 task 5 DONE.** Board: task 5 ticked, task 2's text points at M2.

## 2026-11-29 – M1 task 6 issued: AS builds in the render graph (round 6a skeleton, Claude)
- Rounds: 6a graph learns AS accesses (developer: the barrier branch in `RenderGraph::ExecutePass`), 6b the TLAS
  build becomes a graph pass "Build TLAS" with a transient scratch buffer (`BuildTlas` split into prepare + record),
  6c new BLASes built in a graph pass that the TLAS pass reads (`AccelerationStructureRead` → the graph's barrier).
- Plumbing: `RGAccess::AccelerationStructureWrite/Read` (state = RAYTRACING_ACCELERATION_STRUCTURE, names "AS build" /
  "AS read", write = Write, buffer-only), `IsAccelerationStructureAccess`; `AddAccess` throws for an AS access on a
  transient buffer; `CapturePass` skips AS buffers; `written[]` per pass in `ExecutePass`; TEMP checkpoint in
  `Ocean::RecordRenderGraph`: passes "TEMP AS write" / "TEMP AS read 1" / "TEMP AS read 2" on the imported TLAS.
- Note: Claude's own background MSBuild (header change = near-full lib rebuild) was stopped halfway and left 18
  `cl.exe` holding `EV-Engine.pdb` → the developer's VS build failed (C1041-style "use /FS"). Killed only those
  processes; developer did Rebuild of EV-Engine. Claude no longer builds EV while the developer is developing.

## 2026-11-29 – M1 round 6a done: the graph knows acceleration structures
- **Developer** wrote the AS branch in `RenderGraph::ExecutePass` first try: `states[i] == RAYTRACING_ACCELERATION_STRUCTURE`
  → `UAVBarrier` if `lastUseWasUAV[i]` (= the previous pass built it), `lastUseWasUAV[i] = written[i]`, `continue`
  (never `TransitionBarrier`). No struggles. TODO → two-line comment.
- **Checkpoint** (Debug, main PC): runs, debug layer silent, panel shows the 3 TEMP passes as "AS build" / "AS read",
  breakpoint on the barrier hits only for "TEMP AS read 1".
- Open think question (not answered): trace → in-place rebuild of the same buffer is a write-after-read and needs a
  UAV barrier too; EV doesn't hit it (a new TLAS buffer every frame), refit/update later will.

## 2026-11-29 – M1 round 6b issued: "Build TLAS" as a graph pass (Claude's plumbing)
- `BuildTlas` split: `PrepareTlas(list, instances, TlasBuild&)` (upload + prebuild + result; returns the scratch
  size in `TlasBuild`) and `RecordTlasBuild(list, tlas, build, scratch)` (only the build call + `TrackResource(result)`;
  the graph now transitions the scratch and places the UAV barrier for readers). `TlasBuild { inputs, scratchSize }`
  can be kept until the pass runs because TOP_LEVEL inputs hold only GPU addresses. `Ocean::m_tlasBuild`; OnRender
  calls `PrepareTlas`. TEMP 6a passes removed. TODO(human) at the top of `Ocean::RecordRenderGraph`.

## 2026-11-29 – M1 round 6b code done: "Build TLAS" pass
- **Developer** wrote it: `if (m_tlas.result)` → `Import("TLAS")`, `Create("TLAS Scratch", Raw(scratchSize))`,
  `AddPass("Build TLAS").Write(tlas, AccelerationStructureWrite).Write(scratch)`, lambda `[this, scratch]` →
  `RecordTlasBuild(context.GetCommandList(), m_tlas, m_tlasBuild, context.GetBuffer(scratch))`.
- **Where it went wrong (2 rounds)**: asked for an example snippet (Claude gave an analogous "histogram" pass + a
  mapping table); first lambda captured `commandList`, `tlas`, `scratch` and passed the RGBuffer handles + the
  shared_ptr list straight to `RecordTlasBuild` (`m_tlasBuild` missing). Concept: an RGBuffer is a ticket for the
  declaration; the real buffer exists only when the pass runs → `context.GetBuffer`, `context.GetCommandList`, members
  via `this`. Struggle card on the M1 board (3576,3070). TODO → two-line comment.
- **Checkpoint** (Debug, main PC): Render Graph panel: "Build TLAS" with "TLAS" = AS build and "TLAS Scratch" =
  Unordered access; no debug-layer break reported.

## 2026-11-29 – M1 round 6c issued: BLAS builds as a graph pass (Claude's plumbing)
- `BuildBlas` split like the TLAS: `PrepareBlas(mesh)` → `BlasBuild { mesh, blas, geometry, scratchSize }` (prebuild +
  result) and `RecordBlasBuild(list, build, scratch)` (build call + `TrackResource(result)`). Shared helper
  `BlasInputs(geometry)` builds the inputs for both prebuild and build (pitfall "prebuild inputs ≠ build inputs");
  `pGeometryDescs` points at `build.geometry`, so the build must not move until recorded.
- `BlasCache::GetOrBuild(list, mesh)` → `GetOrPrepare(mesh)` (queues into `m_pending`), `TakePendingBuilds()`
  (`std::exchange`). `RaytracingSceneVisitor` no longer takes a command list. `Ocean::m_blasBuilds` taken after the
  visitors. Pass shell "Build BLASes" (loop + Execute calling `RecordBlasBuild` per i with `scratches[i]`) at the top
  of `Ocean::RecordRenderGraph`; TODO(human) = the per-BLAS declarations. Round 2 of 6c: "Build TLAS" reads them.

## 2026-11-29 – M1 round 6c-1 done: per-BLAS declarations in "Build BLASes"
- **Developer** wrote the loop body: import result (`AccelerationStructureWrite`), transient `name + " Scratch"`,
  import VB (slot 0) + IB (`NonPixelShaderRead`), one chained `blasPass.Write().Write().Read().Read()`, push handles.
- **Where it went wrong / questions**: "not sure how to do it" → Claude gave 4 pieces mapped onto the developer's own
  6b lines + the "Ocean Surface" loop; then "where do I call Import, I don't have rg" = was writing inside the
  `Execute` lambda (only sees its captures) instead of the loop body. Left `blasPass` in the capture list (unused,
  Claude removed it). Nit: line rebuilds `"BLAS " + i` / `m_blasBuilds[i]` instead of `name` / `build`. Blue struggle
  card on the M1 board (2364,3500; section now h=2840). TODO cleaned; 6b comment "first pass" corrected.
- **Round 6c-2 issued**: TODO in the TLAS block: named builder + `Read(blas, AccelerationStructureRead)` per
  `builtBlases` handle. Checkpoint for 6c-1 + 6c-2 together.

## 2026-11-29 – M1 round 6c-2 done: "Build TLAS" reads the new BLASes
- **Developer** wrote it first try: `auto tlasPass = rg.AddPass("Build TLAS")`, loop over `builtBlases` →
  `Read(handle, AccelerationStructureRead)`, then the two Writes + the same lambda. TODO → two-line comment.
- **Checkpoint** (Debug, main PC): the breakpoint on the 6a `UAVBarrier` hits for "Build TLAS" on the first frame and
  again when a model is dropped from Assets; quiet otherwise; debug layer silent.
- **M1 task 6 DONE.** All AS builds are graph passes: "Build BLASes" (only frames with new meshes) → UAV barrier per
  new BLAS → "Build TLAS" (every frame), scratches transient from the graph's pool. M2's RayQuery pass only has to
  declare `Read(tlas, AccelerationStructureRead)`.
- Before the commit: comments of tasks 4–6 cut to one-liners (explanations live on the Task 4–6 boards).
  **Committed + pushed `eb9975d`** (tasks 4–6, on `path-tracing`).

## 2026-11-29 – M1 task 7 issued: uploads bigger than one 2 MB page (Claude's plumbing)
- Developer wants to finish M1 today → more guidance per step.
- Choice: `UploadBuffer::Allocate` gives a too-big allocation its own one-off page (kept in `m_largePages`, freed in
  `Reset` = when the list has run) instead of `std::bad_alloc`. Simpler than a graph copy pass, works for every
  `UploadData` user; such big uploads are rare, so pooling them isn't worth it.
- Plumbing: `m_largePages` + clear in `Reset`; TEMP panel checkbox "40k instances (task 7)" →
  `m_rtInstances.resize(40000, front)` = 2.56 MB of descs. TODO(human) in `UploadBuffer::Allocate`.

## 2026-11-29 – M1 task 7 code done + task 8 issued
- **Developer** wrote task 7 first try: `make_shared<Page>(Math::AlignUp(sizeInBytes, alignment))`, push into
  `m_largePages`, `return page->Allocate(...)`. TODO → one comment. Checkpoint (40k box) together with task 8's build.
- Task 8 plumbing (Claude): `BlasCache::Stats::bytes` (sum of live result buffers) + panel line "BLAS memory X MB".
  GPU ms of "Build BLASes" / "Build TLAS" already come from the graph since task 6. TODO(human): pass type "AS build"
  in `GetPassType` (editor_render_graph.cpp), before the UAV check.
- **Developer** wrote task 8 in 2 tries: first `asBuild` computed but unused (label stayed "Compute"); then
  `return asBuild ? "AS build" : (uav ? "Compute" : "Other");`. Yellow struggle card on the M1 board (2768,3500).
  TODO → one comment.

## 2026-11-29 – M1 tasks 7–9 done on the main PC → M1 DONE (laptop rows later)
- **Checkpoint** (Debug, main PC): 40k box → TLAS line 40000 instances, no crash, debug layer silent (task 7);
  Render Graph panel labels "Build TLAS" **AS build** (task 8).
- **Task 9 numbers** (performance.md, M1 row): Build TLAS 0.023 ms normal scene, 0.35 ms with 40 000 instances;
  BLAS memory 1.72 MB for the helmet (15452 tris ≈ 117 B per triangle). Laptop row: another time (like RC-0).
- TEMP 40k checkbox + `m_tempStressInstances` + the resize removed.
- **M1 DONE on the main PC.** Open: laptop rows (task 9), the RRA visual check (moved to M2's first RayQuery).
  Next: M1b (optional, decided 2026-11-26: before M2) or M2.
- **Decision (developer):** M1b postponed ("I'll do it later"), they want rendered output soon → **M2 next**
  (plan.md M1b row updated). Tasks 7–8 + docs committed + pushed (hash: see git log, commit "M1 tasks 7-9").

## 2026-11-29 – M2 started: step 1 issued (runtime-DXC engine shaders + "PT Debug" pass)
- Roadmap "YOU ARE HERE" moved to M2; M2 task 1 "doing"; board node "Step 1 · Runtime engine shaders" on the M2
  board (rounds 1a/1b/1c).
- **Claude's plumbing**: `Shader(name, target)` source-only constructor + `HasBytecode()`, `GetBytecode()` returns
  `{nullptr, 0}` without bytecode; `ShaderLibrary` searches `<solution>/EV-Engine/shaders/raytracing` by default and
  `FindSource` looks up `<name>.hlsl` by name (not by the .cso path); `LoadSource` declared; Shaders panel shows
  "Compiled: at runtime (no .cso)". New `EV-Engine/shaders/raytracing/pt_debug.hlsl` (cs_6_6, 8×8, writes magenta),
  listed as `<None>` in EV-Engine.vcxproj. `OceanCompute(std::shared_ptr<Shader>, …)` constructor; `Ocean::m_ptDebugPSO`
  (u0 table + 2 constants); graph pass "PT Debug" writes a transient RGBA16F viewport-sized texture, `SideEffects()`
  so it isn't culled. Also fixed `m_chessboard` that sat inside a comment in ocean_scene.h since M1.
- **Round 1a issued**: TODO(human) = `ShaderLibrary::LoadSource` body, incl. the decision what happens when the first
  compile fails (no .cso to fall back on).

## 2026-11-29 – M2 round 1a code done: `ShaderLibrary::LoadSource`
- **Developer** wrote it in 3 rounds: (1) make_shared + FindSource + throw on missing source + Compile + push_back,
  but no reuse loop and no check of the first compile; (2) added the reuse loop (name + target, same shape as
  `Load`); (3) `if (!shader->HasBytecode()) throw std::runtime_error(name + GetError())`. Decision: **throw** at load
  (no .cso to fall back on; otherwise `{nullptr, 0}` reaches PSO creation as an unreadable E_INVALIDARG).
- Questions answered: `unordered_map` for `m_shaders`? No: ~25 entries, lookups only at startup, mostly iterated
  (Update, ReloadAll, panel in load order), mixed keys; BlasCache's map is the contrast (per-frame lookups).
  `Compile()` returning 0/1? No: the outcome lives on the Shader (`HasBytecode`, `GetError`) because the panel reads
  it later; a yes/no return would be `bool` + `[[nodiscard]]`.
- Claude: TODO + commented-out copies of `Load` removed, two one-line comments. 3 cards in the new "Where I
  struggled · M2" section on the M2 board (2000,1100, h=520). Waiting for the checkpoint (magenta in the Texture
  Viewer, Shaders panel "Compiled: at runtime").

## 2026-11-29 – M2 round 1a checkpoint OK → round 1b issued
- **Checkpoint** (Debug, main PC): Render Graph → "PT Debug" → Texture Viewer solid magenta; Shaders panel lists
  `pt_debug` "Compiled: at runtime". Round 1a DONE (board ticked).
- **Round 1b issued**: TODO(human) in `pt_debug.hlsl` main: uv = pixel centre / OutputSize, write `float4(uv, 0, 1)`;
  done by hot reload (no rebuild). Knowledge: knowledge.md §3.1 "Camera rays" bullet (the same mapping, then NDC).
  Checkpoint: corners black / red / green / yellow, centre ≈ (0.5, 0.5).

## 2026-11-29 – M2 round 1b code done: uv gradient
- **Developer** wrote it first try: `float2 uv = (pixel + 0.5) / float2(OutputSize); Output[pixel] = float4(uv, 0, 1);`
  (`pixel + 0.5` promotes uint2 → float2 through the float literal; the divisor cast avoids integer division).
  TODO + "magenta" comment replaced by a one-line comment. Waiting for the corner-colour checkpoint; 1c (hot reload
  test, no code) handed out together with it.

## 2026-11-29 – M2 step 1 DONE (runtime-DXC engine shader + hot reload)
- **Checkpoint 1b** (Debug, main PC): Texture Viewer corners black / red / green / yellow.
- **1c hot reload test**: live colour change reloads within a second; a typo while running → Shaders panel "Error"
  with the compiler message, EV keeps running on the old bytecode; fix → back. (Contrast with 1a: a failed FIRST
  compile throws at startup.)
- M2 task 1 ticked on the board, step-1 highlights cleared. Uncommitted: all of step 1 + docs.
- Next: step 2 = debug pass for meshes (camera ray per pixel + RayQuery on the TLAS: depth / normal / instance),
  plus the RRA capture owed from M1 task 5.

## 2026-11-29 – M2 step 1 committed (50596e4) → step 2 issued: camera rays + RayQuery debug views
- Rounds: 2a `MakeCameraRay` (developer), 2b RayQuery trace + committed hit → views Hit/miss, Depth, Instance,
  Barycentrics, 2c traced vs raster depth + the RRA capture owed from M1 task 5. Normals need vertex fetch
  (bindless VB/IB) → later round of task 2.
- **Claude's plumbing**: `CommandList::SetAccelerationStructure(root, tlas)` (inline SRV + TrackResource, no
  transition: AS buffers aren't in the state tracker); `PtDebugRoot` {OutputUAV, Constants, Tlas} + `PtDebugConstants`
  (inverse view, inverse projection untransposed, size, viewMode; 144 B, static_assert); "PT Debug" pass moved before
  Tonemap, only when the TLAS exists, `Read(tlas, AccelerationStructureRead)`; Tonemap reads "PT Debug" instead of
  "HDR Color" when "Show in Scene panel" is on (the raster passes are then culled); Path Tracing panel section
  "PT Debug" (View combo + checkbox); `pt_debug.hlsl` with the cbuffer, `Scene` TLAS at t0, view constants, UV and
  Ray direction views, others magenta.
- **Round 2a issued**: TODO(human) = `MakeCameraRay(uv)` body (uv → NDC with y flip → InverseProjection, /w →
  normalize → InverseView with w=1 origin / w=0 direction). Knowledge: knowledge.md §3.1 "Camera rays"; board
  "Step 2 · Camera rays + RayQuery" on the M2 board. Checkpoint = Ray direction view (top greener, looking down →
  centre G ≈ 0, pattern turns with the camera).

## 2026-11-29 – M2 round 2a code done: MakeCameraRay
- **Developer** got it in 4 rounds: (1) `normalize(p)` on the float4 (w = 1 in the length, then truncated) and the
  direction never transformed by InverseView; (2) moved the w = 0 into the InverseProjection input (→ view z = 0,
  rays flat in the camera plane), direction still view space; (3) direction correct, but origin's w flipped to 0
  (every ray from the world origin); (4) correct: point (NDC, 1, 1) → /w → normalize(.xyz) → InverseView with w = 0
  for the direction, w = 1 for the origin.
- TODO replaced by three short comments. Yellow struggle card "Step 2a · the w of a vector" on the M2 board
  (2024,1620; section h=880). Waiting for the Ray direction checkpoint, then 2b.

## 2026-11-29 – M2 round 2a checkpoint OK → round 2b issued (first RayQuery)
- **Checkpoint 2a** (main PC): Ray direction view correct (top greener, down → G ≈ 0, horizon → 0.5, turns with the
  camera, walking doesn't change it). Round 2a DONE.
- **Claude's plumbing 2b**: `struct HitInfo { hit, t, instanceID, primitiveIndex, barycentrics }`, empty
  `TraceScene(ray)`; `main` colours the 4 hit views (Hit/miss green vs dark, Depth 1 − t/20, Instance = integer hash
  colour, Barycentrics = (b0, b1, b2)). BLAS geometry is OPAQUE and InstanceID = table index (M1), so a single
  `Proceed()` call finds the closest hit.
- **Round 2b issued**: TODO(human) = `TraceScene` body (RayQuery<template flags>, TraceRayInline with mask 0xFF,
  Proceed loop, CommittedStatus → Committed accessors). Knowledge: knowledge.md §6.3.

## 2026-11-30 – M2 round 2b done: first RayQuery (TraceScene)
- **Developer** wrote `TraceScene` first try once the task was spelled out per block: `RayQuery<RAY_FLAG_FORCE_OPAQUE |
  RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES>`, `TraceRayInline(Scene, RAY_FLAG_NONE, 0xFF, ray)`, empty `while
  (rq.Proceed())`, `COMMITTED_TRIANGLE_HIT` → t / InstanceID / PrimitiveIndex / TriangleBarycentrics.
- **Checkpoint** (main PC): Hit/miss, Instance, Barycentrics and Depth views work in the Scene panel. First rendered
  ray traced image in EV.
- **Detour**: "RayQuery not defined" = Visual Studio's own HLSL parser (no SM 6.5+ types), not DXC. Verified by
  compiling with EV's DXC (Windows SDK 10.0.26100, DXC 1.9.2602, `-T cs_6_6 -E main`): only "Flags must match usage"
  while the query was unused. ReSharper is NOT installed in the current VS (2026 Community Insiders, instance
  0819f8ce; the old 83fdf521 instance + its ReSharper are gone). Options given: Rider (installed) for shaders, or
  reinstall ReSharper. Experiment kept for now: pt_debug.hlsl is an `FxCompile` item (ExcludedFromBuild, Compute,
  SM 6.6) instead of `<None>` — didn't help VS; revert if Rider/ReSharper don't need it.
- Blue struggle card on the M2 board (2868,1620). TODO cleaned. Next: 2c (traced vs raster depth + RRA capture).

## 2026-11-30 – M2 step 2a+2b committed (12b464c) → round 2c issued: traced vs raster depth
- Commit left out the vcxproj FxCompile experiment (still uncommitted). Highlights of the step 2 files cleared.
- **Claude's plumbing 2c**: `PtDebugRoot::RasterDepth` (descriptor table, SRV t1); "PT Debug" now
  `Read(depth, NonPixelShaderRead)` and binds the graph's "Depth Render Target" (Texture creates depth buffers as
  R32_TYPELESS with an R32_FLOAT SRV, so no format work needed). Side effect: the raster passes stay alive even when
  the Scene panel shows PT Debug. New view "Depth difference" (index 6): green |traced − raster| < 1 mm, red/blue =
  trace further/closer, grey = raster only (ocean, not in the TLAS yet), yellow = trace only (bug), dark = sky.
  pt_debug.hlsl compiles with the stubs (DXC 1.9.2602, cs_6_6). OceanRenderer needs a rebuild (root signature).
- **Round 2c issued**: TODO(human) = `RasterViewDepth(uv, d)` (unproject with InverseProjection, w = 1, /w, .z) and
  `TracedViewDepth(ray, t)` (forward = InverseView × (0,0,1,0), t · dot). Practice of the 2a weak spot (w of a vector)
  with less guidance. Then the RRA capture owed from M1 task 5.

## 2026-11-30 – M2 round 2c: depth check passed + the RRA capture (owed since M1 task 5)
- **Developer** wrote `RasterViewDepth` (NDC → InverseProjection × (ndc, d, 1) → /w → .z) and `TracedViewDepth`
  (forward = InverseView × (0,0,1,0), t · dot) with both w's right first time (the 2a weak spot, less guidance). Missed
  the NDC y flip in `RasterViewDepth` (invisible: perspective view z only depends on clip z/w) → added for
  consistency with `MakeCameraRay`. TODO → two one-line comments.
- **Checkpoint** (main PC): Depth difference = helmet green (< 1 mm), also at the image edges; ocean grey; no yellow.
  Traced depth − raster depth ≈ 0 ✓ (M2's main verify item).
- **RRA**: with the RayQuery pass running (View = Hit/miss), Ctrl+F8 now writes a capture (18 MB) → the M1 hypothesis
  holds: the driver dumps only TLASes that rays traverse. RRA 1.10 (suite 2025-10-29) sat idle "loading" it (0.02 s CPU
  per 3 s, no hidden dialog; RDP log spammed "initial driver state is unexpected: 2") → version mismatch with driver
  32.0.32029.2010 (Nov 2026). Suite 2026-10-02-1872 (already downloaded) opens it. knowledge.md §6.7 RRA row updated.
- **RRA checks (suite 2026-10-02, main PC)**: 1 TLAS, 2 instances; helmet upright at its scene position (instance
  transform / transpose ✓); helmet BLAS 15452 triangles ✓; the two instances reference the **same BLAS address**
  (BLAS cache sharing ✓). Open question: RRA lists **2 BLASes** while both instances share one → asked the developer
  what the second one is (retired BLAS still tracked by the driver? something dropped + removed?).
- **Round 2c DONE**; step 2's checks complete. Still open in M2 task 2: normals (vertex fetch). Uncommitted since 12b464c.

## 2026-11-30 – M2 step 2c committed (0c19ebe) → round 2d issued: normals (vertex fetch)
- Binding choice = the plan's "fixed-size staged table until M8a" (knowledge.md §2.2 gap table): EV's
  DynamicDescriptorHeap copies a whole table, so unused slots must hold a valid view → a null raw-buffer SRV.
- **Claude's plumbing**: `CommandList::SetComputeDynamicStructuredBuffer` (compute twin of the graphics one);
  `PtDebugRoot` + InstanceVertices (table of 128 raw SRVs, t0 space1), InstanceIndices (t0 space2), InstanceData (root
  SRV t2, `PtInstanceData { indexSize, vertexStride }`); `g_maxRtInstances = 128` (= HLSL `MaxRtInstances`);
  `RawBufferSrvDesc`; `Ocean::m_ptNullBufferSrv`; per frame in "PT Debug": raw SRVs per instance's VB/IB (made per
  frame, never outlive a deleted mesh), null views for the rest. HLSL: the tables + `InstanceInfo`,
  `HitInfo.objectToWorld` (+ `CommittedObjectToWorld3x4()` in TraceScene), `LoadTriangleIndices` (32-bit Load3;
  16-bit via aligned Load2 + halves; known gap: odd triangle count → last triangle's 3rd index outside the raw view),
  view 7 "Normal". Compiles with DXC (stub + a scratch full version using the tables).
- **Round 2d issued**: TODO(human) = `HitWorldNormal(info)` (indices → 3 normals at index·stride + 12 via asfloat →
  barycentric blend b0/b1/b2 → objectToWorld with w = 0 → normalize). Board section "2d" on the Step 2 board.

## 2026-11-30 – M2 round 2d code done: HitWorldNormal
- **Developer** wrote it first try: guard, `LoadTriangleIndices`, 3 × `asfloat(Load3(index · stride + 12))` with
  `NonUniformResourceIndex`, b0/b1/b2 blend, `mul((float3x3)objectToWorld, n)` (the cast = dropping the translation
  column, equivalent to w = 0), normalize. Nit (left as is): stride / table lookups repeated 3×.
- TODO → a 3-line comment (incl. the uniform-scale assumption). Waiting for the Normal-view checkpoint.
- Build fix (Claude's plumbing bug): C2662 at the "PT Debug" binding loop, `GetIndexBuffer()` on a `const Mesh*` →
  `Mesh::GetIndexBuffer()` made `const` (only returns the member, like `GetVertexBuffer`; no overrides).
- **Checkpoint 2d** (main PC): Normal view = smooth helmet, top green, colours fixed while turning, dropped model
  correct too. **M2 task 2 DONE** (mesh debug pass: hit/miss, depth, instance, barycentrics, depth difference,
  normal). "My weak spots" theme 4 (index & coordinate math) → done (2c + 2d first try). Highlights cleared.

## 2026-11-30 – Plan change: ocean later, test scenes first
- Committed + pushed `1f1acea` (M2 step 2d). M2 tasks 1–2 done.
- **Decision (developer):** the ocean isn't important for now → **M2 ocean tasks 3–8 postponed until right before M5**
  (spectral water, which needs the ocean BLAS; M2w too). The ocean stays raster-only, invisible to the path tracer.
- **Next: M3 with test scenes pulled forward from M8c**: Cornell box + Crytek Sponza first. Developer asked for research
  into demo scenes / glTF models for testing (Claude running it; the developer also found a few). Known loader gaps
  that matter (research/followup_gi_comparison_method.md §7): no lights from files, no emissive strength, no alpha
  cutout, no .glb embedded textures, no EXR. plan.md M2 + M3 rows updated.
- **Added milestone S0 "Test scenes + loader fixes"** (developer: "fix the gaps, add it to the plan"): plan.md row
  between M3 and M3-ref (M8c's "test scenes + loader fixes" → only the rest of the scenes stays there). The 5 gaps as
  tasks, each fixed just before the scene that needs it: (1) emissive surfaces + emissive strength (Cornell box),
  (2) alpha cutout incl. RayQuery candidate loop (Sponza), (3) lights from files + .evscene lights, (4) .glb embedded
  textures, (5) EXR read/write; plus loading a test scene without ocean/skybox. Roadmap node "S0 · Test scenes +
  loader fixes" (linked to M3, "alongside M3") with tasks + verify list.
- **Test-scene research** (Claude, background agent) → `research/test_scenes.md`: first scenes McGuire
  CornellBox-Original.obj → Bitterli cornell-box (reference image) → Mitsuba cbox → white furnace →
  MetalRoughSpheresNoTextures + veach-mis → Khronos glTF Sponza; Khronos sample models as loader-gap regression tests
  (EmissiveStrengthTest, AlphaBlendModeTest, …); bigger scenes for later. Developer's extras: TinyBVH's San Miguel =
  self-made `.bin` triangle soup (use McGuire's San Miguel OBJ instead); Activision Caldera = OpenUSD, geometry only,
  non-commercial, needs USD → glTF conversion + cropping (scale / BVH test only). Downloads tried by the agent are in
  the session scratchpad (temporary).
- Developer's extra: **NVIDIA Zorah** → research section 5c: UE5 project only (~102 GB 7z), no exported meshes, needs
  an Unreal (NvRTX) export of a cropped region; skipped for now (dense-geometry tests → Zero-Day / Bistro / Caldera).
- **Added optional milestone SKY** (developer: yes): physical atmosphere **Hillaire 2020** (developer's original
  choice; compared with Hosek–Wilkie: Hosek = small, spectral data, = Mitsuba `sunsky`; Hillaire = physical medium,
  any altitude/twilight, aerial perspective for the raster ocean, same LUTs for raster + PT, teaches M5's medium
  physics). Reference trick: bake EV's sky to an EXR env map and give the same map to Mitsuba. Spectral version in
  M4 (Rayleigh ∝ λ⁻⁴, ozone table, solar spectrum; LUTs at N wavelengths). Aerial perspective in the PT: none at
  first → camera-segment single scatter (real-time mode) → full path-traced atmosphere after M5. plan.md row SKY +
  D17 note; roadmap node "SKY · Physical atmosphere" (linked from M3) with decision, "what spectral means" (Rayleigh
  graph) and the three aerial-perspective options. Starting point: branch `atmosphere-scatter` (stub only).
- vcxproj experiment (pt_debug.hlsl as excluded `FxCompile` with SM 6.6) **reverted** on the developer's request:
  back to `<None>` (it didn't give VS any RayQuery IntelliSense). All EV highlights cleared.

## 2026-11-30 – M3 step 1 issued: miss = sky lookup (in the PT Debug pass for now)
- Docs committed + pushed `cf95887`. M3 starts (S0 alongside). Step 1 lives in `pt_debug.hlsl` as view 8 "Sky (M3
  step 1)"; the path tracer gets its own shader at step 2 (accumulation), with the shared ray code moved to an include.
- **Claude's plumbing**: `OceanCompute` ctor takes static samplers; `PtDebugRoot::Environment` (SRV table t3) bound to
  `m_skyboxCubemapSRV` (the skybox's TextureCube view, all mips) + static sampler s0 linear clamp (like
  `skybox_PS.hlsl`); "PT Debug" pass `Read(skyboxCubemap, NonPixelShaderRead)`; HLSL `Environment`,
  `LinearClampSampler`, `SkyRadiance(direction)` stub (magenta), view 8: miss → SkyRadiance, hit → normal colours.
  Compiles (stub + scratch version with SampleLevel).
- **TODO(human)** = `SkyRadiance`: SampleLevel(…, direction, mip) + why not Sample() in a path tracer.
- **Developer** wrote `SkyRadiance` first try: `Environment.SampleLevel(LinearClampSampler, direction, 0).xyz`.
  TODO → a 2-line comment (why mip 0 / SampleLevel). Side questions answered: reversed-Z (raster precision, medium
  change, no ray speed-up) and skipping sky rays via raster depth (= M8b's G-buffer primaries; misses are already
  cheap, near misses are the expensive rays; raster depth as TMax trick). Uncommitted; checkpoint pending.
- **Checkpoint** (main PC): Sky view = identical to the raster skybox (orientation, not mirrored). **M3 step 1 DONE**
  (M3 board task 1 ticked; the board's goal text now says "no ocean, test scenes"). Uncommitted.
- **Developer**: step 1 checkpoint OK (see above).

## 2026-11-30 – M3 step 2 issued: own path tracer shader + accumulation (round 2a)
- **Claude's plumbing**: shared code moved to `shaders/raytracing/pt_common.hlsli` (bindings, Constants, MakeCameraRay,
  HitInfo/TraceScene, LoadTriangleIndices, HitWorldNormal, SkyRadiance — the developer's code unchanged — plus a PCG
  hash RNG: `PcgHash`, `RandomSeed(pixel, frame)`, `RandomFloat`); `pt_debug.hlsl` keeps only its views;
  new `path_tracer.hlsl` (1 sample per pixel per frame, sub-pixel jitter, placeholder radiance = sky / normal);
  `PtDebugConstants` 160 B (+ frameIndex, sampleCount); `Ocean::BindPathTracingResources` shared by both passes;
  `m_pathTracerPSO` (same root signature); `m_ptAccumulation` RGBA32F persistent, resized with the Scene panel
  (resize → reset); pass "Path Tracer" (while "Enable Path Tracing" is on); panel: "Scene panel shows" Raster /
  PT Debug / Path tracer (replaces the checkbox), "Path tracer" section with samples per pixel + "Reset accumulation";
  `m_ptFrameIndex` +1 per frame. New files listed as `<None>` in EV-Engine.vcxproj. Both shaders compile with DXC.
- **Round 2a issued**: TODO(human) = the running average in `path_tracer.hlsl` (SampleCount = samples already in the
  average, 0 = reset). Round 2b next: automatic reset (camera / scene changes).
- **Developer** wrote round 2a in 2 tries: first `radiance + (old − radiance)/(n+1)` (roles swapped: n = 0 keeps the
  old value, the new sample weighs n/(n+1); n = 1 happened to be right), then `old + (radiance − old)/(n+1)` ✓.
  Nit given: at n = 0 write the sample directly so a NaN/Inf in the buffer can't stick. TODO → 2-line comment.
  Struggle card on the M3 board (new section "Where I struggled · M3" at 2600,1100). Checkpoint pending.
- Developer: "2b!" (2a checkpoint taken as OK).

## 2026-11-30 – M3 round 2b issued: automatic reset (snapshot comparison)
- Choice: compare a snapshot of what the path tracer sees every frame instead of a scene-version counter hooked into
  every editor change site (table 2.5) — catches camera, gizmo moves, Assets drops/deletes, environment swaps and any
  shader recompile in one place. Play-mode edges + material edits (not used by the PT yet) come later.
- **Claude's plumbing**: `Ocean::PtSceneSnapshot { view, projection, instances, environment, shaderReloadCount }`,
  `m_ptLastSnapshot`, `PathTracerSceneChanged()` filling `current` (called before the "Path Tracer" pass; true →
  `m_ptResetRequested`), `<cstring>`. TODO(human) = the comparison (memcmp for matrices / instance descs incl. the
  size check, != for the rest) + storing the new snapshot (copy vs move).
- **Developer** wrote round 2b after a memcmp explanation (first time using it): round 1 compared correctly but never
  stored the new snapshot (→ reset every frame) and used sizeof(PtInstanceData) (16 B) instead of the instance desc
  (64 B); round 2: `m_ptLastSnapshot = std::move(current)` + `sizeof(current.instances[0])` ✓. TODO → 2-line comment.
  Struggle card on the M3 board (2624,1520; section h=800). Checkpoint pending.
- **Checkpoint 2b** (main PC): camera moves reset at once, gizmo / Assets drop reset, standing still keeps
  accumulating. **M3 step 2 DONE.** Steps 1 + 2 committed + pushed `0c35df5`; EV highlights cleared; boards updated.

## 2026-11-30 – Resources board + M3 round 3a issued (cosine-weighted hemisphere sampling)
- **Developer request:** one place for all reading → Patroni node "Resources · theory, articles, docs" next to the
  Roadmap on the path-tracing board: "▶ NOW" section (minimum reading for the current step only), M3 theory, DXR /
  engine, test scenes, later (SKY / spectral / water), project docs. Claude keeps it up to date every step.
- Step 3 split: 3a cosine sampling, 3b bounce loop (+ self-hit offset), 3c white furnace, 3d materials + Cornell box.
- **Claude's plumbing 3a** (`pt_common.hlsli`): `Pi`, `BuildOrthonormalBasis` (Duff et al. 2017 listing 3),
  `CosineSampleHemisphere(normal, rng)` stub (returns the normal); `path_tracer.hlsl`: on a hit, radiance =
  SkyRadiance(one cosine-sampled direction) — a no-visibility sky-lighting test that converges to irradiance/π.
- **TODO(human)** = `CosineSampleHemisphere` body (Malley: r = √u1, φ = 2πu2, z = √(1−u1), to world via the basis).
- Resources board restructured (developer: "a header per link: why, what to learn, what order"): every entry = a
  card "#n · title / Why / Learn / Read / When" + its link, sections in reading (= step) order, "How to use" note.
  New section "Sources used in EV's code": Duff et al. 2017 (BuildOrthonormalBasis), Jarzynski & Olano 2020
  (PcgHash), Malley / pbr-book A.5.3 (CosineSampleHemisphere); JCGT links verified via the PDF titles.
- **Rule (developer):** source attributions in code comments (paper / article / book a function comes from) are
  KEPT through every comment cleanup.
- **Developer** wrote `CosineSampleHemisphere` first try (u1/u2, r = √u1, φ = 2πu2, z = √(1−u1), to world via the
  basis; no normalize needed since r² + z² = 1). TODO → 3-line comment that keeps the source (Malley / pbr-book
  4ed A.5.3). Checkpoint pending.
- **Checkpoint 3a** (main PC): soft, smooth sky lighting on the helmet, no black spots. Round 3a DONE.

## 2026-11-30 – M3 round 3b issued: the bounce loop
- **Claude's plumbing** (`pt_common.hlsli`): `SurfaceHit { position, geometricNormal, shadingNormal }` +
  `GetSurfaceHit(ray, info)` (geometric normal from the triangle's 3 positions via objectToWorld, both normals turned to
  the ray's side); `OffsetRay(p, n)` = Wächter & Binder 2019, RTG1 ch. 6 listing 6-1 (source line kept).
  `path_tracer.hlsl`: 3a test removed; `MaxBounces = 4`, `Albedo = 0.7` (static const, hot reload); `RayDesc ray`
  mutable; `radiance` / `throughput` declared. Compiles (+ a scratch loop using every helper).
- **TODO(human)** = the loop (trace, miss → +throughput·sky & stop, hit → surface, throughput *= f·cos/p, next ray:
  offset along the geometric normal, direction around the shading normal).
- Resources "▶ NOW" → 3b (knowledge §3.1 path form, RTG1 ch. 6, Bikker part 1 optional); "Sources used" + RTG1.
- **Developer** wrote the bounce loop in 2 rounds: round 1 had 3 compile errors (`ray.direction`, `PI`, `surface`
  out of scope) + 2 logic issues (literal f·cos/pdf with the incoming ray's cos → 0/0 NaN risk; direction sampled
  around the geometric normal → facets); round 2: throughput *= Albedo, offset along the geometric normal, direction
  around the shading normal ✓. Claude removed a dead `dot(normal, position)` line + the TODO comments (3-line comment
  kept with the f·cos/pdf = ρ cancellation). Struggle card on the M3 board (2624,1900; section h=1200). Checkpoint
  pending.
- **Checkpoint 3b** (main PC): sky-lit diffuse helmet, darker creases, no acne, no facets. Rounds 3a + 3b committed +
  pushed `0b50a67`; EV highlights cleared; boards updated.

## 2026-11-30 – M3 round 3c issued: the white furnace test
- **Why:** a closed-form check of the whole path loop. Albedo 1 + a sky that is the same everywhere → the exact answer
  is the sky value at every pixel, whatever the geometry. Darker = energy lost, brighter = energy invented.
- **Claude's plumbing** (`path_tracer.hlsl`): `WhiteFurnace` (static const bool, hot reload), `FurnaceSky = 1`,
  `EnvironmentRadiance(direction)` shell returning 0 (not called yet).
- **TODO(human)** = `EnvironmentRadiance` body + the miss branch calls it + albedo 1 when `WhiteFurnace` is on.
- **Experiment (predict first):** `MaxBounces` 1 → 4 → 64 on the helmet (concave: creases trap paths, so the bounce
  cap shows up as dark creases; at 1 bounce the furnace image IS ambient occlusion). Anything left at 64 = a bug
  (self-hit, shading-normal rays below the triangle, the 16-bit last-triangle index gap).
- **Developer** wrote `EnvironmentRadiance` + the miss branch + `albedo = WhiteFurnace ? 1 : Albedo` (once per path,
  before the loop). Round 1: the loop still multiplied by `Albedo` (capital A = 0.7; HLSL is case-sensitive) → helmet
  darker than the background = the furnace caught it. Round 2 ✓. The bounce cap was hard-coded in the loop
  (`bounce < 64`/`256`) instead of changing `MaxBounces` → restore the constant.
- **Checkpoint 3c** (main PC): 64 bounces → helmet nearly gone, faint shadow in hard-to-reach areas; 256 → essentially
  invisible, only light shadow in the back (the closed-in head opening). Fainter with a higher cap = the cap (paths
  still bouncing add 0), not a per-bounce loss. **Round 3c DONE.** TODO comments removed by Claude.
- Round 3c committed + pushed `60206a6` (developer restored `MaxBounces`, `WhiteFurnace = false`).

## 2026-11-30 – M3 round 3d-1 issued: a material per instance
- Step 3d split: **3d-1** material → GPU (C++), **3d-2** the shader uses it (albedo per instance + emission on hit),
  **3d-3** McGuire Cornell box (download, drop via Assets, sky off, compare with a reference image).
- Found: Assimp's OBJ loader reads `Ke` as the emissive colour (`Scene::ImportMaterial` → `SetEmissiveColor`); M1's
  `m_rtInstanceTable[i].material` already holds each instance's material; `ModelPreview` (model_preview.cpp) has the
  pattern, incl. "ignore the emissive colour when an emissive texture exists" (glTF reports factor 1 with a texture →
  the DamagedHelmet would glow white everywhere).
- **Claude's plumbing:** `PtInstanceData` + `InstanceInfo` gain `baseColor` + `emission` (float4 each, 48 B,
  static_assert); the per-instance fill split into named fields.
- **TODO(human)** (ocean_scene.cpp, the instance loop in the PT bind function) = fill `baseColor` + `emission` from
  the instance's material; decide the no-material default. Owner rebuilds OceanRenderer (no engine change).
- **Developer** filled `baseColor` / `emission` (no material → 0.7 grey: "1 is maybe better in the end" → discussed:
  the furnace forces 1 anyway, so the default only affects normal rendering; mid grey ≈ Blender's 0.8). Round 1: the
  emissive-texture condition inverted (colour used only WITH a texture → helmet glows, Cornell light dark); round 2 ✓
  + `const auto&` (no shared_ptr copy per instance per frame). TODO → 2-line comment. Round 3d-1 DONE.

## 2026-11-30 – M3 round 3d-2 issued: the shader uses the material
- **TODO(human)** (path_tracer.hlsl, hit branch) = `radiance += throughput · emission` (before the albedo multiply),
  albedo = the instance's `baseColor` (furnace → 1), remove the now-unused `Albedo`/`albedo`, decide whether emission
  counts in the furnace. Checkpoint: helmet NOT glowing, colours per object; no light source in the scene yet.
- **Developer** wrote 3d-2 in 2 rounds. Round 1: emission before the albedo multiply ✓, but deleting the `albedo`
  variable also deleted the furnace override (furnace would no longer force albedo 1 → coloured objects stay visible)
  + `float3 * float4` (implicit truncation warning). Round 2: per-hit `albedo` / `emission` with the furnace override,
  `.xyz` ✓; **decision: emission ignored in the furnace** (keeps "pixel = sky" exact in any scene; emission gets checked
  by the Cornell reference instead). Nit left: both reads sit above the miss check (a miss reads InstanceData[0] for
  nothing) → move into the hit branch. TODO → one-line comment; header comments updated. Round 3d-2 DONE.

## 2026-11-30 – M3 round 3d-3 issued: the Cornell box
- **Claude's plumbing:** `static const bool SkyOff = true` (McGuire's box has no front wall → the sky would shine in).
- **TODO(human)** = `EnvironmentRadiance` returns black when `SkyOff` (decide which switch wins with `WhiteFurnace`).
- Then by hand: download McGuire's CornellBox.zip (Resources → Test scenes #2), unzip into `EV-Engine/assets/`, drop
  `CornellBox-Original.obj` via the Assets panel, move it away from the helmet (helmet at (0,2,0)), `MaxBounces` 8;
  compare with the classic Cornell look (colour bleeding, soft shadows, bright ceiling light).
- **Developer** wrote `SkyOff` (2nd save: the first time the TODO wasn't in the saved file and the removed `Albedo`
  constant had come back → stale editor buffer). Furnace checked first = furnace wins ✓; `Albedo` constant removed ✓;
  `InstanceData` reads moved below the miss check (3d-2 nit) ✓. TODO → one-line comment. Visual checkpoint pending.
- **Checkpoint 3d-3** (main PC): sky pure black; Cornell box lit only by the ceiling quad, red/green colour bleeding
  onto the boxes, soft shadows, low noise after accumulating. Screenshot `Resources/Screenshots/cornellBox.png` (also
  on the M3 board). Overall darker than published references: 8-bounce cap, no front wall (light leaves the box),
  exposure — not a bug. **Step 3 (3a–3d) DONE → M3 task 3 done.**

## 2026-11-30 – Plan change: M3 steps 4 and 5 swapped
- **Developer agreed:** step 4 = **NEE on emissive triangles + MIS** in the Cornell box (sky off → env importance
  sampling would show nothing there; emissive-triangle NEE wasn't in the plan at all, only sun/point lights); env IS +
  sun/point NEE become step 5. `plan.md` M3 row + `knowledge.md` M3 "Order" updated.

## 2026-11-30 – Plan change: M3 steps 4 and 5 swapped
- **Developer agreed:** step 4 = **NEE on emissive triangles + MIS** in the Cornell box (sky off → env importance
  sampling would show nothing there; emissive-triangle NEE wasn't in the plan at all, only sun/point lights); env IS +
  sun/point NEE become step 5. `plan.md` M3 row + `knowledge.md` M3 "Order" updated.

## 2026-11-30 – M3 step 4 (NEE on emissive triangles + MIS) · round 4a issued: the emissive light list
- Rounds: **4a** light list (C++) → **4b** sample a point on a light + its area pdf (HLSL) → **4c** NEE without MIS
  (shadow ray; emission only on the camera ray; must converge to the 3d image with less noise) → **4d** MIS (power
  heuristic, previous BSDF pdf in the path state).
- Developer asked "what is NEE and MIS?" → Patroni board "Step 4 · NEE + MIS (what + why)" (node on the M3 board at
  3960,500): the problem (BSDF rays rarely hit a small light), NEE (shadow ray to a point on the light), the double
  counting catch → MIS weights, the rounds.
- **Claude's plumbing:** `PtEmissiveLight {instanceID, triangleCount}` (16 B) + root SRV t4 `EmissiveLights`
  (`PtDebugRoot::EmissiveLights`), `EmissiveLightCount` in the constants (from padding, still 160 B), placeholder entry
  when empty, panel line "Emissive lights: N (M triangles)" (`m_ptEmissiveLightCount` / `m_ptEmissiveTriangleCount`).
- **TODO(human)** (instance loop in `BindPathTracingResources`) = push the instance when it emits + count triangles.
  Checkpoint: Cornell box → "Emissive lights: 1 (2 triangles)"; helmet alone → 0. Owner rebuilds OceanRenderer.
- **Developer** wrote 4a first try: any emission channel > 0 → push `{i, GetIndexCount() / 3}`, triangles summed.
  Nit: `GetIndexCount()` is `size_t` → implicit narrowing to `uint32_t` (C4267-style warning) → `static_cast`. TODO →
  one-line comment. Panel checkpoint asked together with 4b.

## 2026-11-30 – M3 round 4b issued: sample a point on a light
- **Claude's plumbing:** `PtInstanceData` + `InstanceInfo` gain the instance transform (3 rows, 96 B; copied from
  `m_rtInstances[i].Transform`: NEE needs world positions WITHOUT a ray hit); `LoadTrianglePositions`,
  `InstanceToWorld`, `struct LightSample {position, normal, emission, pdfArea}`, `SampleEmissiveLight(rng)` shell
  (placeholder pdf 1 so the preview can't divide by 0). TEMP `PreviewLightSampling` in path_tracer.hlsl: first hit
  only, unshadowed direct light from one light sample (albedo/π · Le · cosS · cosL / (d² · pdfArea)).
- **TODO(human)** = `SampleEmissiveLight` body (light, triangle, sqrt barycentrics — pbr-book 3ed §13.6.5, normal +
  area via cross product, pdfArea = 1/(lights · triangles · area), emission).
- Checkpoint: Cornell box smoothly lit with NO shadows (no shadow ray yet), brightest under the light, noise fading.
  Light quad = 0.47 × 0.38 = 0.1786 m² (2 triangles of 0.0893) at unit scale.
- Noted (pre-existing): the running average `old + (new − old)/(n+1)` keeps a NaN after a reset (NaN · 0 = NaN); the
  2a tip "write the sample directly at n = 0" would clear it → offer when it matters.
- **Developer** (2 hint rounds: count vs index explained with the Cornell numbers): light/triangle picks with `min`
  guards ✓, world corners via `InstanceToWorld` ✓, √ barycentrics ✓, area = ½·|cross| ✓, pdfArea ✓, emission ✓.
  **Still missing:** `result.position` + `result.normal` never assigned (preview = black). Developer: "I felt weak in
  knowledge doing this, I get it a bit better but I don't own it yet."
- **Owner request → boards:** (1) guide "Understanding EV's path tracer" got an **M3 chapter (growing)** (node at
  1500,200): picking a point on a light — chain of choices + Cornell numbers, cross product area/normal, per area → per
  solid angle (graph), the 4b struggles as my-code-vs-should-be, Q1–Q7, exercises E1–E3 (graded), answer key node.
  (2) Resources board: **📚 Reading checklist** (tick-off rows, every resource so far in step order, for reading on the
  train) + pbr-book 3ed §13.6.5 card in "Sources used". Rule saved: every resource mentioned → card + checklist row.
- **Developer** set `result.position` + `result.normal` ✓ (nit: the cross product computed twice → one variable).
  Code review 4b passed; TODO → 2-line comment that keeps the pbr-book source; placeholder pdf line removed.
  Developer: "I don't understand why area is calculated the way it is" → M3 chapter section "Why area = ½ ·
  length(cross(e1, e2))" (interactive: angle + edge sliders, base × height = |e1|·|e2|·sinθ = |cross|, half =
  triangle; why not acos). Checklist row updated. Preview checkpoint pending.
- **Owner request → "practice board"** (the owner's name for the Patroni guide "Understanding EV's path tracer"):
  pen-and-paper maths in every chapter. Built "✏️ Pen & paper" sections with MY ANSWER cards + worked solutions and
  "full marks" criteria in the answer keys: **M3 P1–P9** (Monte Carlo by hand + variance, running average, cosine pdf
  integral, Malley's √, bounce cap as a geometric series (0.7⁴ → 24 % missing; 13 / 44 bounces for < 1 %), cross
  product area/normal incl. the Cornell light (0.0893 m², normal down), triangle √ trick, pdf chain, solid angle of the
  Cornell light (≈ 0.046 sr → 1.45 % of bounces hit it from the floor centre)); **RC-0 P1–P6** (interval series,
  equal cost per cascade + why c4/c5 deviate, ray gap 2πt0/3 → the 6.3 leaks, "over" associativity, 0.25/0.75
  weights, child cones). Two checklist rows added; a checklist row I had overwritten by mistake (§3.3) restored.
- **Checkpoint 4b** (main PC): passes (unshadowed light preview + panel "Emissive lights: 1 (2 triangles)"). Round
  4b DONE → next 4c (NEE with a shadow ray; TEMP preview removed then).
- Committed + pushed `16544bd` (3d + 4a + 4b + plan swap + docs); the TEMP 4b preview was removed before the commit.

## 2026-11-30 – M3 round 4c issued: NEE with a shadow ray
- **Claude's plumbing:** `IsVisible(from, to)` in pt_common.hlsli (RayQuery with ACCEPT_FIRST_HIT_AND_END_SEARCH,
  TMax = 0.999 · distance so the light's own triangle isn't a blocker); `static const bool UseNee = true` in
  path_tracer.hlsl (false = BSDF sampling only, for the A/B).
- **TODO(human)** (hit branch) = emission only on the camera ray when NEE is on; the NEE term (sample, direction,
  d², cosSurface with skip, cosLight abs, IsVisible from the offset point, throughput · albedo/π · Le · cosS · cosL /
  (d² · pdfArea)), using the throughput BEFORE this surface's albedo multiply; skipped without lights / in the furnace.
- Checkpoint: UseNee on vs off converge to the same brightness; NEE far less noisy at equal spp; box shadows appear.
- Practice board: M3 chapter section "4c · The NEE estimator, term by term + who may add emission" (factor list, the
  two paths that find the same light, IsVisible details, back-facing skip) + ✏️ P10 (NEE vs BSDF by hand: 0.179 both,
  BSDF std ≈ 8× mean, double count = 2×) with solution. Resources ▶ NOW = 4c, 2 checklist rows; knowledge.md opened at §3.3.
- **Editor tweaks (Claude, asked by the developer):** ticking "Enable Path Tracing" now also sets "Scene panel shows" to
  the path tracer (unticking → Raster); at startup the "Path Tracing" tab is selected instead of "RC-0" (the two share
  a dock tab bar and ImGui selects the last-added tab when it rebuilds the bar → `ImGui::SetWindowFocus("Path Tracing")`
  once on the 2nd GUI frame, `m_guiFrameCount`). OceanRenderer only; not built by Claude.
- **New Scene fix (Claude, asked):** File > New Scene only removed dropped models; the app's own scenes (helmet,
  ocean) stayed → nothing visible happened. Now (EV-Engine editor): New Scene also HIDES application scenes
  (`m_hiddenApplicationScenes`, out of the Hierarchy/picking; `Editor::IsSceneShown` for the app) and loads the
  default environment (`SetDefaultEnvironmentPath`); new File > **Reset to Default Scene**; opening a scene file
  shows exactly the application scenes it lists (a file saved after New Scene lists none). Ocean: the "Ocean
  Surface" pass skips drawing while hidden (simulation passes keep running). **Helmet no longer built in** (developer:
  "I'll make a scene with it"); drop `assets/damaged_helmet/DamagedHelmet.gltf` instead. Needs EV-Engine + OceanRenderer
  rebuild. Not built by Claude. Noted: `m_chessboard` + `m_boat` are loaded at startup but never drawn.
- **Reverted the same day** (developer: the hide mechanism only exists because the ocean is hardcoded, and the ocean
  will become a placeable object): hidden application scenes, `IsSceneShown`, Reset to Default Scene, file-driven
  show/hide, the ocean-pass skip are gone. **Kept:** helmet no longer built in + New Scene loads the default skybox
  (`Editor::SetDefaultEnvironmentPath`). **Queued after 4c is committed:** the ocean as an instantiable object
  (built-in object type in the editor/Assets panel, saved by type in .evscene, one ocean max, drawn only when placed).
- **Developer** wrote 4c in 5 rounds: (1) emission-only-on-bounce-0 without the NEE term → only the lamp visible;
  (2) `throughput = …` instead of `radiance += …` + `sample` (HLSL keyword) + shadow ray not offset + `length` holding
  d²; (3) cosSurface with the un-normalized vector (×d); (4) normalized before taking d² (d² = 1); (5) ✓ d² from the
  raw vector, then normalize. TODO → 2 short comments. Struggle card on the M3 board (2624,3170; section h=2420);
  practice board: "Where I struggled · 4c" (5 code pairs + rules) + ✏️ P11 (length before normalize) with solution;
  checklist row. A/B checkpoint (UseNee on/off, 64 spp, scene cornellBox.evscene) next — Claude runs it (asked).
- **Checkpoint 4c — A/B run by Claude (asked)** (main PC, Debug build, scene `scenes/cornellBox.evscene`, scripted
  via scratchpad evcap.ps1; imgui.ini backed up + restored; UseNee flipped by hot reload and set back to true):
  NEE 72 spp vs BSDF-only 83 spp → NEE smooth, BSDF heavy grain; at ~3300 spp the region means match within 0.3 %
  (back wall 104.2/84.8/44.4 vs 104.0/84.6/44.3, floor 67.9/50.8/27.5 vs 67.7/50.6/27.3, red/green walls equal).
  **Round 4c DONE.** Finding: NEE leaves fireflies around the lamp (lamp at y 1.98, ceiling at 1.99 → cosS·cosL/d²
  explodes for ceiling points a few cm away; seen indirectly → white dots everywhere) = the motivation for MIS (4d).
  Also: the lamp emits both ways (abs(cosL)). Screenshots `Resources/Screenshots/cornell_nee_72spp.png`,
  `cornell_bsdf_83spp.png`, `cornell_nee_3316spp.png`, `cornell_bsdf_3339spp.png`, `cornell_nee_vs_bsdf.png` (on the
  M3 board + practice board). Noticed: while the Open Scene dialog is open, the Assets panel says "assets not found
  (relative to …\scenes)" → the dialog changes the working directory despite OFN_NOCHANGEDIR (check later).
- Committed + pushed `9b72696` (4c + editor tweaks + `scenes/cornellBox.evscene`; a stray `scenes/imgui.ini` from
  the dialog bug deleted).

## 2026-11-30 – Editor: the ocean as a placeable built-in object (Claude, asked by the developer)
- **Editor (EV-Engine):** `RegisterBuiltInObject(type, factory, maxCount)`, `PlaceBuiltInObject`, `GetBuiltInObjects`.
  Built-ins show first in the Assets root as a blue tile ("<builtin>/Type" virtual path), are dragged / double
  clicked like models (made right away by the factory on the main thread, a ready future so the drag code is
  shared), keep the factory's transform (not dropped at the mouse), can be selected/moved/deleted, and are saved
  in scene files as `"builtInObjects": [{type, transforms}]`. `GetSpawnedScenes` no longer includes them. Older
  files that listed the ocean as application scene "Ocean" load it as a built-in (cornellBox.evscene works as-is).
- **Ocean app:** no hardcoded `AddScene("Ocean")`; factory = a new Scene sharing `m_oceanPlane`'s mesh (no GPU
  work), max 1; the default scene places one; the "Ocean Surface" pass draws the placed ocean (none → nothing
  drawn; the simulation passes still run).
- **Working-directory bug fixed:** the Open/Save dialog moved the working directory (OFN_NOCHANGEDIR is documented as
  ineffective for GetOpenFileName) → the directory is restored after the dialog, and ImGui's layout file is an
  absolute path fixed at startup (GUI.cpp), so no more `imgui.ini` next to scene files.
- Built (Debug, EV-Engine + OceanRenderer, no errors) and checked by Claude in EV: default scene has the ocean; New
  Scene = empty sky; double click Ocean → placed at the origin, a second one refused (max 1); old cornellBox.evscene
  opens with ocean + box; TLAS still only the Cornell meshes; no stray ini.
- **Crash fix (developer: "changing preset crashes because there is no ocean"):** reproduced in Debug (New Scene →
  apply a preset → crash a few seconds later, exception 0x87A = debug-layer break). Captured the debug output with a
  small DBWIN listener (no debugger installed): `D3D12 ERROR #921 OBJECT_DELETED_WHILE_STILL_IN_USE: 'Diffuse
  Irradiance Texture' … deleted prior to closing the command list`. Cause: the preset loads a new skybox →
  `SetEnvironment` replaces the IBL maps during the frame; the render graph's barriers referenced the old maps but
  only a draw that BINDS them (`SetShaderResourceView`) keeps them alive. With the helmet/ocean gone, "Objects" and
  "Ocean Surface" bind nothing → the old map was freed inside the open list. Fix (render_graph.cpp,
  `RenderGraph::ExecutePass`): every resource a pass barriers is `TrackResource`d on the command list. Verified: two
  preset changes in an empty scene, EV stays up, no debug-layer messages. (Latent since the graph existed; exposed by
  removing the built-in helmet/ocean.)
- **No ocean simulation without an ocean (developer: misleading for benchmarks):** `RecordRenderGraph` adds the
  per-cascade simulation passes and "Ocean Surface" only when an ocean is placed; `RegenerateSpectrum` (the H0
  rebuild = the hitch after a slider/preset change) just sets `m_spectrumDirty` when there is none, and the graph
  rebuilds H0 once an ocean is placed. Verified in EV: empty scene = 3 passes (Skybox, Objects, Tonemap), GPU 0.06 ms;
  preset change → no rebuild, no errors; placing the ocean → 32 passes, 1.31 ms, waves from the new parameters.
  (A preset that changes the sky still hitches: that's the skybox + IBL bake, independent of the ocean.)
- **Self-review (developer asked, critical):** moved `IsBuiltInPath` out of the middle of the background-load
  declarations; removed a dated "helmet no longer built in" code comment (history lives here); `simulatedCascades`
  instead of hiding the skip in the loop condition; the startup-tab counter stops at 2 (no wrap after months);
  Hierarchy empty text for users, not programmers; **Hierarchy reparenting under a built-in object or application
  scene is refused** (they're saved as transforms only, so a moved node would be lost on save). Rebuilt Debug, clean.
  Considered and kept: barrier tracking adds a ComPtr per resource per pass (cheap; duplicates harmless); the working
  directory is only restored after the dialog closes (while it's open the Assets panel can show "not found");
  `RegenerateSpectrum` still doesn't wait for its copy-queue upload (pre-existing).

## 2026-11-30 – M3 round 4c+ issued: one-sided emitters
- **Why:** in 4c the lamp emitted from both sides (`abs(cosL)` + emission on any hit). Real lamps have a housing and
  reference renderers default to one side (pbrt `DiffuseAreaLight::L` returns 0 behind the light unless `twoSided`);
  in the Cornell box the lamp's top lit the 1 cm gap to the ceiling = most of the 4c fireflies + extra energy.
- **Convention:** front = the side `cross(p1 − p0, p2 − p0)` points to (world space). Checked the Cornell lamp: OBJ
  corners give (0, −1, 0); Assimp's `ConvertToLeftHanded` mirrors z (flips the cross) AND flips the winding (flips it
  back) → still down. DXR's `CommittedTriangleFrontFace()` not used: its "front" is clockwise unless an instance flag
  says otherwise, so one rule of our own for both places.
- **Claude's plumbing:** `SurfaceHit.frontFace` in `GetSurfaceHit` (the un-flipped geometric normal faces the ray);
  `LightSample.normal` comment = the front normal. Known gap: a mirrored instance (negative scale) gets opposite
  answers from `GetSurfaceHit` (transforms the object-space cross) and `SampleEmissiveLight` (cross of world corners).
- **TODO(human)** (hit branch, path_tracer.hlsl): emission only when `surface.frontFace` (both branches); NEE's
  cosLight = cosine between the light's front normal and the light → surface direction, ≤ 0 → nothing (no abs).
- Checkpoint: UseNee on/off still converge to the same image; the firefly halo around the lamp mostly gone; the
  ceiling right around the lamp darker.
- Practice board: M3 chapter section "4c+ · One-sided emitters" (why, which side is front, two places one rule,
  predictions, Q8–Q11) + ✏️ P12 (sign of cosLight, the ≈ 280 ceiling firefly sample, Assimp mirror + flip, Φ per
  side); answers on the answer key. Resources ▶ NOW = 4c+ (pbr-book 4ed §12.5 card + 2 checklist rows).
- **Developer** (2 rounds): frontFace around both emission branches ✓, cosLight sign ✓ (`-direction`), but the cosine
  was taken from the un-normalized vector (× d, the 4c round-3 bug on the light side); the fireflies vanished anyway
  (the `> 0` test only needs the sign). Round 2: `-normalize(direction)` ✓ (nit: normalized twice). **Round 4c+
  DONE**: developer confirms the firefly halo is gone. TODO → 2 comment lines; highlights cleared. Struggle cards on
  the M3 board (2624,3490; section h=2660) + practice board "Where I struggled · 4c+". UseNee A/B after 4c+ not run
  yet. Next: 4d MIS (+ P13).

## 2026-11-30 – Editor: Ctrl + scroll sets the camera speed (Claude, asked by the developer)
- Ocean: `m_cameraSpeed` (default 16 m/s, Shift still 4× = the old 64) replaces the hardcoded 16/64 in `OnUpdate`;
  Ctrl + scroll over the Scene view multiplies it by 1.25 per notch (0.1–1000 m/s); a tooltip at the mouse shows the
  new speed for 1.5 s (`OnGUI`). Plain scroll still zooms the FOV.
- GUI.cpp: `io.FontAllowUserScaling = false` (ImGui's Ctrl + wheel window-font scaling would also fire over the Scene
  view; developer doesn't need it). Needs EV-Engine + OceanRenderer rebuild; not built by Claude. First try used a
  wrong field name (`e.control` → `controlButton`); developer built it and confirmed it works.
- Committed + pushed `453d8f3` (4c+ + camera speed + cornellBox.evscene re-saved without the ocean).

## 2026-11-30 – Checkpoint 4c+ — A/B run by Claude (asked)
- Main PC, Debug build, `scenes/cornellBox.evscene`, scripted (scratchpad evcap.ps1; imgui.ini backed up + restored;
  UseNee flipped by hot reload and set back to true, shader identical to HEAD afterwards).
- **Same image:** NEE 11716 spp vs BSDF only 12051 spp, region means within 0.34 % (back wall 90.7/78.1/39.3 vs
  90.5/78.0/39.2, floor 87.4/66.4/36.0 vs 87.1/66.3/36.0, ceiling near the lamp 57.8/44.3/21.6 vs 57.6/44.2/21.6,
  red/green walls within 0.2 %) → both places use the same one-sided lamp.
- **Noise** at 70 vs 67 spp (std of the brightness per region): NEE 4.7–9.0, BSDF only 22.7–47.6 (4–10× less).
- **vs 4c (two-sided, same camera, 3316 spp):** the firefly halo around the lamp and the white dots on every wall are
  gone; the room is 2–4 % darker (back wall 81.0 → 78.0, floor 70.1 → 68.7, ceiling near the lamp 47.1 → 45.5) and the
  ceiling right at the lamp's edge is dark (the 1 cm gap gets no direct light). Developer's predictions all confirmed.
- Screenshots `Resources/Screenshots/cornell_onesided_compare.png` (2×2 NEE/BSDF at 70 and ~12k spp) and
  `cornell_ceiling_before_after.png` (4c vs 4c+); on the M3 board (3960,2260) + practice board (24,7850).

## 2026-11-30 – M3 round 4d prepared: MIS with the power heuristic (during the developer's break, asked)
- **Why:** NEE alone fails on shiny surfaces (rare huge samples = fireflies; a perfect mirror would not reflect the
  lamp at all, because the bounce ray that hits it may not count). MIS lets both strategies count a light, weighted
  by how likely each was to make that path; the two weights of one path sum to 1. In the all-matte Cornell box the
  visible gain will be small (NEE weight ≈ 1 almost everywhere); the A/B stays the test, the payoff comes with
  steps 5 (env) and 6 (GGX), which only plug new pdfs into the same weights.
- **Claude's plumbing:** `PtInstanceData.emissiveTriangleCount` (C++, from the light-list loop; was padding) +
  `InstanceInfo.emissiveTriangleCount`; `EmissivePdfArea(instanceID, primitiveIndex)` in pt_common.hlsli (the
  pdfArea NEE would have used for a HIT point: 1/lights × 1/triangles × 1/area, 0 = not a light);
  `PowerHeuristic(pdfA, pdfB)` shell in path_tracer.hlsl (returns 1 → image unchanged until written). Both shaders
  compile with DXC 10.0.26100 (cs_6_6). C++ not built by Claude (needs an OceanRenderer rebuild).
- **TODO(human)** (path_tracer.hlsl hit branch): 0 PowerHeuristic body; 1 NEE term × PowerHeuristic(lightPdf, bsdfPdf)
  per solid angle; 2 remember the bounce direction's cosine pdf across iterations; 3 emission on hit: bounce 0 →
  weight 1, later → PowerHeuristic(previous bsdf pdf, EmissivePdfArea · t² / cosLight).
- Practice board: M3 chapter section "4d · MIS" (why + the mirror case, the weights, graph power/balance vs
  p_light/p_bsdf, where each number comes from in EV, predictions, Q12–Q16) + ✏️ P13 (floor centre: w_nee 0.9998;
  5 cm under the lamp: 0.002; sum = 1; glossy p_bsdf 50 → 0.16; balance vs power); answers on the answer key.
  Resources ▶ NOW = 4d (knowledge.md §3.4 all bullets, Veach ch. 9, optional pbr-book 4ed §2.2.3) + 2 checklist rows.

## 2026-11-30 – M3 round 4d: pieces 0 + 1 reviewed (power heuristic + weighted NEE)
- **Before starting** the developer was lost ("I don't even get 0"); re-explained from the ground up: two ways find
  the same lamp light, both unweighted = 2×, each path gets a share summing to 1, share ∝ how likely each way was
  (pdf); then "per solid angle": pdfArea is per m² of lamp, cos/π per sr of direction → p_ω = pdfArea · d² / cosθₗ.
- **Piece 0** `PowerHeuristic`: right first time (pA² / (pA² + pB²)).
- **Piece 1** round 1, two bugs: `lightPdf = cosLight / sqLength * pdfArea` (left-to-right precedence = (cosL/d²)·pdfA,
  and the intended cosL/(d²·pdfA) would be 1/p_ω anyway) and the NEE term lost its ÷ pdf when the weight was added
  (no falloff, ~20–35× too bright). Round 2 correct: `lightPdf = (sqLength * pdfArea) / cosLight`, old estimate kept
  whole × weight.
- Practice board: "Where I struggled · 4d" (y 9900: MIS in plain words, per m² vs per sr, the precedence card, the
  lost ÷ pdf card, rules, E4 precedence + `AreaToSolidAnglePdf`) + ✏️ P14 (units + the 3 HLSL expressions by hand at
  the floor corner); answers on the answer key (4d section).
- Next: pieces 2 (store the bounce pdf across iterations) + 3 (weighted emission on hit), then the A/B.

## 2026-11-30 – M3 round 4d: pieces 2 + 3 reviewed, A/B passed (run by Claude)
- **Piece 2** round 1 stored the NEE direction's pdf in the carried variable and used `bsdfPdf == 1.0` as the
  "camera ray" marker; round 2 correct: `bsdfPdf = dot(shadingNormal, ray.Direction) / Pi` after picking the bounce,
  NEE keeps a local `neeBsdfPdf`. **Piece 3** round 1: start weight 0 (black lamp seen by the camera) and
  `PowerHeuristic(lightPdf, bsdfPdf)` swapped (≈ 2× direct light); round 2 correct (weight 1 at bounce 0,
  `PowerHeuristic(bsdfPdf, lightPdf)` with lightPdf = EmissivePdfArea · t² / dot(geometricNormal, −ray.Direction)).
- **Open:** the developer's NaN guard in `PowerHeuristic` returns 0 when EITHER pdf ≈ 0, so (1, 0) → 0 instead of 1.
  Harmless in the Cornell box (both pdfs > 0 at every call), wrong in general (step 5/6) → fix, then clean the TODO.
- **A/B (Cornell box, SkyOff temporarily true, restored to the developer's false):** MIS at 24k spp vs BSDF only at
  30k spp, region means within 0.4 % (back wall 89.4/76.2/38.4 vs 89.2/76.1/38.4, floor 88.7/67.6/36.7 vs
  88.5/67.6/36.7, ceiling next to the lamp 66.5/57.2/26.3 vs 66.3/57.1/26.3, red/green walls ≤ 0.2). Lamp seen by
  the camera 255/255/236. Noise at ~85 spp: MIS std 4–10 vs BSDF only 32–51.
- Screenshots `T:\Projects\DX12\Resources\Screenshots\PathTracing\Cornell\cornell_mis_compare.png` (2×2 MIS/BSDF
  at 85 spp and 24k/30k), `cornell_mis_85spp.png`, `cornell_mis_24kspp.png`, `cornell_mis_sky.png` (sky on, for a
  blog / projects page); compare also on the practice board (24, 11670) with the numbers.
- From now on Claude runs these confirm tests + progress screenshots itself after a passing review (developer's ask).
- **Guard fixed** by the developer: `if (pdfA + pdfB <= 1e-10) return 0;` → (1, 0) = 1, (0, 1) = 0, (0, 0) = 0. Round 4d
  passed: TODO(human) + guide comments removed (short MIS comments kept), DXC compile check exit 0, highlights cleared.
  M3 board: task 4 done (4a–4d), struggle card 4d, MIS compare picture + numbers. EV closed after the test (from now
  on always). Next: step 5 (env importance sampling + sun disk + point lights, NEE + MIS).

## 2026-12-01 – RC-0: "Run reference" toggle (Claude, asked by the developer)
- Developer found RC-0 slow. Analysis: the brute-force "RC-0 Reference" pass ran every frame in every view (never
  timed; estimated about as costly as all the cascades), and the cascades grow ~×4 per cascade because 1-px marching
  costs the interval length (7.1 table: c3 + c4 = 16.5 of 17.7 ms). Not optimised: the 3D RC will trace the BVH.
- Reference section: checkbox "Run reference" (`m_runReference`, default off). Off = no reference pass; Reference /
  Difference show the frozen average (the texture is still imported, the View pass binds it as t1). Turning it back on
  restarts the average (`m_referenceFrame = 0`: paints made while it was off aren't in it). `m_clearRequested` is
  still reset every frame. Release builds.

## 2026-12-01 – GI track: surfel radiance cascades researched, milestone M9c-rc added (Claude, asked)
- Deep research (4 parallel researchers + report): `research/followup_surfel_radiance_cascades.md`, raw notes in
  `research/research_notes/Surfel radiance cascades/` (primary sources, hierarchical surfel theory, surfel GI
  fundamentals, comparison + fit). Indexed in `research/README.md`.
- Findings: no paper exists. The only public surfel RC code is SRC-DGI (Max Coppen, BUAS student project 2025, MIT,
  Vulkan/Slang, archived 2026-08): six surfel sets, ¼ surfels / 2× radius / 4× directions per cascade, software BVH,
  one bounce, inverse-distance merge without visibility; Split RC (2026) calls its interpolation artefacts
  "noticeable". Love and Deepspace (GDC 2026) combines surfels with 3D RC on mobile (secondary sources only). New surfel
  GI references beyond GIBS: Wicked Engine (2026 overhaul, closest DX12 reference), SurfelPlus, Chalmers 2022 + Lund
  2023 theses.
- **Plan**: new optional row **M9c-rc** "Surfel radiance cascades experiment" after M9c, before M9x (order line
  updated): reuses M9c's surfels + M8d's intervals + M9r's merge, adds a visibility-aware irregular-parent merge and a
  per-surfel SH projection so it is one toggle apart from M9c; go/no-go criterion included. No tutor entry yet
  (CLAUDE.md list updated).
- Patroni (next session, MCP server now set up for this project): Roadmap node **M9c-rc · Surfel radiance cascades
  (optional)** under M9c (link "optional, after M9c + M9r" → M9x), with the usual 4 sections + a cascade table visual
  (surfels ÷4, directions ×4 → ≈ 1 M rays per cascade); GI-track board: proposed order, Optional note, research notes.

## 2026-12-02 – GI overview, two swap slots, PAPER milestone + paper notes (no code, Claude, asked)
- **Question (developer)**: path tracing already has multiple bounces, so how does GI fit in, what comes first, how
  fast is it, and can it be noise-free while moving? Answer written down as `knowledge.md` §9.0: a path tracer
  already is GI, the techniques are reuse shortcuts (terminator vs hybrid); M8b = baseline, M8d SPWI RC = first GI
  technique, M9 SHaRC = first cache; SPWI explained (probes on depth, intervals, merge, cost 2.36 ms published);
  "noise-free while moving" = looks noise-free by trading noise for bias (temporal reuse, world caches), never
  unbiased in real time.
- **Question (developer)**: will it be easy to swap GI solutions and compare them? Mostly yes by design (shared
  interface, panel toggle, M8c harness), but SPWI RC and ReSTIR GI aren't queryable caches → `plan.md` Shared
  groundwork: **two swap slots** (bounce-1 diffuse source + path terminator), combinations allowed, only selected
  passes recorded, reset + warm-up on switch, denoiser settings part of the harness cell. Marked "proposed, confirm
  at M8c".
- **Plan change (developer)**: final milestone **PAPER**: a paper on the findings, what was learned and
  implementation guides for some systems. `plan.md` row + order line + documents table. New
  `paper-notes.md`: candidate contributions C1–C7 (★ = nothing published: two-GPU GI comparison, surfel RC), findings
  so far with numbers and build-log pointers (M0, RC-0, M1, M2, M3), decisions, timeline, lessons, captured figures,
  open questions. `CLAUDE.md`: rule to update it after every step.
- **Patroni**: not reachable from this session (the MCP server is configured only for sessions started in
  `C:\Buas\DX12\EV`) → queued in `CLAUDE.md` "Pending Patroni updates": M8d overview card, GI-track swap-slot note,
  roadmap node PAPER.

## 2026-12-02 – knowledge.md: symbol legends (no code, Claude, asked)
- **Ask (developer)**: symbols in `knowledge.md` are often unclear (e.g. §3.4 `w_i = p_i / Σ_k p_k`) → a legend per
  section.
- New **§3.0 Notation** (symbols shared by §3–5 and §9) + a **Legend** block at the end of every subsection with
  formulas: 3.1–3.10, 4.1–4.6, 4.8, §5 (shared legend + 5.1–5.4, 5.6–5.8), 9.0, 9.2, 9.4, 9.6, the §10.1 error metrics
  and the RC-0, M1b and M3-ref tutor entries. Engineering sections (1, 2, 6–8) have no formulas and got none.
- Reused letters are flagged where they appear: `β` (throughput / power-heuristic exponent / scattering function /
  RC transmittance), `n` (normal / IOR), `q` in 3.5 (survival probability in the text, termination probability in the
  pbrt code), `L` in 9.4 (layer count / loss / hash-grid levels), `σ` in 5.3 (wavenumber), `(u, v)` in 3.8 (texture
  coordinates, not random numbers). 3.4 got a worked MIS example (p_light 4, p_bsdf 1 → 16/17).
- Patroni: nothing (reference text only).
- Follow-up (developer: "the headers used to have an overview, now it's just symbols"): no text was lost (the only
  removed line was the replaced §3 index row), but the legends sat between heading and overview → all 31 moved to the
  **end** of their section; the text order is the original again (checked: identical non-blank lines).

## 2026-12-02 – Zorah track researched, Z0–Z10 added to the plan (Claude, asked)
- Developer's goal: path trace NVIDIA's Zorah with meshlets / cluster LOD + geometry streaming, at a reasonable frame
  rate (a challenge). Also asked: what is RTX Mega Geometry and does it belong in the plan; look at the Solis engine
  (VrKosachev/Solis), which brought up the idea.
- Deep research (6 parallel researchers + report): `research/followup_zorah_geometry_streaming.md`, raw notes in
  `research/research_notes/Zorah geometry streaming and meshlets/` (Zorah asset, meshlets/DAG, RT of huge geometry +
  Mega Geometry, streaming/IO, alternatives + learning path, Solis source read at 8a2fbec). Indexed in `research/README.md`.
- Machine facts checked: 31.7 GB RAM (full-Zorah preprocessing needed 45–64 GB in NVIDIA's/zeux's tools → converter
  must be mesh by mesh under a budget), T: 146 GB free (geometry-only v2 fits, textured v1 at ~200 GB doesn't).
- Key findings: Assimp can't read Zorah (`EXT_meshopt_compression`); brute force ≈ 77 GB of BLAS on RDNA 4; only a
  streamed cluster DAG fits; one distance-only "RT cut" for all rays, frozen while accumulating; Microsoft's DXR
  Clustered Geometry + PTLAS **preview** (2026-10-28) is cross-vendor (RX 9000 + all RTX + WARP), so Mega Geometry's
  idea is no longer NVIDIA-only; Solis rasterizes Zorah and its RT skips streamed meshes (design choice).
- **Plan**: new section "Zorah track" in `plan.md`: Z0–Z6 core (retail DXR, both GPUs), Z7 optional DXR clusters +
  PTLAS on an experiment branch ("expected" for the performance goal), Z8 texture streaming (needs disk), Z9 mesh-shader
  raster (only for M8b), Z10 performance pass with targets (9070 XT ≤ 33 ms p95 at 1080p 1 spp 3 bounces, laptop
  ≤ 50 ms). NVAPI Mega Geometry: not in the plan. No tutor entry yet.
- Patroni: roadmap node "Zorah track" + track board with the findings, Mega Geometry explainer, options, Solis, targets,
  and one node per Z milestone.

## 2026-12-03 – M3 step 5 started: round 5a = the environment's importance map (plumbing by Claude)
- **Why:** with the sky on, BSDF sampling finds the sun only by luck (a 0.5° disk = ~1/50,000 of the hemisphere), so
  sky-lit scenes are full of fireflies. Step 5 samples the sky the way step 4 samples lamps: pick a direction ∝ how
  bright the sky is there, shoot a shadow ray, combine with BSDF sampling by MIS (same PowerHeuristic).
- **Design (Claude, explained in chat):** a 512 × 512 equirectangular importance map (u = φ/2π around +y, v = θ/π down
  from +y) built on the GPU **from the cubemap the path tracer already samples**, so the importance map and the radiance
  can't disagree about directions (the `pano_to_cubemap_CS.hlsl` mismatch pitfall no longer exists). Mips = averages of
  4 children → step 5b picks a texel by walking the mips top-down (hierarchical sample warping, Clarberg et al. 2005;
  RTXPT/Falcor do the same), no CPU CDF, no readback.
- **Claude's plumbing:** `env_importance.hlsl` (mip 0: average of 4 × 4 sub-samples per texel, cube mip 1) with the
  `ImportanceWeight(uv)` shell (returns 0); `env_importance_mips.hlsl` (2 × 2 average per level); both added to
  EV-Engine.vcxproj as None items; `EnvImportance` t5 in pt_common.hlsli; ocean_scene: `EnvImportanceRoot` (u0, u1, t3,
  s0), `m_envImportance` R32_FLOAT 512² × 10 mips, graph pass "Env Importance" (runs when `SetEnvironment` set
  `m_envImportanceDirty` or env_importance.hlsl was hot reloaded; UAV barrier between mips), PtDebugRoot::EnvImportance
  (t5) bound in `BindPathTracingResources`, both PT passes Read it, panel line "Env importance map: 512 x 512, built N x".
  All 4 shaders compile with DXC 10.0.26100 (cs_6_6). C++ not built by Claude.
- **TODO(human) 5a** (env_importance.hlsl `ImportanceWeight`): uv → θ, φ → direction (+y up) → radiance from cube mip
  `ImportanceCubeMip` → luminance (Rec. 709) → × sin θ. Checkpoint: Texture Viewer "Env Importance" = the sky in grey,
  top + bottom rows fading to black, the sun the brightest spot; saving the file → "built" count +1.
- Next rounds: 5b `SampleEnvironment` (mip walk + pdf), 5c env NEE + MIS on a miss (+ `EquirectUv` inverse), 5d sun
  disk / point lights (ask SKY now-or-skip). Patroni not updated (another session is using it; owner asked).

## 2026-12-03 – Bokšanský test scenes added + plan change: S0 task 1 → step 6 → new step 6b (RGB glass) (Claude, asked)
- **Scenes** (CC0, https://boksajak.github.io/): Cook-Torrance Watch (original + modern), Whitted Spheres, Walter Globe,
  Cornell Box 2026, downloaded to `EV-Engine/assets/<scene>/` (git-ignored). Per-scene needs + reference settings:
  plan.md "Bokšanský test scenes".
- **Loader findings while getting them to load:** (1) embedded images (data URIs in 4 scenes, `bufferView` images in the
  Cornell box) → Assimp names them `*N` → EV's `LoadTextureFromFile` throws "File not found"; unpacked offline to PNGs
  as a stopgap (scripts were in the session scratchpad), the engine fix (S0 task 4) stays the developer's;
  (2) the `.assbin` cache is used whenever it exists, never re-imported when the `.gltf` changes → stale caches deleted,
  staleness check added to S0 task 4; (3) Cornell's `asset.version` "6.4" → Assimp `DeadlyImportError` → set to "2.0";
  (4) `ImportMaterial` reads `AI_MATKEY_REFRACTI` without `== aiReturn_SUCCESS` (inverted, uninitialised IOR) → S0 7.
- **Plan change (developer agreed):** after step 5 comes **S0 task 1** (glTF emissive strength + factor × emissive
  texture; drop round 3d-1's "emissive texture → ignore colour" rule, which blacks out the Cornell 2026 pendant and the
  watch LEDs; `doubleSided` emitters), then **step 6** (GGX + textures, normal maps now explicit), then **new step 6b**:
  RGB dielectric BSDF (smooth + rough Walter 2007, Fresnel, TIR, η², Beer–Lambert from `KHR_materials_volume`) +
  **delta lobes** (no NEE at a delta vertex, MIS weight 1), then step 7 (RR; glass scenes need 32–48 bounces). M5's water
  will reuse 6b spectrally. S0 gained task 6 (glTF cameras → `recommended_camera`) and task 7 (the REFRACTI fix).
  Optional, ask now-or-skip after 6/6b: anisotropic GGX, sheen, `KHR_materials_specular`, iridescence (→ M4).
- Updated: plan.md (M3 row, S0 row, new section), knowledge.md M3 (Order, Pitfalls, Read). Patroni: S0 board (heading; tasks 1, 4, 5 updated; new tasks 6 cameras
  from files + 7 REFRACTI fix) and M3 board (task 6 text: after S0 task 1, then 6b RGB glass + delta lobes).

## 2026-12-03 – M3 round 5a code passed; round 5b issued (SampleEnvironment + two PT Debug check views)
- **5a review:** `ImportanceWeight` first had `x = cos θ · sin φ` (θ = 0 gave (sin φ, 1, 0); at the horizon (0, 0, sin φ)).
  Fixed by the developer to `sin θ · cos φ`; the other 4 points (u → φ, v → θ from +y, cube mip 1, Rec. 709, × sin θ)
  were right first time. Lesson: test any sphere formula at the pole + its length. A wrong map would only have added
  noise (the pdf comes from the same map), so no image would ever have shown it. Image checkpoint still owed (needs
  the one OceanRenderer rebuild; the map is under Render Graph → Resources → "Env Importance" → View, not under
  Passes, since that pass only runs in frames that rebuild the map).
- **Claude, for 5b:** `pt_common.hlsli` gained `EnvImportanceSize`/`EnvImportanceTopMip` (9), `Luminance`,
  `EquirectDirection(uv)` (the developer's 5a formula moved into one shared place; env_importance.hlsl calls it),
  `struct EnvSample { direction; pdf (per sr) }` and the `SampleEnvironment(float2 xi)` shell with the TODO(human).
  `xi` is a parameter so `pt_debug.hlsl` can feed it the screen uv: new views 9 "Env warp (M3 5b)" (sky at the sampled
  direction: bright parts get screen area ∝ weight) and 10 "Env pdf check (M3 5b)" (Y / (pdf · 2π² · w̄) ≈ 1 → green;
  catches a wrong pdf formula, not a wrong walk frequency: that's what the warp view is for). Names added to
  `g_ptDebugViews` in ocean_scene.cpp. All four shaders DXC-checked (cs_6_6); C++ not built.
- **TODO(human) 5b:** w̄ from mip 9 (0 → pdf 0) → mip walk 9 levels (column with xi.x, row with xi.y, rescale) → uv →
  `EquirectDirection` + `pdf = w_i / (w̄ · 2π² · sin θ)`.
- Patroni: S9 ④ task card = round 5b + "My mistakes · step 5" card (the 5a bug); new F0 board "Angles: sin, cos +
  directions on a sphere" on the M3 hub (developer asked: trig refresher, unit circle → side view (cos θ height, sin θ
  ring radius) → top view → three.js 3D view + GLSL map shader on shared u/v dials → poles → traps → inverse with
  atan2; 🔍 deep dives; F0.1–F0.6 + answer key).

## 2026-12-04 – Work-in-progress push so the laptop has it (cleanup owed)
- Pushed on the developer's request, to carry on from the laptop: M3 round 5a (importance map) + the open round 5b
  task (`SampleEnvironment` with its `TODO(human)` in `pt_common.hlsli`), the env importance shaders, PT Debug views
  9–10, the Zorah track docs and research, the Unifluids write-up, the 5a briefing. `EV-Engine/imgui.ini` stays out.
- **CLEANUP OWED before the next push:** the developer asked to keep the explanation comments for now. The usual
  pre-push cleanup was skipped, so cut the comments of finished tasks (5a and older) to a minimum then. Keep source
  attributions, the `TODO(human)` of 5b (still open) and its guide comments until 5b passes review.
- Laptop note: the developer moves the laptop's projects to `C:\Projects` (so EV at `C:\Projects\DX12\EV`). The
  Patroni MCP server there was configured for `C:\Buas\DX12\EV` only, so it needs adding again for the new path.

## 2026-12-04 – M3 round 5b done (SampleEnvironment) + the owed comment cleanup
- **5b (developer, reviewed):** `SampleEnvironment` in `pt_common.hlsli`: w̄ from mip 9 (≈ 0 → pdf 0), mip walk from
  mip 8 down to 0 (column ∝ (wA + wC) with xi.x, row inside it with xi.y, both rescaled to [0, 1)), what is left of xi
  = a uniform point inside the texel → uv → `EquirectDirection`, `pdf = w_i / (w̄ · 2π² · sin θ)` (sin θ ≈ 0 → pdf 0).
- **Cleanup (Claude), the one owed since the WIP push:** `TODO(human)` + guide comments removed; comments of 5a + 5b
  cut to one-liners in `pt_common.hlsli`, `pt_debug.hlsl`, `env_importance.hlsl`, `env_importance_mips.hlsl`,
  `ocean_scene.h/.cpp`; PT Debug view names now "Env warp" / "Env pdf check". Source lines added at
  `SampleEnvironment` (Clarberg et al. 2005 hierarchical sample warping; pbr-book 4ed "Image Infinite Lights" for the
  pdf), both listed on the Resources board ("Sources used in EV's code"). All four PT shaders DXC-clean (cs_6_6);
  C++ not built by Claude.
- Still owed: the 5a image checkpoint; S9 / M3 boards for 5b. Next: 5c env NEE + MIS (`SkyOff` → false).

## 2026-12-05 – M3 5a + 5b checks passed; round 5c-1 issued (EnvironmentPdf)
- **Checks (developer, laptop, after one OceanRenderer rebuild):** Texture Viewer "Env Importance" (sky in grey, poles
  fading to black, sun brightest), PT Debug "Env warp" (bright sky gets screen area) and "Env pdf check" (green): all
  as predicted. 5a's image checkpoint is no longer owed.
- **Step 5c split in two rounds:** 5c-1 = `EnvironmentPdf(direction)` (inverse of `EquirectDirection` + the same pdf
  formula; the miss branch needs it for MIS), 5c-2 = env NEE at every hit (`PowerHeuristic(envPdf, cos/π)`, shadow ray
  to infinity) + the miss weight `PowerHeuristic(bsdfPdf, envPdf)` after bounce 0, `SkyOff` → false, A/B + furnace.
- **Claude's plumbing (5c-1):** `EnvironmentPdf` shell (returns 0) in `pt_common.hlsli` with the `TODO(human)`; PT Debug
  view 11 "Env pdf round trip" (`SampleEnvironment(uv)` → ratio `EnvironmentPdf(direction) / pdf` → green within 2 %,
  red too small, blue too big; whole screen red until written); name added to `g_ptDebugViews` (C++ change → needs a
  rebuild for the combo entry). pt_debug, path_tracer, env_importance compile with DXC 10.0.26100 (cs_6_6).
- **Developer asked** why atan2, which argument order, and how to decide sin vs cos → F0 board extended (Patroni was
  down at first): steps 13–16 (atan's lost half + graph, DXC's atan2 expansion, the order recipe, an interactive top-view
  explorer with atan / swapped-order ghosts, the sin-or-cos recipe + inverse ranges, a worked inverse with edge cases +
  wrap graph), practice ⑤b (F0.Q7–Q10, F0.7–F0.12) + answers on the F0 answer key, 2 check-yourself ticks.
- **Finding (checked in DXIL):** DXC expands `atan2(y, x)` into `atan(y / x)` + 4 `select`s; `x == 0 && y >= 0` → +π/2,
  so HLSL `atan2(0, 0)` = **+π/2** (C++/JS: 0). F0 step 12 said 0 → corrected. Harmless at the poles (sin θ guard).

## 2026-12-06 – M3 round 5c-1 DONE (EnvironmentPdf)
- **Result (developer, laptop):** PT Debug view 11 "Env pdf round trip" all green; one column bottom-left with a red
  dot followed by a blue one (≤ 5 px) = a sample on a texel edge rounding into the neighbour (darker → red, brighter
  → blue), as predicted in the view's comment.
- **Review rounds (6):** (1) rebuilt the direction from undefined `x, y` with a bare `( , , )` = HLSL's comma operator
  (gives only the last value) — the input already is the direction; (2) `u = (atan2/π + 1)·0.5` lands in [0, 1] but
  shifts φ by half a turn (+x → u 0.5): an inverse must undo the forward mapping, not just hit its range; (3) `acos`
  of `normalize(dir.y)` (normalize of a scalar = ±1) → `clamp(…, −1, 1)`; (4) `atan2 / 2.0 * Pi` = (a/2)·π, same
  precedence trap as 4d's `cosL / d2 * pdfA`, and no wrap of negative φ; (5) `phi = phi < 0 ? phi += 2π : phi` —
  correct under HLSL 2021 (EV's DXC has no `-HV`), fragile under 2018 where `?:` evaluates both sides → `phi + 2π`;
  (6) `sin(v)` with v in uv units instead of sin(π·v) (would have shown blue top, red bottom).
- **Developer asked:** why `atan2(z, x)` not `(x, z)` (order = sin side, cos side, read off `EquirectDirection`), and
  why atan2 at all rather than acos/asin (one-argument inverses cover half a circle and keep the sin θ factor; atan2
  uses the ratio + both signs → full 360°; θ can use acos because it only spans 0…π).
- **Claude:** TODO + instruction comments removed, one comment line on the atan2 order + wrap kept; `pt_debug.hlsl`
  and `path_tracer.hlsl` DXC-clean (10.0.26100, cs_6_6).
- Next: round 5c-2 = env NEE at every hit + miss-branch MIS weight, `SkyOff` → false, A/B + furnace.
- **Committed + pushed** `192db43` (imgui.ini left out).

## 2026-12-06 – M3 round 5c-2a issued (env NEE)
- **5c-2 split in two** (like 4c → 4d): 5c-2a = env NEE at every hit (MIS-weighted on the NEE side only), 5c-2b = the
  miss-branch weight `PowerHeuristic(bsdfPdf, EnvironmentPdf(dir))` after bounce 0. Between them the sky is counted
  twice on purpose → prediction: the white furnace turns BRIGHTER after 2a and vanishes again after 2b.
- **Claude's plumbing:** `IsVisibleDirection(from, direction)` in `pt_common.hlsli` (shadow ray to TMax 1e30, same
  flags as `IsVisible`); `UseEnvNee` const in `path_tracer.hlsl` (A/B switch; env NEE also runs in the furnace, since
  the furnace sky is a light and checks the weights); empty `if (UseEnvNee && !SkyOff)` block with the
  `TODO(human)` under the lamp NEE. `SkyOff` was already false. path_tracer + pt_debug DXC-clean (cs_6_6). Shader-only
  change → hot reload, no rebuild.
- **Patroni:** S9 task card → 5c-2a; S9 section "5c-2 · The sky in MIS" (two-strategy diagram, lamp-vs-sky NEE table,
  🔮 P1–P4, S9.7 + answers on the S9 answer key).

## 2026-12-06 – M3 round 5c-2a DONE (env NEE); round 5c-2b issued (miss weight)
- **Result (developer):** white furnace BRIGHTER than the background = prediction P1 (the sky is counted twice: the
  NEE share + the full miss term). DXC clean, no truncation warnings.
- **Review rounds (3):** (1) asked what f · L · cos / pdf is (named it `what`) → the one-sample MC estimate of the
  sky's direct light at this surface (`skyEstimate`); empty `if`s as "add nothing" (the add line still ran: negative
  light below the surface, sky through walls) → one `if (pdf > 0 && cos > 0 && IsVisibleDirection(…))`;
  `RandomFloat(rng1)` with a float as the `inout uint` state → constant second number for every pixel + billions
  written back into rng1 (compiles silently); `float` for albedo/π, L and the estimate = red channel only (DXC
  truncation warnings); (2) L + estimate still `float`; (3) ✓.
- **Claude:** 2a TODO removed (one comment line kept: per-sr pdf, no aim point). 5c-2b `TODO(human)` in the miss
  branch: weight 1 at bounce 0 or env NEE off, else `PowerHeuristic(bsdfPdf, EnvironmentPdf(ray.Direction))`.
  Checkpoint: furnace vanishes again; then A/B `UseEnvNee` by Claude. S9: 5c-2a mistakes card, task card → 5c-2b.

## 2026-12-06 – M3 round 5c-2b DONE (miss weight) → step 5c done; furnace + A/B by Claude
- **Review rounds (3):** (1) weight-1 condition `!UseEnvNee && SkyOff`: the negation of `UseEnvNee && !SkyOff` must
  flip the `&&` too (De Morgan) → with env NEE OFF the sky would still get only its w_bsdf share (too dark), invisible
  in the furnace with env NEE on; (2) developer confused about what the condition means → explained as one question
  ("did env NEE run at the hit before this ray?"; any reason to skip = `||`), offered one shared `EnvNeeOn` const;
  (3) ✓ `bounce == 0 || !UseEnvNee || SkyOff` (De Morgan form, no shared const).
- **Furnace (Claude, laptop, Release, Cornell box, MaxBounces 64 TEMP; 8-bit screen values, background 180.0):**
  env NEE on: walls 179.48–179.55; env NEE off: 179.41–179.96 → the box vanishes in both (≤ 0.33 %). At
  MaxBounces 8 the inside stays darker (the 3c bounce-cap effect, not an MIS bug). Before 5c-2b the developer saw
  the furnace brighter (sky counted twice), as predicted.
- **A/B real sky (sky4k, Cornell box, MaxBounces 8):** converged means (env NEE off 18,239 spp vs on 9,721 spp) agree
  within 0.03 of 255 in every region (back wall, floor, red wall, small box, sky) → unbiased. Noise at low spp: small
  box front std 6.08 @ 71 spp (off) vs 6.24 @ 51 spp (on) ≈ 13 % less noise per sample with env NEE; per second
  env NEE is slower here: **~1.9× cost per sample** (405 vs 216 spp/s at 1852×941; extra shadow ray + 9-level walk).
  The Cornell box is a weak test for env NEE (sky only enters through the open front, sky4k's sun is low and behind
  clouds) → the noise win needs an open scene with a bright sun (S0 / 5d).
- **Screenshots:** `C:\Projects\DX12\Resources\Screenshots\PathTracing\Cornell\` (laptop): `cornell_envnee_off_71spp`,
  `cornell_envnee_on_51spp`, `cornell_envnee_off_18k`, `cornell_envnee_on_9.7k`, `furnace_64b_envnee_on/off`.
- Capture helper: scratchpad `evcap.ps1` (start/termhide/click/dclick/resetshot/stats/close). Default scene has no
  meshes in the TLAS (the ocean isn't traced yet) → File > Open Scene > `scenes/cornellBox.evscene`. Esc = Exit in EV.
- **Claude:** TODO removed, one comment on the weight + the De Morgan line kept; DXC clean; highlights cleared.
- Next: 5d sun disk + point lights (first decide: sky4k contains a sun → "sun counted twice" pitfall, knowledge.md
  §3.8 bullet 3), plus an open test scene for env NEE noise.

## 2026-12-06 – M3 step 5d planned; round 5d-1 issued (sun cone sampling)
- **Decision (sun counted twice?):** Claude scanned `assets/sky4k.hdr` (4096 × 2048): brightest texel luminance 46.2 at
  4.6° elevation, texels > 20 hold 0.0 % of the sky's power; a real sun in an HDR is 10⁴–10⁵ → sky4k has **no sun**, so
  the analytic sun disk counts nothing twice. For a puresky HDR with a sun in it: untick "Sun disk" (clamping the
  sun's pixels out of the map stays an option). Scanner: scratchpad `hdrsun.py` (pure Python, no numpy on the laptop).
- **5d split:** 5d-1 `SampleSun(xi)` (uniform cone, pdf 1/Ω) → 5d-2 sun NEE + its MIS weight in the miss branch (the
  sun as its own light next to the env map: L = L_sky + L_sun, each with its own pair of strategies) → 5d-3 point
  lights (delta: NEE only, weight 1; needs a root SRV, the constants are full) → an open sun-lit test scene.
- **Plumbing (Claude):** cbuffer +32 bytes (`SunDirection`, `SunCosThetaMax`, `SunRadiance`, padding; 192 bytes =
  48 root DWORDs, signature now 60 of 64); `Ocean::GetPtSunConstants` (direction = +Position of the Directional
  Light, L = colour · E / Ω with Ω from the same float cos θ_max the shader tests; 1 − cos θ_max is exact in float,
  Sterbenz); Path Tracing panel: "Sun disk", "Sun radius (deg)" (0.2666), "Sun irradiance" (5); sun values in the
  reset snapshot; PT Debug view 12 "Sun cone check" (unit length, inside the cone, pdf · Ω = 1, green gradient =
  angle / θ_max). DXC clean (`path_tracer`, `pt_debug`). **C++ changed → rebuild OceanRenderer in VS.**
- **TODO(human) 5d-1:** `SampleSun(float2 xi)` in pt_common.hlsli. Patroni: S9 section "5d · The sun disk" (math,
  √ graph, predictions P1–P3, S9.8).

## 2026-12-06 – M3 round 5d-1 DONE (`SampleSun`, uniform cone) → verified by Claude
- **Developer asked for more guidance** (low-focus day) → Claude built a stepper board "5d-1 · SampleSun, one small
  step at a time" (9 steps, a hand check per step, a colour → step troubleshooting card) linked from S9.
- **Review rounds (3):** (1) first try before the stepper: `xi` fed through `RandomFloat` (a uint-seed hash, not a
  0…1 value), `cos(ξπ)` (whole sphere, uniform in θ not in solid angle), float2 direction with `sin(ξ)` /
  `sin φ · sin φ`, no world step, result never written (view 12 stays purple); pdf line already right;
  (2) after the stepper: everything right except `cosTheta = (1 − ξ1)(1 − cos θ_max)` = only the "distance moved",
  never starting at 1 (ξ1 = 0 → 1e-5 → θ ≈ 90°, all red); explained with cos θ_max = 0.9 table (1.0 → 0.9);
  (3) ✓ `1 − ξ1 (1 − cos θ_max)`.
- **Verify (Claude, laptop, Release, Cornell box loaded so the TLAS exists – view 12 needs a TLAS to run):** radius
  0.2666° all green (banded near the centre, acos in float, as predicted); 10° all green, smooth √ξ1 ramp along x,
  constant along y (φ); Sun disk off → flat purple (114, 0, 114) everywhere. No red / yellow / blue pixels.
- **Screenshots:** `C:\Projects\DX12\Resources\Screenshots\PathTracing\Sun\` `sun_cone_check_0.27deg`,
  `sun_cone_check_10deg`, `sun_cone_check_off`.
- **Claude:** TODO + commented-out first try removed, one comment on the cos θ line; DXC clean; highlights cleared
  for both shaders.
- Next: 5d-2 sun NEE + its MIS weight in the miss branch.
## 2026-12-06 – 5d-1 committed + pushed 1bac84d; round 5d-2a issued (sun NEE, weight 1)
- Before the push: view 12 / GetPtSunConstants comments cut to a minimum; EV highlights cleared.
- **Owner's note after 5d-1:** struggled a lot; not yet confident with cos θ / sin θ logic or deriving a pdf → practice
  added to the F0 board (steps 17–20 "a cone + its pdf", exercises F0.Q11–Q13 + F0.13–F0.17, ⑥b checks, answer key
  "Cones + pdfs"); the owner practises later during an F0 review, progress goes on.
- **5d-2 split:** 2a = sun NEE with weight 1 (the miss branch can't find the sun yet, so NEE is its only strategy →
  already the right image); 2b = the miss branch finds the disk + MIS on both sides (PowerHeuristic(bsdfPdf, 1/Ω),
  camera ray weight 1).
- **Decided:** the sun is off in the white furnace and with SkyOff (SkyOff = no light from outside at all).
- **Plumbing (Claude):** `UseSunNee` const + the `if (UseSunNee && !WhiteFurnace && !SkyOff)` block under env NEE;
  TODO(human) 5d-2a inside it. DXC clean, hot reload only (no C++ change).
- **Test setup:** Cornell box opens towards −z (camera at z = −17); default sun is at +z → set the Directional Light
  Position ≈ (−100, 150, −300). Predictions P4–P7 on S9 (patch + sharp shadows; UseSunNee off → gone; radius 5° →
  same brightness, softer edges since f·L·cos/p = f·E·cos; no visible disk for the camera until 2b).
- Patroni: S9 section "5d-2a" at 1740,9320 + stepper board "5d-2a · Sun NEE, one small step at a time" (7 steps).
## 2026-12-06 – M3 round 5d-2a DONE (sun NEE, weight 1) → verified by Claude
- **Review rounds (2):** (1) `float f = albedo / Pi;` (float3 → float keeps only red: red wall would reflect the sun
  grey, green wall near black; the same slip as 5c-2a); (2) ✓ `float3 f`. Everything else right first time (fresh
  rng, the 3 tests, L = SunRadiance, ÷ pdf, added before `throughput *= albedo`, no weight).
- **Verify (Claude, laptop, Release, Cornell box, Directional Light Position (−100, 150, −300) via Window > Light
  Parameters):** P4 sunlit floor/green wall + sharp block shadows; P5 `UseSunNee = false` → sun gone (lit floor
  185 → 105 of 255); P6 radius 5° → soft edges, same brightness (194 vs 190.5, ≈ 2 %: f·L·cos/p = f·E·cos).
- **Screenshots:** `Resources/Screenshots/PathTracing/Sun/cornell_sun_nee_0.27deg`, `_off`, `_5deg`.
- **Claude:** TODO removed; DXC clean; highlights cleared for path_tracer.hlsl.
## 2026-12-06 – round 5d-2b issued (the sun in the miss branch + MIS on both sides)
- **TODO(human) 5d-2b** at the end of the miss branch (after the sky): disk test (dot(dir, SunDirection) ≥
  SunCosThetaMax, off in furnace / SkyOff), weight 1 at bounce 0 or `!UseSunNee`, else PowerHeuristic(bsdfPdf, 1/Ω);
  add throughput · SunRadiance · w; plus × PowerHeuristic(sunSample.pdf, cos/π) on the sun NEE side. The disk test is
  a cos comparison on purpose (practice for the angle weak spot).
- **Numbers for the predictions:** real sun p_sun ≈ 14,700 → bounce-ray weight ≈ 5e-10 (NEE does all the work); 5° →
  Ω = 0.0239, p = 41.8, w_bsdf ≈ 5e-5; 30° → Ω = 0.842, p = 1.19, w_bsdf ≈ 0.06 (only there would a missing NEE
  weight show, ≈ 6 % too bright). Camera sees the disk ≈ 11 px wide at 45° FOV.
- Patroni: S9 section "5d-2b" at 1740,10640 (P8–P11, S9.10, sky-vs-sun table) + stepper board (7 steps).
## 2026-12-06 – M3 round 5d-2b DONE (the sun in the miss branch + MIS) → verified by Claude
- **Review rounds (owner did the 7-step stepper, one step at a time):** `cos(dot(dir, SunDirection))` (the dot already
  is cos θ); `SkyOff` without `!`; weight-1 case without `!UseSunNee` (sun NEE off → the bounce ray's sun gets
  MIS-weighted with no partner = too dark); called `SampleSun` only for its pdf (a uniform cone's pdf is the constant
  1/Ω); NEE side copied the miss side's `PowerHeuristic(bsdfPdf, 1/Ω)` (own pdf goes first, and `bsdfPdf` is the
  previous bounce's) → final `PowerHeuristic(1/Ω, cosSurface/π)`.
- **Verify (Claude, laptop, Release, Cornell box, Directional Light Position (−100, 150, −300)):** P8 sun patch as in
  2a; P9 the camera sees the disk (sun moved to (−150, 60, 300) to get it in view; the camera pitches ≈ 4° down);
  P10 radius 20°, sun NEE on (4,723 spp) vs `UseSunNee = false` (19,671 spp): six region means all within 0.15 of
  255 (tall block 190.28 / 190.23, red wall R 133.42 / 133.27, floor R 172.69 / 172.58) → the two weights sum to 1.
- **Test gotcha:** the capture helper's "Reset accumulation" click landed on the Sun disk checkbox in this panel
  layout, so a first OFF run had the sun switched off (numbers = 2a's "sun off"); redone with the box ticked.
- **Screenshots:** `Resources/Screenshots/PathTracing/Sun/cornell_sun_disk_visible`, `cornell_sun_mis_20deg_nee_on`,
  `cornell_sun_mis_20deg_bsdf_only`.
- **Claude:** TODO removed; `UseSunNee` restored to true after the A/B. Highlights cleared for path_tracer.hlsl.
- Next: 5d-3 point lights (I / d², weight 1), then an open sun-lit scene, then "now or skip?" for the SKY milestone.
## 2026-12-06 – 5d-2 committed + pushed 5c13ac2; round 5d-3 issued (point lights)
- **Plumbing (Claude, C++ → VS build needed):** the path tracer gets its own point lights (the raster's `m_pointLights`
  stay separate): `Ocean::m_ptPointLights` + Path Tracing panel ("Add point light": enabled, position, colour,
  intensity, Remove; a new light starts at (−0.15, 5.0, −12.9) = the middle of the Cornell box, 1.09 above the floor);
  `GetPtPointLights` (enabled only, I = colour × intensity); root SRV t6 `StructuredBuffer<PointLight>` (32 B: position,
  pad, intensity, pad; root signature 60 → 62 of 64 DWORDs); `PointLightCount` in the cbuffer's old padding (size stays
  192 B); point lights in `PtSceneSnapshot` (any change resets the accumulation).
- **Shader skeleton:** `if (!WhiteFurnace) for (lightIndex < PointLightCount) { PointLight pointLight = …; TODO(human) }`
  after sun NEE. Decided: one shadow ray to EVERY point light (few lights, no random pick, no random numbers); weight 1
  (a delta light: no bounce ray can hit it); stays on with SkyOff (inside the scene, like the lamp). DXC clean.
- **Units:** I in W/sr; equal power to the ceiling lamp (Φ = π·L·A ≈ 9.6 → I = Φ/4π) at intensity ≈ 0.76.
- Patroni: S9 section "5d-3" at 1740,12040 (what + why, P12–P15, S9.11, lamp/sun/point table) + stepper board
  (7 steps); Resources ▶ NOW = 5d-3 + checklist rows for 5d-1 (F0 practice), knowledge §3.3, pbr-book §12.1.
- **Owner's request:** the point-light UI belongs in Light Parameters → moved there (CollapsingHeader "Point Lights
  (path tracer only)"); Window > Light Parameters.
## 2026-12-06 – M3 round 5d-3 DONE (point lights) → verified by Claude
- **Review rounds (3):** (1) shadow ray with `IsVisibleDirection` (copied from the sun block: runs past the light and
  hits the ceiling → always blocked) + `float3 radiance = …` inside the `if` hid the path's `radiance` (the light was
  added to a local); (2) `IsVisible(…, pointLight.position)` ✓, but the rename went to both sides of `+=`
  (`lightRadiance += … * lightRadiance`); (3) ✓ `radiance += throughput * lambert * lightRadiance`. Right first time:
  vector direction, d² before normalize, cos > 0 skip, float3 f, no pdf, no MIS. Naming tip given (E / irradiance,
  cosSurface), left as is.
- **Verify (Claude, laptop, Release built 20:19 = before the UI move, shader hot-reloaded; the owner's running EV):**
  P13 no dot at the light; P12 sharp-edged lit areas. **Same-E test** (I/d² = 0.8 for both, white light at x 0.42 so
  its wall spot is visible): I 0.05 at 0.25 from the back wall vs I 0.2 at 0.5 → spot centre 136.4 vs 140.1 of 255
  (≈ equal; +3 % = 4× power → more bounce light); off the centre B is clearly brighter (116 vs 127, green wall G 93 vs
  109). Back wall at world z ≈ −11.84 (OBJ z flipped on load).
- **Screenshots:** `Resources/Screenshots/PathTracing/PointLights/cornell_point_I0.05_d0.25`, `_I0.2_d0.5`,
  `cornell_point_blue_owner` (the owner's own blue light, I 5).
- **Claude:** TODO removed; DXC clean; owner's light settings restored after the test; highlights cleared.
- Next: an open sun-lit scene, then "now or skip?" for the SKY milestone.
## 2026-12-06 – SKY milestone: "Do SKY now" (developer) + round SKY-1a issued (the medium)
- **Decision:** asked now-or-skip after 5d-3 → **SKY now** (sky4k's bright area and the aimable sun disk don't match;
  a physical sky fixes that for raster + PT). The open sun-lit closing check of step 5 moves to after SKY-4 (then the
  sky and the sun agree). Then back to M3: S0 task 1 → 6 → 6b → 7.
- **Old branch:** `origin/atmosphere-scatter` = one stub commit (AtmospherePSO + a 56-line ray–sphere test shader) on
  a base from before the render graph → not merged; the developer's `RaySphereIntersect` moved into
  `sky_common.hlsli` unchanged. Built on `path-tracing`.
- **Values checked** against Hillaire's reference code (SetupEarthAtmosphere, RenderSkyCommon.hlsl): km units,
  radii 6360 / 6460, Rayleigh (5.802, 13.558, 33.1)·10⁻³/km H 8, Mie σs 3.996·10⁻³ σt 4.44·10⁻³ H 1.2 g 0.8, ozone
  (0.65, 1.881, 0.085)·10⁻³ tent 10–25–40 km, transmittance LUT 256×64 with Bruneton's mapping (ported verbatim).
- **Plumbing (Claude, C++ → VS build):** ShaderLibrary also searches `EV-Engine/shaders/sky`; `sky_common.hlsli`
  (constants, `MediumSample`, `RaySphereIntersect`, `UvToTransmittanceLutParams` / `TransmittanceLutParamsToUv`);
  `sky_transmittance.hlsl` (for 1a: a density check view, R/G/B = Rayleigh/Mie/ozone density per row);
  `m_skyTransmittanceLut` 256×64 RGBA32F + pass "Sky Transmittance LUT" (rebuilt on shader save; kept by the graph
  because it writes an imported texture). DXC clean.
- **TODO(human) SKY-1a:** `SampleMedium(h)` in `sky_common.hlsli`. Docs: plan.md "SKY milestone steps" (SKY-1a … 6),
  knowledge.md §10 "SKY" tutor entry.

## 2026-12-07 – SKY-1a DONE (the medium, `SampleMedium`) → passed after 3 rounds (laptop)
- **Sources (developer's request):** every constant in `sky_common.hlsli` now names its source with a clickable
  permalink: [H] Hillaire 2020 paper §4 + Table 1 (PDF p. 3) + reference code `SetupEarthAtmosphere`, [B17] Bruneton
  2017 `demo.cc` / `constants.h` / `GetLayerDensity`, [B08] (values not checked). Checked against the files themselves.
  **Finding:** Hillaire's Table 1 prints Mie absorption 4.40·10⁻⁶ /m; his code and Bruneton's give 0.444·10⁻⁶ /m
  (extinction 4.44 − scattering 3.996). EV follows the code (paper-notes).
- **Teaching change (developer):** the SKY-1a stepper board was reshaped to read, then reason, then build: deep links to the
  exact sections, Reason questions without answers, and a concrete Build spec (variables, types, inputs, expected result).
- **Rounds:** (1) densities + ozone tent right (the tent from both named constants, no hand-typed 2/3 and 8/3), but the
  Mie term of `extinction` used Mie *scattering*, so absorption missing; the check view could not show it (the blue channel went
  NEGATIVE near the ground, the viewer shows that as black, and ozone is 0 there anyway). (2) added absorption as
  `MieExtinction − mieScatter`: a ground value minus a value at height h, so the Mie extinction became constant with
  height (right only at h = 0). (3) `(MieExtinction · densityMie) − mieScatter` ✓.
- **Verify (Claude):** DXC cs_6_6 clean; a Python copy of `SampleMedium` matches Hillaire §4's formulas
  (exp(−h/8), exp(−h/1.2), max(0, 1 − |h − 25|/15)) at 10 heights 0–100 km to 1.7·10⁻¹⁸. Extinction at the ground
  = (0.010242, 0.017998, 0.037540) /km. EV itself not run by Claude (the developer looked at the check view).
- TODO + guide comment removed, highlights cleared for `sky_common.hlsli`. Committed + pushed 4206c61.

## 2026-12-07 – SKY-1b issued (the transmittance march)
- **Skeleton (Claude, shader only, hot reload):** `sky_transmittance.hlsl` no longer writes the density check view;
  `main` writes `TransmittanceToTop(viewHeight, viewZenithCos)`, which returns 1 (white LUT) until done.
  `TransmittanceSteps = 40` (Hillaire `RenderTransmittanceLutPS`, sources + permalinks in the header). DXC clean.
- **TODO(human) SKY-1b:** in `TransmittanceToTop`: the ray (origin on +y at viewHeight, unit direction with
  y = viewZenithCos), its length to the top (`RaySphereIntersect` with `TopRadius`), the march (τ = Σ σt(h)·dt, h from
  the GROUND = length(point) − BottomRadius), then T = exp(−τ).
- Patroni: SKY-1b board (read, reason, build; node on the SKY-1 board next to 1a), Resources ▶ NOW + 3 checklist rows.
  Highlights step "SKY / SKY-1b – Transmittance march".
- **Verify after the review (Claude):** a Python copy of the march vs the exact integral; straight up from the ground
  ≈ (0.940, 0.868, 0.762); the LUT white at the bottom rows, red to black toward the horizon column.

## 2026-12-07 – SKY-1b DONE (the transmittance march) → passed (laptop)
- **Help at step 3 (developer asked):** step 2 had two slips. The origin was `BottomRadius + viewHeight` (viewHeight is
  already from the centre: SKY-1a's ground-vs-centre mix in reverse), and the direction was `(0, μ, 0)`, which is not unit length, while
  `RaySphereIntersect` assumes a = 1. Explained with the unit-circle picture (y = cos θ, x² + y² = 1); fixed by the developer.
- **Result:** origin (0, viewHeight, 0), direction (√(1 − μ²), μ, 0), length = `.y` of `RaySphereIntersect` with
  TopRadius, 40 equal segments sampled at the MIDPOINT, h = length(p) − BottomRadius, T = exp(−τ). DXC clean.
- **Verify (Claude):** Python copy of the mapping + march at 9 texels vs a 20 000-step integral: max |ΔT| = 0.0028
  (ground, straight up: 0.940 / 0.866 / 0.760 vs 0.939 / 0.865 / 0.758; ground, horizon: 0.099 / 0.0085 / 0.00002).
  Where to sample in a segment (zenith τ_R, exact 0.0615): start 0.0765 (+24 %), Hillaire's 0.3 0.0657 (+7 %),
  midpoint 0.0605 (−1.6 %); with equal steps the midpoint rule wins (Hillaire's 0.3 is tuned for his t² spacing).
- **Correction to the board:** the bottom rows (≈ 100 km) are NOT white across the whole width: the right column
  there looks DOWN (μ ≈ −0.17) through the whole atmosphere to the horizon point (T ≈ 0.017 red). Fixed on the SKY-1b board.
- TODO removed, comments cut to a header + one line on the midpoint choice, highlights cleared. UNCOMMITTED.
  Next: SKY-2 (multiple scattering LUT).
- Comments trimmed further on request (short Sources block + one line per constant group; derivations moved to
  paper-notes.md). Committed + pushed d8e8dc7.

## 2026-12-07 – SKY-2 started: round SKY-2a issued (64 directions over the sphere)
- **Split (Claude):** 2a uniform sphere directions (the developer's weak spot: cos θ / sin θ + deriving a pdf),
  2b the march per direction (L₂ + f_ms, Hillaire eq. 5–8), 2c Ψ_ms = L₂ / (1 − f_ms) + an energy check.
- **Plumbing (Claude, C++: VS Release build needed):** `ocean_scene.cpp` `SkyMultiScatRoot` (u0 output, t0 transmittance
  LUT) + static linear-clamp sampler s0, `g_skyMultiScatLutSize = 32`, texture "Sky Multiple Scattering LUT" 32×32
  RGBA32F, pass after the transmittance pass (`.Read(skyTransmittance)`, `Dispatch(32, 32, 1)`), rebuilt when its shader
  is saved or the transmittance LUT is rebuilt (`m_skyMultiScatDirty`). Members in `ocean_scene.h`.
- **Shader (Claude):** `shaders/sky/sky_multiscattering.hlsl`: `numthreads(1, 1, 64)`, one group per texel, groupshared
  tree sum 64 to 1 (Hillaire `NewMultiScattCS` unrolls it; here a loop). 2a check view: R = |mean d|, G = mean |d|²,
  B = mean d.y². `sky_common.hlsli`: `MultiScatLutSize = 32`, `SkyPi` (own name: pt_common.hlsli has `Pi`). DXC clean.
- **Decision:** EV keeps +y as the pole (as SKY-1b and M3 5a); Hillaire uses +z. Cell centres (i + 0.5)/8 like Hillaire.
- **Expected (Python, by Claude):** uniform cos θ = 1 − 2v gives (0, 1, 0.328125); θ = π·v gives (0, 1, 0.5).
- **TODO(human) SKY-2a:** `SphereSampleDirection(sampleIndex)`: index to cell (i, j), to (u, v), to φ and cos θ / sin θ,
  to a unit vector with y = up. Boards: SKY-2 course board (hub node) + SKY-2a read/reason/build board; Resources
  ▶ NOW + 4 checklist rows + a [H] NewMultiScattCS source card. Readings: pbr-book 3ed 13.6.1, MathWorld Sphere Point
  Picking (θ/φ names swapped there), Hillaire lines 448–463 (links checked 2026-12-07).

## 2026-12-07 – SKY-2a DONE (64 sphere directions) → passed first try (laptop)
- **What** (developer): `i = index % 8`, `j = index / 8`, cell centre + 0.5, φ = 2π·u/8, cos θ = 1 − 2·v/8,
  sin θ = √(1 − cos²θ), `float3(sinθ cos φ, cosθ, sinθ sin φ)`: uniform per solid angle, +y pole, no `acos`.
- **Verify (Claude):** DXC clean; Python copy: R = |mean d| = 5·10⁻¹⁷, G = 1, B = 0.328125 (θ = πv would give 0.5);
  lengths 1 ± 2·10⁻¹⁶; each cell 4π/64 = 0.19635 sr. |cos θ| ≤ 0.875 so the sqrt can't go negative (no clamp needed).
- **Naming point (not blocking):** `u`, `v` hold 0.5 … 7.5 (grid units) and the / 8 comes later, so they are not the
  (0, 1) fractions their names suggest. Developer's choice whether to move the / 8 up.
- Owed by the developer: step 2–5 answers + SKY2.3 (not in the review message).
- TODO removed, highlights cleared for `sky_multiscattering.hlsl`. Patroni: SKY-2a ticks, ④ status + mistakes card,
  SKY milestone struggle card (2254, 1010). UNCOMMITTED. Next: SKY-2b (the march per direction: L₂ + f_ms).
- Developer skipped the step answers + predictions ("lets skip the predictions"); the 2b board has no predict step.

## 2026-12-07 – SKY-2b issued (the march per direction: L₂ + f_ms)
- **Skeleton (Claude, shader only):** `main` maps the texel to the sun direction (x = cos zenith, sun in the xy plane)
  and the height (sub-uv so the first/last texel centres hit the range ends, [H] `fromSubUvsToUnit`), marches
  `IntegrateRay` per direction, sums L₂ and f_ms, writes the mean. Check view: `CheckViewShowsFms` (f_ms, or L₂ × 50).
  `SampleTransmittanceLut` (SKY-1's LUT via `TransmittanceLutParamsToUv`), `MultiScatSteps = 20`,
  `PlanetRadiusOffset = 0.01` km. DXC clean; a private solution copy also compiles.
- **Decision:** height = Bottom + max(v · 100 km, 0.01 km). [H]'s code writes `saturate(uv.y + PLANET_RADIUS_OFFSET)`,
  adding 0.01 km to a 0 … 1 fraction, so its lowest row sits at 1 km while the lookup (§5.5.2) reads it as 0 km.
- **Noticed in [H]'s march (fixed step count):** `dt = NewT − t` with NewT = tMax (s + 0.3) / N makes the first segment
  0.3·tMax/N and the march end at 19.3/20 of tMax (my reading of lines 138–144, not measured). EV: equal midpoint segments.
- **Expected (Python copy, scratchpad ms_ref.py, ground albedo 0):** f_ms ground (0.070, 0.136, 0.246), 100 km
  (0.033, 0.068, 0.148), the same for every sun angle; L₂ at the ground, sun overhead (0.0053, 0.0099, 0.0169), 0 with the
  sun far below the horizon. Ψ_ms (2c) at the ground, sun overhead: (0.0057, 0.0115, 0.0224); with albedo 0.1:
  (0.0218, 0.0275, 0.0385).
- **TODO(human) SKY-2b:** `IntegrateRay`: ray length (ground hit or top), march frame + throughput, exact segment
  integral for f_ms, L₂ with sun T + earth shadow + phase 1/(4π). Board: SKY-2b (node on the SKY-2 board, 1925, 2700).
  Ground albedo for 2c: [B17] demo.cc kGroundAlbedo = 0.1 ([H] SetupEarthAtmosphere sets 0).
- **Format change (developer, same day):** no separate step-by-step board ("the stepper makes me tunnelvision"); the
  round lives in the SKY-2 board's ④ column. After "the instructions have not been clear to me at all": a picture of
  what one call does + the function as a code shape with `___` blanks (parts A–D) + hints per letter + two checkpoints.
  The SKY-2b sub-board was deleted (trash). Per-round Resources / milestone-board updates stopped (memory ev-patroni-scope).

## 2026-12-07 – SKY-2b DONE (the march per direction) → passed (laptop)
- **Questions:** "how can the ray hit the ground if we're above it?" (half the 64 directions point down; slightly-down
  rays high up can still miss the curved ground), "what's wrong with C?" (derived ∫₀^dt e^(−σt·s) ds on the chat),
  and the code of D was given on request (sunT with the local up, earth shadow ray, f_ms term × sunT × shadow × 1/(4π)).
- **Mistakes:** (A) `ground.y` (length INSIDE the planet: a path through the Earth, heights ≈ −6000 km, NaN) instead of
  `ground.x`; the hit test `ground.y > 0` itself was valid. (C) `scattering · throughput · dt` (no dimming inside the
  segment): f_ms at the ground (0.072, 0.147, 0.297) vs exact (0.070, 0.136, 0.246), blue +21 %, so 1/(1 − f_ms) 1.42 vs
  1.33 (Python). Both fixed by the developer.
- **Result:** identical to the Python reference algorithm (ms_ref.py); checkpoint 1 (f_ms) confirmed by the developer in
  the Texture Viewer, checkpoint 2 (L₂ × 50) before "review SKY-2b". DXC clean.
- Comments cut to a minimum (segment integral + L₂ one-liners with the [H] line reference), highlights cleared.
  Patroni: ④ status + mistakes card, ticks. UNCOMMITTED (all of SKY-2). Next: SKY-2c (ground bounce + Ψ_ms).

## 2026-12-07 – Teaching format v1 (developer's questionnaire)
- The developer did not enjoy SKY-2b's round ("I lost sight of the bigger picture … blindly following the steps").
  Claude built a questionnaire page (artifact "How I learn EV"); the answers became round format v1 (EV CLAUDE.md
  "How we work"): big picture first, a "What I added for you" card for every helper in the skeleton, math derived in
  guided steps + bridged to code, at most 4 blanks with their context shown (board + code comments), spoilers folded in
  a "🔒 When stuck" node per blank, check-in questions after each review.

## 2026-12-07 – SKY-2c issued (ground bounce + Ψ_ms), first round in format v1
- **Plumbing (Claude, shaders only, hot reload):** `GroundAlbedo = 0.1` in `sky_common.hlsli` ([B17] demo.cc
  kGroundAlbedo; [H]'s Earth preset sets 0). `sky_multiscattering.hlsl`: `CheckViewShowsFms` replaced by TEMP
  `CheckViewScale = 20` (the LUT now holds Ψ_ms; set to 1 when done). Skeleton with compiling placeholders (no bounce,
  psiMs = L₂), so checkpoint 1 shows L₂. DXC clean.
- **TODO(human) SKY-2c:** after the march in `IntegrateRay`: A `endsOnGround` + `groundPoint`, B ground normal, sun T at
  the ground (SKY-1 LUT) + irradiance E = T · saturate(n · sun), C `L2 += throughput · albedo / π · E`; in `main`:
  D `psiMs = L2 / (1 − fms)`. Ground bounce only into L₂, not f_ms, as [H] lines 240–254.
- **Expected (Python ms_ref.py, albedo 0.1, LUT × 20):** L₂ ground row, sun up (0.41, 0.47, 0.58) (was 0.11, 0.20, 0.34);
  100 km (0.25, 0.26, 0.32). Ψ_ms ground sun up (0.44, 0.55, 0.77) = (0.0218, 0.0275, 0.0385); 100 km (0.26, 0.28, 0.38);
  sun at the horizon (texel 16) ≈ 0.07 grey. f_ms unchanged.
- **Patroni (SKY-2 board):** 2b round cards replaced by the 2c round in ④ (status, ticks, big-picture flow, "What I added
  for you", cards A–D each with a 🔒 node: sibling, checks, rule, formula, code; order graph for D; checkpoints);
  ③ cards 7 (Lambert ground, derive) + 8 (geometric series, derive); ⑤ SKY2.Q4–Q5, SKY2.4–2.5 + answers on the key;
  ② readings for 2c (pbr-book 5.4.1 + 8.3, [H] §5.5.3; anchors checked 2026-12-07).

## 2026-12-07 – SKY-2c DONE (ground bounce + Ψ_ms) → passed in 2 rounds (laptop)
- **First try:** A + D right. B: `groundUp` left at the placeholder (0, 1, 0) (the origin's up, not the ground
  point's), the height passed as `groundPoint.y` (a coordinate, not the distance from the centre), cos not clamped.
  C: `GroundAlbedo * SkyPi * rayLength * E * throughput` (× π instead of / π, and a length on a surface term).
  Python with that code (× 20, sun up): ground row (0.22, 0.34, 0.55) vs (0.44, 0.55, 0.77); 100 km row
  (375, 303, 224) vs (0.26, 0.28, 0.38): rayLength (km) grows with the distance to the ground.
- **Second try:** `normalize(groundPoint)`, `length(groundPoint)`, `max(0, dot)`, `GroundAlbedo / SkyPi * E *
  throughput`: the same math as ms_ref.py. DXC clean. TODO + placeholder comments replaced by short ones, highlights
  cleared for sky_multiscattering.hlsl + sky_common.hlsli.
- **Owed by the developer:** checkpoint 2 in the Texture Viewer, then `CheckViewScale = 1.0` (TEMP, line 23) before
  commit. Check-in questions about format v1 asked (answers go into the teaching profile).
- Patroni: SKY-2 ④ ticks, status, mistakes card (2c rows + 2 rules), Resume. Next: SKY-3.
- **Checkpoint 2 matched** (developer, Texture Viewer). The TEMP × 20 check view (`CheckViewScale`) removed: the LUT now
  holds the true Ψ_ms. Check-in on format v1: context good, big picture clear, "the code can give me a little bit less
  pre-written" (v1.1 from SKY-3). Committed + pushed with this entry (imgui.ini left out).
## 2026-12-07 – SKY-3 started: round SKY-3a issued (sky view LUT, texel to view direction) (laptop)
- **Split (Claude):** 3a texel to view direction (the [H] §5.3 mapping: horizon angle β, non-linear latitude, azimuth
  from the sun), 3b the march (phase functions, single scattering + Ψ_ms · σs), 3c the raster sky + sun disk (inverse
  mapping). First round in teaching format v1.1 (no pre-declared `___` lines: goal, inputs, tools per blank).
- **Plumbing (Claude, C++: VS Release build needed):** `ocean_scene.cpp` `SkyViewRoot` (u0 output, t0 transmittance,
  t1 multiple scattering, b0 8 root constants `SkyViewConstants`), PSO with the linear-clamp sampler, texture
  "Sky View LUT" 192×108 RGBA32F, pass "Sky View LUT" EVERY frame after both LUTs (camera y × 0.001 km, clamped ≥ 0;
  the PT sun's direction; color × `m_ptSunIrradiance`, not switched off with the PT sun disk), `Dispatch(24, 14, 1)`.
  Members in `ocean_scene.h`.
- **Shader (Claude):** new `shaders/sky/sky_view.hlsl` (numthreads 8×8, skips threads past 108 rows), `main`:
  uv = texel / (size − 1) (= [H] `fromSubUvsToUnit`, simplified), viewHeight = R + max(altitude, 10 m), TEMP check view
  (direction × 0.5 + 0.5, ground rays × 0.25). `sky_common.hlsli`: `SkyViewLutSize`. The header doesn't link the
  answer lines (they sit in the 🔒 nodes). DXC clean.
- **Expected (Python skyview_ref.py, camera 10 m):** β = 89.898°, horizon θ = 90.10°; row 0 (0.5, 1, 0.5), row 107
  (0.125, 0, 0.125); row 53 left (1.0, 0.499, 0.5), col 135 (0.50, 0.499, 1.0), right (0, 0.499, 0.5); row 54 the first
  ground row at every height (10 m, 20 m, 1 km); texel (96, 27) (0.73, 0.69, 0.90).
- **TODO(human) SKY-3a:** `SkyViewUvToDirection(uv, viewHeight)`: A β, B θ sky half, C θ ground half, D φ + the unit
  vector (+y up, sun azimuth +x, z ≥ 0).
- **Patroni:** new SKY-3 topic board (node on the SKY hub, replacing the placeholder): summary strip, flow, Resume +
  Recall; ③ cards 1–6 (β triangle derivation, row + column squeeze, the vector, the uv mapping) with dot-only graphs
  (dip vs height, θ per row, φ per column: the shape without the formula); ④ round 3a (ticks, big picture, "What I
  added", A–D cards each with a 🔒 node, checkpoint, if-not); ⑤ SKY3.Q1–Q3 + SKY3.1–3.4 + answer key; ⑥ checks.
  Hub: SKY-2 done, SKY-3 doing. Highlights step "SKY / Step 3a – Sky view LUT: texel to direction".
- **Board rework after "I didn't understand 3a" (developer):** the text-drawn (ASCII) triangle + top view replaced by
  live figures (code cards: horizon triangle with height slider + "name the sides" switch, φ top view with a column
  slider); ③ 2a approach card (5 steps for an angle in a right triangle) + worked ladder figure; ③ 3a ray fan (even vs
  packed rows), the v / a / a² / θ pipeline with a follow-one-row slider, 3c line-through-two-points tool + worked
  temperature graph, card 3 rewritten as "3d your turn" numbered to the pipeline. Teaching profile v1.3 + v1.4.
- **Review 1 (A + B):** A correct: `beta = asin(BottomRadius / viewHeight)` (the sin route: R is opposite β, r the
  hypotenuse; the board asked for cos β, same angle), `zenith = SkyPi - beta` = the horizon's θ; R / viewHeight ≤ 1
  always (viewHeight ≥ R + 10 m), so asin is safe. B: `a = 1 - 2 uv.y` and `a * a` correct; `angle = zenith * aSq`
  wrong: the line through (a² = 0, θ = 0) and (a² = 1, π − β), so straight up and the horizon are swapped (row 45 gives
  2.27° instead of 87.83°). Developer fixes; C + D next.
- **Correction (Claude):** I had said acos(√(r² − R²) / r) is the more accurate route than asin(R / r). Checked in
  float32 at 10 m: both lose about 1–2 % of the 0.10° dip (r² − R² cancels; R / r sits 26 ulps under 1), well under
  the 0.01° between row 53 and the horizon; r itself is already quantized to ~0.5 m (ulp of 6360 km). asin is fine.
- **Review 2 (B + C):** C correct (`a = 2 uv.y - 1`, `zenith + beta * aSq`: π − β at the horizon, π straight down).
  B now has the right shape (`1 - aSq`) but scales by `beta` instead of `zenith` (π − β): ends at β = 89.90° instead
  of 90.10° at uv.y = 0.5, so B and C jump by 0.20° at the horizon and row 53 tips just ABOVE level (row 45: 87.63°
  instead of 87.83°). β and π − β are both ≈ 90° at sea level, so only the v = 0.5 check shows it. Developer fixes.
- **Board for D (developer's request, before starting D):** ③ 4a column fan (top view, even vs packed, count within
  15°), the u / u² / cos φ / φ column pipeline (follow-one-column slider with cos φ + sin φ), 4c sin-from-cos tool +
  unit-circle graph (worked cos = 0.6), 4d two-angles-to-a-vector tool + side/top view figure (θ, φ sliders, worked
  60° / 45°); cards 4 + 5 rewritten as "your turn" steps; ④ D card points at them.
- **Review 3 (B fix + D part 1):** B fixed (`zenith * (1.0 - aSq)`). D part 1 correct first try: `uv.x * uv.x`,
  `cos φ = 1 - 2 u²`, `sin φ = sqrt(max(0, 1 - cos²))` (+ root = z ≥ 0, guarded). Developer didn't get the vector
  tool: the side-view figure drew triangle O-F-P (height on the far side, θ not inside it); redrawn as O-H-P (height
  along the up axis = adjacent θ, the line across = opposite θ, dashed copy = the floor shadow) + a new stepped 3D
  figure (canvas projection, drag to turn; a three.js version stayed on "loading" in the card) and 4d rewritten
  around "a stick of length 1". Vector part next.
- **Review 4 (D part 2, developer stuck, 2026-12-08):** asked "what should θ be": θ = `angle` (B / C's zenith
  angle, radians); the name hid it. `height = sin(angle)` should use cos (θ is measured from up, the height is
  adjacent: θ = 0 must give 1); `floorShadow = cos(height)` takes the cos of a length (0 … 1), not of an angle.
  Developer fixes; the x / z split + return still to do.
- **Review 5:** `height = cos(angle)` correct. `floorShadow = 1.0 - height * height` = sin² θ (the 4c tool without
  its √; 0.75 instead of 0.866 at 60°). Stuck on the last step (x / z split + return): guiding question via the 4d
  worked example (x = 0.866 × 0.707: which variables?).
- **Review 6: SKY-3a code PASSED (2026-12-08).** `floorShadow = sin(angle)`, return
  `float3(floorShadow * cosPhi, height, floorShadow * sinPhi)`: the [H] §5.3 mapping, algebraically the same as
  skyview_ref.py (β via asin instead of acos, same angle), so the checkpoint values in "SKY-3 started" apply. The 3D
  figure sliders had no readouts (developer lost 60° / 45°): added value labels + a reset button. TODO(human) block
  replaced by three one-line explanations; DXC (cs_6_6) clean. **Owed by the developer:** VS Release build (the C++
  pass is new), then the CHECKPOINT in the Textures panel. Developer's verdict on the round: "a breakthrough ... not
  too much not too little" (teaching profile v1.4 confirmed). Mistakes over 3a: B's endpoints swapped, then β for
  π − β; D's sin/cos swap, cos of a length, sin² for sin. Next: 3b the march.
- **SKY-3a checkpoint passed (developer, 2026-12-08)** after the VS build. Check-in: context "initially 2-3 but once
  you understood how i would want it to be, 5"; big picture explained in own words (rows packed at the horizon where
  the sky changes fast); spoiler level right.

## 2026-12-08 · SKY-3b issued: the sky view march (laptop)
- **Skeleton** (`shaders/sky/sky_view.hlsl`, shader only, hot reload; DXC cs_6_6 clean): `SkyViewSteps` 30,
  `MiePhaseG` 0.8, `SampleTransmittanceLut`, `SampleMultiScatLut`, `RayleighPhase` / `MiePhase` shells (uniform
  1/(4π)), `IntegrateSkyView(origin, direction, sunDirection)` shell (black), main's TEMP black output line. ONE
  TODO(human) in `IntegrateSkyView` listing A (phases), B (main: the sun in the LUT's space + output × illuminance),
  C (S per segment), D (the march). The 3a TEMP check view in main is gone.
- **Decisions:** (1) 30 EQUAL midpoint segments, as SKY-1b/2b, ([H] SkyViewLutPS passes 30 as its sample count; its
  march can also vary the count and space the samples non-linearly, compile-time options EV skips): one way of
  marching across the whole milestone.
  (2) No ground bounce in the sky view ([H] calls IntegrateScatteredLuminance with ground = false). (3) The Ψ_ms
  LUT read is the exact inverse of SKY-2's main, `(unit · (N − 1) + 0.5) / N`; [H]'s fromUnitToSubUvs is ≈ 0.03
  texel off it. (4) μ = dot(view, towards the sun), so Mie's peak is at μ = +1 ([H] passes −cos θ because its
  function holds + 2g·cos θ). (5) TEMP `UseCheckSun` (sun zenith cos 0.5, illuminance 1) so the checkpoint values
  are fixed whatever the scene's light does; off after the checkpoint.
- **Checkpoint values** (pure-Python copy of the whole chain, `skyview3b_ref.py` in the session scratchpad: SKY-1b
  40 steps, SKY-2 8 × 8 × 20 + albedo 0.1, the 3a mapping, the 3b march; camera 10 m; GPU within a few % because it
  reads both LUTs bilinearly): (0, 0) (0.00386, 0.00845, 0.02059); (0, 23) (0.0375, 0.0460, 0.0681); (96, 27)
  (0.0105, 0.0216, 0.0461); (0, 53) (0.1201, 0.1115, 0.0935); (135, 53) (0.0454, 0.0541, 0.0571); (191, 53)
  (0.0686, 0.0802, 0.0800); (96, 80) ≈ 0. Phase checks: Rayleigh μ 1 / 0 = 0.1194 / 0.0597; Mie μ 1 / 0.5 / 0 / −1 =
  4.069 / 0.0264 / 0.00775 / 0.00558; both integrate to 1 over the sphere (numeric check). Worked S at the camera
  (μ 0, check sun): sunlight (0.000334, 0.000634, 0.001172) + glow (0.000128, 0.000307, 0.000945).
- **Board (SKY-3, v1.4 format):** ③ 3b-1…3b-6 from y 9940 (view-ray side figure with view / sun sliders and the
  planet's shadow; phase polar plot, Rayleigh linear + Mie log radius, angle + g sliders; a 30-segment chart that runs
  a JS port of the reference live: single vs glow bars, throughput, the running sum, R/G/B, view / φ / sun sliders,
  reset = texel (0, 53); S tool with numbers; "you wrote these before" card for D + B; your-turn A–D). ④ from y 7200:
  NOW note, 6 ticks, big-picture flow, What I added, A–D cards + 🔒 nodes (one rule · formula · code card each),
  checkpoint, if-not, 3b mistakes card. ⑤ SKY3.Q4–Q8 + SKY3.5–3.7 (answers on the key board), ⑥ 4 checks + "where
  3b can bite". 3a ticks + NOW note set to done. The developer's pulled-out 🔒 card moved to x 2640, y 7990 (it lay
  over the new flow).
- **Board extras (developer's questions):** the polar card showed "paused off screen": Patroni runs at most 6 code
  cards at once (`MAX_LIVE`, patroni-web `canvas/cards.rs`) and a waiting card never retries when a slot frees (the
  slot list isn't reactive); the label is misleading too. Workaround: zoom in. Fix offered, not built. "What is the
  zenith?": ③ 3b-7, a native graph (no code-card slot) of the zenith angle, the elevation and cos θ = the height.
- **Review 1: SKY-3b code PASSED (2026-12-08).** All four parts right on the first review: Rayleigh + Cornette–Shanks
  with μ = +1 as the peak, μ + phases once before the loop, the per-point up for T to the sun and Ψ_ms, the planet
  shadow test from p, `(S - S * segmentT) / extinction` × throughput, the sun as (√(1 − c²), c, 0), × illuminance in
  main. The same formulas as skyview3b_ref.py, so the checkpoint values above apply. TODO(human) block replaced by
  short explanations; DXC (cs_6_6) clean. **Owed by the developer:** the CHECKPOINT texels in the Textures panel, then
  `UseCheckSun = false`. Next: 3c the raster sky + sun disk.
- Check-in: context 4/5; the 🔒 nodes were opened "because its getting late and i understood the concept"; big
  picture "the sun is here" (the long horizon path is the second reason). Patroni's code-card slot bug goes to a
  later Patroni session (developer's call).
- **SKY-3a + 3b checkpoint passed (developer, 2026-12-08); committed + pushed.** Before the commit: the TEMP check sun
  (`UseCheckSun`, `CheckSunZenithCos`) removed, main reads the scene's sun directly; the round-only header lists
  ("What Claude added") cut to a short source header. DXC clean. `imgui.ini` left out.

### 2026-12-08 · SKY-3c issued: the raster sky + the sun disk (laptop)
- **What:** every screen pixel turns its view direction into the sky view LUT's uv (SKY-3a's mapping run backwards)
  and reads the sky's radiance there; the sun disk goes on top per pixel, dimmed by T along the view. Source: [H]
  §5.3, `SkyViewLutParamsToUv` (RenderSkyCommon.hlsl), the sky view branch of `RenderSkyRayMarchingPS` and
  `GetSunLuminance` (RenderSkyRayMarching.hlsl).
- **Claude's plumbing (uncommitted):** `shaders/sky/sky_raster_vs.hlsl` (a full-screen triangle from SV_VertexID at
  depth 1, the world view direction from inverse(rotation-only view × projection)); `shaders/sky/sky_raster.hlsl`
  (t0 sky view LUT, t1 transmittance LUT, b1 altitude + sun direction + cos radius + disk radiance;
  `SampleSkyViewLut` with the texel-centre remap; TEMP `CheckRoundTrip`); the developer's 3a `SkyViewUvToDirection`
  moved unchanged into `sky_common.hlsli` next to the shell `SkyViewDirectionToUv`. C++: pass "Physical Sky"
  (reads both LUTs, LESS_EQUAL, no depth writes) replaces "Skybox" while the Path Tracing panel's new checkbox
  "Physical sky (raster)" is ticked; the disk constants come from `GetPtSunConstants`. The ocean's image based
  lighting stays the HDR's until SKY-4. All shaders DXC-clean. **The developer must VS-build Release once.**
- **The one TODO(human)** (in sky_raster.hlsl's main): A `ViewToLutAngles` (zenith cos = d.y; cos φ between the
  floor shadows `.xz`, length-0 guard), B + C `SkyViewDirectionToUv` (β, π − β, the half from θ, undo the square;
  u = √((1 − cos φ)/2)), D `SunDisk` (dot > cos ρ, the planet test from (0, viewHeight, 0), × T(viewHeight, view
  zenith cos)).
- **Checkpoint 1** (`CheckRoundTrip = true`): red = |zenith cos error| × 100, green = |cos φ error| × 100; black =
  B + C invert 3a exactly. Shells: red everywhere; after A: red except straight up; after B: green except towards
  the sun; after C: black. **Checkpoint 2:** deep blue zenith, bright horizon towards the sun, halo + small white
  disk; the disk orange then red as the sun drops.
- **Expected numbers** (sky3c_ref.py, camera 10 m: β 89.8984°, π − β 90.1016°): 30° up + 60° from the sun gives
  uv (0.5000, 0.2110) = texel (95.5, 22.6); level towards the sun (0, 0.4832); straight up (0, 0); 10° down at
  φ 90° (0.7071, 0.6659). T looking at the sun by its elevation: 30° (0.887, 0.756, 0.585), 10° (0.716, 0.462,
  0.224), 5° (0.547, 0.251, 0.064), 2° (0.333, 0.086, 0.006), 0.5° (0.168, 0.022, 0.0003). Disk Ω (0.2666°) =
  6.80·10⁻⁵ sr, 1/Ω ≈ 14 700.
- **Board (SKY-3, v1.4):** ③ 3c-1…3c-5 from y 13760 (one code card: the pixel-to-texel pipeline with stage readouts
  ①–⑧ + reset; native graphs for the floor shadows, the sibling two-piece inverse with a y slider, the cone test,
  the T chart from a table); ④ round from y 12980 (NOW note, 8 ticks, big-picture flow, What I added, A–D + 🔒 nodes,
  checkpoints 1 + 2, if-not, mistakes card); ⑤ SKY3.Q9–Q13 + SKY3.8–3.10 from y 4600 (answers on the key board);
  ⑥ 4 checks + "where 3c can bite" from y 2870. Patroni maths: `acos` isn't known, `arccos` is.
- **Review 1: SKY-3c code PASSED (2026-12-08, 2:30 am).** The developer wrote A (`ViewToLutAngles`) themselves and
  took B, C and D from the 🔒 nodes because it was late ("i get the idea since its the reverse of what we did
  before"); they'll revisit the nodes. A's guard differs from the node's: `dot / (magnitude > 0.0001 ? magnitude : 1)`
  gives cos φ ≈ 0 straight up (the node gives 1). Both are fine, because when the view or the sun is straight up every
  LUT column holds the same sky. The TODO(human) block was replaced by a one-line comment; DXC is clean (ps_6_6 + sky_view cs_6_6).
  **Still owed:** checkpoint 1 (black screen, `CheckRoundTrip` still true), then false + checkpoint 2.
- **SKY-3c checkpoints passed (developer, 2026-12-08):** "Physical sky (raster)" works and `CheckRoundTrip` is set to
  false by the developer. SKY-3 is done; uncommitted. Before the commit: remove the TEMP round-trip block and cut the
  round-only header lists. Next: SKY-4.
- **SKY-3c committed + pushed (2026-12-08).** Before the commit: the TEMP round-trip check (`CheckRoundTrip`) and
  the "What Claude added" header list were removed from sky_raster.hlsl, and the comments cut to short headers. DXC is
  clean for sky_raster (ps), sky_raster_vs (vs) and sky_view (cs). `imgui.ini` left out.
- Check-in (asked at the next session start): context 4/5; spoiler level right (the 🔒 nodes only from fatigue); big
  picture "we used uv to store a direction before, now we needed to use the stored direction to get the uv" (nearly:
  the texel's uv encodes a direction, the texel stores that direction's radiance). No format change; straight to SKY-4.

### 2026-12-08 · SKY-4a issued: bake the physical sky into a panorama (laptop)
- **What:** SKY-4 = the physical sky becomes the ENVIRONMENT, not only the background: the skybox cube, the ocean's
  image based lighting and the path tracer's sky + importance map. Round 4a bakes the sky view LUT into an
  equirectangular panorama; 4b (next) dims the path tracer's sun by T (E · T / Ω); then the A/B + furnace checks and the
  open sun-lit check owed since step 5.
- **Decision: a panorama, not a cube written directly.** The panorama goes through the SAME path as an HDR file
  (`PanoToCubemap`, the IBL convolutions, the importance map rebuild), so nothing new in the C++ except the bake pass,
  and the HDR and physical skies can't drift apart. Cost: one extra resampling (LUT, then panorama, then cube), harmless
  for a sky this smooth (2048 × 1024 = 0.18° per row, the cube 0.09° per texel).
- **Decision: no sun disk in the bake.** The path tracer has the sun as its own light (NEE + MIS with the miss branch,
  5d-2), so a disk in the cube would be counted twice; the raster ocean gets its glints from directional light 0.
- **Decision: bake on change, debounced.** Inputs = sun direction, sun illuminance, camera height in 50 m steps; a bake
  only once they stayed the same for 8 frames (dragging the sun would else redo the 4096-sample specular convolution
  every frame). The raster background (SKY-3c) still follows the sun live. Each bake gives a new cube view, so the
  path tracer's snapshot resets the accumulation.
- **Claude's plumbing (uncommitted):** `ocean_scene.cpp/.h`: `SetEnvironment` split into `SetEnvironment` (an HDR file:
  remembered in `m_hdrPanorama`, built only while the physical sky is off) + `BuildEnvironment(panorama, generateMips)`
  (the old body; the baked panorama gets `GenerateMips` first) + `UpdatePhysicalSkyEnvironment` (in OnUpdate: Flush the
  direct queue, then build from the baked panorama; unticking builds the HDR again); pass "Physical Sky Panorama" after
  "Sky View LUT" (u0 panorama 2048 × 1024 RGBA16F full mips, t0 sky view LUT, b0 altitude + sun direction);
  checkbox renamed "Physical sky" + "Physical sky bakes" counter + TEMP checkbox "background from the baked cube".
  Shaders: `ViewToLutAngles` + `SampleSkyViewLut` (now with texture + sampler parameters) moved unchanged from
  sky_raster.hlsl into sky_common.hlsli; NEW `shaders/sky/sky_panorama.hlsl` with `DirectionToPanoramaUv` (copied from
  pano_to_cubemap_CS.hlsl main) + TEMP `CheckRoundTrip`. DXC clean (sky_panorama cs, sky_raster ps, sky_view cs).
  **The developer must VS-build Release once.**
- **The one TODO(human)** (sky_panorama.hlsl): A `PanoramaUvToDirection` (inverse of u = atan2(−x, −z) / 2π,
  v = acos(y) / π), B the texel's uv in main (texel centres, NOT the LUT's 0-and-1 rule), C the sky in that direction
  with the SKY-3 helpers (no disk).
- **Checkpoint 1** (`CheckRoundTrip = true`, tick "Physical sky", Textures panel "Physical Sky Panorama"): black
  everywhere (red = u error × 100, green = v error × 100). Careful: the placeholders (uv 0, direction straight up)
  are ALSO black, so write B first: B + shell A = yellow almost everywhere (both errors above 1 % saturate); A right =
  black. **Checkpoint 2** (false): the panorama = a stretched sky (blue top half, bright band in the middle row,
  the glow in the sun's column); the TEMP checkbox flips the background between the LUT pass and the baked cube with no
  visible change except the sun disk (only the LUT pass draws it); the ocean's reflections turn to the physical sky.
- **Board:** SKY-4 topic board (node 01a254dd-03b1-741e-9b5d-4cbf714145ed on the SKY hub, board
  01a254dd-03b1-741e-9b5d-4cbe0a95f073; replaces the hub's placeholder note; study route: SKY-3 done, SKY-4 doing).
  ③ 4a-1…4a-5 (pipeline code card with stages ①–⑥ + resets; atan2 tool + compass worked example graph; the importance
  map's convention as the sibling; texel-centre dots; the disk counted twice, bars) + YOUR TURN; ④ NOW, 7 ticks, What I
  added, code shape, A–C + 🔒 nodes, checkpoints 1 + 2, if-not, mistakes card (empty); ⑤ SKY4.Q1–Q3 + 4.1–4.3, MY
  ANSWERS, 🔑 key; ⑥ 3 "I can" + "where 4a can bite". Expected values: sky4a_ref.py (session scratchpad).

### 2026-12-08 · SKY-4a DONE: the panorama bake (laptop)
- **Passed** (uncommitted). Checkpoint 1 black with the bake counter going up (so not the never-baked black);
  checkpoint 2: the background looks the same from the LUT pass and from the baked cube, minus the sun disk.
- **The developer's code:** A `PanoramaUvToDirection`: φ = 2πu, θ = πv, height = cos θ, floor shadow = sin θ,
  returns (−sinθ·sinφ, cosθ, −sinθ·cosφ). B: `(threadID + 0.5) / size` (texel centres) on the first try. C: the
  SKY-3c chain (viewHeight, `ViewToLutAngles`, `SkyViewDirectionToUv`, `SampleSkyViewLut`) without `SunDisk`, on the
  first try; the LUT's uv named `skyUv`, which avoids clashing with the panorama's `uv`.
- **A took 5 tries:** `float cos = cos(θ)` (a variable hiding the function: DXC "called object type 'float' is not a
  function"); then `floor / cos(phi)` (divided instead of multiplied, 1/0 at u 0.25), sin on z and no minus signs;
  then the minus signs fixed but sin and cos still on the wrong axes; then correct. What made it click: the rule
  "**the axis you START on gets the cos, the axis you turn TOWARDS gets the sin**" (φ starts on −z and turns towards
  −x) + "minus signs belong to the negative axes, not to the angle", explained with an endpoint table (0°/90°/180°/270°:
  where does the length go?) and the relabelled unit circle. The words "sin side / cos side" alone didn't work.
- **Board:** new ③ card 4a-7 (three.js 3D view: direction, height, floor shadow, −z/−x parts, φ/θ arcs, uv sliders +
  3 resets, readout ①–⑥), linked from the A card; ④ all 7 ticks done; the mistakes card filled in; Resume note = 4a done.
- **Cleanup (Claude):** TODO(human) block + instruction comments removed; TEMP `CheckRoundTrip`, `RoundTripError` and
  `DirectionToPanoramaUv` removed (checkpoint 1 passed); header comment notes why the sun disk stays out. DXC clean.
  Still TEMP before the commit: the C++ checkbox "background from the baked cube" (`m_skyCheckBakedBackground`).
- **Next:** 4b, the path tracer's sun dimmed by the air (E · T / Ω, bind the transmittance LUT to the PT).
- **Also (2026-12-08, developer's question "will this give us god rays?"):** no; 4b dims the sun uniformly. God rays
  need in-scattering in the air between camera and surface AND shadows inside that air, which the LUTs assume away.
  Added as optional **FOG** to plan.md (FOG-r raster froxels + shadow map after SKY-5, FOG-p a path tracer medium with
  M5); the developer's own raymarched fog from Traverse is the reference (research queued for the dev PC, private
  notes outside this repo).

### 2026-12-08 · SKY-4b issued: the path tracer's sun through the air (laptop)
- **What:** `SunRadiance` (E / Ω) is the sun ABOVE the air. With "Physical sky" on, every place the path tracer
  receives sunlight (miss branch with weight 1, miss branch with MIS, sun NEE) must use SunRadiance × T, T = SKY-1's
  transmittance from the camera's height towards the sun (0 below the horizon). Same idea as 3c's `SunDisk`.
- **Decision: one T per frame,** from the camera's height along the sun's centre direction. EV's scenes span metres,
  the air's scale height is 8 km, and the disk is 0.27° wide, so T is the same for every hit (< 1 % at a 5° sun for
  tens of metres). Pdfs and MIS weights don't change: T dims the light, it doesn't change the disk's solid angle.
- **Decision: the HDR sky keeps T = 1** (`CameraAltitude = −1`), so every earlier A/B with the HDR sky stays valid.
- **Claude's plumbing (uncommitted):** `ocean_scene.cpp`: `PtDebugRoot::TransmittanceLut` (t7, descriptor table; the
  signature now uses 63 of 64 DWORDs), bound in `BindPathTracingResources`, read by the "PT Debug" + "Path Tracer"
  passes; `GetPtSunConstants` [7] = the camera's height in km while "Physical sky" is on, else −1 (also in the
  snapshot, so ticking "Physical sky" restarts the average). `pt_common.hlsli`: includes `../sky/sky_common.hlsli`,
  `TransmittanceLut` (t7), `PlanetRadiusOffset`, `SunPadding` renamed `CameraAltitude` (first `SunAltitude`; renamed after the developer asked why it's called that when it's the camera's height). `path_tracer.hlsl`: shell
  `SunTransmittance()` (returns 1) + TEMP `CheckSunTransmittance` (checkpoint 1: every pixel = T). DXC clean
  (path_tracer, pt_debug, env_importance, env_importance_mips). **The developer must VS-build Release.**
- **The one TODO(human)** (path_tracer.hlsl): A `SunTransmittance()` (HDR case, height from the centre + zenith
  cos, planet test, LUT lookup); B the dimmed sun in main's three places, pdfs unchanged.
- **Checkpoint 1** (flat color, Texture Viewer "PT Accumulation", camera ≤ 10 m; fine integral of the SKY-1 medium,
  sky4b_ref.py in the session scratchpad): sun 90° (0.9405, 0.8678, 0.7626), 30° (0.8850, 0.7541, 0.5827),
  10° (0.7133, 0.4598, 0.2221), 5° (0.5442, 0.2499, 0.0639), 0.5° (0.1680, 0.0220, 0.0003), 1° below 0, Physical sky
  off (1, 1, 1). Camera 1 km, 30°: (0.8998, 0.7779, 0.6233). **Checkpoint 2:** orange sunlight at 5°, PT disk color =
  raster disk color, Physical sky off = the image from before 4b; then Claude's A/B (UseSunNee) + furnace.
- **Board:** SKY-4 board, ③ 4b at x 2625 (4b-1 what, the sun-through-the-air code card with stages ①–⑥ + resets,
  4b-2 tool + tinted-window bars, 4b-3 sibling table vs SunDisk, 4b-4 where sunlight arrives + figure, continued
  section: 4b-5 numbers table + graph, YOUR TURN), ④ 4b at x 3685 (NOW, 5 ticks, what I added, code shape, A + B with
  🔒 nodes, checkpoints 1 + 2, if-not, mistakes); ⑤ SKY4.Q4 + SKY4.4 (answers on the key board); ⑥ 2 "I can" + "where
  4b can bite". 4a's ④ column renamed "(done)".

### 2026-12-08 · SKY-4b DONE: the path tracer's sun through the air (laptop)
- **Result:** checkpoint 1 (flat T matched the expected numbers at 30°, 5°, below the horizon and with Physical sky off)
  and checkpoint 2 (orange sunlight at a low sun, PT sun matches the raster disk) passed; review passed after 2 rounds.
- **The developer's code:** `SunTransmittance()` (HDR case returns 1; height from the planet's centre; zenith cos =
  `dot(SunDirection, normalize(camera))`; planet test with `RaySphereIntersect`; `SampleLevel(…, 0).rgb` on the LUT)
  and `float3 transmittedSun = SunTransmittance() * SunRadiance;` once before the bounce loop, used in the miss branch
  (weight 1 and MIS) and in sun NEE.
- **Review findings, fixed by the developer:** a leftover `zenith = cos(camHeight)` (a height is not an angle);
  `Sample` in a compute shader (no derivatives, so `SampleLevel`); a float4 into a float3 (truncation warning, so
  `.rgb`); `SunRadiance = SunRadiance * T` (DXC "cannot assign to variable … with const-qualified type": cbuffer
  values are read-only, so a local).
- **Trap found while testing:** the PT accumulation was black in every setting because the ocean-only scene has no
  TLAS (the ocean isn't in it until M5), so the Path Tracer pass is skipped without a message. With a mesh loaded it
  worked. Noted on the board's if-not card; a "PT skipped (no TLAS)" hint in the panel would be a small fix.
- **Verification by construction:** white furnace unchanged (the sun branches are off there); the UseSunNee A/B holds
  because all three sun places use the same `transmittedSun` and no pdf changed.
- **Verification run (Claude, while the developer was away):** chess model (`assets/chess`, scale 18, z 11) on the
  ocean, Physical sky on, Release build, sun = Light Parameters "Position" (300, y, −300).
  - Sunset series (screen mean of a lit patch, 0–255): 30° (157, 153, 149) white; 10° (122, 110, 96); 5° (102, 81, 61);
    2° (80, 51, 36) orange; −1° (21, 17, 20) skylight only, no direct sun. Blue falls first, as the T table predicts.
  - UseSunNee A/B at 10°: with the real 0.27° disk, NEE off is still speckled at 32k spp (a BSDF ray almost never
    finds the disk) and the tonemapper clips the specks, so a screen mean can't compare. Same code with a 5° disk:
    NEE on (123.9, 110.8, 96.1) vs off (123.4, 110.5, 96.0) on the pieces, (131.8, 117.2, 102.3) vs (131.1, 116.7,
    102.1) on the board, sky identical: **pass** (≤ 0.4 / 255). The fixed irradiance keeps the 5° result equal to the
    0.27° one (122.3, 109.8, 95.7). `UseSunNee` restored to true, EV closed, imgui.ini restored.
  - **New finding, not from 4b: NaN pixels with a sun at or below the horizon.** Captures hold rgba (0, 0, 0, 0)
    pixels (NaN after the swapchain write): PT at −1°: 128 (a run along the horizon row + spots on the pieces), at 2°: 3,
    at 5°/10°/30°: 0. The RASTER view at −1° has them too (327: ocean sparkles near the horizon + the pieces). Below the
    horizon `SunTransmittance` returns exactly 0, and both views share the baked sky (panorama, cube, IBL), so the
    likely source is upstream: NaN texels in the sky view LUT or the panorama near the horizon when the sun is low.
    Left for the developer to find (a small debug round before or with SKY-5). **Corrected in SKY-4c: not NaN**, these
    are finite, very dark pixels that round to 0 in 8 bits (see "SKY-4c resolved").
  - **Screenshots:** `Resources/Screenshots/PathTracing/Sky/` `sky4b_pt_sun30deg`, `_sun10deg`, `_sun5deg`, `_sun2deg`,
    `_sun_minus1deg`, `sky4b_pt_sunset_strip` (the five side by side), `sky4b_pt_sun_nee_on_off_0.27deg`,
    `sky4b_pt_sun10deg_5degdisk_nee_on` / `_off`, `sky4b_raster_sun_minus1deg_nan` (laptop `C:\Projects\DX12\Resources`).
- **Cleanup (Claude):** TODO(human) + instruction comments removed, TEMP `CheckSunTransmittance` removed, short headers
  kept. DXC clean (path_tracer, pt_debug, env_importance, env_importance_mips). Still TEMP before the commit: the C++
  checkbox "background from the baked cube" (`m_skyCheckBakedBackground`).
- **Board:** ④ 4b ticks done, NOW note = done, mistakes card filled (moved below the if-not card), Resume note = 4b done.
- **Next:** SKY-5, aerial perspective (the air between the camera and a surface), then optional FOG ("now or skip?").

### 2026-12-08 · SKY-4a + 4b committed; the NaN debug round goes first (laptop)
- TEMP checkbox "background from the baked cube" (`m_skyCheckBakedBackground`) removed (Claude; checkpoint 2 of 4a
  passed long ago), comments checked, 4a + 4b committed + pushed without `imgui.ini`. **The developer must VS-build**
  (the checkbox removal touches `ocean_scene.h/.cpp`).
- **Order (developer's choice):** first a debug round on the NaN pixels at a sun ≤ 2° (found in the 4b verification
  run), then SKY-5. Why first: SKY-5's aerial perspective reads the same LUTs at near-horizon directions, exactly
  where the distant ocean is, so NaNs there would spread into its froxels.

### 2026-12-08 · SKY-4c issued: the NaN hunt (laptop)
- **What:** find where the NaN (black) pixels at a sun ≤ 2° are born and fix that line. Method = bisection with a
  probe over the chain ① transmittance LUT, ② multi-scat LUT, ③ sky view LUT, ④ panorama, ⑤ mips + cube + IBL +
  importance (C++ / build-time shaders), ⑥ shading. ①–④ hot reload, so ④ is the cheap first split.
- **Claude's static read (no answer given to the developer):** in exact math none of the four sky shaders can make a
  NaN (every `sqrt` gets `max(0, …)`/`saturate`, `acos`/`asin` inputs are clamped or in range, σt > 0 at every
  height, the Mie phase base ≥ (1 − g)² > 0). `GenerateMips` is the stock 2×2 box filter. So the suspect is float
  rounding at a range edge, or stage ⑤; the hunt will tell.
- **The one TODO(human)** (sky_common.hlsli): A `MarkNan(float3)` (TEMP probe: NaN / ∞ in any channel becomes a loud
  finite color); B bisect (wrap one pass's final write); C the line (probe intermediates); D fix at the cause
  (clamp = kind 1, or branch out a case with no light = kind 2; never NaN-to-0 at the end), probes removed.
- **Checkpoints (visual, v1.7):** 1 = one stage turns the dots magenta, the stage before it doesn't; 2 = sun −1° and
  2° without black dots, raster + PT, 30° unchanged; then Claude captures + counts NaN pixels at −1°, 2°, 5°.
- **Board:** SKY-4 board, ③ 4c at x 4545 (4c-1 what, the chain card = an interactive bisection game with a random
  planted NaN, 4c-2 tool: born / spreads / hides + the √(1 − 12x²) graph, "where each recipe could hide" note, 4c-3
  bisection, 4c-4 why only at a low sun + table, continued: 4c-5 the fix, YOUR TURN), ④ 4c at x 5605 (NOW, 6 ticks,
  What I added, code shape, A–D + 🔒 nodes, checkpoints, if-not, mistakes); ⑤ moved to 6465 (+ SKY4.Q5, 4.5, 4.6,
  answers on the key board), ⑥ to 7525 (+ 2 "I can", "where 4c can bite"). 4b's ④ column renamed "(done)".

### 2026-12-08 · SKY-4c resolved: there was no NaN (Claude, at the developer's request)
- **The developer's part:** `MarkNan` (correct: `any(isnan) || any(isinf)`, finite magenta) on the final writes of ①
  transmittance, ② multi-scat, ④ panorama and the PT accumulation: no magenta anywhere. Then handed the hunt over.
- **Claude's tests** (raster, ocean only, sun −1° = Position (300, −7.4, −300), Release; screen captures counted for
  exact (0, 0, 0) pixels; TEMP tonemapper builds compiled with dxc into `x64\Release\HDR_to_SDR_PS.cso`, original
  restored afterwards, hash checked):
  1. HDR sky: 0 black pixels. Physical sky on: 286, all on the horizon row (y ≈ 517 of the Scene view).
  2. A Reinhard tonemapper with NaN = magenta, exact 0 = green: 0 black, 0 magenta, 0 green.
  3. The ORIGINAL Hable/filmic tonemap math + markers (input NaN/∞ = magenta, input < 0 = yellow/red, output rounds
     to 0 = green): 299–302 black, every marker 0.
  4. Same + output NaN = cyan, and every written pixel lifted by +0.1: 0 black, 0 cyan.
- **Conclusion:** the black pixels are written by the tonemapper with a finite, non-negative, very dark value at the
  8-bit rounding edge (the filmic curve's slope near 0 is ≈ 0.33 and it divides by the white point, so inputs of
  ~10⁻⁵ land on 0 / 255). Not NaN. The 4b run's "NaN" reading was Claude's mistake: an exact (0, 0, 0) pixel in a screen
  capture was taken as proof of a NaN without a marker test. The rows sit on the horizon, where the physical sky at a
  sun below the horizon is darkest (likely the below-horizon part of the sky, the planet, showing between the ocean's
  far edge and the horizon; not checked further, harmless).
- **Cleanup:** all probes + `MarkNan` removed; the shaders equal a165be4 again. No code fix was needed.
- **Next:** SKY-5, aerial perspective.

### 2026-12-08 · SKY-5a issued: aerial perspective (laptop)
- **Scale decision (developer):** EV's ocean is one 1024 m plane and the far plane is 1000 m, so the farthest visible
  water is ~0.5–1 km away, where real air dims blue by ~2–4 % (σt at the ground (0.0102, 0.0180, 0.0375) /km). Asked
  "distance scale knob / extend the ocean to the horizon / physical only": the developer picked the **knob**. Panel
  "Distance scale" 1 … 32 reads the scene as N × bigger, the camera's height included (otherwise a ray 1° down from
  10 m is read 11.5 km long but hits the planet after 0.57 km).
- **Design:** [H]'s camera volume, 32 × 32 × 32 RGBA16F ("Sky Aerial Perspective"): x, y = screen cells, z = squared
  slices, distance = ((z + 0.5)/32)² · 32 · 1 km ([H] AP_KM_PER_SLICE = 4; EV 1, so a 32 km reach); rgb = haze for the
  real sun, a = 1 − mean T. Applied by a full-screen pass "Aerial Perspective" after "Objects" (ocean AND models),
  blend src + dst · (1 − a); sky pixels (depth 1) skipped. Raster only; the PT has none (plan).
- **Claude's plumbing (uncommitted):** `sky_march.hlsli` (new): the developer's SKY-3 march + LUT helpers + phases
  moved out of `sky_view.hlsl` unchanged, plus `tMax` + `steps` in and `SkyMarchResult { radiance, transmittance }`
  out (sky_view passes 1e9 km + its 30 steps: same image). `sky_common.hlsli`: `AerialPerspectiveSize`,
  `AerialPerspectiveKmPerSlice`. `sky_aerial_perspective.hlsl` (compute, 4 × 4 × 32 groups) and
  `sky_aerial_apply.hlsl` (pixel shader on `sky_raster_vs`; `ViewDistanceMetres` from the depth buffer).
  `ocean_scene.cpp/.h`: `SkyAerialPerspectiveRoot` (u0, t0, t1, b0 = 24 constants), `SkyAerialApplyRoot` (VS b0, PS b1
  = 20 constants, t0 volume, t1 depth), `CreateSkyAerialApplyPipelineState` (blend ONE / INV_SRC_ALPHA, alpha kept, no
  depth buffer bound), the 3D texture, both passes, panel "Aerial perspective" + "Distance scale". Every blank has a
  compiling placeholder (no haze, nothing dimmed), so EV starts before the blanks are filled. DXC clean (sky_view,
  sky_aerial_perspective, sky_aerial_apply, sky_raster, sky_panorama). **The developer must VS-build Release.**
- **The one TODO(human)** (sky_aerial_perspective.hlsl): A froxel to direction (cell centre, uv to NDC with the y flip,
  rotation-only inverse view-projection); B slice to km (squared) + steps ([H]: 2 per slice index); C the march ends at
  tMax + returns the throughput as T (sky_march.hlsli), store (L · E, 1 − mean T); D (sky_aerial_apply.hlsl) the way
  back: km to s, the near fade below s = 0.5 ([H] Weight), z = √(s / 32), sample × weight.
- **Expected numbers** (sky5_ref.py in the session scratchpad): slice 5 at 0.945 km, slice 10 at 3.445 km (22 steps),
  slice 31 at 31.0 km (64 steps); 20 km of air from 200 m up: T = (0.828, 0.712, 0.486), mean 0.676 (a = 0.32); 1 km
  at scale 1: a = 0.02.
- **Checkpoints (visual, v1.7):** 1 = the volume in the Texture Viewer (depth slider: dark at 0, brighter deeper, a
  blurry copy of the sky with the sky on top, alpha growing); 2 = Scene view at scale 20, sun 30°: far water pale
  blue-white into the horizon without a seam, near water unchanged, scale 1 almost no change, sun 5° orange-pink haze.
  Then Claude captures + checks numbers (texel readback vs the expected values).
- **Board:** new SKY-5 topic board under the SKY hub (node at 1637, 726, placeholder note replaced; study route
  updated: SKY-4 done, SKY-5 doing). ③ 5a at 705 (5a-1 what + side-view figure with z / scale sliders, 5a-2 tool A +
  clickable 4 × 4 / 32 × 32 grid, 5a-3 tool B + t² graph, 5a-4 tool C (the blend, mean T) + T per color graph, 5a-5
  the near fade + graph; continued: YOUR TURN + math-to-code), ④ 5a at 1765 (NOW, 7 ticks, what I added, code shape,
  A–D + 🔒 nodes, checkpoints, if-not, mistakes), ⑤ at 2625 (SKY5.Q1–Q4, SKY5.1–5.3, MY ANSWERS, 🔑 key node), ⑥ at
  3685.

### 2026-12-08 · SKY-5a DONE: aerial perspective → passed (laptop)
- **Engine bug found on the way (Claude):** the first run broke at startup ("exception at memory location"):
  `Texture::CreateViews` (`EV-Engine/source/resources/texture.cpp`) gave every texture with `DepthOrArraySize > 1` a
  hard-coded `TEXTURE2DARRAY` UAV, which the debug layer rejects for a 3D resource. The 32³ volume was EV's first 3D UAV.
  Fix: that branch now calls the existing `GetUAVDesc(desc, mip)` (3D = `TEXTURE3D` view, 2D arrays unchanged).
- **The developer's code:** A (cell centre, uv to NDC with the y flip, far point / w, normalize), B (t², × 32, × km per
  slice; steps 2 (z + 1)), C (`rayLength = min(rayLength, tMax)` before `dt`, T = the loop's `throughput`, store
  L · E + 1 − mean T), D (km to s, weight = 2s below s = 0.5 and read s = 0.5, z = √(s / 32), the whole sample × weight).
- **Rounds:** A–C took 3 reviews (placeholders kept next to the new lines, a missing normalize, slice math inside the
  march, × 32 twice after a rename). D took 3: first the weight was missing and the alpha was 0 (haze added, nothing
  dimmed); then the weight was there but computed after `t` (s not clamped to 0.5, so the fade counted twice); the
  developer was tired and asked for the answer, given with the why (stuck rule).
- **Checkpoints:** 1 passed (volume dark near, brighter + bluer deeper, sky on top, alpha growing). 2 passed: at
  scale 20 the far water fades towards the horizon sky, but a seam stays. Expected: 20 km of clear air still lets
  ~68 % through (a ≈ 0.32), while the sky pixel right behind the water holds hundreds of km of air. The checkpoint card
  promised "without a seam": too strong for clear-air values (the developer had imagined a depth-fog look).
- **Own-words why** (why every froxel's march must end at its own distance): "it would keep scattering forever and
  become fully hazed". Right: every surface would get the whole sky ray's haze and dimming, at any distance.
- **Check-in:** 1) the "why" behind a trick (the near fade's straight line near 0) belongs on the board BEFORE the
  blank, not in chat once stuck: yes. 2) checkpoint card fine, the expectation was the developer's own. 3) D's size
  was fine; the retries came from being tired + impatient for the result.
- **Cleanup (Claude):** TODO(human), the A–D blank comments and the "What I added for you" headers removed from
  `sky_aerial_perspective.hlsl`, `sky_march.hlsli`, `sky_aerial_apply.hlsl`; one-line comments kept. DXC clean
  (sky_aerial_perspective, sky_view, sky_aerial_apply).
- **Ideas for a stronger look (not planned):** a "Haze density" art knob (Mie × N) or the optional FOG milestone.
- **FOG asked (optional milestone):** "skip it for now, but i want to do it sometime soon so ask me at the next
  milestone": skipped; asked again when SKY ends (after SKY-6, before the next milestone).
- **Verification (Claude, Release, laptop, ocean only, camera at its start position):**
  - **Texel readback** (Texture Viewer, froxel (16, 15) = just above the horizon, sun 30°, scale 20) vs a horizontal ray
    through sea-level air, a = 1 − mean(e^(−σt·d)): slice 0 (0.008 km) 1.67e-4 vs 1.71e-4; slice 5 (0.945 km) 0.0199
    vs 0.0204; slice 10 (3.445 km) 0.0698 vs 0.0720; slice 25 (20.3 km) 0.326 vs 0.342 (planned: 0.324 from 200 m);
    slice 31 (31.0 km) 0.435 vs 0.462. Slightly under at the far slices because the ray rises into thinner air: as
    expected. So B's slice distances and C's T are right. Haze blue > green > red, growing with depth.
  - **NaN check** (TEMP marker in the apply pass: NaN/∞ = magenta, negative or a > 1 = yellow; removed afterwards):
    0 marker pixels and 0 exact-black pixels in every capture (sunset start sun, 30°, 5°; scale 1 and 20).
  - **The horizon "noise" the developer saw is not SKY-5:** 1) a dark band ~8 px high (rows 608–614 of the screen,
    luma ~15 vs ~125 for the sky above) sits between the ocean's far edge and the true horizon in EVERY capture, AP on
    or off: the ocean plane ends at ~0.5–1 km, so the directions just below the horizon show the sky's planet ground
    (dark). Waves at the edge cover and uncover it. 2) Speckle on the far water = sub-pixel waves + specular glints
    (aliasing), there with AP off too. AP reduces the pixel-to-pixel noise there (mean |Δluma| at 30°: 1.70 off vs
    1.26 on; at 5°: 1.31 vs 0.97). Possible fixes later: ocean to the horizon (or a far-field ocean below the horizon),
    specular anti-aliasing (roughness from wave slope variance).
  - **Far water** (screen row 616, scale 20): sun 30° (34, 42, 53) off vs (47, 62, 83) on, pale blue; sun 5° (30, 30,
    30) off vs (42, 41, 39) on, warm. EV closed, imgui.ini restored, the marker removed, DXC clean.
  - **Screenshots:** `Resources/Screenshots/PathTracing/Sky/` `sky5_sun30_scale1_ap_on`, `sky5_sun30_scale20_ap_on` /
    `_off`, `sky5_sun5_scale20_ap_on` / `_off` (each + `_horizon_x4`), `sky5_volume_slice25_viewer` (laptop
    `C:\Projects\DX12\Resources`).
- **Next:** SKY-6.
- Committed + pushed 48912d2 (without imgui.ini).

### 2026-12-08 · Ocean: 2048 m plane + far plane 3 km (Claude, at the developer's request; laptop)
- **Why:** the dark band at the horizon (SKY-5a verification) is where the ocean plane ends before the true horizon,
  and the 1000 m far plane clipped the view. Analysis of the options (chat): the FFT cascades are periodic and read
  with a wrap sampler, so more ocean never needs more simulation; tiling copies only needs the waves read by WORLD
  position (today both ocean shaders use the mesh's local xz). Options: copies of the plane, camera-following rings
  (geometry clipmap / CDLOD, ~130k vertices for ~16 km), a projected grid, a flat far-field sea in the sky pass.
- **Developer's choice:** now only a 2× plane; the camera-following rings + reversed Z are the developer's own later
  round (with Claude tutoring). Reversed Z waits for them: at 3 km standard Z with near 0.1 m still resolves ~5 m
  (z² × 6·10⁻⁷), at 20 km ~240 m. What reversed Z will touch: the projection in `camera.cpp` (near/far swapped), the
  default depth test LESS in every PSO (ocean, objects, gizmos/lines, model preview), LESS_EQUAL in `skybox_pso.cpp` +
  the sky raster PSO, the depth clear 1 to 0 (render graph + optimized clear values), `clip.xyww` in `skybox_VS.hlsl`
  and z = w in `sky_raster_vs.hlsl`, `depth >= 1` in `sky_aerial_apply.hlsl`, the editor's depth readers (picking,
  the Texture Viewer's linearize). Reconstructions through the inverse projection keep working.
- **Change:** `ocean_scene.h`: `OCEAN_PLANE_SIZE` 1024 to 2048 m, new `OCEAN_PLANE_SUBDIV` = 1024 (2 m between
  vertices; the FFT size `OCEAN_SUBRES` stays 512, it was also the mesh subdivision before), `CAMERA_NEAR_PLANE` 0.1 m,
  `CAMERA_FAR_PLANE` 3000 m (past the far corner at 1448 m), used by `SetProjection` and `SetCameraClipPlanes`.
  Mesh 263k to 1.05 M vertices. Comments on the aerial perspective's reach updated (32 km covers the ocean up to
  scale ~20; farther reads the last slice). **The developer must VS-build.** Expected: the horizon band about half as
  tall (~4 px instead of ~8 from a few metres up).
- **Reverted the same day (developer: "I see more artifacts now, we'll fix it properly eventually"):** the plane is
  1024 m with `OCEAN_SUBRES` (512) subdivisions again, `OCEAN_PLANE_SUBDIV` is gone, and the comments on aerial perspective's reach are
  back to the original. Kept: `CAMERA_NEAR_PLANE` 0.1 m / `CAMERA_FAR_PLANE` 3000 m (comment: past the ocean's
  corners at 724 m + room to fly). The real fix is the developer's own camera-following rings round.

### 2026-12-08 · Frame spikes when flying vertically: panorama bake key 50 m to 500 m (Claude, asked; laptop)
- **Cause (code read, not measured):** the SKY-4 panorama bake key holds the camera height in 50 m steps, so flying up
  or down rebakes after every pause of 8 frames. A bake stalls the frame: `UpdatePhysicalSkyEnvironment` Flushes the
  direct queue, `BuildEnvironment` allocates a new 1024² cube + irradiance maps, runs the 4096-sample specular
  convolution and waits on the compute fence (CPU), then the importance map is rebuilt. The panel's "Physical sky
  bakes" counter shows each one.
- **Fix A (done):** height steps of 500 m (`key.values[6] = round(km × 2)`); the live raster sky still uses the exact
  height. **The developer must VS-build.**
- **Planned B (developer: "an amazing solution", to do):** no CPU waits in a bake: persistent environment textures
  (no allocation per bake, two sets so frames in flight keep reading the old one), GPU-side queue waits instead of
  Flush / WaitForFenceValue, swap when the compute fence is done. C (filtered importance sampling, fewer samples) can
  follow. Best before or with SKY-6 (time of day moves the sun, so bakes get frequent). Plan written for another
  session: `docs/tasks/async-environment-bake.md` (queued in EV `CLAUDE.md`).

### 2026-12-08 · Fix B phase 1: the environment bake without CPU waits (Claude task; laptop)
- **What changed** (`ocean_scene.cpp/.h` only): `BuildEnvironment` is split into `StartEnvironmentBuild` (records the
  mips, PanoToCubemap and both convolutions on the compute queue, submits, returns the fence value) and
  `ApplyEnvironment` (the swap: skybox cube, irradiance maps + SRVs, `m_envImportanceDirty`, `SetIBLTextures`).
  `BuildEnvironment` = start + `WaitForFenceValue` + apply, still used by the rare user-triggered paths (HDR file,
  unticking "Physical sky", IBL shader reload).
- **The physical sky path** (`UpdatePhysicalSkyEnvironment`): CPU wait #1 (`directQueue.Flush()`) became
  `computeQueue.Wait(directQueue)` (GPU-side: the build starts after the frame that baked the panorama). CPU wait #2
  became a pending build (`m_pendingEnvironment` + `m_pendingEnvironmentFence`): every frame checks
  `IsFenceComplete`, and the first frame it's done swaps it in (+ bake counter), the same frame the "Env Importance"
  pass rebuilds the importance map, so the path tracer's pdf and lighting still change together.
- **Guards:** no new bake while a build is pending (it reads `m_skyPanorama`; added to the bake condition in
  `RecordRenderGraph`). Unticked while pending: the result is dropped when it completes (only applied while
  "Physical sky" is on). A synchronous build drops a pending one (the compute queue runs in order, so the pending one
  finished first and the new one replaces it); if that was the first physical build, `!m_physicalSkyEnvironmentActive`
  rebakes it. `UnloadContent` releases the pending maps (`Application::Run` flushes every queue before it).
- **Resource states:** unchanged from before: the new textures are touched only by the compute queue until the swap,
  and the direct queue's first use transitions them to PIXEL_SHADER_RESOURCE.
- **TEMP (remove after the measurement):** `#include <chrono>` + a `steady_clock` timer around
  `UpdatePhysicalSkyEnvironment`, shown in the Path Tracing panel as "Env update CPU: last, max" with a "Reset max"
  button; the bake counter line shows "(building)" while a build is pending.
- **Check:** `cl /Zs` on `ocean_scene.cpp` clean (only the old warnings). **The developer must VS-build.**
- **Expect:** the CPU stall is gone, but the GPU work isn't: the specular convolution is ~2.1 M texels × 4096 samples
  ≈ 8.6 G samples. On the compute queue it overlaps the frames instead of blocking them, so a GPU-time bump spread
  over a few frames may stay; if the Stats graph shows it, that's phase 3 (filtered importance sampling, fewer
  samples), not phase 2. Numbers before/after: to be measured (task file "Tests").

### 2026-12-08 · Fix B phase 1: tests (Claude, laptop RTX 3070 Ti, Release + Debug builds by the developer)
- **Method:** the Stats panel's "max" = the worst frame of the last 120 frames (~0.3 s). Screenshot bursts make
  ~10–12 ms frames themselves (measured idle: max 9.5–12.5 ms), so every reading is ONE screenshot at a set delay
  after a sun change (Light Parameters, sun Y typed), 2.5 s rest between changes; one process does click + type +
  wait + capture (scratchpad `suntest.ps1`).
- **Sun changes (ocean scene, physical sky):**

  | delay after the change | bakes | worst frame (120 frames) | env update CPU max |
  |---|---|---|---|
  | 150 ms | (building) | 89.8 ms | 6.8 ms |
  | 300 ms | done | 95.8 ms | 6.2 ms |
  | 450 ms | done | 57.7 ms | 6.0 ms |
  | 600 ms – 2.5 s | done | 4.3–5.0 ms | 5.9–7.1 ms |
  | control (same value, no bake) | – | 4.7 ms | 0.000 ms |

  Idle frame 3.05 ms; over the 120-frame window the average rises to 5.08 ms, so the bake costs ≈ 250 ms of extra
  frame time spread over a few frames of 60–95 ms. **Before (reference):** the synchronous path (unticking "Physical
  sky", Flush + HDR build + CPU fence wait) blocked the CPU for 339 ms in one frame; the old bake did the same work.
- **Findings:** (1) the CPU stall is gone, but the spike is not: the 4096-sample specular convolution on the compute
  queue starves the graphics queue on this GPU (frames wait behind it). The fix for the spike is phase 3 (filtered
  importance sampling, far fewer samples) or slicing the convolution over frames, not phase 2. (2) The build START
  costs ~6 ms CPU per bake (goal < 0.5 ms): the per-bake allocations (cube, PanoToCubemap staging texture, irradiance
  maps, views) = phase 2's target.
- **Passed:** bakes + importance builds count up together (sun sweep: 9 bakes; fly to ~2 km and back: 9 to 13 to 17
  bakes, importance 14 to 18, one bake per 500 m); untick during a build (0 ms after the change; the sync rebuild then
  took 437 ms instead of 339 = it waited for the running build, whose result was dropped: bakes unchanged, HDR sky +
  reflections, no stale physical cube), tick again rebakes; hot reload of `sky_panorama.hlsl` (timestamp touch)
  rebakes; path tracer (Cornell box + physical sky): the accumulation restarts when the new environment swaps in,
  env NEE on (7,720 spp) vs off (10,322 spp) region means equal within 0.01 of 255 (walls, floor, box, sky, ocean) =
  importance map and cube swap together. `UseEnvNee` restored, highlights cleared.
- **FAILED, Debug build:** ticking "Physical sky" stops at D3D12 ERROR #527 RESOURCE_BARRIER_BEFORE_AFTER_MISMATCH:
  the compute list's barrier on "Physical Sky Panorama" subresource 1 says before = COMMON, the real state is UAV
  (from the bake pass), raised in `StartEnvironmentBuild` (log captured with an OutputDebugString listener, scratchpad
  `dbwin.ps1`). **Cause: an engine bug that predates fix B** in `ResourceStateTracker::ResourceBarrier`: when a
  list already has a final-state entry for a resource (here mip 0, from GenerateMips' first SRV barrier) and then
  transitions a subresource it has not touched yet (mip 1), `GetSubresourceState` falls back to the entry's default
  state COMMON instead of making it a pending barrier resolved against the global state. The old synchronous code
  recorded the same compute list, so it fails the same way; Debug was never run with the physical sky (the Debug exe
  dated from 2026-11-23). Related: `CommitFinalResourceStates` overwrites the global entry with the list's partial
  view, and an ALL-subresources transition only visits subresources listed in the map. Release tolerates the wrong
  before-state (images correct), the debug layer does not.
- **Evidence** (`C:\Projects\DX12\Resources\Screenshots\PathTracing\Sky\`): `fixB_sun_sweep_frame_max.png`,
  `fixB_cornell_envnee_on_7720spp.png`, `fixB_cornell_envnee_off_10322spp.png`, `fixB_debug_layer_error527.log`.
- **TEMP timer stays** until phase 2 is decided (it measures phase 2's effect).

### 2026-12-08 · ResourceStateTracker: subresources a command list hasn't touched (Claude, developer's choice)
- **Fix** (`EV-Engine/source/DX12/resource_state_tracker.cpp` only, no header change): a final-state entry created by
  a single-subresource transition gets the base state `g_unknownState` (a sentinel). Then: (1) a later transition of
  a subresource the list hasn't touched becomes a pending barrier (resolved against the global state at submission)
  instead of COMMON-to-X; (2) an ALL transition on a partly known entry visits every subresource
  (`CD3DX12_RESOURCE_DESC::Subresources`, planes included), unknown ones pending; (3) a pending ALL against a global
  entry with per-subresource states visits every subresource, not only the listed ones; (4)
  `CommitFinalResourceStates` merges a partial entry into the global one instead of replacing it; (5)
  `GetResourceState` (snapshot/restore of the texture viewer, model preview, readback) resolves an unknown base from
  the global state.
- **Check:** `cl /Zs` clean. **Debug rerun PASSED** (developer rebuilt Debug + Release): tick "Physical sky", four
  sun changes (bakes 1 to 5, "(building)" seen), untick during a build + tick again, Textures panel thumbnails and the
  Texture Viewer on "Env Importance" (10 mips: the snapshot/restore path): 0 D3D12 errors/warnings in the captured
  OutputDebugString log (EV's own lines present, so the listener worked), process alive throughout.
- **Next session: phase 3** (filtered importance sampling for the specular convolution; the frame spike).

### 2026-12-08 · Fix B phase 3: 1 sample for mip 0, 1024 for mips 1–4 (Claude, developer: "yes start it")
- **Finding:** `ibl_specular.hlsl` already did filtered importance sampling (GPU Gems 3 ch. 20 §20.4, eq. 13, +1 mip
  bias); only the sample count was high. Work per build was 512² × 6 × 4096 for mip 0 alone = 75% of the 8.6 G
  samples, and mip 0 is roughness 0: GGX with α = 0 puts every half vector on N, so all 4096 samples read the same
  texel. One read is exact.
- **Change:** `ibl_specular.hlsl`: the loop moved into `Prefilter(N, roughness, count)` (sources cited: Karis 2013
  p. 5–6 `PrefilterEnvMap`, n = v = r + NoL weighting, verified in the PDF; GPU Gems 3 §20.4); roughness 0 does one
  `SampleLevel(N, 0)`. `ocean_scene.cpp`: `g_specularSampleCount = 1024` replaces the literal 4096. Work per build:
  8.6 G to 0.53 G samples (16× less).
- **Measured** against 4096 with a TEMP block in the shader (removed): the mip 1 dispatch wrote the display-space
  difference |x/(1+x)| of N vs 4096 samples for roughness 0.25/0.5/0.75/1.0 into R/G/B/A; the Texture Viewer's Auto
  read the min/max per face. Worst cell over 6 faces × 4 roughness values:

  | samples | photo HDR (sun + clouds) | physical sky (sunset) |
  |---|---|---|
  | 64 | 0.114 | – |
  | 256 | 0.053 | – |
  | 1024 | 0.018 | 0.005 |

  Each 4× more samples lowers the mip each sample reads by one (½·log₂4), so the difference is "how many mips
  blurrier", not noise. At 64 the high-roughness samples hit the clamp at mip 10 (1 texel per face), which is why face 3
  was off by ≥ 2.5% everywhere. 0.018 = 1.8% of the display range in the worst pixel next to the photo's sun.
- **Check:** the cleaned shader hot reloads ("Reloaded" in the Shaders tab); mip 0 of the new map looks like the old.
  The C++ constant needs the developer's VS build. **Developer rebuilt Release: "indeed better"** (seen, not yet
  measured). **Still to do:** measure the sun-drag spike (single shots, `suntest.ps1`, same table as phase 1).
- **Work-in-progress push** (developer's request, leaving): fix B phases 1 + 3, the tracker fix, far plane 3000 +
  500 m bake key. The TEMP "Env update CPU" timer stays on purpose until phase 2 is measured.
- **Editor bug found (not fixed):** the Texture Viewer's Auto applies the PREVIOUS request's range on the click frame
  (`editor.cpp`: `rangePending` is read before the button, and `RequestRange` keeps the old `m_rangeResult` for the
  same texture), so every Auto shows the result of the click before it. Workaround used: one priming Auto per face.
  Also seen: each rebuilt "Specular Irradiance Texture" stayed in the Textures list (5 rows after 4 rebuilds, live
  textures 75 to 84); not checked whether that is a leak or the viewer/readback holding references.
- **Evidence** (`C:\Projects\DX12\Resources\Screenshots\PathTracing\Sky\`): `fixB_phase3_err_256_vs_4096_photoHDR.png`,
  `fixB_phase3_err_1024_vs_4096_photoHDR.png`, `fixB_phase3_err_1024_vs_4096_physsky.png`.

### 2026-12-08 · Fix B after phase 3: the sun-drag spike measured, phase 2 built (Claude, laptop RTX 3070 Ti)
- **Measured** (Release with phase 3, ocean scene, physical sky; same method as "Fix B phase 1: tests": one screenshot
  per sun change at a set delay, Stats max = worst of the last 120 frames, `suntest.ps1`):

  | delay after the change | bakes | worst frame, phase 1 | worst frame, phase 3 |
  |---|---|---|---|
  | 150 ms | done | 89.8 ms | 15.6 / 16.9 ms |
  | 300 ms | done | 95.8 ms | 18.1 / 19.0 ms |
  | 450 ms | done | 57.7 ms | 5.6 / 5.3 ms |
  | 600 ms – 2.5 s | done | 4.3–5.0 ms | 5.4–6.0 ms |
  | control (same value, no bake) | – | 4.7 ms | 3.6–5.2 ms |

  The bake is now finished by 150 ms (phase 1: still "(building)"). The spike went from ~60–95 ms to ~16–19 ms, one
  frame. "Env update CPU" max = 8.5–9.3 ms (running max: the Reset click missed, the button sat at the clipped end of
  the line), so most of what's left is the build START on the CPU: the per-bake allocations, ~85 MB (cube 1024² × 6
  with 11 mips in RGBA16F ≈ 67 MB, specular 512² × 6 × 5 mips ≈ 17 MB, diffuse, views) = phase 2's target.
- **Phase 2 change** (`ocean_scene.cpp/.h` only, no engine change): two persistent sets `m_physicalSkyMaps[2]`
  {cube, diffuse, specular, their SRVs}, made on first use; `StartEnvironmentBuild` allocates only when the maps it gets
  are empty (HDR files, unticking, IBL reload: new textures as before). A physical sky build rewrites the set that
  isn't `m_skyboxCubemap`. Before that, a small **direct** list transitions that set to COMMON: frames already
  submitted may still read it, and it sits in PIXEL_SHADER_RESOURCE, which a compute list's barriers can't name (EV
  resolves pending barriers on the submitting queue). `computeQueue.Wait(directQueue)` then covers the bake and that
  list, so no CPU-side "retired at fence N" bookkeeping is needed (the task file's plan had one). The cube already had
  `ALLOW_UNORDERED_ACCESS` (copied from the panorama's desc), so `PanoToCubemap` never used its staging texture for
  the physical sky. Side effect: the Textures list no longer grows by one set per bake.
- **TEMP panel:** "Reset max" moved in front of the "Env update CPU" text (it was clipped at the panel's edge).
- **Check:** `cl /Zs` on `ocean_scene.cpp` clean. **The developer must VS-build OceanRenderer (Release + Debug; the
  engine is unchanged).** Then Claude: sun sweep (spike + CPU max, goal < 0.5 ms), Debug run with the OutputDebugString
  listener (the new COMMON transition is exactly what the debug layer judges), untick during a build, PT env NEE A/B.

### 2026-12-08 · Fix B phase 2: tests, TEMP timer removed, task DONE (Claude, laptop RTX 3070 Ti on AC power)
- **Caveat on the phase 3 numbers above:** the developer plugged the laptop in during that test, so part of it ran on
  battery (lower GPU clocks). Everything below is on AC power, viewport 1452 × 1013 (the right dock was widened
  so the timer line wasn't clipped), so the table compares only roughly with the earlier ones (1852 px wide).
- **Release, sun sweep** (same `suntest.ps1` method, "Reset max" now working):

  | delay after the change | worst frame (120 frames) | env update CPU max |
  |---|---|---|
  | 150 ms | 12.5 ms (first change: makes set 2) / 11.0 ms | 5.05 ms (first) / 0.22 ms |
  | 300 ms | 4.5 / 7.8 ms | 0.26 / 0.24 ms |
  | 450 ms | 4.0 / 4.8 ms | 0.62 / 0.25 ms |
  | 600 ms – 2.5 s | 4.5–5.5 ms | 0.27–0.59 ms |
  | control (same value, no bake) | 5.0–5.4 ms | 0.000–0.001 ms |

  Build start on the CPU: ~9 ms to 0.2–0.6 ms (goal < 0.5 ms: met on most bakes, 0.59/0.62 on two). The one-off 5 ms
  is the second set being made. Worst frames are mostly at the control's level; a bump of up to ~6–8 ms over the
  control is still seen in some 150–300 ms shots: the GPU convolution sharing the GPU with the frame, not the CPU.
  Whole story (worst frame after a sun change): 339 ms CPU stall (sync) to 60–95 ms (phase 1) to ~16–19 ms (phase 3) to
  ~5–12 ms (phase 2).
- **Untick during a build:** the sync HDR rebuild now takes 44–49 ms (was 339–437 ms before phase 3); HDR sky +
  reflections back, tick again rebakes (counter +1). The builds are now so short that the click (~60 ms after the
  change) always landed after the swap, so the "drop the pending build" path wasn't hit again (unchanged code, passed
  in phase 1).
- **Debug build, OutputDebugString listener:** 11 bakes (9 of them rewrite an existing set, so the direct-queue COMMON
  release ran 9 times; one after an untick/tick, the case where neither set is the environment), 0 D3D12
  errors/warnings in the log, process alive throughout (Debug breaks on warnings). Debug build start: ~1.0 ms CPU.
- **Not rerun:** the PT env NEE on/off A/B. Phase 2 doesn't touch the swap order (cube, IBL maps and the importance
  map still change in the same frame); the PT's reset compares the cube's SRV pointer, which alternates between the
  two sets, so it still changes on every swap.
- **TEMP removed:** the "Env update CPU" line + "Reset max", `m_envUpdateLastMs/MaxMs`, `#include <chrono>` (`cl /Zs`
  clean). **The developer must VS-build OceanRenderer again** (only the panel line goes away).
- **Fix B is DONE** (phases 1, 2, 3). Possible later step if the leftover bump matters with SKY-6's moving sun: split
  the specular convolution over a few frames (one mip or face per frame) or lower the compute queue's priority.

## 2026-12-09 · SKY-6a issued: time of day (dev PC)

- **Developer's choices:** the simple solar model (declination + hour angle, no equation of time), and "can the engine
  pick up the current time when it starts?" = yes: the PC's clock + time zone at startup. 6b (Mitsuba `sunsky` check):
  Claude installs Mitsuba 3 + numpy, compares, then removes them again (developer: "clean up afterwards").
- **Claude's plumbing (uncommitted, `cl /Zs` clean, the developer must VS-build OceanRenderer):**
  - new `OceanRenderer/include/sun_position.h` + `source/sun_position.cpp` (added to `OceanRenderer.vcxproj`):
    `TimeOfDay` (φ, λ, day of year N with 0 = Jan 1, clock hours, UTC offset), `ReadPcClock` (done: `localtime_s` /
    `gmtime_s`, offset = local − UTC clock with a day/year wrap), and the developer's three functions.
  - `ocean_scene.h/.cpp`: `m_sunFromTimeOfDay` (on at startup), `m_timeOfDayFollowPcClock`, Play + Speed (simulated
    s per real s, wraps into the next day), "North" (turns the compass around +y), `UpdateSunFromTimeOfDay` before
    the sky updates in `OnUpdate`: writes the light's Position only when the sun moved > 0.1° (a clock sun creeps
    every frame and would never get 8 still frames for its bake; 0.1° ≈ 24 s of real sun), keeping Position's length.
    The bake ignores the 8-frame rule while Play runs (bakes whenever the last build finished, Fix B).
    `ApplyOceanPreset` turns the clock off (the preset's sun wins; `--preset` at startup too).
    **`m_physicalSky` now starts ON** (a clock sun with the HDR photo's painted sun makes no sense).
  - Light Parameters panel: "Time of day" header (latitude, longitude, Follow PC clock, day of year shown as a
    date, clock time as hh:mm, UTC offset, Play/Pause + Speed, North, readouts "Declination, hour angle" and "Sun:
    elevation, azimuth" from the developer's functions); Position is greyed out while the clock drives it.
  - EV's compass: +x east, +y up, +z north (left-handed y-up seen from above: north at the top, east to the right).
- **The developer's ONE TODO(human)** in `sun_position.cpp`: A `SunDeclinationDegrees` (yearly cosine), B
  `SolarHourAngleDegrees` (clock to UTC to solar time to 15°/h), C the sun in the equator frame (E, M, P), D the tilt
  by φ into (east, north, up) + EV's axes. Checkpoint 1 after A + B (panel readout), checkpoint 2 = Play one day.
- **Sources (verified 2026-12-09):** Wikipedia "Position of the Sun" §Calculations (δ = −23.44°·cos(360°/365·(N+10)),
  N = 0 on Jan 1, sine-only error up to 0.26°); "Hour angle" §Solar hour angle (0 at solar noon, negative before);
  "Solar zenith angle" §Formula; "Solar azimuth angle" §The formula based on the subsolar point (Zhang et al. 2021:
  unit vector x east, y north, z up, λs − λo = −h). The E, M, P frame derivation is mine (it gives Zhang's
  components). Solar time = clock − offset + λ/15 (no equation of time: up to ~16 min off).
- **Expected numbers** (`sky6_ref.py`, scratchpad): 52° N 5° E, June 21 (N 171), 13:40 UTC+2: δ +23.43, h 0, elevation
  61.4°, azimuth 180 · Dec 9 (N 342) 15:00 UTC+1: δ −22.86, h +35.0, elevation 9.1°, azimuth 212.4 · Dec 9 08:30:
  h −62.5, elevation −2.5 (before sunrise) · equinox noon 52° N: elevation 37.5 (δ −0.5 at N 80).
- **Board:** SKY-6 topic board (node on the SKY hub): ③ 6a with a three.js sun-path card (tested in headless Chrome),
  the yearly-wave, Madrid clock, searchlight and ramp tool cards; ④ 6a with the code shape, 🔒 nodes A–D,
  checkpoints; ⑤ SKY6.Q1–Q4 + SKY6.1–4 with the key; ⑥.
- **Next:** the developer writes A + B, builds, checkpoint 1; C + D, checkpoint 2; review. Then 6b (Mitsuba).
- **Same evening:** A + B written by the developer (two points open: A still returns the placeholder, B divides the
  latitude instead of the longitude by 15). Stuck at C (the E, M, P frame vs EV's axes) and stopped for the day.
  Board: card A got a facts block (the tropics, ±23.44° at the solstices; the developer had read δ's range off the
  latitude slider), and a new "C foundations" section (frame + globe analogy, a 3D E/M/P card with the flat part and
  its readouts, 4 small steps + an endpoint table) sits before C; the C/D section moved down.
- **2026-12-10, A + B reviewed:** both points fixed by the developer (A returns `value`, B divides the longitude).
  A peaks at N = 172 (Wikipedia's form peaks at 172.5): N 171 gives +23.43, N 354 −23.44, N 80 −0.30, all inside the
  end checks. `XM_2PI * (dayOfYear - peak) / 365` multiplies by a float first, so no int division. Both mistakes on the
  ④ card. Next: VS build + checkpoint 1, then C from the foundations section (guiding questions, no line on the first ask).
- **C foundations rebuilt (developer: "still vague", new terms like Greenwich and pole star):** the old foundations card
  compared M to "the globe's Greenwich", a term that was never explained. Now two sections in 3 layers, each with a
  three.js card (tested in headless Chrome): C1 Earth (axis, equator, latitude/longitude, meridian, Greenwich 1884,
  UTC; h and δ measured at Earth's centre), C2 the sky ball (celestial sphere, Polaris < 1° from the pole, celestial
  equator, δ and h = a latitude and longitude on it), C3 standing in NL (P 52° above north, the sky's equator crosses
  the horizon due east/west, M = its highest point 38° above south), then C4 the frame + the recolored 3D frame card
  (h and δ arcs) + the 4 small steps. First board on the color key (profile v1.10): red δ, blue h, green P, purple M,
  orange E on every C/D card and in the 3D cards (Patroni's dark-theme text colors); colored inline code shows its
  backticks raw, so colored code names are written without backticks. ② got an orientation reading list (PVEducation
  Motion of the Sun, Wikipedia Celestial sphere / Celestial equator / Polaris / Greenwich; the PVEducation Elevation
  Angle + Sun's Position pages hold the finished formula: after D only).
- **C done (2026-12-09, the developer's code, all 5 end points pass):** E = −sin h·cos δ, M = cos δ·cos h, P = sin δ,
  angles converted with `XMConvertToRadians` once at the top; temporary `return XMFLOAT3(E, M, P)` until D. Path there
  (for "My mistakes vs how it should be"): atan2 for the parts (angle vs length: `sin(P)`); latitude/longitude used
  in C (longitude is already in h, latitude is D's); M/P swapped (sin vs cos for start/towards); `h` held `sin(-h)` so
  `cos(h)` became cos of a sine (fixed by naming angles and parts apart); E's shrink sin δ instead of cos δ; the west
  minus lost and found again; degrees into sin/cos. What worked: ONE test per message (the developer asked for step by
  step after a 4-point review), each test an end point from the board.
- **D math derived by the developer (2026-12-09):** green(P) = cos φ·north + sin φ·up, purple(M) = cos φ·up − sin φ·north,
  sun = E·east + M·purple(M) + P·green(P) (right first time in vector form). Stumbles: longitude instead of latitude
  for φ, M first started on E (E never tilts), "what are north and up?" (ground arrows vs sky arrows, answered with
  EV's x/y/z table). The code step failed on C++ only (XMFLOAT3 has no operators, `float` for a direction); the
  developer had to leave and asked for the answer: given the slot form (x = E, y = M·cos φ + P·sin φ, z = −M·sin φ +
  P·cos φ) + why. Not built yet.
- **SKY-6a DONE (2026-12-09):** Claude checked the lines numerically before the build: June 21 solar noon 52° N =
  61.44° due south, equinox noon 38.0° south, equinox 09:00 solar at the equator 45.0° due east, June 18:00 solar
  18.3° at azimuth 285°, December noon 14.6° south, every vector length 1.0000. The developer built OceanRenderer
  in VS and played a day: "the day plays correctly". Cleanup before the push: TODO(human) + blank instructions
  removed, the commented-out first try removed, short function headers kept (+ a PVEducation source line for the
  declination model), "Blank A/B/C+D" wording gone from `sun_position.h`. Next: 6b (Mitsuba `sunsky` check).

## 2026-12-10 · SKY-6b: EV's sky vs Mitsuba `sunsky` + a brute-force reference (Claude, laptop)

- **Setup:** Mitsuba 3.9.1 + numpy in a throwaway venv (deleted afterwards, the developer's "clean up afterwards").
  EV's window was NOT driven (the developer was using the laptop for an exam), so EV's side is a numpy port of
  `sky_common.hlsli`, `sky_transmittance.hlsl` (direct, no 256×64 LUT), `sky_multiscattering.hlsl` (the 32×32 LUT,
  read bilinearly) and `IntegrateSkyView` (30 steps); the 192×108 sky view interpolation is skipped. Metric:
  L_sky / E_sun at the ground in each model's own units (1/sr), so the sun's color and the units cancel. Suns 61.4°
  (June noon 52° N) and 30°, camera 10 m, ground albedo 0.1 in both. Mitsuba `sunsky`: up = +z, sky and sun evaluated
  apart (`sun_scale` / `sky_scale` 0), the sun integrated over its 0.5358° disk.
- **EV vs a brute-force Monte Carlo of EV's own medium** (delta tracking, NEE at every event, all orders, spherical
  planet; 200k / 100k paths per channel): port ÷ truth, R/G/B. 61.4°: zenith 0.959/0.991/0.999, 45° up away
  1.003/0.985/0.988, 10° up side 0.981/0.977/0.972, 45° up towards the sun 0.889/0.938/0.968. 30°: zenith
  0.995/0.985/0.999, away 0.990/0.970/0.968, side 0.975/0.957/0.941, towards 0.875/0.923/0.950. So EV computes its air
  right; the loss towards the sun = Hillaire's isotropic 2nd+ bounces (§5.5) missing the Mie forward peak.
- **EV vs Mitsuba (T 1–4):** colors + sky shape match T ≈ 2 (zenith blue/red at 61.4°: EV 6.16, T 1 7.30, T 2 5.59,
  T 3 4.26); EV's sky is ≈ 0.5× as bright next to its sun (zenith green 0.0154 vs T 1 0.0262, T 2 0.0319). Mitsuba's
  spectral variant at 550 nm gives 0.028 (RGB 0.026), so the gap is the air model, not an RGB quirk. Hand check:
  single Rayleigh alone ≈ τ·p = 0.108 × 0.106 ≈ 0.011; EV's Mie depth is only ≈ 0.005 (very clean air). Near the
  horizon EV is warmer than every Mitsuba sky (blue/red 2.34 vs 2.65–2.90 at 2° up). Not checked: how much aerosol
  Hosek–Wilkie's T 1 holds.
- **Verdict:** high-sun colors within the expected range (plan.md SKY-6 row) = PASS.
- **Figures:** comparison sheet as a claude.ai artifact "EV sky vs Mitsuba" (fisheyes at one exposure / colors only,
  profile chart, tables); files + scripts (compare.py, mc_truth.py, spectral_check.py, render_figs.py) in
  `C:\Projects\DX12\Resources\Screenshots\PathTracing\Sky\sky6b\` (laptop, outside the repo).
- **GPU spot check (same day, after the exam, the developer closed EV):** Release build, Time of day June 21 13:40
  UTC+2 (readout 61.4°, azimuth 180; Position (−0.004, 387.549, −210.978)), "Physical Sky Panorama" texels in the
  Texture Viewer vs the port at the same texel directions × Sun irradiance 5: (1025, 28) zenith-ish, (1025, 256) 45° up
  away, (7, 256) 45° up towards the sun, (1537, 455) 10° up side: GPU ÷ port 0.999–1.003 in every channel (camera ≤ 10 m;
  a 50 m camera would give 1.003–1.017). So the port = the shaders, LUT interpolation included, and the whole 6b
  comparison holds for EV's real output. Evidence: `gpu_*.png` + `gpu_check.py` in the sky6b folder.
- **Open:** the PT vs Mitsuba EXR check waits for S0 task 5. Optional art knob: more haze (Mie × N) moves EV towards
  T 3–4.
- **SKY-6 DONE = SKY DONE.** Optional FOG: the developer skipped it again ("ask me at the next milestone"): ask
  when M3 ends, before M4. Next: back to M3 (S0 task 1, then step 6, 6b, 7).
- Committed with the developer's own change in `ocean_scene.h` (Light Parameters panel open at startup, aerial
  perspective Distance scale default 23×).

## 2026-12-10 · S0 task 1a issued: emissive strength + double-sided emitters (laptop)
- **Patroni was down** (MCP SELF_SIGNED_CERT_IN_CHAIN on the laptop), so this round was issued in chat; the S0 board
  update is queued in EV `CLAUDE.md` "Pending Patroni updates".
- **Task 1 split in two rounds:** 1a = `KHR_materials_emissive_strength` + `doubleSided` emitters; **1b** = the emissive
  texture in the path tracer (a per-instance texture table + uv at the hit / at the NEE point), which also drops round
  3d-1's "emissive texture means ignore the color" rule. Dropping that rule without the texture would light the whole
  DamagedHelmet (factor 1, 1, 1 + texture) and the whole Cornell pendant.
- **Scenes on the laptop:** the Bokšanský glTFs weren't here (assets are git-ignored). Downloaded from
  boksajak.github.io/files/… (Cornell 2026, Whitted, Walter, Cook-Torrance Watch; not the 1.16 M-triangle Modern watch,
  no EXRs yet), embedded images unpacked to `<scene>_imageN.png` + Cornell's version "6.4" set to "2.0" (same
  stopgap as 2026-12-03; script in the session scratchpad).
- **Emitters in the scenes** (read from the JSON): Whitted disk (1, 1, 1) × 120, no texture, one-sided; Walter overhead
  (1, 1, 1) × 25, one-sided; Cornell pendant (1, .92, .8) × 15000 + texture, one-sided; Cook-Torrance LEDs (1, 0, 0) ×
  1.8 + texture, **double-sided** (17 segments); DamagedHelmet (1, 1, 1) + texture, no strength.
- **Assimp facts:** glTF2 importer writes strength as `AI_MATKEY_EMISSIVE_INTENSITY` (float, only when the extension is
  present) and `doubleSided` as `AI_MATKEY_TWOSIDED` (a 1-byte bool buffer; `aiMaterial::Get(…, bool&)` reads both that
  and the int other formats store), `glTF2Importer.cpp` lines ~279 / ~376.
- **Claude's plumbing:** `MaterialProperties` gains `emissiveStrength` (1) + `doubleSided` (0) at the END (pixel.hlsl's
  cbuffer reads only the prefix) + getters/setters; Material panel "Emissive strength" + "Double-sided"; `.evscene`
  save/load (old files keep the imported values); `PtInstanceData` / `InstanceInfo` `padding` became `doubleSided`;
  `LightSample.instanceID`; **material edits now reset the accumulation** (`PtMaterialKey` per instance in the
  snapshot: base color, emissive, strength, doubleSided, hasEmissiveTexture; 48 B, no hidden padding for memcmp).
  `cl /Zs` clean (laptop scratchpad zs.bat, VS 18 vcvars64).
- **TODO(human)** (one marker in `scene.cpp`, blanks searchable as "S0 1a ·"): **A** `ImportMaterial` reads strength +
  doubleSided with the defaults kept; **B** `data.emission` × strength + `data.doubleSided` (ocean_scene.cpp; texture rule
  stays until 1b); **C** hit branch: a back hit counts for a double-sided emitter; **D** NEE: the same rule for the
  sampled point (cosLight < 0 behind it, used in the test, the pdf and the estimate).
- **Checkpoints:** 1 (after A + B, VS build EV-Engine + OceanRenderer): Whitted Spheres lit ~120× brighter than before
  (the disk shows "Emissive strength 120" in the Material panel). 2 (after C + D, hot reload): Walter's overhead light,
  tick "Double-sided": the ceiling right above it lights up. Claude then checks UseNee on/off converge to the same image.
- **Expected review point:** in C, `surface.geometricNormal` is already turned towards the ray, so the hit branch's
  `cosLight` is positive on a back hit as well (no abs needed there); in D `lightSample.normal` is the unturned front
  normal, so |cosLight| is needed in the test, the pdf and the estimate (pbrt-v4: `DiffuseAreaLight::L` `twoSided`,
  `Triangle::PDF` `AbsDot`).

## 2026-12-10 · S0 task 1a DONE (emissive strength + double-sided emitters) (laptop)
- **A** (`ImportMaterial`) passed first try: `Get` into a `float` / `bool` with `== aiReturn_SUCCESS`, setters only on
  success (defaults from MaterialProperties); nit: `doubleSided != 0` on a bool.
- **B** (instance loop) in 3 tries: the strength line dereferenced `material` without the null check twice (the check
  only guarded the color read above it); third version guards every read, strength fallback 1, `data.doubleSided`
  null-guarded 0/1. `cl /Zs` clean. **Checkpoint 1** (developer, VS build): Whitted Spheres lit, strength 120 ✓.
- **C + D** first try: C `frontFace || doubleSided`; D `abs(cosLight)` before the test, so test + pdf + estimate share
  it. Review point: C's `abs` was a no-op (GetSurfaceHit turns geometricNormal towards the ray), the developer removed
  it. Naming nit left: D reuses C's `doubleSided` variable for the light's instance. DXC clean. **Checkpoint 2**
  (developer): Walter overhead light ticked double-sided, the ceiling area above it lights up ✓.
- **Own-words why** (C and D must agree): "NEE and the bounce must account for the same lights, else dimmer" = right;
  refined: it's bias, not noise (MIS shares w_nee + w_bsdf = 1 only when both see the light; NEE-only back side
  converges to w_nee · L, BSDF-only to 0).
- **A/B by Claude** (developer's EV, SkyOff + UseNee flipped via hot reload, restored): NEE on 2460 spp vs off 616 spp,
  32² block means: panel 22.40 vs 22.01, back wall above the light 191.9 vs 190.9 /255; the uniform −0.4…−1 offset =
  the noisier image under a concave tonemap. PASS. Screenshots `Resources/Screenshots/PathTracing/S0/`.
- **Developer's request:** one `TODO(human)` marker per open blank (clickable in the ClaudeHighlights window), each
  replaced by its final comment when it passes (EV CLAUDE.md + teaching profile v1.12).
- Check-in: context 5/5 in chat only ("i knew exactly what to do"), spoilers right, big picture right minus the
  material to PtInstanceData hop.
- Markers → final comments; no `TODO(human)` left. Uncommitted. **Next: S0 1b** (emissive texture in the PT: texture
  table + uv at the hit and at the NEE point; drop the "texture means ignore the color" rule).

## 2026-12-10 · S0 task 1b issued: the emissive texture in the path tracer (laptop, chat)
- First texture in the PT; step 6 reuses the mechanism (more slots, same uv lookup).
- **Claude's plumbing:** root parameter `MaterialTextures` = ONE descriptor table at t0 space3 with
  `g_maxRtInstances × g_ptTextureSlots` Texture2D views (slot s of instance i = i·slots + s; slots = 1, emissive = 0).
  **The root signature is now full (64/64 DWORDs)**, so step 6 adds slots to this table instead of new tables. Null
  Texture2D view (`m_ptNullTextureSrv`) fills every slot each frame before the material code; static sampler s1 =
  linear WRAP (glTF default sampler = REPEAT), s0 stays linear clamp (`ptLinearClamp` still shared by the sky/env
  passes). `PtInstanceData` / `InstanceInfo` + `hasEmissiveTexture` + padding (96 to 112 B). Emissive textures load
  as sRGB (`LoadTextureFromFile(…, true)` then `MakeSRGB`), so a read is linear. `cl /Zs` + DXC (path_tracer, pt_debug)
  clean. Running EV (old root signature) was closed when checked; the new shader needs the C++ rebuild.
- **TODO(human) markers** (one per blank): **A** `TriangleUV(instanceID, primitiveIndex, barycentrics)` in
  pt_common.hlsli (uv at +48 bytes, RayQuery's (b1, b2) convention); **B** hit emission × texture(uv) when
  `hasEmissiveTexture` (path_tracer.hlsl); **C** the same at the NEE point in `SampleEmissiveLight` (map weight1..3
  of P0..P2 to (b1, b2) = (weight2, weight3)); **D** ocean_scene.cpp: bind the emissive texture into its slot, set the
  flag, drop round 3d-1's rule.
- **Checkpoints:** 1 (D + A + B, VS build): DamagedHelmet glows only where its emissive texture does (the camera sees
  it), Cornell pendant's bulb lit. 2 (C): Cornell 2026 room brightness drops to plausible (before C, NEE still sends
  untextured factor × 15000 from the whole pendant mesh); Claude runs the UseNee A/B.

## 2026-12-10 · S0 task 1b DONE (the emissive texture in the path tracer) (laptop, chat)
- **D** (ocean_scene.cpp, bind + flag) in 2 tries: `material->GetTexture` in the `if` without `material &&` (same
  null-guard pattern as 1a's B); then fine. **B** (hit emission × texture) passed; review point: the table index is
  `instanceID * PtTextureSlots + TextureSlotEmissive`, not the bare instanceID (same while slots = 1, wrong at step 6).
- **A** (`TriangleUV`) passed, then broke during the developer's own cleanup (rename n0..n2 to t0..t2 + `Load2`): the
  t2 load and the `b2 · t2` term were dropped. Symptom: the helmet's shell full of scattered cyan/yellow line
  fragments, no visor HUD (raster view correct, so material + texture fine). Claude's diagnosis: a TEMP uv-as-color
  view (red = u, green = v) showed a per-triangle patchwork with a dark corner per triangle (vertex 2 pulled to uv 0)
  instead of smooth uv islands; removed after the capture. Fix by the developer.
- **C** (NEE point × texture) in 2 tries: first `TriangleUV(…, float2(weight1, weight2))`; review point: the point is
  `weight1·P0 + weight2·P1 + weight3·P2`, so RayQuery's (b1, b2) = (weight2, weight3). DXC clean.
- **Checkpoint 2 corrected:** the Cornell 2026 pendant's emissive texture is a 1×1 WHITE pixel (`image0.png`), so C
  doesn't change that room (its brightness came from 1a's strength 15000). The helmet (factor 1, mostly black texture)
  is the only textured emitter that tests C. Developer's view on the helmet: PT visor = raster HUD ✓.
- **UseNee A/B by Claude** (helmet, SkyOff, flags restored): first try 169 vs 22,380 spp gave NEE-on 0.31/255 darker
  (accumulation had restarted: unequal spp, Jensen); redone at 27,503 vs 22,380 spp: helmet region (225 blocks of 32²)
  6.19 vs 6.18 /255, max block 0.15. PASS. At low spp NEE-on is speckled around the lamp dots: uniform-by-area triangle
  picking on a mostly black texture (unbiased, high variance; power-weighted light picking would fix it). Screenshots
  `Resources/Screenshots/PathTracing/S0/s0_1b_helmet_visor_nee_{on_27503spp,off_22380spp}.png`.
- **Own-words why** (why the uv of the exact NEE point): "the light it would get is the same, maybe occlusion?" =
  not yet: the answer (texture varies inside a triangle; NEE must estimate the same textured light as the BSDF hits,
  or MIS mixes two different lights = bias) given in chat with an example.
- Check-in: clarity 3/5; "the line + why" was right for the helmet bug; C's marker question ("which weight belongs to
  which corner?") did not help, still confused about barycentric weights (explained with corner examples).
- Markers → final comments; no `TODO(human)` left. VS left an untracked `EV-Engine/enc_temp_folder/` (remove before
  the push). Uncommitted. **S0 task 1 done. Next: M3 step 6** (plan.md: "S0 task 1, then step 6, then 6b, then 7").
- Committed + pushed 08b4007.

## 2026-12-10 · M3 step 6a issued: GGX BSDF evaluation (laptop, chat)
- **Optional M3-ref asked: SKIPPED for now** (developer); GPU checks instead (white furnace per roughness, UseNee
  A/B). Offer again before 6b (glass).
- **Step 6 split:** 6a = EVALUATE glTF's metal-roughness BSDF (GGX specular + Lambert diffuse) everywhere f is used,
  sampling stays cosine (so every MIS pdf stays cos/π and the change is isolated); 6b = VNDF sampling + lobe selection;
  6c = material texture slots (base color, metal-rough, normal map).
- **Claude's plumbing:** `Material::GetMetallic/GetRoughness`; `PtInstanceData` / `InstanceInfo` padding[3] became
  `metallic, roughness, padding` (still 112 B); instance loop fills them (no material = metallic 0, roughness 1);
  `PtMaterialKey` + metallic/roughness (64 B) so a slider edit resets the accumulation. Editor sliders + .evscene
  already existed. New `shaders/raytracing/pt_bsdf.hlsli` (included by path_tracer.hlsl). DXC + `cl /Zs` clean.
  Developer must VS-build EV-Engine + OceanRenderer before testing (until then the shader reads roughness 0).
- **TODO(human) markers:** **A** `GgxD(nDotH, alpha)` (derive the cos form from pbr-book eq. 9.16; check α = 1 gives
  1/π); **B** `SmithLambda` + `SmithG2` (height-correlated, eq. 9.20 + 9.22); **C** `EvalBsdf` (h, α = roughness² with a
  floor, F0 = lerp(0.04, base, metallic), Schlick, spec = D·G2·F / (4 cos cos), diffuse (1 − F)(1 − metallic)·base/π);
  **D** path_tracer.hlsl: EvalBsdf in the 4 NEE blocks + the bounce (pick the new direction first, then
  throughput ×= f·cos/pdf).
- **Checkpoints:** 1 (developer): an object at Metallic 1, Roughness 0.2 vs 0.7: a sharp vs a broad highlight tinted
  by the base color; Metallic 0: a white highlight on the colored diffuse. 2 (Claude): white furnace at metallic 1,
  base 1, roughness 0.2 / 0.5 / 1 (low roughness ≈ vanishes, roughness 1 slightly darker = single-scatter GGX's
  expected loss), UseNee A/B on a metal.
- **Re-scoped the same day (developer: "i already understand this fully"):** D, Fresnel and the diffuse/specular mix
  are identical to the developer's raster `pixel.hlsl`, so Claude ported them (`GgxD`, `FresnelSchlick`, `EvalBsdf`).
  The only BSDF difference is G: raster = Schlick-GGX with k = α/2 (the IBL k, used for direct light too), separable;
  PT = exact height-correlated Smith (needed by 6b: the VNDF weight F·G2/G1 cancels only with the exact Smith G1).
  Blanks now: **A** `SmithLambda` + `SmithG2`; **B** the wiring in path_tracer.hlsl (was D).
- **Project files (Claude, developer's question):** the 10 `shaders/sky/*` files + `pt_bsdf.hlsli` were not in
  EV-Engine.vcxproj; added as `None` items ("listed for editing, not built", like pt_common.hlsli). `path_tracer.hlsl`
  changed from `FxCompile` to `None` too: it is compiled at runtime by ShaderLibrary (no .cso), so VS shouldn't build
  it with FXC (SM 6.0 project default).

- **Board (2026-12-10 evening, laptop, Patroni back):** S10 topic board "S10 · GGX metal + rough surfaces (step 6)"
  under the M3 course hub (board 01a261b7-823e-7431-840a-37a8b898275b; S9 node renamed ✓). ③ 6a: a step-through
  microfacet code card (masking, shadowing, seen AND lit on a toy 1D surface), tool card cos θ to tan²θ (ladder
  example + unit-circle graph), Λ / G1 / G2 graph + endpoint numbers, why height-correlated (separable vs 1/(1+Λo+Λi),
  the raster's PBRCalculateGeometry = ggx1 * ggx2), your turn A1–A3, the bounce weight order for B, a 6b preview graph
  (weight spike at the mirror direction). ④ 6a: task, ticks, What I added, code shape, blanks A/B + 🔒 nodes,
  checkpoint 1, mistakes card. ⑤ S10.Q1–Q4 + S10.1–S10.4 + key; ⑥. Finding while testing the toy figure: on a 1D
  surface with the camera and light on opposite sides, "seen AND lit" is not reliably ≥ G1 · G1 (back-facing facets
  dominate), so height correlation is taught with the formula card, not the toy.

### M3 step 6a DONE: GGX BSDF evaluation (2026-12-11, laptop)
- **A** (`pt_bsdf.hlsli`): `SmithLambda` (tan²θ from cos θ, pbr-book 4ed eq. 9.20) + `SmithG2` = 1 / (1 + Λo + Λi)
  (eq. 9.22), first try. Own-words why height-correlated: "multiplying counts the hiding twice, so it's too dark"
  (refined: G1·G1 = 1 / (1 + Λo + Λi + ΛoΛi), the extra ΛoΛi term; tall bumps that hide from the camera are the same
  ones that hide from the light, so the two are correlated).
- **B** (`path_tracer.hlsl`): `EvalBsdf` in the lamp / env / sun / point-light NEE blocks, and the bounce picks ωi
  first, then weights f·cos/pdf = f·π (cosine pdf). Review points, one per message, fixed by the developer:
  (1) `f` was put into the two MIS weights (miss-branch sun, lamp hit): MIS weights take pdfs only, bsdfPdf restored;
  (2) env NEE evaluated f with `sunSample.direction` instead of `envSample.direction`; (3) the point lights still used
  Lambert; (4a) bounce weight `* f * bsdfPdf`, then `/ Pi`: the answer `* f * Pi` given on request; (4b) `float f`
  instead of `float3 f` (lost the gold tint).
- **Checkpoint 1** (Claude, on request; temp Cornell scenes, deleted): gold metal (1, 0.77, 0.34) at roughness 0.2
  = a sharp highlight + mirrored room, at 0.7 = a broad gold sheen, no matte color ✓. Red plastic, metallic 0: a soft
  white highlight at 0.5, close to Lambert at 1.0 ✓. Cosine sampling makes the 0.2 lobe sparkly (expected; 6b fixes it).
- **White furnace** (Claude): (a) in EV, the Cornell box with WhiteFurnace on: the 0.7 sphere has the same brightness
  as the floor next to it (158 vs 160 /255) and the 0.2 sphere reflects the open front = the sky (179 vs 180); the
  box interior sits below the sky because MaxBounces = 8 cuts the closed box (not a BSDF issue). (b) A pure-Python
  port of `EvalBsdf` (scratch, not kept), directional albedo with base color 1, by cos θo 1.0 / 0.7 / 0.4 / 0.15:
  metal r 0.2 = 0.999 / 0.998 / 0.993 / 0.957, r 0.5 = 0.916 / 0.885 / 0.844 / 0.868, r 0.7 = 0.698 / 0.691 / 0.721 /
  0.822, r 1.0 = 0.307 / 0.379 / 0.499 / 0.694: never above 1, the loss = single-scattering GGX (Kulla & Conty 2017).
  Dielectric r 1.0 = 0.97–0.99, but r 0.2 = 1.000 / 1.001 / 1.067 / **1.349**: the glTF mix (diffuse × (1 − F(ωo·h)))
  GAINS energy at grazing angles for smooth plastic. Same in the raster (same mix). Not the developer's code.
- **UseNee A/B** (Claude, gold scene, 90 s each, 40² patch means /255, off vs on): back wall 83.8 vs 85.2, floor
  78.4 vs 79.3, left wall 44.3 vs 45.1, ceiling 92.1 vs 93.4, 0.7 sphere top 79.6 vs 80.8: within ~1.5 %, the usual
  slight undershoot of the noisier image under the tonemap. The 0.2 sphere's floor reflection 29.2 vs 45.3: with NEE
  off that region is sparse sparks (glossy f·π weights up to ~600 × rare lamp hits), clipped at 255, so its 8-bit
  mean undershoots; no path in that region differs from a wall path except the shared sphere prefix. PASS.
- **Screenshots:** `Resources/Screenshots/PathTracing/S10/` `s10_6a_gold_metal_r02_r07_nee_{on,off}_90s.png`,
  `s10_6a_red_plastic_r05_r10.png`, `s10_6a_white_furnace_box.png`.
- **Own-words why B** (MIS weights = pdfs only): "f would change how much each sample counts" = half right; given in
  chat: the same path can be found by NEE and by the bounce, the two weights must add to 1 so it counts once; f is the
  same for both ways (same path), so it carries no "which sampler is better" information and breaks the sum = bias.
- **Check-in:** context 5/5; one review point per message = right ("understand the pieces rather than being
  overwhelmed"); an f-vs-pdf table on the task card would have helped, added for 6b on (teaching profile v1.16).
- Markers replaced by final comments, no `TODO(human)` left. Uncommitted. **Next: 6b** (VNDF sampling + lobe selection; the MIS pdfs change from cos/π to the real sampling pdf).

### M3 step 6b issued: GGX sampling, VNDF + lobe pick (2026-12-11, laptop)
- **Scope** (S10 board naming: 6a evaluate, 6b sample, 6c textures; knowledge.md's older "6b = RGB dielectric" comes
  after 6c). M3-ref as a separate round: skipped by the developer on Claude's advice, folded into Claude's checks
  (the developer gets the idea of the two tests + one question on reading a result).
- **Skeleton (Claude, shader only, DXC clean, no VS build):** `pt_bsdf.hlsli` gets `SpecularProbability` (p_s from
  Fresnel at ωo vs the diffuse albedo, floor 0.1, metals 1), `SampleGgxVndf` (stretch + unstretch given, Dupuy &
  Benyoub 2023 Listings 1 + 3), `PdfBsdf` and `SampleBsdf` (guards, frame, woLocal given). Markers: **A** SmithG1 +
  PdfBsdf = p_s · G1(ωo) D(h) / (4 cos θo) + (1 − p_s) · cos θi / π; **B** the cap sample (z = 1 − u.y (1 + woStd.z),
  the developer's SampleSun cone with another floor); **C** the lobe coin + local-to-world + reflect(−ωo, h); **D**
  (`path_tracer.hlsl`) bounce = SampleBsdf, f · cos / PdfBsdf with a break on lost picks, bsdfPdf = PdfBsdf, and
  PdfBsdf in the lamp / env / sun MIS weights.
- **Pre-check of the given sampler** (Claude, pure Python, scratch): the cap VNDF reflected to ωi vs the analytic pdf
  G1 D / (4 cos θo), α 0.09 / 0.49 / 1 × cos θo 0.9 / 0.3, 300k samples: the pdf's integral over the upper hemisphere =
  the sampled share above the surface within 0.001 in all 6 cases (e.g. α 1, cos 0.9: 0.526 vs 0.525 = 47 % of
  picks lost below the surface), worst 16×16 bin within sampling noise. Sources checked (pbr-book 4ed eq. 9.23 = the
  VNDF pdf, §9.6.5 the half-direction transform; Listing numbers in the cap paper).
- **Board:** S10 ③ 6b (x 2625: what changes, the f-or-pdf table (profile v1.16), the cap tool + graph, an 8-step code
  card deriving pdf_spec, the lobe mix + endpoint numbers, D's wiring, a weight graph 6a vs 6b), ④ 6b (x 3685: task,
  ticks, What I added, code shape, blanks A–D + 🔒 nodes, checkpoint 1, mistakes card); ⑤ moved to 4545 (+ S10.Q5–Q7,
  S10.5–S10.7, answers on the key board), ⑥ to 5605 (+ 4 I-cans, where 6b can bite).
- **Endpoint numbers for A:** G1(0.5, α 0.5) = 0.861; roughness 0.5, ωo = ωi = n: pdf_spec 1.273, white plastic
  PdfBsdf 0.414, gold 1.273; α 1 from above: 1/(4π) = 0.0796.

### M3 step 6b DONE: GGX sampling, VNDF + lobe pick (2026-12-11, laptop)
- **Walked through step by step in chat** (developer: "walk me through it step by step because im not connecting the
  dots"), one small piece per message. Asked about first: 1/sr, VNDF, D(h), f, ∝, woStd.z, dθ, red α, the sun disk;
  card 4 got a pink pdf_spec lobe from step 6 on (its α slider changed nothing before step 6), and a ring code card
  (why the cap point's x/y are sin θ·cos φ, sin θ·sin φ looking down the z axis).
- **A** (`pt_bsdf.hlsli`): `SmithG1` = 1 / (1 + Λ); `PdfBsdf` = p_s · G1(ωo) D(h) / (4 cos θo) + (1 − p_s) · cos θi / π.
  **B**: the cap point z = 1 − u.y (1 + woStd.z), sin θ, φ = 2π u.x, hStd = point + woStd. **C**: the lobe coin,
  local-to-world h, ωi = reflect(−ωo, h). **D** (`path_tracer.hlsl`): bounce = SampleBsdf, f · cos / PdfBsdf, break on
  pdf or cos ≤ 0, bsdfPdf = PdfBsdf, PdfBsdf in the lamp / env / sun MIS weights. The developer added
  `#include "pt_common.hlsli"` to `pt_bsdf.hlsli` (RandomFloat, Pi).
- **Review points, one per message, fixed by the developer:** the coin compared `rng` instead of `RandomFloat(rng)`
  (twice, once a discarded return value); a hand-written reflect mirrored in n instead of h; a missing return; C++ `&`
  in HLSL (DXC "pointers are unsupported"); a missing semicolon; bsdfPdf = cos/pdf, then the weight × pdf instead of
  ÷; the MIS lines called SampleBsdf (with `-direction, rng`) instead of PdfBsdf; wo = −direction then a dirToOrigin
  vector (now `-ray.Direction`); float3 metallic/roughness (truncation warnings). The developer also removed the
  now unused `bounceOrigin`.
- **Claude's checks (M3-ref folded in):** DXC `cs_6_5` clean, no warnings. Python port of the developer's
  SampleBsdf + PdfBsdf, 300–400k samples, share of picks above the surface vs ∫PdfBsdf: white plastic r 0.5 θo 30°
  0.9939 / 0.9939; gold r 0.3 0.9913 / 0.9914; gold r 1.0 θo 0° 0.5005 / 0.5000; red plastic r 0.7 θo 60° 0.9637 /
  0.9635; sharp plastic r 0.1 θo 70° 1.0000 / 1.0000 (fine grid; the coarse one read 0.857 because it can't resolve a
  ~1° lobe); worst bin within noise. Endpoint PdfBsdf at ωo = ωi = n: plastic 0.414, gold 1.273 (= the board's numbers).
- **Checkpoint 1** (developer): "i think it looks right now".
- **In EV** (Claude, new check scene `scenes/checks/check_ggx_gold.evscene`, the 6a gold scene: r 0.2 left, r 0.7
  right; 2560×1600, Release, night sun): (a) UseNee A/B, 90 s each, 40² patch means /255 on vs off: back wall 82.9 vs
  82.8, floor 75.6 / 75.3, left wall 37.7 / 37.6, right wall 37.9 / 37.8, ceiling 43.8 / 43.5, r 0.7 sphere 55.5 /
  55.4, r 0.2 sphere 32.2 / 32.1, r 0.2 floor reflection 61.5 / 61.1: PASS. (b) vs 6a (same spots, 6a shot shifted
  −20, +12 px): walls within 0.5 of 255, so the same average; noise (patch std, includes real shading) with NEE off:
  back wall 11.0 to 4.4, r 0.2 sphere 19.1 to 3.1; with NEE on, back wall 3.0 to 1.6, r 0.2 sphere 5.6 to 2.5. 6a's
  NEE-off undershoot on the r 0.2 sphere (22.5, its floor reflection 40.1, from clipped sparks) is gone (32.1 / 61.1).
  The wall fireflies of 6a (wall paths bouncing off the glossy sphere with a cosine pick) are gone too. (c) White
  furnace, 40 s: sky 180, the r 0.2 sphere mirroring the open front 179, the r 0.7 sphere 158 (6a: 158), nothing above
  the sky; the box interior stays below the sky because MaxBounces 8 cuts the closed box (as in 6a). PASS.
  (d) `check_ggx_plastic` (red, r 0.5 / 1.0), 60 s: looks like 6a (that scene was already low-noise).
- **Screenshots:** `Resources/Screenshots/PathTracing/S10/` `s10_6b_gold_metal_r02_r07_nee_{on,off}_90s.png`,
  `s10_6b_white_furnace_box.png`, `s10_6b_red_plastic_r05_r10.png`. 🖼 Gallery: two before/after rows (gold NEE on
  6a vs 6b, furnace 6a vs 6b); the plastic gets no row (Gallery rule: only new features or visible progress).
- **Own-words why** (both lobes in PdfBsdf): "there is still a chance that the random bounce picked that direction
  as well … if only specular counts it the result would be incorrect because it wont add up to 1 anymore" = right in
  spirit; refined: divide by the pdf of the whole sampling process (coin + lobe), otherwise the estimate is biased.
  Big-picture correction given: 6a = f, 6b = sampler + pdf; the average stays the same, only the noise drops.
- **Check-in:** context 2/5. The information was hard to find: pdf_spec lived only inside a step card, many terms were
  never defined, the task didn't say what to build from the pieces. Changes (teaching profile v1.18): formulas as text
  on ③, a 📖 Words card, key terms as term() with their color, the 📋 "what each blank asks" card gives hints + item
  links to where the information is (not formulas + "compute"; a trial, revert if less clear); the chat walkthrough
  only when the developer struggles with a topic for a while.
- **Also this session:** 🖼 Gallery node on the practice board (10 rows from 5c to 6a + the developer's 📷 section);
  plan.md "Check + showcase scenes" (tier 1 check scenes, tier 2 showcase: the developer's composed Sponza atrium,
  Bistro, San Miguel, Zero-Day, each with a reminder trigger) + the Gallery rule.
- Uncommitted (6a + 6b together). **Next: 6c** (material textures: base color, metal-rough, normal maps), first round
  with profile v1.18; then the glass step, then step 7 (RR). Reminder due now: the composed atrium scene's first
  version (plan.md trigger "after the 6b checks").

### Showcase: the atrium scene, first version (2026-12-11 night, laptop, Claude)
- **What:** `EV-Engine/scenes/showcase/atrium.evscene` + `README.md` (settings `.evscene` does not save, object
  placements, known gaps) + `plinth.obj/.mtl` (a 12-triangle 2.4 × 0.9 × 1.2 m stone block made for the scene).
  Scene work only, no path tracer code. The developer's idea from plan.md tier 2 row 1.
- **How:** each model placed once in EV (Assets panel), saved, then the transforms set in the file by a scratch
  script: Sponza scale 0.01 (the OBJ is in cm), courtyard centre at the origin (measured from the `floor` and
  `column_a` groups: floor y −3 cm, columns 20 m × 5.7 m), turned 90° so the courtyard runs north-south (a noon sun from
  the south then shines down its length instead of hitting a wall). Mesh entries have no `"material"` index, so every
  mesh keeps its imported material.
- **Swapped `sponza.obj` for `sponza_nobanner.obj`:** `sponza.obj` still holds McGuire's "long untextured banner
  floating in the middle of the atrium" (copyright.txt); it hung right across the camera.
- **Walter Globe:** only two of its six meshes: the overhead area emitter (strength 25, moved to 1.8 m above the
  plinth) and the etched globe (radius 0.14 m, on the plinth); the scene file can pick single meshes of a model.
- **Instance budget:** 79 meshes (Sponza 25, chess 49 = one per piece, plinth, helmet, 2 Walter). The
  Cook-Torrance watch is left out: 134 meshes on its own, and the PT's per-instance tables hold 128
  (`g_maxRtInstances`). Nothing guards that limit today: instance 128+ would index past the vertex/index/texture
  tables. Raising it is not free: the dynamic descriptor heap holds 1024 descriptors per draw and the PT tables
  take 128 × (2 + texture slots), which 6c's extra slots grow. Asked the developer.
- **Lighting:** day 172 (21 June), Follow PC clock off. 12:40 = sun due south, 61° up, flat light from behind the
  camera. **19:45 = the keeper**: the sun is behind the west wing, the Walter emitter becomes the key light (pool of
  light on the plinth, soft contact shadows, the courtyard fading into the dark), skylight through the open roof.
  ~78 ms per frame in the PT at 1810 × 1013 on the 3070.
- **Pictures:** `Resources/Screenshots/PathTracing/Showcase/atrium_v1_evening_lamp.png` (~100 s),
  `atrium_v1_noon_sun_30s.png`.
- **Known gaps (README):** grey everywhere (no base color textures until 6c), plants and chains solid (S0 task 2),
  globe + glass chess pieces opaque (glass step), no normal maps (6c), the watch (instance limit).
- **Found on the way (not fixed):** File > Save Scene As changes EV's working directory to the dialog's folder (the
  Assets panel then says "'assets' not found"; the common dialog lacks `OFN_NOCHANGEDIR` in
  `editor_scene_file.cpp`). `.gitignore`: VS's `*.obj` rule also caught the plinth, so scene props under `scenes/` are
  excepted now, and EV's `.assbin` import caches are ignored.
- **Instance limit 128 to 256 + the watch and a mirror sphere (developer's go, same night; developer built
  EV-Engine + OceanRenderer):** `g_maxRtInstances` (`ocean_scene.cpp`) and `MaxRtInstances` (`pt_common.hlsli`) = 256
  (the C++ comment named the wrong shader file, fixed). Guard: meshes past the limit are dropped from the TLAS
  (`m_rtInstances` + `m_rtInstanceTable` resized after the visitor) and the Path Tracing panel shows "Instances: N /
  256", red when some are dropped (before, only `HitWorldNormal` + `TriangleUV` checked the limit; material and texture
  reads did not). Engine: `command_list.cpp` gives the CBV/SRV/UAV dynamic descriptor heap pages of 4096 (was 1024;
  the PT tables are copied whole per dispatch, 256 × (2 + texture slots) = 768 now, 1536 with 6c's ~4 slots, and a
  full page forces a new heap + a re-copy of every table); sampler pages stay 1024 (a shader-visible sampler heap holds
  at most 2048). `cl /Zs` clean. Side effects told to the developer: the copy cost follows the limit, not the scene;
  all of it goes away with M8a's bindless heap except a (much larger) instance cap.
- **Added:** the Cook-Torrance watch (134 meshes, scale ×3 = 21 cm, front centre, display towards the camera) and
  Whitted's "Reflective sphere" (mesh 2 of its merged node, radius 0.12 m, front right). In EV: Instances 213 / 256,
  Emissive lights 3 (the watch's LED joined), 703 spp after 40 s, no errors. The watch is the first color in the
  scene: its materials are factors, not textures, so the gold and the red display already work before 6c.
  Picture: `Showcase/atrium_v1b_evening_watch_mirror.png`.

### M3 step 6c issued: material textures + normal maps (2026-12-11 night, laptop)

- **Board:** a new topic board **S11 · Material textures + normal maps** under the M3 course hub (not more columns
  on S10: S10's color key already uses all 7 colors, and every 6c symbol needs its own). Course format v1.18:
  ① what + why, 🎨 key (red T, green B, blue N, purple n_s, orange n_g, pink ωo, the same rule as the texel's r/g/b),
  big-picture flow, ② 4 readings (LearnOpenGL sRGB + normal mapping, glTF §3.9.2/§3.9.3, MTL map_Kd), ③ 📖 Words +
  cards 1–4 (formulas as text, sRGB decode graph, side-view TBN graph, two-normals graph with the leak wedge) + a
  symbol-to-variable bridge, ④ task / ticks / What I added / code shape / 📋 per-blank steps with item links / f-vs-pdf
  note / blank notes + 🔒 nodes / checkpoints / mistakes, ⑤ S11.Q1–Q4 + S11.1–4 with a key board, ⑥ 3 I-cans.
- **Claude's plumbing (C++ needs a VS build of OceanRenderer; the old exe crashes with the new shaders, the table
  sizes no longer match the root signature):** `g_ptTextureSlots` / `PtTextureSlots` 1 to 4 (0 emissive, 1 base
  color, 2 metal-rough, 3 normal); `PtInstanceData` / `InstanceInfo` + `hasBaseColorTexture`,
  `hasMetallicRoughnessTexture`, `hasNormalTexture` (112 to 128 B); `bindMaterialTexture` in the instance loop;
  `PtMaterialKey` gets the 3 texture flags (padding replaced, still 64 B), so adding/removing a texture resets the
  accumulation. `GetSurfaceHit` now keeps `smoothNormal` and flips it together with the mapped `shadingNormal`;
  `NormalMappedNormal(info, normal)` is a stub returning `normal`. Descriptors per PT dispatch: 256 × (2 + 4) = 1536
  of the 4096 page. `cl /Zs` clean, path_tracer.hlsl compiles with DXC (cs_6_6).
- **Blanks (one marker each):** A base color = factor × texture (path_tracer.hlsl, not in the furnace), B metallic +
  roughness = factors × texel.g / .b AND every BSDF call switched to the locals (path_tracer.hlsl still read
  `InstanceData[...].metallic/.roughness` and `instanceInfo.*` in 7 calls), C `NormalMappedNormal` (tangent at byte
  24, bitangent at 36, blended + to world, `v = texel × 2 − 1`, `normalize(v.x T + v.y B + v.z N)`; port of the
  developer's raster pixel.hlsl TBN, v1.14), D1 eye below the mapped normal = use the smooth one (GetSurfaceHit), D2
  bounce direction below the geometric normal = end the path. NEE needs no D2: its shadow ray hits its own triangle.
- **Decisions:** factor × texture as glTF §3.9.2 and the MTL spec say (the raster replaces); Sponza's Kd = 0.588 makes
  its walls darker than the raster, which is the spec, not a bug (on the board + ⑤ S11.Q2). glTF normal `scale` is not
  imported (1 for our models).
- **New check scene:** `scenes/checks/check_helmet.evscene` (Damaged Helmet alone, scale 1, turned 25°, camera at
  (0, 0, −4.2), sky4k.hdr); README row. Not opened in EV yet (needs the build).

### M3 step 6c DONE: material textures + normal maps (2026-12-12, laptop)
- **Board first:** S11 reworked on the developer's feedback before they started (part colors, term() pills,
  interactive figures); developer: "this looks a lot more like what i'd expect ... good intuitive and information
  rich". Patroni's 7 text colors are the limit for more symbol colors (a prompt for a Patroni session went out: more
  text colors + a term hue per family).
- **A + B** (`path_tracer.hlsl`): one `triangleUv` per hit (also used by the emissive read), base color texel ×
  factor (white when missing), metal-rough texel `.gb` × factors into `metallic` / `roughness` locals.
  **Review points, one per message, fixed by the developer:** (1) 7 BSDF calls still read the instance factors, plus
  the bounce's SampleBsdf; (2) `NonUniformResourceIndex` missing on both texture reads (the index differs per lane);
  (3) uv computed 3× and a float3 fallback for a float2.
- **Checkpoint 1** (developer): the colors match the raster closely, the raster helmet is bluer. Answer: the raster's
  irradiance map (`pixel.hlsl`) lets the whole sky reach every point (only baked AO), the PT traces the helmet
  blocking its own sky; the split-sum's grazing sheen adds to it.
- **C** (`NormalMappedNormal`, `pt_common.hlsli`): review points: an `asfloat` parenthesis wrapped the whole sum
  (Claude moved it on the developer's request); the bitangent lacked the b2 weight on `indices.x` (developer fixed).
  NaN risk (a degenerate tangent) = measured, not changed: 0 NaN pixels in every run below.
- **D1** (GetSurfaceHit): first `dot(ray.Direction, n_s)` (the sign flipped, the eye is −ray.Direction), developer
  fixed. **D2** (bounce): `dot(ray.Direction, n_g) <= 0` ends the path; passed first time.
- **Checkpoint 2** (developer) passed. **Own-words why** (two normals): "our incoming direction is below the smoothed
  normal which would give a black pixel or the outgoing ray goes into geometry which would cause leaking" = right;
  refined: D1 is about the *mapped shading* normal (not the smooth one), and the core reason is that n_s is fake
  (shading only) while n_g is the real surface rays must respect.
- **Claude's checks** (Release, viewport 1810 × 1013, 3070 Ti; Follow PC clock OFF, it resets the accumulation every
  minute; TEMP switches added and removed, `TempUseD2`, a NaN marker): DXC cs_6_6 clean.
  - `check_helmet`, HDR sky (Physical sky off), 90 s: 36,012 spp, 0 NaN. UseNee off 90 s (34,487 spp): every patch
    within 0.1 of 255 of NEE on: PASS. D2 on vs off: patches within 0.6 of 255.
  - White furnace on the helmet, 40 s: sky 180, helmet patches 172.7 to 179.9; 4,714 pixels above the sky (0.25 %,
    max 205), only on panel seams. With the normal map switched off: ~4,545 above, max 203, so the cause is the smooth
    vertex normals at sharp edges (shading-normal energy gain, Veach ch. 5), there before 6c. PASS with that note.
  - Atrium (Sponza showcase, night 00:30, physical sky on = only the overhead emitter): 0 NaN in 5 views; D2 on vs
    off ~1,800 spp: the same image within 0.1 of 255.
  - **D2 speed** (developer asked: "i think i had less FPS before"): D2 on is 2 to 4 % faster in every view:
    helmet ~360 vs ~345 spp/s (2.75–2.84 vs 2.94–2.97 ms), atrium wide 18.7 vs 18.3 spp/s, atrium side (grazing)
    18.3 vs 17.9. Why: a leaking path would keep bouncing inside the object; D2 ends it. A small effect, so a bigger
    FPS jump the developer saw likely had another cause (asked what they compared).
  - Atrium frames ~50–60 ms with periodic ~110 ms plateaus in the frame graph (cause not looked at yet).
- **Screenshots:** `Resources/Screenshots/PathTracing/S11/` `s11_6c_helmet_hdr_pt_36000spp.png`,
  `s11_6c_helmet_hdr_raster.png`, `s11_6c_helmet_white_furnace_40s.png`, `s11_6c_helmet_furnace_above_sky_mask.png`
  (red > 182, blue < 170), `s11_6c_atrium_{wide_night_90s,side_night_160s,chess_closeup_160s,helmet_front_160s,
  watch_helmet_mirror_160s}.png`. The developer's own: `Resources/Screenshots/{textures,convergedMaterials,
  chessMaterials,materials}.png`. 🖼 Gallery: a new band "M3 step 6c" (7 cards) + the 📷 section's second row.
- Committed + pushed with the 6c plumbing. **Next:** the glass step (dielectric BSDF), then step 7 (Russian roulette).
- **Check-in:** S11 had everything needed ("especially the 3d visualizations"); 5 blanks fine because normal mapping
  was known from the raster; one review point per message keeps it readable ("a big wall of text makes me want to
  skim"). No format change (teaching profile v1.20).

### M3 glass step, round 6d issued: smooth glass + delta lobes (2026-12-12, laptop)
- **Decisions (developer):** the glass step in 3 rounds: 6d smooth glass + delta lobes, 6e tint (Beer–Lambert),
  6f rough glass (Walter 2007). M3-ref skipped again: Claude ports the sampler to Python after the review (as in 6b).
  Optional material extras (anisotropic GGX, sheen, `KHR_materials_specular`, iridescence): ask again at M3's end.
- **Claude's plumbing** (uncommitted; the developer VS-builds EV-Engine + OceanRenderer): `scene.cpp` `ImportMaterial`
  IOR read fixed (S0 task 7: `if (material.Get(AI_MATKEY_REFRACTI, …))` lacked `== aiReturn_SUCCESS`, so it stored an
  uninitialised float when the read FAILED) + `AI_MATKEY_TRANSMISSION_FACTOR`; `MaterialProperties.transmission` at the
  end (raster cbuffer unchanged) + Get/SetTransmission, `.evscene` key, Material panel sliders Transmission + IOR;
  `PtInstanceData` / `InstanceInfo` padding became `transmission` + `ior` (still 128 B; IOR outside 1–3 or unset = 1.5,
  glTF's default); `PtMaterialKey` 72 B. `path_tracer.hlsl`: `MaxBounces` 8 to 16 (until step 7's RR), `glassLobe`
  coin on transmission before NEE. `pt_bsdf.hlsli`: `struct GlassSample` + empty `FresnelDielectric`,
  `RefractDirection`, `SampleSmoothGlass`. DXC cs_6_6 + `cl /Zs` clean.
- **Blanks (one TODO(human) each):** 6d · A `FresnelDielectric` (exact, unpolarized, TIR = 1), B `RefractDirection`
  (Snell as a vector, false on TIR), C `SampleSmoothGlass` (η from `frontFace`, coin with chance F, weight 1 / 1/η²),
  D1 the glass bounce (no NEE, offset to the side the ray goes, n_g side check, flag), D2 MIS weight 1 after a delta
  bounce (sky, sun, lamp hit). References: pbrt-v4 `FrDielectric`, `Refract` (util/scattering.h),
  `DielectricBxDF::Sample_f` smooth branch (`ft /= Sqr(etap)` in Radiance mode).
- **Expected numbers** (scratchpad `glass/ref6d.py`): F(1, 1.5) = 0.0400, F(cos 45°, 1.5) = 0.0502, F(cos 45°, 0.667)
  = 1 (TIR from 41.81°), Brewster 56.31°; refract (0.7071, 0, 0.7071) about +z with η 1.5 = (−0.4714, 0, −0.8819);
  refract weight 0.444 in, 2.25 out (a closed object: product 1, so a glass ball vanishes in the white furnace).
- **Board:** S12 topic board 01a26b21-acef-725f-8a59-4a9f5dddc69f (node on the M3 hub at 834,1880; S11 renamed ✓,
  study route rows S10–S12 added, hub current-step text). Two interactive SVG cards (interface: θ_i / IOR / inside,
  with the ω split; sphere cross-section: entering / leaving / TIR + offset side, hollow Whitted shell).
- **Checkpoints:** 1 (after D1) WhittedSpheres.gltf + a `check_ggx_plastic` sphere at Transmission 1 look like glass
  (solid ball = upside-down lens image, bright rim); 2 (after D2) UseNee on = off with glass. `check_glass.evscene`
  (Whitted) is made by Claude in EV at the verification (Assimp's OptimizeGraph merges its nodes, so not by hand).
- **Expected review traps:** η upside down when leaving; TIR missing (NaN from sqrt); the refracted ray's origin on
  the near side; 1/η² put into a pdf or MIS weight; the flag never reset after an opaque bounce; 6c's D2 check
  (dot(dir, n_g) ≤ 0 = break) still applied to a refraction.

- **Board catch-up (2026-12-12, laptop):** SKY-6 board got "④ 6b · Mitsuba check (Claude) ✓ PASS" (⑤ ⑥ moved right) + an updated Resume note. New retro topic board **S0-1 · Glowing materials** under the M3 hub (node between S9 and S10; ③/④ 1a + 1b, two interactive cards: lamp sides + barycentric uv with the 1b bugs, S01.1–S01.4 + answer key). Hub: study-route task + journey card up to S12; Roadmap "YOU ARE HERE" = M3 glass step. EV CLAUDE.md "Pending Patroni updates" is empty.
- **Progress (2026-12-13, laptop): A, B, C and D1 passed review** (walked through step by step; markers are now
  final comments). Review points, for the ④ mistakes card at the round's end: A missed the TIR check; B squared a
  float3 per component, left out the sqrt, then put the sqrt bracket around `* n`, used threshold `>= 0.0` and returned a
  float3, flipped the surface part's sign, mixed the card's formula with its own variables (the line `wi = xTLength +
  nT;` was given on request); C used `ior / entering` (bool to 0 gives inf), clamped A's output instead of its input,
  dropped B's bool; D1 needed a concrete breakdown at the side check. Corrections Claude made: the clamp goes only
  where cos θ_i enters A (in C, `saturate`). B needs none: its split is an exact projection, and a clamp there makes ωi
  non-unit (checked against pbrt over 100k samples, max diff 3e-14). The 6d header no longer claims dot(n, ωo) ≥ 0.
  Unused `bool refract` in `SampleSmoothGlass` goes before a push. `.editorconfig` (CRLF) added at the repo root
  and the sky shaders + `pt_bsdf.hlsli` converted to CRLF (uncommitted, line endings only).
  **Next: checkpoint 1** (the developer VS-builds, WhittedSpheres: upside-down room in the solid ball; sky/lamps
  through glass may look dark until D2), **then D2** (the only open marker).
- **Progress (2026-12-13, later, laptop): checkpoint 1 passed, D2 passed first try on all four spots** (walked
  through one spot per message): `|| fromGlass` on the sky and the sun weight-1 conditions, `bounce > 0 && !fromGlass`
  on the lamp-hit MIS (the inverted condition, De Morgan), `fromGlass = false;` next to `bsdfPdf = pdf;` in the opaque
  bounce. Marker replaced by the final comment; no `TODO(human)` left for 6d. **Checkpoint 2 passed** (developer:
  UseNee on and off look the same with glass in WhittedSpheres). Own-words why ("only 1 way" = right; added why
  NEE fails), check-in (context 4/5 after the card fixes, one spot per message good), S12 ④ ticks + mistakes card
  done.
- **6d verified by Claude (2026-12-13, laptop), ALL PASS:**
  - *Python port* of A/B/C (scratchpad `glass6d/check6d.py`): F vs the angle form of the Fresnel equations (Hecht
    §4.6.2) max 4.6e-14 over 6 IORs × 900 angles; F(0°, 1.5) = 0.0400, F(45°, 1.5) = 0.0502, TIR at 41.81° for 1/1.5;
    refract over 100k random cases: |ωi| − 1 ≤ 1.1e-15, Snell ≤ 3.4e-14, in-plane, right side, TIR flags all match;
    reciprocity F(θi, η) = F(θt, 1/η) ≤ 1.7e-10; furnace glass ball (IOR 1.33 / 1.5 / 2.42, 200k paths): exactly 1.0000.
  - *New check scene* `scenes/checks/check_glass_cornell.evscene` (Cornell box, both spheres glass IOR 1.5; made from
    check_ggx_plastic; the Whitted `check_glass` stays open). "Follow PC clock" must be OFF for long accumulations:
    the clock moves the sun and resets the accumulation (seen: 2383 then 1448 spp).
  - *UseNee A/B* (14,522 vs 17,702 spp, 9 regions incl. both caustics, through-glass, the shadow beside the ball):
    max difference 0.1/255.
  - *White furnace*: at MaxBounces 16 the balls are ~2/255 darker than the wall behind (glass paths are longer, so
    they hit the cap first); at 64 they match it (171.4–171.7 vs 171.4) = the ball vanishes. The box interior stays
    below the open sky (171 vs 180 at 64, 166 at 16) = the cap on a closed white box; step 7's RR removes it. Left:
    a 1 px dark ring on the silhouettes (likely the n_g side checks ending paths where smooth normals bend the ray
    across the real triangle, the same class as 6c's furnace note) and the lamp quad as a thin dark line. Not 6d bugs.
  - Screenshots `Resources/Screenshots/PathTracing/S12/s12_6d_*` (before = opaque spheres, NEE on/off, furnace 16/64);
    🖼 Gallery new band "M3 glass step" at y 5480 (text 01a2703d-8fdb, pictures y 5690).
  Still open: paper-notes; before a push: remove unused `bool refract` in SampleSmoothGlass, comments minimum.
- **Check scenes + chess pictures (2026-12-13, Claude, developer's request):** `scenes/checks/check_glass.evscene`
  (Whitted Spheres, the glTF's own camera "Figure7") and `check_sky_chess.evscene` (A Beautiful Game, low camera along
  the black pawn row), made by dragging the model into an empty scene + Save Scene, then root to the origin and the
  camera set in the file; README has the settings. Only the 16 pawn heads are glass in that model. Golden-hour
  pictures (22 June, 20:15 = sun 4.9°, 19:15 = 13.2°): `S12/s12_6d_chess_pawn_row_sunset_2015`,
  `_closeup_sunset_2015`, `_closeup_golden_1915`, `s12_6d_check_glass_whitted`; Gallery text 01a2704e-b48b next to
  the 6d row. Seen: the sun caustics through the heads speckle the board (bounce-only; MNEE row), the physical sky is
  black below the horizon (no ground in the sky model).
- **Noisy glass shadows (2026-12-13, developer noticed):** the light in a shadow behind glass is a caustic, found
  only by bounce rays that pass through the glass and land on a small light (NEE's straight shadow ray is blocked;
  point lights never make caustics), so it converges slowly. Expected for a unidirectional path tracer. Options
  discussed: transparent shadows (straight shadow ray × (1 − F) per interface; 1/η² cancels for a closed object)
  = **rejected by the developer, biased** (no bending, breaks UseNee on = off); **MNEE (Hanika et al. 2015) added to
  plan.md as an optional roadmap row**, asked again at M3's end; for now: continue (6e, 6f, step 7 RR).
  Later the same day (developer saw the sun-caustic fireflies on the chess board grow while accumulating = rare,
  huge L S D E samples, unbiased): **path guiding (Müller et al. 2017), path regularization (Kaplanyan & Dachsbacher
  2013, biased toggle after 6f) and BDPT / light tracing (Veach & Guibas 1994) added as optional rows next to MNEE**,
  all four asked together at M3's end.
- **Committed + pushed ebef8b4 (2026-12-13, developer's request):** 6d + the 3 check scenes + docs; comments trimmed,
  unused `bool refract` removed; imgui.ini left out.

## 2026-12-13 – M3 glass step, round 6e issued: tinted glass (Beer–Lambert)

- **What:** glass that eats light on the way through (glTF `KHR_materials_volume`): a run of t metres inside keeps
  T = e^(−σa·t) per channel, with σa from glTF's definition T(d) = c (attenuationColor c after attenuationDistance d).
- **Claude's plumbing (uncommitted, needs a VS build of EV-Engine + OceanRenderer):**
  - `MaterialProperties.attenuationColor` (XMFLOAT3) + `attenuationDistance` at the end (raster cbuffer unchanged);
    EV stores glTF's default infinity as **0 = no absorption**, so .evscene files and the panel never hold an infinity.
  - `scene.cpp` reads `AI_MATKEY_VOLUME_ATTENUATION_COLOR` / `_DISTANCE` (assimp stores the color as rgba; a missing
    or non-finite distance stays 0); `thicknessFactor` is not read (a raster hint).
  - Material panel *Attenuation color* + *Attenuation distance*; .evscene keys `attenuationColor` (3 floats) +
    `attenuationDistance`; `PtMaterialKey` 88 B (edits reset the accumulation).
  - `PtInstanceData` / `InstanceInfo` 144 B: `attenuationColor` + `attenuationDistance` after `ior`.
  - Skeleton: `BeerLambertTransmittance(attenuationColor, attenuationDistance, distance)` at the end of
    `pt_bsdf.hlsli`, returning 1 (= 6d) until A is written.
  - New `scenes/checks/check_glass_tint.evscene` = check_glass_cornell with sphere materials 0 amber (0.95, 0.55,
    0.15) and 1 teal (0.25, 0.75, 0.85), d = 0.3 m (balls 0.65 m across, measured from the OBJ).
  - cl /Zs of the 5 changed C++ files + DXC cs_6_6 of path_tracer.hlsl: clean.
- **Blanks (2):** `TODO(human) 6e · A` Beer–Lambert transmittance (pt_bsdf.hlsli; d = 0 means 1, σa = −ln(c)/d, guard
  log(0)); `TODO(human) 6e · B` in path_tracer.hlsl right after GetSurfaceHit: on a BACK-face hit (the glass lies
  behind every front normal, so the run that ended here was inside) throughput ×= T(that instance's c, d, info.t);
  before the emission; not in the white furnace.
- **Assets with a volume:** Cornell 2026 `Optical_Glass` c (0.86, 0.98, 0.93), d 1.5 m (slightly green); Whitted
  hollow glass c 1 (clear); Walter Globe no distance (clear); A Beautiful Game pawn heads c 0.8 but no distance =
  clear per the spec.
- **Board:** S12 ③ 6e section 01a2706f-b669 (Words, cards 1–5, interactive T(t) + swatch figure, sphere figures)
  at x 2625, ④ 6e section 01a2706f-b66e at x 3685 (ticks 01a27072-81b1…81ca, checkpoint 01a27072-d6ae, 🔒 A
  01a27072-d6b3, 🔒 B 01a27072-d6bf, mistakes 01a27072-d6cc); ⑤ moved to x 4545 (S12.Q4–Q5, S12.5, S12.6; key
  note 01a27073-6c6a), ⑥ to x 5605; color key got a 6e block (colors reused: red σa, blue t, green d, yellow c,
  pink T); ② got an optional-extras note.
- **Expected numbers (Claude's check):** amber, d 0.3, t 0.65 (through the middle): T = (0.895, 0.274, 0.016).
- **After the review:** Python port of A (end points, the k^(t/d) form), white furnace (glass ball still vanishes:
  absorption off there), UseNee A/B on check_glass_tint, Gallery row (clear vs tinted).
- **Progress (2026-12-13, later, laptop):** A + B written by the developer, walked through in small steps (developer
  tired, asked for more guidance), both passed review (one point per message); markers replaced by final comments;
  DXC cs_6_6 clean. Review points: A exited early on `length(c <= 1e-6)` (bool3: a zero channel made the glass
  clear, should be `log(max(c, 1e-6))`), σa stored in a `float` (only red kept), σa's minus missing, the law's own
  minus missing in `exp` (T ≈ 60); B missed `!WhiteFurnace` and first computed T without `throughput *=`. Back face,
  `info.t` and the place before the emission were right first try. Next: VS build + checkpoint on check_glass_tint,
  own-words why, check-in, then Claude's checks.
- **Round 6e DONE (2026-12-13, laptop):** checkpoint passed (developer: "it looks good"). The developer then asked
  "shouldn't it be only for glass?" and added `InstanceData[...].transmission > 0.0` to B's condition: glTF's
  `KHR_materials_volume` only counts together with transmission, so an opaque back face (open lamp shade, single-sided
  plane) with a stray attenuation distance can no longer tint a run through air. Before the guard only opaque d = 0
  protected it. Known limit: nested media (an ice cube in a drink) need a medium stack, not the front/back test.
  Own-words why (back face = the run was inside) right; the front-face half added (there `info.t` is air).
  **Verified by Claude, ALL PASS:**
  - *Python port of A* (scratchpad `check6e.py`): T(0) = 1, T(d) = c exactly, amber middle (t 0.65) =
    (0.8948, 0.2738, 0.0164), d = 0 clear, a c = 0 channel stays finite, T(0.2)·T(0.45) = T(0.65) and = c^(t/d)
    to 7e-18.
  - *UseNee A/B* on `check_glass_tint.evscene` (20,059 vs 30,595 spp, the 6d regions incl. both tinted caustics and
    the views through both balls): max difference 0.1/255.
  - *White furnace*: identical to the 6d glass furnace in every region (balls grey, ~2/255 under the wall = the
    MaxBounces 16 cap from 6d), so absorption is off there as intended.
  - Screenshots `Resources/Screenshots/PathTracing/S12/s12_6e_tint_nee_on|nee_off|furnace.png`; 🖼 Gallery row at
    y 6250 (text 01a27190-7512, 6d clear vs 6e tinted).
  Next: 6f rough glass (Walter 2007).

## 2026-12-14 – M3 glass step, round 6f issued: rough glass (Walter 2007)

- **What:** rough (frosted) glass = 6d's smooth glass on one GGX microfacet m per sample. Pick a facet ωo can see
  (6b's VNDF), Fresnel + coin + mirror/Snell around m, drop the sample when ωi lands on the wrong side of the smooth
  normal n, weight = 6d's weight × G2(ωo, ωi) / G1(ωo). No NEE at rough glass yet (`fromGlass` stays true, so the next
  light found keeps MIS weight 1, as after 6d).
- **Why the short weight:** f·|ωi·n| / pdf with pbrt-v4's full rough `DielectricBxDF::f` / `::PDF` (Walter et al.
  2007 BTDF, VNDF pdf, the reflect/refract half-vector Jacobians): D, F (the coin), the Jacobians and the cosines
  cancel. Claude's check (scratchpad `check6f.py`, plain Python): equal to G2/G1 (× 1/η² on refraction) to 7e-16
  over 20,000 random samples (α 0.02–1, η 1.5 and 1/1.5).
- **Claude's plumbing (shader only, no VS build, uncommitted):** `SampleVisibleNormal(n, wo, alpha, rng)` (6b's
  `SampleGgxVndf` in the frame of n) and the frame of `SampleRoughGlass(n, wo, entering, ior, alpha, rng)` at the end
  of `pt_bsdf.hlsli` (result = lost sample, silhouette guard, eta, m); `GlassSample.weight` comment (0 = lost);
  `path_tracer.hlsl`: `if (all(glassSample.weight <= 0.0)) break;` after the glass sample. New check scene
  `scenes/checks/check_glass_rough.evscene` (glass Cornell, left roughness 0.15, right 0.5) + README rows for it and
  for `check_glass_tint` (missing since 6e). DXC cs_6_6 of path_tracer.hlsl clean; files stay CRLF.
- **Blanks (4):** `TODO(human) 6f · A` smooth glass on the facet (expected: `SampleSmoothGlass(m, wo, entering, ior,
  rng)`), `6f · B` side test against n (reflect needs ωi·n > 0, refract < 0; lost = weight 0), `6f · C` weight
  ×= SmithG2(|ωo·n|, |ωi·n|, α) / SmithG1(|ωo·n|, α), `6f · D` in path_tracer.hlsl: α = roughness², smooth when
  α < 1e-3 (pbrt-v4 `EffectivelySmooth`), else `SampleRoughGlass` (if/else: HLSL `?:` rejects structs, checked with
  DXC).
- **Numbers (board worked examples + practice key):** ωo 40°, facet tilted 15° away, η 1.5, α 0.09: cos(ωo, m)
  0.574, F 0.070, reflect 70° from n, refract 18.1° from −n (smooth: 25.4°), G1 0.9986, weights 0.985 / 0.444.
  Energy kept per hit (lost + G2/G1, 0–75°, entering | leaving): r 0.1 ≈ 1 | ≥ 0.999; r 0.3 0.97–1.00 | 0.93–0.99;
  r 0.5 0.92–0.99 | 0.80–0.93; r 1.0 0.70–0.89 | 0.41–0.50 (single-scattering loss: the furnace will show it).
- **Board:** S12 ⑤ moved to x 6465, ⑥ to x 7525; ③ 6f section 01a2719a-ac87 at x 4545 (Words 01a2719e-c22f,
  card 1 + 2D sample figure, card 2 + 3D direction-cloud figure (three.js, tested in headless Chrome), card 3, card 4)
  + continued section 01a271a0-421f (step card for the weight derivation, card 5, card 6 bridge); ④ 6f section
  01a2719a-ac8c at x 5605 (ticks 01a271a1-9ea0…9ec0, 📋 01a271a1-9ed5, checkpoint 01a271a1-ebc1, 🔒 A ebc8 / B ebd8 /
  C ebe8 / D ebf6, mistakes 01a271a1-ec02); ⑤ S12.Q6–Q8, S12.7, S12.8 + key text 01a271a2-a458; ⑥ 2 I-cans + "where
  6f can bite"; color key got a 6f block (yellow = m), Resume, TIME and flow note 3a updated.
- **Expected review traps:** side test against m (drops every refraction), threshold on roughness vs α or EvalBsdf's
  0.04 clamp (roughness-0 glass turns rough), 1/η² applied twice, G1/G2 swapped (weights > 1), `?:` on structs.
- **After the review:** Python port of the developer's A–C, UseNee A/B + white furnace on check_glass_rough (expect
  the 0.5 ball slightly dark in the furnace), Whitted unchanged, Walter Globe (roughness texture), Gallery row
  (smooth vs rough).
- **Progress (2026-12-14, laptop):** A–D written by the developer, walked through step by step in chat (developer's
  request), one point per message; all markers replaced by final comments; DXC cs_6_6 clean. A: `SampleSmoothGlass(m,
  wo, entering, ior, rng)` first try. B: first wrote `result.refracted` from the side of n (renamed a dived
  reflection to "refracted" and kept it), then an else that also dropped good refractions; final = keep reflect &
  ωi·n > 0 or refract & ωi·n < 0, else weight 0 + return. C: `weight *= SmithG2(n·ωo, ωi·n, α) / SmithG1(n·ωo, α)`
  first try (no abs: fine, SmithLambda uses cos²). D: condition α ≤ 0.001 right, branches swapped once. Checkpoint
  passed (developer: left ball soft, right milky, caustics spread; Whitted unchanged). Own-words why (NEE off +
  weight 1 at non-delta rough glass) right: one strategy ran. Left: Claude's checks. Before a push: the given `eta`
  in SampleRoughGlass is now unused (A passes ior): remove it.
- **Round 6f DONE (2026-12-14, laptop). Verified by Claude, ALL PASS:**
  - *Python port* of the developer's SampleRoughGlass + 6d's SampleSmoothGlass (scratchpad `port6f.py`): per sample
    weight = pbrt-v4's full rough DielectricBxDF f·|cos|/pdf to 8.6e-16 (45,112 kept of 50,000 random samples);
    unbiased: mean weight = brute-force ∫ f·|cos| dω over the sphere (1200 × 600 grid): r 0.3/40° in 0.4688 ± 0.0002
    vs 0.4692, r 0.5/40° in 0.4608 vs 0.4609, r 0.5/60° out 0.9556 vs 0.9556, r 0.8/20° in 0.4319 vs 0.4319.
  - *UseNee A/B* on `check_glass_rough.evscene` (29,204 vs 41,299 spp, Follow PC clock OFF): max difference 0.1/255
    over the 9 regions incl. both blurred caustics and both balls.
  - *White furnace* (MaxBounces 64): the 0.15 ball vanishes (168.7 vs wall 168.0, a hairline at the silhouette);
    the 0.5 ball stays darker, 162 in the middle and 154 at the rim (linear ≈ 8 % and 18 % lost) = the predicted
    single-scattering loss (card 3 table), not a bug.
  - Whitted (roughness 0) unchanged (developer's capture `Resources/Screenshots/whitted.png`).
  - New check scenes (owner's request): `check_emitters.evscene` (Walter Globe, glTF camera ZoomOut) and
    `check_cornell_2026.evscene` (Cornell Box 2026, glTF Concept_Camera), made by drag + Save As + a script for the
    root/camera (glTF to EV: position (x, y, −z), quaternion (−x, −y, z, w)); README rows. Walter Globe renders
    right (frosted land, clearer sea, blurred caustic). Cornell 2026 at 19k spp still sparkles: light that reaches
    the lamp only through glass or the mirror ribbon (an argument for step 7 + the optional caustic rows).
  - Screenshots `Resources/Screenshots/PathTracing/S12/s12_6f_rough_nee_on_29k`, `_nee_off_41k`, `_furnace_64`,
    `s12_6f_walter_globe_17k`, `s12_6f_cornell_2026_19k`; 🖼 Gallery row x 1460 y 6250 (text 01a271f4-5fd4; 6d smooth
    vs 6f rough, Whitted, Walter Globe, Cornell 2026).
  Next: commit when asked, then step 7 (Russian roulette).
- Committed + pushed 0aad563 (developer's request).

## 2026-12-14 – M3 step 7, round 7 issued: Russian roulette

- **What:** from loop pass 2 on, a path survives with chance q = min(1, max component of throughput · etaScale) and
  survivors are divided by q (unbiased: E = q · X/q = X). etaScale = the product of η² over the path's refractions,
  so glass's 1/η² radiance scaling doesn't make paths inside glass look dim to the roulette (pbrt-v4
  `PathIntegrator::Li`, `rrBeta = beta * etaScale`, `depth > 1`; pbr-book 4ed §2.2.4 for the estimator).
- **Developer's decision (2026-12-14):** step 7 first, then FOG-r (plan.md FOG paragraph).
- **Claude's plumbing (shader only, no VS build, uncommitted):** `path_tracer.hlsl`: `MaxBounces` 16 to 64,
  `UseRussianRoulette` (A/B toggle), `RussianRouletteStartBounce = 2`, stub `RussianRouletteSurvival(throughput,
  etaScale)` returning 1. DXC cs_6_6 clean, file CRLF.
- **Blanks (3):** `TODO(human) 7 · A1` etaScale start value (before the loop), `7 · A2` × η² after a refraction in
  the glass bounce (η = frontFace ? ior : 1/ior), `7 · B` the survival chance, `7 · C` the coin at the TOP of the loop
  (the glass bounce ends with `continue`, so a check at the bottom would skip glass paths).
- **Numbers (scratchpad `rr7.py`):** X = 0.3: survivors 0.375 / 0.6 / 1.0 / 3.0 at q 0.8 / 0.5 / 0.3 / 0.1, variance
  X²(1/q − 1) = 0.25 / 1 / 2.33 / 9 · X²; MC check 0.3004 (q 0.5), 0.3005 (q 0.2). Throughput (0.3, 0.2, 0.1) gives
  q 0.3, survivor (1, 0.667, 0.333). Glass η 1.5, β 0.8: inside 0.356, q without etaScale 0.356 (factor 1.81), with
  etaScale 2.25 q 0.8 (factor 0.25); out again: β 0.8, etaScale 1. Toy scene (escape 0.3, weight 0.8): RR on/off
  averages 0.681 / 0.685 vs exact 0.682, 26 % fewer passes.
- **Board:** new topic board S13 01a27403-6ce1-743c-a52e-63334ce05e21 (node 01a27403-6ce2-77fd-887b-cd40c70b179a
  on the M3 hub at 1390,1880; S12 node ✓, hub current step, study-route task 01a2740b-0f8c, journey line): ① color key
  (red q, blue β, green etaScale, purple ξ, orange X), Words, Recall S12, Resume; ② readings (pbr-book §2.2.4
  #RussianRoulette verified, §13.4 text fragment); ③ cards 1–6 (coin + path-length code cards tested in headless
  Chrome, 3 graphs + a table chart); ④ task, ticks 01a27409-44dd…44f7, code shape, 📋, f-vs-pdf style table,
  checkpoint, 🔒 A/B/C, mistakes 01a27409-455b; ⑤ S13.Q1–Q4, S13.1–S13.5 + key node; ⑥.
- **Expected review traps:** `<` instead of `>=` (dark image), divide missing or applied to stopped paths, etaScale
  multiplied into the throughput, η inverted (glass noisier), roulette at the bottom of the loop, q not clamped to 1.
- **After the review:** UseRussianRoulette A/B in numbers on check_glass_cornell + Cornell 2026, white furnace (RR
  never fires there: must stay exact), time per frame / samples per second with RR on vs off.
- Board audit (fresh agent) fixed: unclamped q makes the image darker (not brighter); a flipped comparison gives
  fireflies (not a dark image); Words card radiance direction; 4 broken item links; f·cos/pdf defined.

## 2026-12-14 – M3 step 7 DONE: Russian roulette (laptop)

- **Developer's code** (walked through step by step in chat, on request): A1 `etaScale = 1`; A2 × η² only when
  `glassSample.refracted` (η = frontFace ? ior : 1/ior); B `min(max channel of throughput · etaScale, 1)`; C at the
  loop top: survive if ξ < q then `throughput /= q`, else `break`.
- **Review points (3):** A2 first recorded reflections too (condition `transmission > 0`, always true inside the glass
  branch); then `!WhiteFurnace` + the redundant transmission check removed (rule: etaScale records exactly what the
  throughput got; the glass weight ignores the furnace flag); B computed q but still returned the stub's 1.0.
  Lesson: an A/B can't catch a dead roulette (on = off would pass), the timing does.
- **Checkpoint (developer):** on = off by eye on check_glass_cornell, "speed increased dramatically".
- **Verified by Claude (Release, laptop 3070 Ti, Follow PC clock off, night), ALL PASS:**
  - *check_glass_cornell* 90 s each: off 15,740 spp at 6.31 ms/frame, on 28,203 spp at 3.57 ms (1.77× faster);
    all 9 regions (walls, both balls, both caustics, shadow) equal to 0.1/255.
  - *check_cornell_2026* 120 s each: off 8,719 spp at 14.91 ms, on 18,223 spp at 8.95 ms (1.67× per frame, 2.1×
    samples); 9 regions within 0.5/255 (noise: the scene still sparkles), whole image within 0.1/255.
  - *White furnace* (RR on, MaxBounces 64): balls vanish (171.4–171.7 vs wall 171.4); box interior 171–174 vs open
    sky 180, the same as 6d. **Correction to 6d:** MaxBounces 256 gives the same values (to 0.1), so that gap is NOT
    the bounce cap (and RR can't remove it: q = 1 in the furnace). Open finding, cause unknown (pre-existing).
  - Flags restored (UseRussianRoulette true, WhiteFurnace false, MaxBounces 64); DXC cs_6_6 clean; file CRLF.
- Screenshots `Resources/Screenshots/PathTracing/S13/s13_rr_off_glass_cornell_15k`, `_on_glass_cornell_28k`,
  `_furnace_64`, `_off_cornell_2026_9k`, `_on_cornell_2026_18k`.
- Next: own-words why + check-in answers, board ④ ticks + mistakes card, commit when asked, then FOG-r.
- Own-words why + check-in answered; comments cut; committed + pushed f757a89 (developer's request).

## 2026-12-14 – FOG-r started: course boards + round 1a planned (laptop, no code yet)

- **Developer's choices:** sun shadows from a real **shadow map** (EV's raster had none; a RayQuery per froxel was
  the other option), and the full scope **core + temporal + ambient**: FOG-1 the volume (1a plumbing + integration,
  1b exponential slices + height fog + phase), FOG-2 shadow map + god rays, FOG-3 temporal jitter + reprojection,
  FOG-4 sky light. About 6 rounds (more than the 2–3 told before, because of the shadow map + temporal + ambient).
- **New way of working (developer's request):** the developer now does the GPU-facing **plumbing** too (shader
  shells, constants structs, root signatures, PSOs, 3D textures, graph passes), guided step by step in chat (what,
  why, the pattern to copy, done when). Claude keeps panel lines, check scenes, docs, verification. A 4th check-in
  question per round tunes the split. Meant to continue in M4/M5 if it works.
- **Design for 1a:** two persistent 3D textures 160 × 90 × 64 RGBA16F (graph textures are 2D only, FOG-3 needs
  history): "Fog Scattering" (rgb = S, a = σt) and "Fog Integrated" (rgb = L, a = T up to the FAR side of slice k).
  Slices measured along each ray (as SKY-5), 1a equal length over a 100 m range. Passes: Fog Scattering (compute,
  per froxel), Fog Integrate (compute, one thread per column, Hillaire's slice integral S(1 − e^(−σtΔ))/σt), Fog
  Apply (full screen after Aerial Perspective, blend ONE + SRC_ALPHA = surface × T + L; sky pixels get the whole
  range; near fade below one slice). Sun = sun color × 5 (`m_ptSunIrradiance`), so thick white fog settles at
  5/(4π) ≈ 0.40.
- **Boards:** FOG hub under the practice board, "🔧 P0 · Plumbing a pass in EV" (the anatomy of a pass with SKY-5's
  aerial perspective as the worked example; reused for M4/M5), FOG-1 topic board (③ 1a math: one ray, froxels,
  Hillaire's integral, front-to-back, the lookup; ④ 1a: plumbing steps P1–P4, blanks A + B, checkpoints).
  Worked numbers in scratchpad `fog1.py` / `fog2.py`.
- Next: developer reads ③ 1a, then plumbing step P1 in chat.
- **Changed the same day (developer):** grid 240 × 135 × 64 instead of 160 × 90 (8 px froxels at 1080p, as in their
  earlier fog and TLOU2's default; 16.6 MB per volume, Dispatch 30 × 17 × 64 / × 1, 1 row past the edge). Rule: follow
  TLOU2 closely unless EV can't or a better way exists; differences listed on the FOG hub ("TLOU2 map": slice range
  scaled for metre scenes, slices along the ray, HG phase, one sun shadow map instead of a cascade cache, sky ambient
  instead of baked probes, density + lighting in one pass; PS4 culling/async work skipped). Cards updated; a fresh
  agent's audit of both boards found 1 wrong link + 5 small inconsistencies, all fixed.

## 2026-12-15 – FOG-1a plumbing P1 DONE: the `VolumetricFog` class + its two volumes (laptop)

- **Developer's choice:** the fog is its own class (`OceanRenderer/include/fog.h`, `source/fog.cpp`) in RcToy's
  shape (`Initialize` / `AddPasses` / `DrawPanel` / `Release`), not more members on `Ocean`.
- **Developer's code (guided step by step in chat, the first plumbing round):** the grid constants (240 × 135 × 64,
  three named `constexpr`), the class declaration, `Initialize` (one Tex3D RGBA16F desc with the UAV flag, two
  `CreateTexture` calls: "Fog Scattered Texture", "Fog Integrated Texture"), `Release`, and the wiring in `Ocean`
  (forward declaration, member `m_volumetricFog`, create + Initialize after RcToy, `DrawPanel` in the Path Tracing
  panel, Release in `UnloadContent`). Review points (one per message): no `public:`, a declared-but-undefined
  constructor (LNK2019 once `make_shared` uses it), empty `Release`, `AddPasses` placed before HDR Color + depth
  exist (moved by Claude after the "Aerial Perspective" apply pass, on request).
- **Claude:** the two files + vcxproj/filters entries, file comment, the Fog panel lines + settings moved from
  `Ocean` into the class, the null-checked release, markers replaced by short comments.
- Builds (developer, VS). Nothing is drawn yet: `AddPasses` is empty until P2.
- **Next:** the `ocean_scene.cpp` split (`docs/tasks/ocean-scene-refactor.md`, on branch `refactor/systems`, one
  commit per step, performance measured per step), then FOG-1a P2 inside the new structure.

## 2026-12-15/16 – Systems refactor: `ocean_scene.cpp` split into three layers, steps 0–11 (laptop)

- **Why (developer, 2026-12-14):** `ocean_scene.cpp` had grown to 3631 lines; each object should own its work, the
  systems should be reusable in a new project, and the code should stay close to where it came from (same names,
  bodies, comments). Branch `refactor/systems` from `path-tracing` 08ade08, one commit per step, checks + a
  performance row per step (plan §11), "where did it go" per step (plan Appendix A).
- **What moved:** step 0 dead code (chess + boat loaded but never drawn, never-created members, the raster test
  point light); 1 shaders to `EV-Engine/shaders/` + `LoadSource` (SM 6.6), `ComputePSO` + `ConvolutionCompute` into
  the engine; 2 `OceanPresets` (app); 3 `CameraController`; 4 `Sun` + `SunState`; 5 `Environment`; 6 `PhysicalSky`;
  7 `RaytracingScene` + `PathTracer`; 8 `OceanSimulation` (app); **9 the developer's: `OceanApp` + `FrameContext` +
  the frame recipe** (guided one step per message); 10 panels Path Tracing / Sky / Fog / Light (+ the editor docks a
  panel `imgui.ini` doesn't know into its slot's tab bar); 11 wrap-up: contract grep, the shader comments that still
  named `ocean_scene.cpp`, `sun_position.*` to tabs, `knowledge.md` §2.0 (today's hook points), docs.
- **Checked every step:** atrium image bit for bit against the previous step (max diff 0), pass lists identical,
  Debug silent, the moved feature exercised (presets round trip, camera keys, time of day, environment hand-off,
  sky passes, path tracer UseNee A/B + white furnace + PT Debug views, ocean presets), frame + GPU totals within the
  run-to-run spread (plan §11).
- **Same session, own commit:** the start camera is the developer's pose (1.65 m, pitch −3.6°, yaw 29.5°);
  `CameraController::Initialize` and R now take pitch / yaw from the camera (R used to zero them).
- **Measuring lessons (paper-worthy):** per-pass raster times depend on the viewport size (drag the panel = fewer
  pixels), so per-pass rows need the same viewport; the laptop GPU idles at 64 °C and thermal-throttles within ~1 min
  of load (1635 to 915–1365 MHz), so log `nvidia-smi` clocks next to a measurement; frame + GPU totals are the gate.
- **Not moved:** the Tonemap pass + `m_sdrPSO` (in `OceanApp`), `VolumetricFog` (moves with FOG-1a P2); contract
  rule 3 (a `Settings` struct per system) not applied, the systems kept their members (rule "close to the origin").
- **Next:** step 12 = the Patroni board (layers, a card per system with "moved from", the frame recipe, where did my
  code go, practice), then merge into `path-tracing` when the developer asks, then FOG-1a P2.
