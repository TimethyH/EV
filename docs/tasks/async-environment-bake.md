# Claude task: an environment bake that doesn't stall the frame ("fix B")

**Status: DONE 2026-12-08** (phases 1, 2, 3; build log "Fix B phase 2: tests, TEMP timer removed, task DONE"):
worst frame after a sun change 60–95 ms (phase 1) to ~5–12 ms, build start CPU ~9 ms to 0.2–0.6 ms, Debug silent.
History: phase 1 BUILT + TESTED 2026-12-08 (uncommitted, build log "Fix B phase 1: tests"): CPU stall gone, but the
spike stays (frames of 60–95 ms: the convolution starves the graphics queue) and a build start costs ~6 ms CPU. Debug
failed on a pre-existing ResourceStateTracker bug, fixed the same day (build log "ResourceStateTracker: subresources
…"); Debug rerun passed (debug layer silent). Phase 3 CODE DONE 2026-12-08 (build log "Fix B phase 3"): mip 0 one
sample, mips 1–4 1024 samples, 16× less GPU work, max display difference 0.018 vs 4096; developer rebuilt: "indeed
better". Phases 1 + 3 pushed as work in progress (TEMP timer still in). Spike after phase 3 MEASURED: 60–95 ms to
16–19 ms, one frame; build start ~9 ms CPU. Phase 2 CODE DONE (build log "Fix B after phase 3"): two persistent sets,
direct-queue COMMON release before a compute rewrite; tested, TEMP timer removed. Queued 2026-12-08 by the
developer ("write the plan for B, I'll let another session do it"). **Owner**:
Claude (engine plumbing, handed over explicitly: the "developer writes all code" rule does NOT apply here). **When**:
best before or with SKY-6 (time of day moves the sun, so bakes get frequent). Start with `git status` on
`path-tracing`: if files this task touches (`OceanRenderer/source/ocean_scene.cpp`, `include/ocean_scene.h`,
`EV-Engine/source/DX12/command_list.cpp`) have uncommitted changes you didn't make, stop and ask. **Builds**: the
developer builds in VS; never run MSBuild in the background (see Claude's memory `ev-auto-verify-and-screenshots`).

## Why

Every environment build stalls the frame, so moving the sun or the camera gives visible frame spikes (developer,
2026-12-08). The bake key's height step was raised from 50 m to 500 m the same day ("fix A", build log "Frame spikes
when flying vertically"), which makes camera-driven bakes rare. It does nothing for sun-driven bakes, and the stall
per bake is unchanged. Fix B removes the stall itself.

## How it works today (read these first)

All in `OceanRenderer/source/ocean_scene.cpp`; search by name, line numbers drift.

1. **The bake pass** (`RecordRenderGraph`, block "SKY-4: bake the sky view LUT into the panorama"): when the key
   `SkyPanoramaKey` (sun direction, sun illuminance, camera height in 500 m steps) stayed the same for
   `g_skyPanoramaStableFrames` (8) frames and differs from the last bake, the pass "Physical Sky Panorama" writes
   `m_skyPanorama` on the **direct** queue and sets `m_skyPanoramaBakePending = true`.
2. **Next frame, `OnUpdate` → `UpdatePhysicalSkyEnvironment()`**: `directQueue.Flush()` (**CPU wait #1**: the whole
   direct queue drains), then `BuildEnvironment(m_skyPanorama, true)`, `++m_skyPanoramaBakes`.
3. **`BuildEnvironment(panorama, generateMips)`**, on the **compute** queue:
   - `GenerateMips(panorama)` (see `CommandQueue::ExecuteCommandLists`: mips lists run on the compute queue after a
     GPU-side `Wait`);
   - **allocates** a new 1024² cube with a full mip chain (`g_skyboxCubemapSize`), `PanoToCubemap` (which itself
     allocates a staging texture + UAVs, `command_list.cpp` `PanoToCubemap`);
   - **allocates** the diffuse (32² × 6) and specular (512² × 6, 5 mips) irradiance maps + their SRVs;
   - diffuse convolution, then the specular one with **4096 samples per texel** (`DispatchSpecular(…, 4096, …)`);
   - `computeQueue.WaitForFenceValue(computeQueue.ExecuteCommandList(commandList))` (**CPU wait #2**);
   - swaps the members (`m_skyboxTexture`, `m_skyboxCubemap(SRV)`, `m_diffuse/specularIrradianceMap`, the SRVs),
     sets `m_envImportanceDirty = true`, calls `SetIBLTextures` on `m_unlitPSO` + `m_displacementPSO`. Frames still in
     flight keep the old textures alive (their command lists hold references).
4. **Same frame, `RecordRenderGraph`**: the "Env Importance" pass rebuilds the importance map from the new cube
   *before* the path tracer reads it (the PT's sampling pdf and its lighting stay consistent). The PT's scene snapshot
   (`PathTracerSceneChanged`, `current.environment = m_skyboxCubemapSRV.get()`) sees a new SRV pointer and resets the
   accumulation.

`BuildEnvironment` is also called for HDR files (`SetEnvironment`), for the physical sky being unticked, and on IBL
shader hot reload (`UpdateImageBasedLighting`). Those may stay synchronous (rare, user-triggered); only the physical
sky bake path must stop stalling. Keep one code path if it stays simple.

## Design

### Phase 1: no CPU waits (the main win, do this first)

1. **Replace CPU wait #1** with a GPU-side wait: `computeQueue.Wait(directQueue)` (`CommandQueue::Wait` exists: it
   waits for the other queue's last signalled fence value). The bake pass was executed in the previous frame, so the
   direct queue's last fence covers it.
2. **Replace CPU wait #2** with a pending build: `BuildEnvironment` (async variant) executes the compute list, keeps
   the fence value and the new textures/SRVs in a `PendingEnvironment` struct, and returns. Each frame,
   `UpdatePhysicalSkyEnvironment` checks `computeQueue.IsFenceComplete(pending.fence)`; when true, it does the swap
   (exactly what step 3's last bullet does today, including `m_envImportanceDirty` + `SetIBLTextures`), then clears
   the pending state. The new lighting appears one or a few frames later: fine.
3. **Guards**:
   - don't start a new bake (step 1 of today's flow) while a build is pending: `m_skyPanorama` is being read by the
     compute queue, and the next bake would overwrite it on the direct queue. Extend the existing
     `!m_skyPanoramaBakePending` condition with "no pending build".
   - unticking "Physical sky" while a build is pending: drop the pending result when it completes (don't swap it in).
   - shutdown / scene unload (`OnUnload` resets the textures): flush the compute queue first if a build is pending.
4. **Resource states across queues**: EV's `ResourceStateTracker` is CPU-side and global; it assumes submission
   order. Freshly allocated textures (phase 1 still allocates per build) are only touched by the compute queue until
   the swap, so this is safe. The compute queue cannot transition into `PIXEL_SHADER_RESOURCE`: check that the direct
   queue's first use after the swap transitions the cube / irradiance maps itself (it does today; keep it so). The
   D3D12 debug layer (Debug build breaks on warnings) is the judge.

**Done when**: a sun drag or a vertical flight shows no frame-time spike in the Stats graph while "Physical sky
bakes" counts up; the CPU time of `UpdatePhysicalSkyEnvironment` stays < 0.5 ms (time it with
`std::chrono::steady_clock`, TEMP, removed after); debug layer silent in Debug.

### Phase 2: no allocations per bake (only if phase 1's measurement still shows a spike)

Allocating ~70+ MB per bake (cube with mips, irradiance maps, PanoToCubemap's staging texture) costs CPU time and
fragments VRAM. Keep **two persistent sets** {cube, diffuse, specular, their SRVs} for the physical sky and alternate.
A set may only be rewritten when no frame in flight still reads it: remember the direct queue's fence value at the
moment a set stops being current, and reuse it only when `directQueue.IsFenceComplete(thatValue)`. `PanoToCubemap`
needs a variant without the per-call staging texture (create the cube with `ALLOW_UNORDERED_ACCESS` and cache its
UAVs). Relates to the queued task `persistent-render-graph-textures.md` (graph-owned persistent textures): don't
build both at once; if that task is done first, use it.

### Phase 3 (optional, "fix C"): a cheaper specular convolution

4096 samples per texel is far more than needed with **filtered importance sampling**: sample the source cube's mip
chosen from the sample's pdf (solid angle per sample vs per texel), so 64–256 samples give the same blur without
noise. References to verify and cite in the code before using them: Křivánek & Colbert, "Real-time Shading with
Filtered Importance Sampling" (GPU Gems 3 ch. 20 / EGSR 2008); Karis, "Real Shading in Unreal Engine 4" (SIGGRAPH
2013 course notes, the prefiltered environment map section). Compare against the 4096-sample result (difference image,
max error per mip) before switching.

## Tests (Claude runs these after the developer's VS build)

- Physical sky on, drag the sun for a few seconds, then let go: the sky and the ocean's reflections catch up within a
  few frames, no spike (Stats graph), bake counter + importance counter go up together.
- Fly up 2 km and back: bakes every 500 m, no spike.
- Untick / tick "Physical sky" during a pending build: no crash, no stale physical cube shown with the HDR sky.
- Hot reload `sky_panorama.hlsl` (save it): rebake as before.
- Path tracer: accumulation resets when the new environment swaps in; the env NEE on/off A/B (M3 5c, build log
  "M3 round 5c-2b DONE") still matches, so importance map and cube swap together.
- Debug build: debug layer silent (it breaks on warnings).
- Capture before/after frame times (the bake frame's CPU + GPU time) for the build log.

## When done

- Build log entry (what changed, the numbers before/after), `paper-notes.md` only if a number is paper-worthy,
  remove TEMP timers, comments as EV's rules say (short headers, one-liners for non-obvious lines).
- Remove this task from EV `CLAUDE.md` "Queued Claude tasks"; mark this file DONE at the top.
- Commit + push only when the developer asks; never commit `EV-Engine/imgui.ini`; no co-author line.
