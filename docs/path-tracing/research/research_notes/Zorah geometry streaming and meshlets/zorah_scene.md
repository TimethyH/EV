# NVIDIA Zorah as a target asset for EV (geometry streaming + meshlets)

Research date: 2026-12-02. All dates are from the cited pages. "Inference" means my own reasoning, not a stated fact.

## 1. What is Zorah (who, when, which tech, which engine)?

### Takeaway
Zorah is NVIDIA's neural rendering / real time path tracing tech demo. It was first shown with the RTX 50 launch at CES 2025 (January 2025), updated with new scenes for GDC 2025 (March 2025), and built in Unreal Engine 5 (NVIDIA's RTX branch, NvRTX). It showcases RTX Kit tech: RTX Mega Geometry (cluster BVH), ReSTIR DI / ReSTIR PT, and the neural rendering stack.

### Cited Findings
- NVIDIA's CES post (2025-01-06) introduces RTX Kit / neural rendering and says "The RTX Kit technologies shown in the Zorah demo were built in Unreal Engine 5"; it also shows RTX Neural Faces "in Project R2X, Zorah technology demo". This post does not tie specific techniques (Mega Geometry, ReSTIR, neural materials) to Zorah. — [NVIDIA blog, CES 2025](https://developer.nvidia.com/blog/nvidia-rtx-neural-rendering-introduces-next-era-of-ai-powered-graphics-innovation)
- GDC 2025 post (2025-03-17): Zorah is "the NVIDIA neural rendering technology demo". It was updated with new scenes to show real time path tracing, using ReSTIR PT, ReSTIR DI and RTX Mega Geometry. It was built in the NVIDIA RTX Branch of Unreal Engine, with no UE version given. — [NVIDIA blog, GDC 2025](https://developer.nvidia.com/blog/nvidia-rtx-advances-with-neural-rendering-and-digital-human-technologies-at-gdc-2025/)
- Press summaries say: fully path traced (no rasterization); "nearly 500 million triangles, over 30,000 materials, more than 2,000 particle lights, and 1,500 high-resolution textures"; tuned for the RTX 5090. These are secondary sources and NVIDIA's own pages do not repeat these numbers. They also conflict with the 1.63 G unique triangles of the glTF export (section 2), maybe because they describe a different scene or version. — [TechSpot](https://www.techspot.com/downloads/7729-nvidia-zorah-tech-demo.html), [TweakTown](https://www.tweaktown.com/news/104654/nvidias-impressive-zorah-tech-demo-is-available-to-download-a-showcase-for-neural-rendering/index.html)
- RTX Mega Geometry lives in the NvRTX *Experimental* branch of UE5. A forum answer says Zorah "is designed for the Experimental branch of NvRTX, which includes Mega Geometry and ReSTIR-GI with PT". The poster's NVIDIA affiliation is not shown. — [NVIDIA dev forum thread (2025-04-21 reply)](https://forums.developer.nvidia.com/t/zorah-sample-download-link-broken/327588)
- ArtStation published a "NVIDIA Zorah Art Blast" (May 2025) about the art. — [ArtStation Magazine](https://magazine.artstation.com/2025/05/nvidia-zorah-art-blast/)
- The RTX Kit page lists these components: RTX Neural Shaders, Neural Texture Compression, Texture Filtering, Neural Materials (still sign-up only), Texture Streaming, Mega Geometry, Dynamic Illumination (ReSTIR DI/GI/PT), Global Illumination (NRC, SHaRC, DDGI), RTXPT, NRD denoisers, OMM, RTXMU, Character Rendering, Neural Faces. Cooperative vectors (SM 6.9) "use RTX Tensor cores". — [NVIDIA RTX Kit](https://developer.nvidia.com/rtx-kit)

### Inferences
- The *full* Zorah demo (neural materials, neural faces, DLSS 4, Mega Geometry via NVAPI) is an NVIDIA-only showcase. For EV, only the **geometry (and textures)** are useful as a target asset, not the rendering features.

### Gaps
- No primary NVIDIA statement giving Zorah's exact UE5/NvRTX version, or a primary list of the CES vs GDC scene differences.
- The 500 M triangles / 30,000 materials numbers could not be confirmed from an NVIDIA source.

## 2. Has NVIDIA released the scene? Where, which format, how big, how many triangles / instances / textures?

### Takeaway
Yes, in two forms. (a) The **UE5 source project** `ZorahSample_UE5_Source_1.1.0.7z` (about 108 GB) on the RTX Kit page. (b) Much more useful for EV: **glTF exports** hosted for nvpro-samples `vk_lod_clusters` and NVIDIA-RTX `RTXMG`. There is a geometry-only `zorah_main_public.v2` (7.22 GB 7z, unpacks to 9.32 GB, 1.63 G unique triangles / 18.9 G instanced) and a textured `zorah_textured_public.v1` (70 GB 7z, unpacks to about 78 GB, 4,418 textures). NVIDIA says the glTF asset is MIT licensed.

### Cited Findings
**glTF exports (from the vk_lod_clusters `docs/scenes.md`, current as of Dec 2026)**
- "This is a glTF export of the highly detailed raw geometry from the NVIDIA RTX Kit - Zorah Sample". Store it on an SSD (ideally NVMe). "A large render cache file is required next to them." You only need one of the two versions. — [vk_lod_clusters docs/scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)
- **Geometry-only**: https://developer.download.nvidia.com/ProGraphics/nvpro-samples/zorah_main_public.v2.gltf.7z
  - Attributes: positions and normals. "1.63 G Triangles, with instancing 18.9 G Triangles".
  - "7.22 GB 7z - 2026/3/10, unpacks to 9.32 GB on disk". The render cache needs "26 GB on disk" next to the glTF.
  - "We recommend GPUs with at least 8 GB VRAM". "Cannot be pre-loaded must be streamed".
  - "Older versions of this file were larger". — [scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)
- **Textured**: https://developer.download.nvidia.com/ProGraphics/nvpro-samples/zorah_textured_public.v1.7z
  - Attributes: positions, normals, tangents, texcoords. 1.63 G / 18.9 G triangles. "4418 Textures".
  - "70 GB 7z - 2026/8/25, unpacks to 78 GB on disk". The render cache needs "50 GB on disk".
  - "We recommend GPUs with at least 12 GB VRAM". "Textures default to a ~4 GiB budget" (`--maxtexturemegabytes`).
  - Open the `.cfg` (`zorah_textured_public.v1.cfg`), "_NOT_ the `.gltf` directly". — [scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)
- The RTXMG README describes the same textured file differently: "1.6 billion unique triangles (18.9 billion instanced), 2,034 meshes, and 4,357 textures". It is 70 GB compressed, with **31 GB mesh data + 48 GB textures** extracted. **Conflict:** 4,357 textures (RTXMG) vs 4,418 (vk_lod_clusters). — [NVIDIA-RTX/RTXMG](https://github.com/NVIDIA-RTX/RTXMG)
- Instance count, derived: vk_lod_clusters says Junkworld's 2.0 M instances are "about 125 times as many instances as Zorah". That gives **about 16 k instances** for Zorah (my arithmetic; no exact number is stated). — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)
- History (2025 version): the old `zorah_main_public.gltf.7z` was a 36.1 GB glTF, mostly position-only meshes, with a 62 GB render cache. The original UE scene is "about 100 GB". Some meshes reach tens of millions of triangles; one source mesh had about 90 M vertices for 30 M triangles. — [zeux.io, "Billions of triangles in minutes" (2025-09-30)](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- 2026 version: the glTF geometry is about 32 GB (raw geometry would be 63.3 GB) thanks to EXT_meshopt_compression. The textured download is 70 GB, "it now has a lot of textures!" NVIDIA's "attribute-less, texture-less version" is "just 9 GB". The processed cluster hierarchy is about 3.26 B triangles (about 2x the source). — [zeux.io, "Billions of triangles redux" (2026-09-30)](https://zeux.io/2026/09/30/billions-of-triangles-redux/)
- Removed content: "Compared to the original demo some of the vegetation had to be removed to make the sharing of the glTF possible". Objects float a bit and have no animation. Grass fades out fast under simplification. — [scenes.md, Known issues](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)
- There is also a `zorah_main_public.v2.no_mountains.cfg`, because "ray tracing performance does suffer from the background mountains overlapping with the primary buildings". — [scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)

**UE5 source project**
- The RTX Kit page has a "Download Zorah Sample" button for `ZorahSample_UE5_Source_1.1.0.7z` (dlss.download.nvidia.com), captioned "built in Unreal Engine 5". — [NVIDIA RTX Kit](https://developer.nvidia.com/rtx-kit)
- Version 1.0.0 (`ZorahSample_UE5_Source_1.0.0.7z`, about 108 GB) had broken links from March to August 2025. NVIDIA removed the link "until the new version is released" (2025-08-07) and pointed back to the RTX Kit page in September 2025. — [NVIDIA dev forum thread 339157](https://forums.developer.nvidia.com/t/zorah-sample-download-link-broken/339157), [thread 327588](https://forums.developer.nvidia.com/t/zorah-sample-download-link-broken/327588)
- The press reported a 108 GB UE project (not an executable) that needs Unreal Engine installed. — [TweakTown](https://www.tweaktown.com/news/104654/nvidias-impressive-zorah-tech-demo-is-available-to-download-a-showcase-for-neural-rendering/index.html), [Wccftech](https://wccftech.com/nvidia-unreal-engine-5-zorah-tech-demo-neural-rendering-download/)

### Inferences
- For EV, `zorah_main_public.v2` (9.32 GB, positions + normals) is the realistic first target. `zorah_textured_public.v1` needs about 78 GB plus a cache, and its textures alone (48 GB) are far beyond 16 GB VRAM. You need texture mip dropping or texture streaming.
- About 16 k instances over about 2,000 to 2,900 unique geometries is small for a TLAS. The difficulty is the **18.9 G instanced / 1.63 G unique triangles**, which is far beyond "one BLAS per full-resolution mesh" on 16 GB or 8 GB.

### Gaps
- No exact per-texture resolution or format list for the textured version. No exact material count. No exact instance count.
- The 1.1.0 UE project size could not be verified. The 108 GB figure is for 1.0.0.

## 3. Licence and terms of use

### Takeaway
NVIDIA's own vk_lod_clusters docs state that the Zorah glTF "asset itself is licensed under MIT License". The sample code (vk_lod_clusters) is Apache-2.0. MIT allows a student to use it in a hobby engine and to show screenshots or videos, with attribution and the licence notice.

### Cited Findings
- "(the asset itself is licensed under MIT License)" (the Known issues bullet about removed vegetation). — [vk_lod_clusters docs/scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)
- The vk_lod_clusters repository is Apache-2.0. — [vk_lod_clusters](https://github.com/nvpro-samples/vk_lod_clusters)
- For the UE sample, a forum reply (2025-04-21) says Zorah is MIT-licensed open source and works with any UE branch. The poster's NVIDIA staff status is not shown. — [forum thread 327588](https://forums.developer.nvidia.com/t/zorah-sample-download-link-broken/327588)
- The RTXMG repo ships LICENSE.txt and notice.txt but states no separate Zorah licence. — [RTXMG](https://github.com/NVIDIA-RTX/RTXMG)

### Inferences
- MIT means: use, modify, redistribute, and portfolio screenshots or videos are fine. Keep the copyright and licence notice and credit "NVIDIA Zorah (RTX Kit sample), MIT". Do not suggest NVIDIA endorsement.

### Gaps
- I did not read a LICENSE file inside the 7z archives themselves. Check the bundled text after download.

## 4. Hardware / memory, and what NVIDIA's samples do to fit it

### Takeaway
Both NVIDIA paths stream clusters from a continuous LOD hierarchy (Nanite-style) into fixed VRAM pools of about 2 GB each (geometry, CLAS, textures). Total use is about 7 GB, measured on an RTX 5070 12 GB. vk_lod_clusters suggests 8 GB VRAM for the geometry-only version and 12 GB for the textured one. The ray tracing paths are NVIDIA-only on Vulkan (VK_NV_cluster_acceleration_structure). Only the new **D3D12 DXR clusters preview (Agility SDK 1.722, SM 6.10)** is cross-vendor and supports RX 9000.

### Cited Findings
**vk_lod_clusters (Vulkan, nvpro-samples, Apache-2.0)**
- It uses meshoptimizer for cluster / LOD build. Streaming is on by default. `--streaming 0` preloads and "can use a lot of memory". It writes an uncompressed `.nvsngeo` cache next to the file. — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)
- Needs Vulkan SDK 1.4.341.0 or newer. Ray tracing uses `VK_NV_cluster_acceleration_structure` (driver 572.16 or newer, 2025-01-30) and `VK_NV_partitioned_acceleration_structure`. Rasterization uses `VK_EXT/NV_mesh_shader`. "The sample should run on older drivers with just rasterization available." "The Persistent kernel is deactivated for non-NVIDIA hardware." — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)
- Preprocessing Zorah: `--processingonly 1 --processingthreadpct 0.5 --processingpartial 1 --processingmemorygigabytes -60`. On a 16-core Ryzen 9 this takes "around 5-7 minutes" (textured). — [scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)
- Software rasterization "pays off where triangles approach pixel size, for example Zorah at 3840x2160". — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)
- Textures are dds/ktx2, loaded at init and **not streamed**. Above the 4 GiB budget, fine mips are dropped round-robin. — [docs/materials.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/materials.md)

**Numbers from zeux (meshoptimizer author, worked with NVIDIA on this)**
- 2025: about 2 GB geometry pool. On an RTX 3050: 26 ms RT, 16 ms raster. Processing peak RAM about 45 GB after optimization (it was 180+ GB early on). On a Ryzen 7950X, 192 GB RAM: about 2m35s, or 3m20s for the full run including the 62 GB cache. — [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- 2026: clusters of at most 128 triangles / 128 vertices. Textures, geometry and CLAS pools are 2 GB each; "total memory use was a bit over 7 GB" on an RTX 5070 12 GB.
  - Geometry footprint: 996 MB, or 678 MB with clamped error. CLAS: 880 MB, or 574 MB.
  - Meshlet index compression: 9.8 GB to 2.6 GB (about 6.5 bits/triangle). Final processed on-disk size 47.0 GB.
  - Processing 3m45s on a 16-core 7950X. — [zeux 2026](https://zeux.io/2026/09/30/billions-of-triangles-redux/)

**RTXMG (NVIDIA-RTX, D3D12 + Vulkan)**
- Loads `zorah_textured_public.v1.scene.json` (`rtxmg_demo.exe -mf ...`). The first load bakes the LOD hierarchy for 2,852 geometries and can need **up to 64 GB RAM** at peak (`--bake-workers <n>`, resumable shards).
- On D3D12, cluster API is DXR clusters (preview, Agility SDK 1.722, Developer Mode) or NVAPI (`--cluster-api dxr|nvapi`). On Vulkan it is `VK_NV_cluster_acceleration_structure`.
- "NVIDIA RTX GPU is required for the NVAPI and Vulkan paths", with 10 GB VRAM recommended and driver 621.01 or newer.
- Default budgets: 2,048 MB streamed geometry, 2,048 MB CLAS, 4,096 MB textures.
- Zorah courtyard: **15.5 ms/frame on RTX 5090 at 4K, DLSS Quality**, 56 M unique / 778 M instanced triangles resident, 1.5 GB resident mesh, 2.3 GB CLAS. — [RTXMG README](https://github.com/NVIDIA-RTX/RTXMG)

**Microsoft DXR clusters preview (cross-vendor)**
- Dated 2026-10-28. Agility SDK **1.722.0-preview**, **Shader Model 6.10** for cluster intrinsics, DXC v1.10.2605.37, Windows Developer Mode.
  - CLAS limits: up to 256 triangles / 256 vertices.
  - Operations: `BUILD_CLAS_FROM_TRIANGLES`, `BUILD_BLAS_FROM_CLAS`, PTLAS `WRITE_INSTANCE`/`UPDATE_INSTANCE`/`TRANSLATE_PARTITION`. Run via `ExecuteIndirectRTASOperations()`.
  - Support: all GeForce RTX, **AMD Radeon RX 9000** (driver release notes RN-RAD-MS-AGILITY-SDK-26-20-12-01), Intel Arc B-series, WARP.
  - Sample on an RX 9070: 1.2 to 79 FPS, total AS memory 7,519 to 774 MiB.
  - "NVIDIA's Zorah scene runs on D3D12 in the RTX Mega Geometry sample (RTXMG v2.2.0)", but Zorah "hasn't been tested on other vendors' GPUs yet". — [DirectX blog, CLAS/PTLAS preview](https://devblogs.microsoft.com/directx/clas-ptlas-preview/); spec: [Raytracing2.md](https://github.com/microsoft/DirectX-Specs/blob/master/d3d/Raytracing2.md)
- NVIDIA's Mega Geometry Vulkan samples blog (2025-02-06) lists vk_animated_clusters, vk_partitioned_tlas (100K+ physics objects), vk_tessellated_clusters, vk_lod_clusters, nv_cluster_builder and nv_lod_cluster_builder. — [NVIDIA blog](https://developer.nvidia.com/blog/nvidia-rtx-mega-geometry-now-available-with-new-vulkan-samples)

### Inferences
- **On the RX 9070 XT:** vk_lod_clusters *raster* mode should work, since EXT_mesh_shader is supported on RDNA and the README says the persistent kernel is disabled on non-NVIDIA hardware. Its RT mode will not, because the VK_NV cluster extensions are NVIDIA-only. RTXMG's DXR-clusters path *might* run on the 9070 XT, but nobody has tested it.
- **In EV:** EV is on Agility 1.620 / SM 6.6. Cluster AS (CLAS) needs moving to 1.722 preview + SM 6.10 + Developer Mode. Without that, EV must stream LOD clusters and build **regular per-cluster-group BLASes** (or per-instance-LOD BLASes), which means slow builds and much more AS memory. The MS numbers show the size of that gap: 7.5 GB vs 0.77 GB AS.
- **On the 3070 Ti Laptop (8 GB):** this is at the vk_lod_clusters minimum for geometry-only. Budgets of 2+2 GB geometry/CLAS fit. Textured Zorah needs the texture budget cut further.
- **Offline bake:** expect 45 to 64 GB peak RAM for Zorah preprocessing with NVIDIA's tools. EV's own cluster builder must stream per mesh and checkpoint. A 2,852-geometry bake is a multi-minute, multi-core job.

### Gaps
- No published AMD performance or VRAM numbers for Zorah on any path.
- No frame rates for vk_lod_clusters Zorah in the 2026 post.
- RTXMG release date and exact version on GitHub not confirmed; Microsoft names "v2.2.0".

## 5. Can a normal glTF loader (Assimp, cgltf, fastgltf) load it? Extensions, pitfalls

### Takeaway
Not with Assimp. The Zorah glTF uses **EXT_meshopt_compression**, which Assimp's glTF2 importer does not recognize. Even uncompressed, a 1.63 G-triangle scene cannot be loaded "whole" by Assimp, Blender or UE. Use cgltf or fastgltf (both list EXT_meshopt_compression and EXT_mesh_gpu_instancing), decode with meshoptimizer, and process **mesh by mesh, streaming** into your own cluster cache.

### Cited Findings
- Zorah 2026 uses EXT_meshopt_compression (v0 vertex encoding). KHR_meshopt_compression "was only standardized in early 2026". KHR_mesh_quantization "is _not_ part of the original Zorah scene". Some meshes lack tangents. — [zeux 2026](https://zeux.io/2026/09/30/billions-of-triangles-redux/)
- vk_lod_clusters loader supports EXT_meshopt_compression and EXT_mesh_gpu_instancing, "with the restriction that buffers referenced by its accessors must **not** be compressed". — [vk_lod_clusters README](https://github.com/nvpro-samples/vk_lod_clusters)
- Loading tests (2025 file): Blender ran about 10 minutes and then ran out of memory. Unreal crashed in just under 5 minutes. zeux memory-maps the file with cgltf. — [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- Assimp `glTF2Asset.h` extension flags: KHR_materials_* (pbrSpecularGlossiness, specular, unlit, sheen, clearcoat, transmission, volume, ior, emissive_strength, anisotropy), KHR_lights_punctual, KHR_texture_transform, KHR_draco_mesh_compression, KHR_texture_basisu, EXT_texture_webp, FB_ngon_encoding. **No EXT_meshopt_compression, no EXT_mesh_gpu_instancing, no KHR_mesh_quantization.** — [assimp glTF2Asset.h (master)](https://raw.githubusercontent.com/assimp/assimp/master/code/AssetLib/glTF2/glTF2Asset.h)
- cgltf lists EXT_mesh_gpu_instancing, EXT_meshopt_compression, KHR_texture_basisu (transcoding needs an external lib) and more. KHR_mesh_quantization is not in its list. — [cgltf README](https://github.com/jkuhlmann/cgltf)
- fastgltf's `Extensions` enum includes EXT_meshopt_compression and EXT_mesh_gpu_instancing (`instancingAttributes` per node). This is from v0.6/v0.7 docs; check the current release. — [fastgltf v0.7 API](https://fastgltf.readthedocs.io/v0.7.x/api.html)
- vk_lod_clusters textures must be external dds/ktx2. Only TEXCOORD_0 is used. Spec-gloss is not textured. — [docs/materials.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/materials.md)

### Inferences
- Pitfalls for EV:
  - (1) Assimp will fail or produce garbage on meshopt-compressed buffers. Keep Assimp for small scenes and add a cgltf/fastgltf + `meshopt_decodeVertexBuffer`/`meshopt_decodeIndexBuffer` path for Zorah.
  - (2) Use memory mapping. A 9 to 32 GB `.bin` cannot be read into RAM naively on most machines.
  - (3) Respect node-based and `EXT_mesh_gpu_instancing` instancing, so you never flatten 18.9 G triangles.
  - (4) Expect missing tangents and textures as DDS/KTX2, which is outside Assimp's normal path.
  - (5) Open via NVIDIA's `.cfg` settings in their sample, which encodes recommended settings.
- cgltf most likely only *parses* the meshopt extension metadata, and you call meshoptimizer to decode. The README does not say this.

### Gaps
- Whether the Zorah files actually use `EXT_mesh_gpu_instancing` vs plain node instancing: not stated.
- Exact texture container (DDS vs KTX2, BCn format) in the textured version: not stated.

## 6. Exporting the UE project yourself

### Takeaway
It is not needed. NVIDIA already did the export, and it is MIT. Exporting the 108 GB UE5 project by hand is impractical: UE crashes on the glTF, Nanite meshes are huge, and the rendering setup relies on NvRTX Experimental. Licence-wise it is MIT, per a forum reply only.

### Cited Findings
- The glTF is "a glTF export of the highly detailed raw geometry from the NVIDIA RTX Kit - Zorah Sample". — [scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)
- The original UE scene is about 100 GB. The UE import of the glTF crashed in under 5 minutes. — [zeux 2025](https://zeux.io/2025/09/30/billions-of-triangles-in-minutes/)
- The UE sample is designed for NvRTX Experimental (Mega Geometry, ReSTIR PT). MIT per a non-verified forum poster. — [forum 327588](https://forums.developer.nvidia.com/t/zorah-sample-download-link-broken/327588)

### Inferences
- The only reason to open the UE project is to see materials, lights or camera paths that the glTF lacks, such as the 2,000+ particle lights reported by press.

### Gaps
- No confirmed official licence text for the UE project in a primary NVIDIA source.

## 7. Stepping-stone scenes (increasing size)

### Takeaway
A sensible ladder for EV:

1. Stanford statues / threedscans (1 to 28 M triangles, single meshes)
2. Intel Sponza + curtains / ivy (glTF, CC-BY)
3. Amazon Lumberyard Bistro (about 2.8 M + 1.3 M triangles, CC-BY 4.0)
4. NVIDIA Emerald Square (about 10 M, CC BY-NC-SA 3.0)
5. NVIDIA **Junkworld** (681 M unique / 28 G instanced, 2.0 M instances, CC0, glTF)
6. Zorah geometry-only (1.63 G / 18.9 G)
7. Zorah textured
8. Disney Moana Island as the "ultimate" production test (15 G+ primitives, USD/PBRT, not glTF)

### Cited Findings
**Small single meshes (cluster / LOD build tests)**
- Stanford: Lucy 14,027,872 vertices / **28,055,742 triangles**. Thai Statue 10 M (provided) / 38.8 M (full merged). Asian Dragon 7.2 M. Happy Buddha 1.09 M. Dragon 1.13 M. Bunny 69,451.
  - Terms: research use; images allowed in scholarly publications with credit; no commercial use without permission.
  - Lucy, Buddha, Dragon and Thai: no morphing, Boolean operations, breaking or exploding. — [Stanford 3D Scanning Repository](https://graphics.stanford.edu/data/3Dscanrep/)
- NVIDIA threedscans scenes for vk_lod_clusters:
  - `threedscans_animals.zip`: 7.9 M triangles, about 1.4 GB preloaded, 128 MB zip (2025/7/11).
  - `threedscans_statues.zip`: 6.9 M triangles, about 1.3 GB preloaded, 116 MB zip.
  - About 10 s processing on a 7950X.
  - URLs: https://developer.download.nvidia.com/ProGraphics/nvpro-samples/threedscans_animals.zip and https://developer.download.nvidia.com/ProGraphics/nvpro-samples/threedscans_statues.zip — [scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md)

**Classic scenes**
- Intel Sponza (Graphics Research Samples): formats include glTF, FBX and USD, with 4k textures.
  - Base scene 3.71 GB; Colorful Curtains 750 MB; Ivy 1.29 GB; Trees 907 MB; Emissive Candles 2.97 GB.
  - Jungle Ruins (USD/Blender, 4.0 GB, "over one trillion total triangle count").
  - "Downloads are available under the Creative Commons Attribution license".
  - Triangle counts per package are not stated. — [Intel Graphics Research Samples](https://www.intel.com/content/www/us/en/developer/topic-technology/graphics-research/samples.html)
- Amazon Lumberyard Bistro (NVIDIA ORCA, FBX): exterior 2,832,120 triangles, interior (with wine) 1,293,691. CC-BY 4.0. A mirror gives the exterior as 2,799,704 unique / 2,832,120 total. — [ORCA Bistro page](https://developer.nvidia.com/orca/amazon-lumberyard-bistro); licence per [Ronen Bekerman](https://www.ronenbekerman.com/orca-amazon-lumberyard-bistro/) and [Godot issue](https://github.com/godotengine/godot/issues/74965)
- NVIDIA Emerald Square: 10,046,405 triangles, CC BY-NC-SA 3.0 (non-commercial), by Nicholas Hull (trees from SpeedTree ORCA). — [ORCA Emerald Square](https://developer.nvidia.com/orca/nvidia-emerald-square)
- ORCA is a "legacy SDK", and its assets are FBX. — [NVIDIA ORCA](https://developer.nvidia.com/orca)
- San Miguel (Guillermo Leal Llaguno): 354 texture maps, 293 MB of textures. It is in pbrt-v4-scenes and the McGuire archive. Triangle count not confirmed. — [Matt Pharr, "San Miguel today"](https://pharr.org/matt/blog/2019/10/16/san-miguel-today), [pbrt-v4-scenes](https://github.com/mmp/pbrt-v4-scenes)

**Huge scenes**
- **NVIDIA Junkworld** (vk_lod_clusters): https://developer.download.nvidia.com/ProGraphics/nvpro-samples/junkworld.v1.7z
  - A 3x3 km generated world: "681 M Triangles in 6,712 geometries, with instancing more than 28 G Triangles", 2.0 M instances.
  - Positions, normals, tangents, UVs. Untextured, with palette terrain.
  - "5.95 GB 7z - 2026/11/9, unpacks to 8.47 GB", plus a 13.3 GB render cache. Five camera paths.
  - Its .cfg enables partitioned TLAS with a 100 m grid. About 3,200 instances are rewritten per frame while flying.
  - **CC0 1.0**. — [scenes.md](https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/scenes.md), [README](https://github.com/nvpro-samples/vk_lod_clusters)
- **Disney Moana Island** (Motunui):
  - Packages: Base 45 GB (93 GB unpacked, v1.1), Animation 24 GB / 131 GB, USD 15 GB / 17 GB (v2.1), PBRT 6 GB / 41 GB, PBRT v4 5.6 GB / 30 GB (v2.0).
  - 20 elements; more than 90 M unique quads + triangles; 5 M curves; more than 28 M instances; more than 15 G primitives when fully instanced.
  - Wald et al. count it differently: 39.3 M instances, 261.1 M unique quads.
  - Licence linked but not named on the page. — [Disney Animation](https://www.disneyanimation.com/resources/moana-island-scene/), counts via [CG Channel 2022](https://www.cgchannel.com/2022/02/download-disneys-usd-version-of-moanas-motunui-island), [Wald et al. 2020](https://www.sci.utah.edu/~wald/Publications/2020/moana/moana.pdf)

**Excluded**
- **UE Valley of the Ancient**: on Fab it is "Content licensed for Use Only with Unreal Engine-based Products". Not usable in EV. — [Fab listing](https://fab.com/s/a38f8ea9c116), [Unreal EULA](https://www.unrealengine.com/eula)
- Khronos glTF-Sample-Assets: small test models for extension conformance, not scale. — [glTF-Sample-Assets](https://github.com/KhronosGroup/glTF-Sample-Assets)

### Inferences
- **Junkworld is the ideal step before Zorah.** It is the same author, the same toolchain, glTF, CC0 (portfolio-safe, no attribution needed), 8.47 GB, and it stresses instance count (2 M) instead of triangle density. Zorah stresses density.
- A good order for EV:
  - Bunny / Dragon: build clusters + LOD.
  - Lucy 28 M: one mesh larger than a naive BLAS should hold.
  - threedscans: NVIDIA reference numbers.
  - Bistro / Sponza with ivy: materials and alpha.
  - Emerald Square: 10 M, many instances.
  - Junkworld: streaming + instance scale.
  - Zorah main v2, then Zorah textured.
- Moana is not glTF. It needs USD or PBRT parsing, Ptex and curves, so it is a separate project.
- Emerald Square is NC (non-commercial). It is fine on a portfolio, but not for anything commercial.

### Gaps
- San Miguel triangle count and McGuire archive licence text not verified (the archive page did not render for my tool).
- Intel Sponza add-on triangle counts not published on the samples page.
- Moana licence name not verified (page links to a "License" file only).
