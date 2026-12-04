# Streaming I/O and residency for a larger-than-VRAM path tracer (EV, target: Zorah)

Scope: moving bytes from disk to GPU and deciding what stays resident (geometry pages/groups and textures). Researched 2026-12-02. Other researchers cover the Zorah asset, cluster LOD building and acceleration structures. Nothing here comes from "breda" or Traverse Research material.

Facts tagged "(background, not re-verified 2026-12-02)" come from my own knowledge of stable D3D12 API behaviour. I did not re-fetch a source for them in this session, so they sit under Inferences, not Cited Findings.

---

## 1. DirectStorage on Windows: version, GPU decompression, throughput, copy-queue and fence integration, vendor support, pitfalls, alternatives

### Takeaway
DirectStorage 1.4 became generally available on **1 Dec 2026**. It adds **Zstd** next to GDeflate, with GPU decompression through Microsoft's own compute shader and a CPU fallback. It also ships GACL 1.2 for BC texture conditioning. For EV, use it with `DSTORAGE_REQUEST_DESTINATION_BUFFER` into a staging/pool buffer, use requests of 32 to 256 KiB, put one `ID3D12Fence` signal per batch, and keep GDeflate where latency matters. On a PCIe 4 NVMe, expect about 5 to 7 GB/s raw, and roughly 13 to 17 GB/s of decompressed output with GPU GDeflate.

### Cited Findings
**Version and features (late 2026)**
- DirectStorage 1.4 and the Game Asset Conditioning Library (GACL) 1.2 left preview on Dec 1, 2026. 1.4 adds Zstd (RFC 8878) as a built-in format next to GDeflate, which remains fully supported. — [DirectX Dev Blog, "DirectStorage 1.4 and the Game Asset Conditioning Library 1.2 are now available"](https://devblogs.microsoft.com/directx/directstorage-1-4-and-the-game-asset-conditioning-library-1-2-are-now-available/)
- Zstd decompression runs on the GPU where possible, through Microsoft's open-source DX12 compute shader. One setting forces it onto the CPU, and on some GPUs Zstd falls back to the CPU automatically with no game changes. GPU Zstd is faster than in the preview, but **GDeflate still has lower decode latency, and Zstd compresses better**. — [same post](https://devblogs.microsoft.com/directx/directstorage-1-4-and-the-game-asset-conditioning-library-1-2-are-now-available/)
- The preview started at GDC (March) 2026. — [DirectX Dev Blog, "DirectStorage 1.4 release adds support for Zstandard"](https://devblogs.microsoft.com/directx/directstorage-1-4-release-adds-support-for-zstandard/); [Chip Dispatch](https://chipdispatch.com/articles/directstorage-1-4-arrives-with-zstandard-and-50-texture-cuts)
- GACL 1.2 offers three transforms. **Shuffle** is lossless and saves up to a further 10% over Zstd alone. **BLER** is lossy and tunable: "can reduce compressed size by up to 50% while keeping PSNR at 40 dB or higher" (BC1 to BC5 and BC7). **CLER** is experimental and BC1 only. DirectStorage 1.4 undoes the shuffle at load time for BC1/3/4/5/7. GACL is MIT licensed, ships on vcpkg as `microsoft-gacl`, and comes with samples GameAssetConditioningDemo and GpuDecompressionBenchmark. — [DirectX Dev Blog 1.4 GA](https://devblogs.microsoft.com/directx/directstorage-1-4-and-the-game-asset-conditioning-library-1-2-are-now-available/)
- **AMD known issue (relevant to EV's RX 9070 XT):** "AMD Radeon RX 9000 Series users should use AMD Software: Adrenalin Edition 26.11.2 or newer". Older drivers can crash when DirectStorage creates the PSO for a GACL shader. — [same post](https://devblogs.microsoft.com/directx/directstorage-1-4-and-the-game-asset-conditioning-library-1-2-are-now-available/)
- 1.4 was co-engineered with AMD, Intel, NVIDIA and Qualcomm. It ships on NuGet as `Microsoft.Direct3D.DirectStorage`. — [same post](https://devblogs.microsoft.com/directx/directstorage-1-4-and-the-game-asset-conditioning-library-1-2-are-now-available/)
- A preview note (secondary source) said staging buffers above 256 MB could fail on some GPUs. I could not confirm whether the GA release fixes this. — reported via search summary of [Chip Dispatch](https://chipdispatch.com/articles/directstorage-1-4-arrives-with-zstandard-and-50-texture-cuts) / [WindowsForum](https://windowsforum.com/news/directstorage-1-4-and-gacl-1-2-launch-with-zstd-compression-to-shrink-windows-games.454844/)

**Developer Guidance (microsoft/DirectStorage `Docs/DeveloperGuidance.md`)** — [raw file](https://raw.githubusercontent.com/microsoft/DirectStorage/main/Docs/DeveloperGuidance.md)
- *Best Practices / Do's:* "read at least 32-KiB with each read request". Smaller reads lower bandwidth. Do not pad data to 4 KiB, because that alignment is not required.
- *Choosing Request Sizes:* GDeflate splits each request into independent **64-KiB tiles**, with back-references kept inside a tile, so large requests still decode in parallel on the GPU. Zstd requests are not tiled, so keep them **at most 256 KiB** (uncompressed size) and keep more of them in flight. With GACL, Zstd back-references reach up to 256 KiB.
- *Compressed Assets:* compress each request's data on its own, because a request always decompresses as a whole. The compression API is `DStorageCreateCompressionCodec()`, then `IDStorageCompressionCodec::CompressBufferBound()` and `CompressBuffer()`. You can call it from an offline packer.
- *Queue capacity:* size the queue at about 2x the maximum number of requests in flight. A full queue blocks `Enqueue*` for "several milliseconds". Auto-submit fires when unsubmitted requests reach half the queue size. Don't call `Submit()` more often than needed, because it wakes the worker thread.
- *CreateQueue1 / DSTORAGE_QUEUE_DESC1:* declare only the `CompressionFormat` and `UsesGaclShuffleTransform` each queue needs, because unused formats cost GPU memory and startup time. Use one queue per format, and create queues at startup, not per batch.
- *Staging buffer:* set it with `IDStorageFactory::SetStagingBufferSize`, which is not limited to 32 MB. Every uncompressed request must fit, or it fails. Too small a buffer stalls requests and too large a buffer eats the render budget, so tune with GpuDecompressionBenchmark.
- *Signals/status:* enqueue all reads of an asset, then one `ID3D12Fence` signal (`EnqueueSignal`) or one `IDStorageStatusArray` entry (`EnqueueStatus`). Avoid a fence per read. Requests **complete out of order**, and a signal fires once everything enqueued before it is done. A read error shows up at the next status or fence entry.
- *Request destinations:* `MEMORY` always decompresses on the CPU. `BUFFER` uses CopyBufferRegion internally. `TEXTURE_REGION` uses the GetCopyableFootprints layout. `MULTIPLE_SUBRESOURCES` covers a whole texture or mip tail. `MULTIPLE_SUBRESOURCES_RANGE` covers a count of subresources. `TILES` writes into a tiled/reserved resource using CopyTiles layout. Store data **unswizzled** on disk, because the driver picks the in-memory layout.
- *Pitfalls:* avoid dependency chains where you load asset A before you know the next asset. The guide's example is 512 KiB waiting 8 ms, which is 64 MB/s. Requests fail if their format or GACL flag doesn't match the queue. `DStorageSetConfiguration()` must run before the factory is created. Windows 10 may need more `NumSubmitThreads`. `ForceMappingLayer` lets you force the Windows 10 I/O path and toggle BypassIO while testing.
- CPU decompression threads are set with `NumBuiltInCpuDecompressionThreads` (0 lets the system choose). Custom decompression is possible through `IDStorageCustomDecompressionQueue1::GetRequests1()`, for example for a meshopt-codec CPU decode path.

**Throughput numbers (PCIe 4 class)**
- A consumer PCIe Gen3/Gen4 NVMe delivers "up to 7 GB/s". In PCGH tests on a PCIe 4.0 x4 SSD (about 7.9 GB/s raw), GPU GDeflate output reached **16.8 GB/s on Arc A770, 15.3 GB/s on RTX 4080, and 14.6 GB/s on RX 7900 XT**, against 5.2 GB/s for CPU decompression on an i9-12900K. — [Tom's Hardware, "DirectStorage Performance Compared: AMD vs Intel vs Nvidia"](https://www.tomshardware.com/news/directstorage-performance-amd-intel-nvidia)
- 3DMark's DirectStorage feature test: without GDeflate, DirectStorage raises throughput from about 3.38 to about 5.85 GB/s. With GDeflate it reaches up to about 13 GB/s. — [Tom's Hardware, 3DMark DirectStorage benchmark](https://www.tomshardware.com/video-games/pc-gaming/3dmark-gets-new-directstorage-benchmark-gdeflate-measures-transfer-rates-from-nvme-ssd-to-gpu-vram)
- An NVIDIA driver raised GPU decompression from 28.09 to 33.12 GB/s (+18%) on a PCIe 5 Crucial T700. — [Tom's Hardware](https://www.tomshardware.com/news/nvidia-driver-boosts-gpu-decompression-by-17-percent-on-pcie-50-ssds)
- NVIDIA's claim: CPU zlib cannot saturate NVMe, while GPU GDeflate can. — [NVIDIA Dev Blog, "Accelerating Load Times for DirectX Games and Apps with GDeflate for DirectStorage"](https://developer.nvidia.com/blog/accelerating-load-times-for-directx-games-and-apps-with-gdeflate-for-directstorage)
- Caveat: most headline GB/s figures are decompressed-output rates, not raw disk reads. — search summary across the sources above.

### Inferences
- **EV integration sketch:** run one DirectStorage file queue (GDeflate) for geometry pages and one for textures, each with `Destination=BUFFER` into an upload/staging region or directly into a DEFAULT-heap pool buffer. After each frame's batch, call `EnqueueSignal(streamFence, value)`. The render graph's direct or compute queue then calls `ID3D12CommandQueue::Wait(streamFence, value)` before the "install pages" compute pass runs the fix-ups. That replaces EV's own copy-queue upload for streamed data. The existing render-graph copy queue stays for non-streamed uploads.
- DirectStorage uses its own internal copy/compute queues. In EV you synchronise **only through the fence**, never by sharing EV's copy queue with it (background, not re-verified 2026-12-02).
- **Format choice for EV:** use GDeflate for geometry pages, where latency matters and pages are 64 to 128 KiB, which fits GDeflate tiles. Use Zstd plus GACL for BC textures, where ratio matters and size on disk counts. Zorah textured is about 130 GB.
- **Per-frame I/O budget:** at 60 fps, 7 GB/s raw is at most about 115 MB per frame. A realistic random-read rate of 3 to 5 GB/s at 128 KiB requests gives about 50 to 80 MB per frame, which is roughly 400 to 650 pages of 128 KiB per frame. Cap streaming at a few hundred pages per frame and spread bursts (camera cuts) across frames.
- **Alternatives:** (a) overlapped `ReadFile` with `FILE_FLAG_NO_BUFFERING` plus IOCP, CPU meshopt decode, and copy into an UPLOAD ring buffer, then `CopyBufferRegion` on EV's copy queue. This is simpler to debug, decodes geometry at 3 to 10 GB/s on the CPU (see section 4), and is a good first milestone. (b) Memory-mapped files are convenient for the offline converter and CPU-side metadata, but page faults are synchronous and unpredictable, so don't use them in the frame streaming path (background, not re-verified 2026-12-02). NVIDIA's vk_lod_clusters streams from its `.nvsngeo` cache file and decodes compressed groups on the CPU, which it calls "fast enough to sit in the streaming path" (see section 2).

### Gaps
- No official 1.4 GA throughput numbers, and no independent RX 9070 XT or RDNA 4 GDeflate/Zstd benchmark. Microsoft says to measure with GpuDecompressionBenchmark.
- I could not open the GitHub `README.md`/samples pages (HTTP 503). Sample names (HelloDirectStorage, BulkLoadDemo, GpuDecompressionBenchmark, GameAssetConditioningDemo) are from the blog and from memory. The repo is https://github.com/microsoft/DirectStorage.
- Whether the 256 MB staging-buffer failure remains in GA is unknown.

---

## 2. Geometry page streaming: Nanite, NVIDIA vk_lod_clusters, Bevy

### Takeaway
Nanite and vk_lod_clusters share one design. A small always-resident coarse part (Nanite "root pages", vk_lod_clusters "persistent" lowest-LOD groups) plus a fixed-budget pool of streamed units (Nanite 128 KB pages, vk_lod_clusters whole cluster groups). The GPU LOD traversal writes "wanted but missing" requests and last-used ages. The CPU trims them to a per-frame and memory budget, loads, then a GPU "update" pass patches the address tables. The current frame always renders the coarsest resident cut, so latency only shows as temporary coarseness. For ray tracing, vk_lod_clusters builds CLAS for each newly loaded group in the update step.

### Cited Findings
**Nanite (UE5)**
- Karis, Stubbe, Wihlidal, "Nanite: A Deep Dive", SIGGRAPH 2021 Advances, is the primary source for the streaming section. The PDF is over 10 MB and I could not fetch it this session. — [PDF](https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf)
- The pool holds **streaming pages**, loaded and unloaded by visibility, and **root pages** that are always loaded. By default each unique mesh has one root page, so "we always have something to draw for every mesh". An Epic forum reply puts streaming pages at **128 KB** and root pages at **32 KB**. Pool size is `r.Nanite.Streaming.StreamingPoolSize`, **default 512 MB**. — Epic forums, [StreamingPoolSize at runtime](https://forums.unrealengine.com/t/is-changing-r-nanite-streaming-streamingpoolsize-at-runtime-production-safe/2836829), [Scaling StreamingPoolSize](https://forums.unrealengine.com/t/scaling-nanite-streamingpoolsize-vram-usage-via-scalability-settings-or-at-runtime/2712963). Sources disagree on the root size, and another thread cites 1024 KB for root geometry. Treat sizes as version-dependent.
- Streaming and root pages share **one GPU buffer, capped near 2 GB on D3D12** (forum users report 4 GB on AMD). The root budget is what remains after the streaming pool. Hitting the limit gives "Cannot allocate more root pages". — [Epic forum "Cannot allocate more root pages"](https://forums.unrealengine.com/t/cannot-allocate-more-root-pages/2651336); [and resources lifetime](https://forums.unrealengine.com/t/cannot-allocate-more-root-pages-and-resources-lifetime/2687597)
- Resizing the pool at runtime is a full teardown and rebuild: everything drops to root pages, then streams again, and Epic advises against it. An undersized pool causes **thrashing**, where clusters stream in and out even for a static view, with pop-in and GPU stalls. — [Epic forum](https://forums.unrealengine.com/t/is-changing-r-nanite-streaming-streamingpoolsize-at-runtime-production-safe/2836829); [Nanite clusters constantly paging in and out](https://forums.unrealengine.com/t/nanite-clusters-constantly-paging-in-and-out-for-nearby-objects/2717382)
- Mechanism, as summarised in a course text "informed by" Karis 2021: LOD evaluation outputs (1) the resident clusters to render now and (2) a list of finer clusters that are missing. The CPU reads the list, adds the DAG nodes needed for a consistent cut, loads from disk and uploads for a later frame. **Priority = visible error** of the LOD a cluster would introduce, with shadow and indirect views ranked below the primary view. High-priority missing data is swapped in and low-priority resident data evicted. Hierarchy metadata stays resident while cluster geometry stays on disk. Groups are packed onto as few pages as possible. On disk, Nanite uses generic LZ after transforming the cluster data into an LZ-friendly byte order. — [UIUC CS418 "Streaming, Level of Detail, and Occlusion"](https://cs418.cs.illinois.edu/website/text/nanite.html)
- Engine API types `FStreamingManager`, `FPendingPage` and `FRootPageInfo` show the CPU-side page manager. — [UE API FStreamingManager](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Engine/FStreamingManager), [FPendingPage](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Engine/FStreamingManager/FPendingPage), [FRootPageInfo](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Engine/FStreamingManager/FRootPageInfo)
- Epic exposes no public "streaming has settled" query. Extra streamer feedback was mentioned as possibly coming in 5.9, without a guarantee. — [Epic forum "settled"](https://forums.unrealengine.com/t/best-way-to-test-whether-nanite-streaming-has-settled/2834622)

**NVIDIA vk_lod_clusters (nvpro-samples), `docs/streaming.md` "Streaming Operations"** — [link](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/streaming.md)
- The unit is the **geometry group** (clusters decimated together, seamless with each other), not a fixed byte page. Each geometry has `Geometry::streamingGroupAddresses`. An entry is valid when its top bit is clear (below `STREAMING_INVALID_ADDRESS_BEGIN`). When invalid, the low 63 bits hold the frame the group was last requested, which dedups requests within a frame.
- Components, each with up to `STREAMING_MAX_ACTIVE_TASKS` in flight: **StreamingRequest** (load and unload lists), **StreamingResident** (resident group/cluster table plus a compact active list), **StreamingStorage** (dynamic memory and transfer), and **StreamingUpdate** (applies changes on the device).
- Flow: traversal (`traversal_run.comp.glsl`, `USE_STREAMING`) appends missing groups. `stream_agefilter_groups.comp.glsl` (in `cmdPostTraversal`) appends groups not used for a while to the unload list. The request is read back at `cmdEndFrame`. The host trims it to per-frame limits and the memory budget (`handleCompletedRequest`). Upload runs on an optional async transfer queue. `stream_update_scene.comp.glsl` (in `cmdPreTraversal`) patches device buffers, and only after it completes is unloaded memory freed for reuse.
- **Always resident:** "For every geometry, the lowest level of detail group is uploaded". For RT, their CLAS are built once and kept. Persistent data is outside the streaming budget, but the residency table grows to fit it.
- **RT specifics:** CLAS for newly loaded groups are built on the device during the update step, into scratch first, because "the actual size of a CLAS is only known on the device after it was built". Allocation is either a persistent CLAS allocator (each CLAS moves once) or simple compaction, which breaks BLAS caching. In RT mode **vertex positions are uploaded only temporarily** and dropped after the CLAS build, with hits reading positions back through `TriangleObjectPositions()` (HLSL). Metadata and attributes stay persistent. Group blobs are 16-byte aligned.
- Defaults "do not represent recommendations and are just arbitrary defaults". Sorting instances by camera distance is a listed future improvement. — [streaming.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/streaming.md)
- README: the CLAS buffer is sparse and grows on demand, sized "to fit N-frames worth of worst-case sized CLAS builds". Host-side size estimates are "often 3-5x bigger than actual". Streaming is on by default, and `--streaming 0` preloads everything ("can use a lot of memory"). **Zorah must be streamed**: `zorah_main_public` is about 35 GB geometry-only and `zorah_textured_public` about 130 GB with the render cache. **Textures are NOT streamed** in the sample. They load at init with a cap of `--maxtexturemegabytes` (default 4096). — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)

**Bevy virtual geometry**
- Not researched this session. I found no source on whether Bevy's meshlet/virtual geometry streams from disk.

### Inferences
- **EV design:** (1) keep CPU and GPU **metadata for all groups resident** (bounds, error, parent and child links, page id). That is small next to vertex data. (2) Keep **root/coarsest groups** for every unique mesh in a persistent buffer outside the budget. (3) Use a **streaming pool** as one big DEFAULT buffer split into fixed slots (for example 128 KiB). Fixed slots avoid fragmentation, eviction means returning a slot to a free list, and a group-to-slot table is patched on the GPU. (4) The traversal compute pass writes `requested[groupId] = frame` with atomics and touches `lastUsed[groupId]`. Read back with a 2 to 3 frame latency ring. (5) On the CPU, sort requests by screen error (or ray-cone error, see section 3), keep only requests whose parent is resident (coarse to fine), evict the LRU slots whose groups are not parents of resident children, and issue DirectStorage reads. (6) After the fence, an "install" compute pass writes slot addresses and builds BLAS/CLAS, and only then flips groups to valid.
- With Nanite's 512 MB default pool and 128 KB pages there are about 4096 pages. vk_lod_clusters needed about 1 GiB of resident geometry for path-traced Zorah (section 3). For EV a 1 to 1.5 GB pool on 16 GB and 0.5 to 0.75 GB on 8 GB looks like the right order of magnitude, before AS memory.
- Copy vk_lod_clusters' "positions only temporarily for RT" trick only if EV builds BLAS from streamed data and the shading reads positions through an HLSL `TriangleObjectPositions()`-style intrinsic. vk_lod_clusters names it for HLSL, but I did not verify which shader model or Agility SDK exposes it on D3D12 or for inline RayQuery, so check before relying on it. Otherwise keep positions resident.

### Gaps
- I could not open the exact Nanite page layout, fix-up details or frames of latency from the Karis PDF (too large). Section "Streaming" in the deck is the source to read.
- Bevy streaming status is unknown.
- vk_lod_clusters per-frame load defaults and budget sizes are not stated in the docs. The sample's UI has to be read.

---

## 3. Ray-aware streaming: residency when secondary rays hit off-screen geometry

### Takeaway
The best current public reference is vk_lod_clusters' **hit-based streaming** (`docs/hitbased_streaming.md`). Closest-hit shaders write a frame stamp and a ray-cone width per resident group. Demand propagates up and down the LOD DAG, and groups unload fine to coarse when not hit. On Zorah it cut resident geometry from **1049 to 648 MiB (-44%)** for about 0.1 ms of frame cost. The baseline every engine uses is "everything has a coarse resident fallback". UE adds a camera-distance radius (default about 1 km) beyond which rays hit simplified geometry.

### Cited Findings
- **vk_lod_clusters hit streaming** (`--hitstreaming 1`, RT only, off by default) — [docs/hitbased_streaming.md](https://raw.githubusercontent.com/nvpro-samples/vk_lod_clusters/main/docs/hitbased_streaming.md):
  - *Recording hits:* each resident group has a `uint32` in `groupHitFrames`, updated with `atomicMax` in closest-hit. Bit 31 means "no finer group resident", bits 30..16 hold the last-hit frame (cyclic 15-bit), and bits 15..0 hold the inverted log2 of the ray-cone width, so the newest and narrowest hit wins.
  - Sun shadow rays register up to "Shadow hit depth" (default 1 = primary only, 2 adds the first bounce). AO, sky and any-hit register nothing.
  - *Hit propagation:* coarser groups inherit the newest hit from resident finer groups, one LoD step per frame. *Stream-in:* a missing finer group is requested only if the surface it covers was hit recently, with demand flooded into `Geometry::groupDemand`.
  - *LoD adjustment* (on by default) uses **ray cones** (Akenine-Möller et al.), width w0 + α·t. Planar mirrors add travel distance, so they ask for coarser detail. Curved mirrors widen the spread by curvature. Shadow rays continue the cone of the surface they start from. Magnifiers can ask for finer detail through a per-instance `atomicMin` error scale. An optional camera floor (`--hitstreamingcamerascale`) helps after fast turns.
  - A group opens only if the camera metric wants it **and** a recent hit demanded finer detail (`streamingDemandsFiner`). The width is smoothed, relaxing by about one LoD level per 16 frames.
  - *Unloading:* a group unloads when not hit for age threshold + 32 frames (default threshold 16) **and** no finer group is resident, so unloading runs fine to coarse.
  - *Costs:* propagation plus demand take 0.12 to 0.21 ms. Frames are 0.10 to 0.68 ms slower. Path-tracer bounces keep shifting demand, so residency changes on most frames (Zorah: 128/128 frames).
  - *Measured (RTX PRO 5000 Blackwell, 1440p to 4K with DLSS RR):* Zorah has **32,641 resident groups and 1049 MiB without hit streaming, against 18,188 groups and 648 MiB with it**, at a frame time of 16,449 vs 16,549 µs. Junkworld goes 195 to 146 MiB and Caldera 117 to 96 MiB. Most of the saving comes from LoD adjustment, and without it residency drops only 1 to 4%.
  - *Limitations:* a frame plus a round trip of lag (disocclusions start coarse), loads not strictly coarse to fine yet, demand is per geometry so the most demanding instance sets detail for all, and overlap links cap at 2^20 groups per geometry.
- **UE5:** the Nanite **fallback mesh** is what ray tracing, collision and light baking use. Lumen traces simplified geometry beyond the ray tracing scene radius (**default about 1 km**), which can show in hard shadows and mirrors. Native Nanite RT (`r.RayTracing.Nanite.Mode 1`) is experimental and "preserves all detail while using significantly less GPU memory than zero-error Fallback Meshes". — [NVIDIA "UE5 Raytracing Guideline v5.4" PDF](https://dlss.download.nvidia.com/uebinarypackages/Documentation/UE5+Raytracing+Guideline+v5.4.pdf); [UE Nanite technical details](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-technical-details)
- UE 5.5 users saw GPU crashes when ray tracing streamed-out Nanite meshes, fixed in 5.6. Ray-traced shadows can be incomplete while Nanite meshes are still streaming. Fallback meshes can cost around 100 MB of VRAM. — [Epic forum GPU crash](https://forums.unrealengine.com/t/gpu-crash-with-ray-tracing-nanite-mesh/2640083); [RT shadows incomplete thread](https://forums.unrealengine.com/t/raytraced-shadows-are-incomplete-due-to-nanite-meshes-are-not-fully-streamed-yet/2700518) (title only seen); [fallback VRAM](https://forums.unrealengine.com/t/nanite-fallback-mesh-buffers-vram-residence/2563974)

### Inferences
- **EV plan:** (1) always keep the coarse (root) level of everything resident, so every ray hits something. (2) Drive streaming from camera traversal first (as in section 2). (3) Add hit feedback as a second milestone: in the inline-RayQuery compute shader, after `CommittedStatus()==COMMITTED_TRIANGLE_HIT`, `InterlockedMax` a packed frame and cone-width word into `groupHit[groupId]`, with `groupId` taken from the instance and geometry index plus primitive-to-cluster mapping. Only primary and first-bounce or shadow hits should write, as NVIDIA does. (4) Ray cones are also needed for texture mips (section 5), so one cone implementation serves both.
- Incoherent path-traced bounces make residency churn every frame. Use hysteresis (NVIDIA's +32 frames, relaxing over 16 frames) or the pool will thrash.

### Gaps
- I found no Epic talk that describes Nanite RT residency in detail. Ray-guided streaming papers beyond NVIDIA's doc were not searched (for example ray-guided volume streaming).

---

## 4. On-disk format, preprocessing and compression

### Takeaway
Build an offline converter from glTF to a pack file with a header, a resident metadata blob (instances, mesh table, group DAG, bounds and errors), resident root groups, and streamable group pages. Each page is independently compressed (meshopt codecs, then GDeflate/Zstd per request). Quantise positions and UVs and octahedral-encode normals. Expect about 1 byte per triangle for indices, 5 to 12 bits per triangle for meshlet topology, and 2 to 4x on quantised vertices.

### Cited Findings
- meshoptimizer README — [link](https://raw.githubusercontent.com/zeux/meshoptimizer/master/README.md):
  - *Vertex compression:* about **2 to 4x** over quantised, packed data. Decode at **3 to 6 GB/s** on desktop CPUs, about 10% more with `MESHOPTIMIZER_VERTEXCODEC_ZEROCOPY`. Format version 1 is the default (v0.23+), pinned with `meshopt_encodeVertexVersion`. Use level 3 (`meshopt_encodeVertexBufferLevel`) for bit-packed data.
  - *Index compression:* best case **1 byte per triangle** (about 6x smaller than 16-bit), typically 1 to 1.2 bytes per triangle when cache- and fetch-optimised, and about 2 bytes per index for non-sequential (LOD) references.
  - *Meshlet compression* (`meshopt_encodeMeshlet`): **5 to 7 bits per triangle** for triangle data, 9 to 12 bits per triangle with vertex references, and 5 to 8 bits per triangle after a general-purpose compressor. Decode at **7 to 10 GB/s**.
  - The output stays compressible by LZ4, zstd or Oodle.
  - *Quantisation:* use small integers or odd bit counts (for example 12-bit UV), half floats, `meshopt_quantizeFloat` to about 15 mantissa bits (7 for extreme), and **octahedral normals and tangents at 10 to 12 bits** per component.
- vk_lod_clusters' optional compressed format: bit-packed positions and UVs (drop mantissa bits), `meshopt_encodeMeshlet` for indices (about 3x smaller), and per-cluster material palettes. Groups are decoded on the CPU in `Scene::decompressGroup`, "fast enough to sit in the streaming path". The uncompressed cache is `.nvsngeo`, saved next to the source. It "can take a lot of space" and is overwritten without warning. "Processing of larger scenes can take a while, even on CPUs with many cores", with no timings given. — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)
- Nanite stores pages with generic LZ after transforming data into an LZ-friendly layout. — [CS418 Nanite text](https://cs418.cs.illinois.edu/website/text/nanite.html)
- DirectStorage requests should be compressed independently, at least 32 KiB, up to 256 KiB for Zstd. GDeflate tiles are 64 KiB. — [DeveloperGuidance.md](https://raw.githubusercontent.com/microsoft/DirectStorage/main/Docs/DeveloperGuidance.md)

### Inferences
- **Pack layout for EV:** `[Header][MeshTable][InstanceTable][GroupMetaTable (all groups)][RootGroups blob][Page 0..N]`. Each page holds one or more whole groups, never a split group, and is compressed as one DirectStorage request (GDeflate). A `PageTable` entry stores {fileOffset, compressedSize, uncompressedSize, firstGroup, groupCount}.
- **Instancing:** store each unique mesh's DAG once. Instances are only transforms plus a meshId in the resident instance table. Residency is per mesh group, not per instance, which matches NVIDIA's "hit data is per geometry". The TLAS holds instances and BLAS/CLAS per resident cut of each unique mesh.
- **Two-stage decode option:** GPU GDeflate turns disk bytes into meshopt-encoded bytes, and a CPU or GPU meshopt decode follows. meshopt decoding has no official GPU decoder, so the simple path is CPU decode (3 to 10 GB/s, enough), then an upload buffer. If EV wants full GPU decompression, skip the meshopt codecs and rely on quantisation plus GDeflate only.
- **Build time:** no public number. Plan for minutes to tens of minutes on Zorah-scale input and make the converter incremental (one cache file per unique mesh, with a hash).

### Gaps
- No measured compression ratio or build time for Zorah or another multi-GB scene was found. vk_lod_clusters gives none.
- No published GDeflate ratio on meshopt-encoded data.

---

## 5. Texture streaming for huge scenes (tiled/reserved resources, SFS, virtual texturing, BC formats, ray-traced sampling)

### Takeaway
For a path tracer, hardware Sampler Feedback is of little use, because it records `Sample` calls only from raster or compute sample ops, while ray-traced hits in compute sample with an explicit LOD. Use reserved (tiled) textures with 64 KiB tiles, per-texture `MinMip` residency, and a **software feedback buffer**: hit shaders compute the mip from ray cones and write "texture id plus wanted mip" (or a tile) with atomics. Stream with DirectStorage `TILES` / `MULTIPLE_SUBRESOURCES` destinations and Zstd plus GACL compressed BC7/BC5. vk_lod_clusters avoids the problem by not streaming textures (4 GB cap).

### Cited Findings
- Sampler Feedback spec: records which texels and mips were sampled, and is meant to improve tiled-resource streaming. Tiled Resources **Tier 2** is the recommended base. Tiers are 0.9 and 1.0. — [DirectX-Specs Sampler Feedback](https://microsoft.github.io/DirectX-Specs/d3d/SamplerFeedback.html); [D3D12_SAMPLER_FEEDBACK_TIER](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_sampler_feedback_tier); [DX blog 2019](https://devblogs.microsoft.com/directx/coming-to-directx-12-sampler-feedback-some-useful-once-hidden-data-unlocked/)
- Sampler feedback is part of DirectX 12 Ultimate (FL 12_2). — [Wikipedia Feature levels in Direct3D](https://www.wikipedia.org/wiki/Feature_levels_in_Direct3D) (secondary; the table extract was garbled)
- DirectStorage can write directly into tiled resources (`DSTORAGE_REQUEST_DESTINATION_TILES`, CopyTiles layout), whole mip chains or tails, or subresource ranges, and data is stored unswizzled. — [DeveloperGuidance.md](https://raw.githubusercontent.com/microsoft/DirectStorage/main/Docs/DeveloperGuidance.md)
- GACL 1.2 plus Zstd compresses BC1/3/4/5/7 up to 50% further (lossy BLER at 40 dB PSNR or better), or up to 10% losslessly with the shuffle. — [DX blog 1.4 GA](https://devblogs.microsoft.com/directx/directstorage-1-4-and-the-game-asset-conditioning-library-1-2-are-now-available/)
- vk_lod_clusters loads textures at init with no streaming, default cap 4096 MB (`--maxtexturemegabytes`). — [README](https://github.com/nvpro-samples/vk_lod_clusters)
- Ray cones (Akenine-Möller et al.) give the footprint w0 + α·t used to choose LOD. vk_lod_clusters uses them for geometry demand. — [hitbased_streaming.md](https://raw.githubusercontent.com/nvpro-samples/vk_lod_clusters/main/docs/hitbased_streaming.md)

### Inferences
- (background, not re-verified 2026-12-02) In D3D12, use `CreateReservedResource`, `UpdateTileMappings` on a queue (ordered against other GPU work), and `ID3D12Heap` tile pools. Tiles are 64 KiB: for BC7 (16 B per 4x4 block) one tile is 256x256 texels, and for RGBA8 128x128. Mips smaller than a tile form a packed mip tail that must be mapped as a unit (`GetResourceTiling`). Shaders can clamp with `Sample(..., clamp)` / `SampleLevel` and a per-texture MinMip value, or use `CheckAccessFullyMapped` with a residency-status return.
- (background) Hardware SFS (`WriteSamplerFeedback`) is usable on RDNA2+, Turing+ and Xe. Intel's GameTechDev "SamplerFeedbackStreaming" sample on GitHub is the reference implementation. I could not confirm RDNA 4 support from a primary source this session (see Gaps). Even where it exists, ray-traced hits would need `WriteSamplerFeedbackLevel` with an explicit LOD, which works in compute in principle. A simple UAV feedback buffer is more predictable.
- **Simplest working EV approach (recommended first):** per-texture mip streaming, no tiles. Keep mip tails (for example 64x64 down) resident for every texture. The hit shader computes `lod = log2(coneWidth * texelsPerWorldUnit)` and does `InterlockedMin(wantedMip[texId], lod)`. The CPU raises or lowers each texture's resident top mip within a budget, using placed or reserved resources so mips can be added without re-creating descriptors. The shader clamps with `max(lod, residentMip[texId])`. Move to 64 KiB-tile virtual texturing only if per-texture granularity wastes too much memory on Zorah's large textures.
- **Formats:** BC7 for albedo, BC5 for normals (two channels, reconstruct z), BC4 for roughness, metalness and AO. At 1 B per texel (BC7/BC5), a 4K texture with mips is about 21 MB and a 2K texture about 5.3 MB.
- **Budget:** 16 GB GPU about 4 to 6 GB textures, 8 GB GPU about 1.5 to 2.5 GB (see section 6).

### Gaps
- I found no primary AMD statement on sampler feedback for RDNA 3/4, nor any source on SFS with inline RayQuery or ray tracing.
- I found no public engine talk on texture streaming driven by ray hits (beyond geometry in NVIDIA's doc).

---

## 6. Memory budget handling

### Takeaway
Poll `IDXGIAdapter3::QueryVideoMemoryInfo(LOCAL)` every frame and register `RegisterVideoMemoryBudgetChangeNotificationEvent`. Size EV's streaming pools to about 90 to 95% of `Budget` minus the fixed allocations, and shrink pools when the budget drops. Allocate pools as a few big heaps with fixed-size slots to avoid fragmentation. `MakeResident`/`Evict` are reference-counted and must be fenced. Microsoft's D3D12 Residency starter library and Dawn's residency manager are references.

### Cited Findings
- Budget info comes from `IDXGIAdapter3::QueryVideoMemoryInfo` and `RegisterVideoMemoryBudgetChangeNotificationEvent`. Do not rely on the kernel's over-budget behaviour. `MakeResident` pages in and pins, `Evict` allows page-out, and both are **reference-counted** (evict as many times as made resident). Call `Evict` only after the GPU finished the command lists that use the object. Handle `MakeResident` failure even when the budget seems sufficient. Check `D3D12_FEATURE_DATA_GPU_VIRTUAL_ADDRESS_SUPPORT` when the VA space is about the size of the budget. — [Microsoft Learn "Residency"](https://learn.microsoft.com/en-ie/Windows/Win32/direct3d12/residency); [MakeResident](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device-makeresident); [Memory management strategies](https://learn.microsoft.com/en-ie/Windows/Win32/direct3d12/memory-management-strategies)
- The D3D12 Residency Starter Library tracks which resources are used per command list and issues `MakeResident`/`Evict` with the needed synchronisation, aiming for D3D11 performance parity. — [Microsoft sample page](https://learn.microsoft.com/en-us/samples/microsoft/directx-graphics-samples/d3d12-residency-starter-library-uwp)
- Dawn (Chrome WebGPU) caps usage at `kBudgetCap = 0.95` of the local segment budget and evicts LRU heaps before making one resident. — [Dawn ResidencyManagerD3D12.cpp](https://dawn.googlesource.com/dawn/+/4e2d7cff8fc304aa9cd7cb6476c7ff72f289ed95/src/dawn_native/d3d12/ResidencyManagerD3D12.cpp)
- Process residency budgets are set by the OS (WDDM) per process. — [Windows drivers "Process residency budgets"](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/process-residency-budgets)
- Nanite keeps its pools in one buffer near the D3D12 2 GB per-buffer limit. — [Epic forum](https://forums.unrealengine.com/t/cannot-allocate-more-root-pages/2651336)

### Inferences
- **EV budget split (starting point; measure and adjust):**

| Item | RX 9070 XT 16 GB | RTX 3070 Ti Laptop 8 GB |
|---|---|---|
| OS/desktop + driver reserve (Budget is below physical) | about 1 to 1.5 GB | about 0.7 to 1 GB |
| Render targets, PT accumulation, denoiser, scratch | about 1 to 1.5 GB | about 0.6 to 1 GB |
| Resident metadata + root groups + root BLAS/CLAS | about 0.5 to 1 GB | about 0.5 to 1 GB (same scene) |
| Geometry stream pool (vk_lod_clusters needed ~0.65 to 1.05 GiB for Zorah PT) | 1.5 GB | 0.6 to 0.8 GB |
| AS for streamed groups (CLAS/BLAS + build scratch) | 1.5 to 2.5 GB | 0.8 to 1.2 GB |
| Textures (mip tails resident + streamed mips) | 5 to 7 GB | 1.5 to 2.5 GB |
| DirectStorage staging + upload rings | 128 to 256 MB | 64 to 128 MB |

- Keep individual pool buffers under 2 GB, matching Nanite's per-buffer cap on D3D12. Allocate textures as placed resources in 64 MB to 256 MB heaps, or reserved resources over tile-pool heaps. Tiles have no fragmentation, because each is exactly 64 KiB. D3D12MA (AMD GPUOpen D3D12 Memory Allocator) is a ready allocator for this (background, not re-verified 2026-12-02).
- Because EV owns all streaming, `MakeResident`/`Evict` are rarely needed. Shrinking a pool (releasing tiles or heaps) is the better response to a budget drop than OS eviction.

### Gaps
- I did not reach GPUOpen pages on memory management or D3D12MA this session.
- No measured `Budget` values for the RX 9070 XT or the 3070 Ti Laptop. Query them at runtime.

---

## 7. Out-of-core path tracing experience (production and academic)

### Takeaway
Production and academic renderers cope with out-of-core scenes in one of two ways. They exploit instancing so the unique data fits, or they make rays coherent so each disk load serves many rays: Disney's sorted deferred shading, chunk streaming in a GPU thesis. For a real-time hobby engine, the lessons are: instance aggressively, keep a coarse proxy of everything resident, and batch or sort feedback so each load serves many rays.

### Cited Findings
- Berchtold (Cal Poly MS thesis), "Out-of-Core GPU Path Tracing on Large Instanced Scenes via Geometry Streaming": hardware RT on one RTX 5000. The scene is split spatially into streamable chunks, loaded by a priority system that maximises ray throughput while capping GPU memory. Moana Island (39.3 M instances, 261.1 M unique quads) rendered in under 19 min at 1024x429 and 1024 spp. A 26x Moana scene (about 230 GB if resident) rendered in under 1 h 28 m. — [Cal Poly Digital Commons](https://digitalcommons.calpoly.edu/theses/2491/); [PDF](https://digitalcommons.calpoly.edu/cgi/viewcontent.cgi?article=4082&context=theses)
- Joe Schutte's Moana post-mortem: binning and sorting rays and hits by geometry (Disney's Hyperion "Sorted Deferred Shading") pays for itself out of core. Incoherent path-tracing rays can otherwise load a sub-scene for a single ray. — [schuttejoe.github.io "Rendering the Moana Island Scene Part 2"](https://schuttejoe.github.io/post/disneypostmortem/)
- Wald et al., "Digesting the Elephant": interactive production-quality path tracing of the full Moana scene. — [arXiv 2001.02620](https://arxiv.org/pdf/2001.02620)
- GPU-Motunui: an OptiX 7 unidirectional path tracer for Moana with a custom out-of-core solution. — [GitHub chellmuth/gpu-motunui](https://github.com/chellmuth/gpu-motunui)
- Garanzha et al., "Out-of-core GPU ray tracing of complex scenes" (SIGGRAPH 2011 talk). — [ResearchGate](https://www.researchgate.net/publication/220721221_Out-of-core_GPU_ray_tracing_of_complex_scenes)
- "GPU Accelerated Path Tracing of Massive Scenes" (ACM TOG). — [ACM DL 10.1145/3447807](https://dl.acm.org/doi/pdf/10.1145/3447807)
- NVIDIA patent "Out-of-core ray tracing with memory-efficient page generation". — [USPTO 9679351](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/9679351)

### Inferences
- Offline renderers can stall on misses, but a real-time path tracer cannot. EV must always trace against the resident cut (root fallback) and accept a few frames of coarseness, as Nanite and vk_lod_clusters do. Offline-style ray sorting is unnecessary at EV scale, but **batching feedback** (one readback per frame, deduped requests, coarse-to-fine ordering) is the real-time equivalent.
- RenderMan and Arnold texture caches (tiled, mip-mapped `.tx`/`.tex` files with an LRU tile cache, mip chosen from ray differentials) are the offline counterpart of section 5's ray-cone mip feedback (background, not re-verified 2026-12-02).

### Gaps
- I did not search sources on Hyperion's texture or geometry caching, or on RenderMan/Arnold texture cache sizes. The Pharr et al. 1997 "Rendering Complex Scenes with Memory-Coherent Ray Tracing" and the "Ray tracing with streaming geometry" papers were not fetched.
- I did not read the full thesis text for its priority formula or chunk size.
