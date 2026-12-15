/**
 *  @file path_tracer.cpp
 *
 *  @brief The path tracer (see path_tracer.h). Moved from ocean_scene.cpp in refactor step 7: PtDebugRoot, the texture
 *  slots, PtInstanceData, PtEmissiveLight, RawBufferSrvDesc, PtDebugConstants, the PT part of LoadContent (root
 *  signature, both PSOs, null views, samplers, the accumulation), PathTracerSceneChanged, BindPathTracingResources,
 *  GetPtPointLights, GetPtSunConstants, the "PT Debug" + "Path Tracer" passes of RecordRenderGraph, the path tracer's
 *  lines of the Path Tracing panel and the point lights of the Light Parameters panel. Bodies as they were; what they
 *  read from the app (camera, sun, scene, environment, sky, viewport) comes in PathTracerInputs.
 */

#include "DX12/dx12_includes.h"

#include "systems/path_tracer.h"

#include <d3dx12.h>

#include <algorithm>
#include <cstring>

#include "core/application.h"
#include "core/camera.h"
#include "DX12/command_list.h"
#include "DX12/compute_pso.h"
#include "DX12/shader_library.h"
#include "DX12/shader_resource_view.h"
#include "resources/buffer.h"
#include "resources/index_buffer.h"
#include "resources/material.h"
#include "resources/mesh.h"
#include "resources/texture.h"
#include "resources/vertex_buffer.h"
#include "systems/raytracing_scene.h"
#include "imgui.h"

using namespace DirectX;

namespace
{
	// M2 "PT Debug" pass (pt_debug.hlsl).
	namespace PtDebugRoot
	{
		enum { OutputUAV, Constants, Tlas, RasterDepth, InstanceVertices, InstanceIndices, InstanceData, Environment,
			EmissiveLights, EnvImportance, PointLights, TransmittanceLut, MaterialTextures, Count };
	}

	// S0 1b: texture slots per instance in the MaterialTextures table (t0 space3): slot s of instance i sits at index
	// i * g_ptTextureSlots + s. The root signature has no DWORD left for another table, so M3 6c added its slots here
	// instead of new tables. 256 instances × 4 slots = 1024 views, copied whole every dispatch. Must match pt_common.hlsli.
	constexpr uint32_t g_ptTextureSlots = 4;
	constexpr uint32_t g_ptTextureSlotEmissive = 0;
	constexpr uint32_t g_ptTextureSlotBaseColor = 1;         // M3 6c: sRGB view, reads as linear
	constexpr uint32_t g_ptTextureSlotMetallicRoughness = 2; // M3 6c: linear; glTF G = roughness, B = metallic
	constexpr uint32_t g_ptTextureSlotNormal = 3;            // M3 6c: linear; tangent-space normal, xyz in 0…1

	// StructuredBuffer<InstanceData> in pt_common.hlsli, one per instance.
	struct PtInstanceData
	{
		uint32_t indexSize;    // 2 (R16_UINT) or 4 (R32_UINT)
		uint32_t vertexStride; // bytes per vertex (60 for EV's VertexPositionNormalTangentBitangentTexture)
		uint32_t emissiveTriangleCount; // M3 4d: its triangles when it is in the light list, else 0 (MIS: light pdf of a hit)
		uint32_t doubleSided;  // S0 1a: 1 = its emission leaves both sides (glTF doubleSided), 0 = only the front
		XMFLOAT4 baseColor;    // M3 3d: Lambert albedo (rgb; a unused)
		XMFLOAT4 emission;     // M3 3d: light the surface gives off itself (rgb; a unused), 0 for most surfaces
		float objectToWorld[3][4]; // M3 4b: the instance's transform (= its instance desc's rows), for points on lights
		uint32_t hasEmissiveTexture; // S0 1b: 1 = slot g_ptTextureSlotEmissive holds its emissive texture, 0 = a null view
		float metallic;        // M3 6a: glTF metallicFactor (0 = dielectric, 1 = metal)
		float roughness;       // M3 6a: glTF roughnessFactor (the slider; the shader squares it into GGX's alpha)
		uint32_t hasBaseColorTexture;         // M3 6c: 1 = slot g_ptTextureSlotBaseColor holds a texture
		uint32_t hasMetallicRoughnessTexture; // M3 6c: 1 = slot g_ptTextureSlotMetallicRoughness holds a texture
		uint32_t hasNormalTexture;            // M3 6c: 1 = slot g_ptTextureSlotNormal holds a texture
		float transmission;    // M3 6d: glTF transmission factor (0 = opaque, 1 = glass)
		float ior;             // M3 6d: glTF IOR of the material (glass 1.5); the outside is air, 1.0
		XMFLOAT3 attenuationColor; // M3 6e: glTF volume: white light becomes this color after attenuationDistance
		float attenuationDistance; // M3 6e: scene units inside the glass; 0 = no absorption (glTF's infinity)
	};
	static_assert(sizeof(PtInstanceData) == 144, "must match pt_common.hlsli's InstanceInfo");

	// M3 4a: StructuredBuffer<EmissiveLight> in pt_common.hlsli: one entry per instance that gives off light, so NEE
	// can pick a light without searching every instance.
	struct PtEmissiveLight
	{
		uint32_t instanceID;    // index into InstanceData / the vertex + index tables
		uint32_t triangleCount; // its triangles (NEE picks one uniformly)
		uint32_t padding[2];
	};
	static_assert(sizeof(PtEmissiveLight) == 16, "must match pt_common.hlsli's EmissiveLight");

	// A raw (ByteAddressBuffer) view of a whole buffer; nullptr gives a null view (reads return 0).
	D3D12_SHADER_RESOURCE_VIEW_DESC RawBufferSrvDesc(uint64_t sizeInBytes)
	{
		D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
		desc.Format = DXGI_FORMAT_R32_TYPELESS;
		desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
		desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		desc.Buffer.NumElements = static_cast<UINT>(std::max<uint64_t>(sizeInBytes / 4, 1));
		desc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
		return desc;
	}

	// Same layout as pt_debug.hlsl's cbuffer. The matrices go in untransposed, like EV's other shaders: HLSL's
	// column-major packing + mul(matrix, vector) then equals DirectXMath's vector * matrix.
	struct PtDebugConstants
	{
		XMMATRIX inverseView;       // from view to world
		XMMATRIX inverseProjection; // from clip to view
		uint32_t outputSize[2];
		uint32_t viewMode;
		uint32_t frameIndex;  // +1 every frame: seeds the random numbers (M3)
		uint32_t sampleCount; // path tracer: samples already in the accumulation, 0 = reset (M3)
		uint32_t emissiveLightCount; // entries in EmissiveLights (M3 4a); the buffer itself always has >= 1
		uint32_t pointLightCount;    // entries in PointLights (M3 5d-3); the buffer itself always has >= 1
		uint32_t padding;
		float sun[8]; // M3 5d: SunDirection, SunCosThetaMax, SunRadiance, CameraAltitude (PathTracer::GetPtSunConstants)
	};
	// 48 DWORDs of root constants; with the other root parameters the signature uses all 64 of its 64 DWORDs (S0 1b's
	// MaterialTextures table took the last one: new data goes into existing buffers / tables from now on).
	static_assert(sizeof(PtDebugConstants) == 192, "must match pt_common.hlsli's Constants");

	// ViewMode values, in pt_debug.hlsl's order.
	constexpr const char* g_ptDebugViews[] = { "UV", "Ray direction", "Hit / miss", "Depth", "Instance", "Barycentrics",
		"Depth difference", "Normal", "Sky (M3 step 1)", "Env warp", "Env pdf check", "Env pdf round trip",
		"Sun cone check" };
}

namespace EV
{

// ── Initialize ───────────────────────────────────────────────────────────────────────────────────────────────────────

void PathTracer::Initialize(uint32_t width, uint32_t height)
{
	auto& app = Application::Get();

	// M2 path tracer debug view: u0 = "PT Debug" texture, b0 = PtDebugConstants, t0 = TLAS. No .cso.
	CD3DX12_DESCRIPTOR_RANGE1 ptDebugOutputRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0); // u0
	CD3DX12_ROOT_PARAMETER1 ptDebugRootParameters[PtDebugRoot::Count];
	ptDebugRootParameters[PtDebugRoot::OutputUAV].InitAsDescriptorTable(1, &ptDebugOutputRange);
	ptDebugRootParameters[PtDebugRoot::Constants].InitAsConstants(sizeof(PtDebugConstants) / sizeof(uint32_t), 0);
	ptDebugRootParameters[PtDebugRoot::Tlas].InitAsShaderResourceView(0); // t0, root SRV = the TLAS's GPU address
	CD3DX12_DESCRIPTOR_RANGE1 ptDebugDepthRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1); // t1: raster depth (R32_FLOAT)
	ptDebugRootParameters[PtDebugRoot::RasterDepth].InitAsDescriptorTable(1, &ptDebugDepthRange);
	// t0 space1 / space2: per instance its vertex / index buffer (raw). Volatile: unused slots hold null views.
	CD3DX12_DESCRIPTOR_RANGE1 ptVertexRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, g_maxRtInstances, 0, 1,
		D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);
	CD3DX12_DESCRIPTOR_RANGE1 ptIndexRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, g_maxRtInstances, 0, 2,
		D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);
	ptDebugRootParameters[PtDebugRoot::InstanceVertices].InitAsDescriptorTable(1, &ptVertexRange);
	ptDebugRootParameters[PtDebugRoot::InstanceIndices].InitAsDescriptorTable(1, &ptIndexRange);
	ptDebugRootParameters[PtDebugRoot::InstanceData].InitAsShaderResourceView(2); // t2: StructuredBuffer<InstanceData>
	const auto nullBufferDesc = RawBufferSrvDesc(4);
	m_ptNullBufferSrv = app.CreateShaderResourceView(nullptr, &nullBufferDesc);
	// t3: the environment cubemap (the skybox's), s0: linear clamp like skybox_PS.hlsl. M3 step 1: miss = sky.
	CD3DX12_DESCRIPTOR_RANGE1 ptEnvironmentRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 3);
	ptDebugRootParameters[PtDebugRoot::Environment].InitAsDescriptorTable(1, &ptEnvironmentRange);
	ptDebugRootParameters[PtDebugRoot::EmissiveLights].InitAsShaderResourceView(4); // t4: StructuredBuffer<EmissiveLight>
	CD3DX12_DESCRIPTOR_RANGE1 ptEnvImportanceRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 5); // t5: importance map, all mips
	ptDebugRootParameters[PtDebugRoot::EnvImportance].InitAsDescriptorTable(1, &ptEnvImportanceRange);
	ptDebugRootParameters[PtDebugRoot::PointLights].InitAsShaderResourceView(6); // t6: StructuredBuffer<PointLight> (5d-3)
	// t7: SKY-1's transmittance LUT (SKY-4b: the sun's light through the air), read with the same linear clamp s0.
	CD3DX12_DESCRIPTOR_RANGE1 ptTransmittanceRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 7);
	ptDebugRootParameters[PtDebugRoot::TransmittanceLut].InitAsDescriptorTable(1, &ptTransmittanceRange);
	// S0 1b: t0 space3 = per instance g_ptTextureSlots material textures (emissive, M3 6c: base color, metal-rough,
	// normal). Volatile: slots without a texture hold a null Texture2D view (reads return 0; InstanceInfo's has*Texture
	// flags say whether to read).
	CD3DX12_DESCRIPTOR_RANGE1 ptMaterialTextureRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, g_maxRtInstances * g_ptTextureSlots,
		0, 3, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);
	ptDebugRootParameters[PtDebugRoot::MaterialTextures].InitAsDescriptorTable(1, &ptMaterialTextureRange);
	D3D12_SHADER_RESOURCE_VIEW_DESC nullTextureDesc = {};
	nullTextureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	nullTextureDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	nullTextureDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	nullTextureDesc.Texture2D.MipLevels = 1;
	m_ptNullTextureSrv = app.CreateShaderResourceView(nullptr, &nullTextureDesc);

	// s0: linear clamp (sky, LUTs). s1 (S0 1b): linear WRAP for material textures, glTF's default sampler repeats uvs
	// outside 0…1 (glTF 2.0 spec, "Samplers": wrapS/wrapT default 10497 = REPEAT).
	const CD3DX12_STATIC_SAMPLER_DESC ptLinearClamp(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR,
		D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
	const CD3DX12_STATIC_SAMPLER_DESC ptSamplers[2] = { ptLinearClamp,
		CD3DX12_STATIC_SAMPLER_DESC(1, D3D12_FILTER_MIN_MAG_MIP_LINEAR,
			D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_WRAP) };
	m_ptDebugPSO = std::make_shared<ComputePSO>(app.GetShaderLibrary().LoadSource("pt_debug", L"cs_6_6"),
		ptDebugRootParameters, _countof(ptDebugRootParameters), ptSamplers, 2);
	// M3: the path tracer uses the same bindings (u0 = its accumulation instead of the debug texture).
	m_pathTracerPSO = std::make_shared<ComputePSO>(app.GetShaderLibrary().LoadSource("path_tracer", L"cs_6_6"),
		ptDebugRootParameters, _countof(ptDebugRootParameters), ptSamplers, 2);

	// M3: the path tracer's running average, Scene panel sized (the app's ResizeViewport calls Resize).
	auto accumulationDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32G32B32A32_FLOAT, width, height, 1, 1, 1, 0,
		D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	m_ptAccumulation = Application::Get().CreateTexture(accumulationDesc);
	m_ptAccumulation->SetName(L"PT Accumulation");
}

void PathTracer::Release()
{
	m_ptDebugPSO.reset();
	m_pathTracerPSO.reset();
	m_ptNullBufferSrv.reset();
	m_ptNullTextureSrv.reset();
	m_ptAccumulation.reset();
}

void PathTracer::Resize(uint32_t width, uint32_t height)
{
	if (m_ptAccumulation)
	{
		m_ptAccumulation->Resize(width, height);
		m_ptResetRequested = true; // new pixels: the old average doesn't belong to them
	}
}

// ── Passes ───────────────────────────────────────────────────────────────────────────────────────────────────────────

PathTracerFrame PathTracer::AddPasses(RenderGraph& rg, const PathTracerInputs& inputs)
{
	++m_ptFrameIndex; // new random numbers every frame (M3)

	const RGBuffer tlas = inputs.tlas;
	const RGTexture depth = inputs.frame.depth;
	const EnvironmentFrame& env = inputs.env;
	const SkyFrame& sky = inputs.sky;

	// M2 path tracer debug view: one camera ray per Scene panel pixel, traced against the TLAS with RayQuery.
	// SideEffects keeps it when the viewport doesn't show it; otherwise look at it in Render Graph, then Texture Viewer.
	RGTexture ptDebug;
	if (tlas.IsValid())
	{
		ptDebug = rg.Create("PT Debug",
			RGTextureDesc::Tex2D(DXGI_FORMAT_R16G16B16A16_FLOAT, inputs.frame.viewportW, inputs.frame.viewportH));
		// Reading the raster depth (for "Depth difference") puts the pass after "Objects" and keeps the raster passes
		// alive even when the Scene panel shows "PT Debug" instead of HDR Color.
		rg.AddPass("PT Debug")
			.Read(tlas, RGAccess::AccelerationStructureRead) // UAV barrier after "Build TLAS"
			.Read(depth, RGAccess::NonPixelShaderRead)
			.Read(env.cubemap, RGAccess::NonPixelShaderRead) // miss = sky (M3 step 1)
			.Read(env.importance, RGAccess::NonPixelShaderRead) // shared root signature has t5
			.Read(sky.transmittance, RGAccess::NonPixelShaderRead) // and t7 (SKY-4b)
			.Write(ptDebug)
			.SideEffects()
			.Execute([this, inputs, ptDebug, depth](RGPassContext& context)
			{
				CommandList& commandList = context.GetCommandList();
				m_ptDebugPSO->SetPipelineState(commandList);
				BindPathTracingResources(commandList, inputs, context.GetTexture(ptDebug), context.GetTexture(depth), 0);
				commandList.Dispatch((inputs.frame.viewportW + 7) / 8, (inputs.frame.viewportH + 7) / 8, 1); // 8×8 threads per group
			});
	}

	// M3 path tracer: one sample per pixel per frame, added to the running average in m_ptAccumulation (imported:
	// it lives across frames). Runs while "Enable Path Tracing" is on.
	RGTexture ptAccumulation;
	if (tlas.IsValid() && m_pathTracingEnabled)
	{
		if (PathTracerSceneChanged(inputs))
		{
			m_ptResetRequested = true;
		}
		if (m_ptResetRequested)
		{
			m_ptSampleCount = 0;
			m_ptResetRequested = false;
		}
		const uint32_t sampleCount = m_ptSampleCount++; // samples already in the average before this frame's

		ptAccumulation = rg.Import("PT Accumulation", m_ptAccumulation);
		rg.AddPass("Path Tracer")
			.Read(tlas, RGAccess::AccelerationStructureRead)
			.Read(depth, RGAccess::NonPixelShaderRead) // only because the shared root signature has t1
			.Read(env.cubemap, RGAccess::NonPixelShaderRead)
			.Read(env.importance, RGAccess::NonPixelShaderRead)
			.Read(sky.transmittance, RGAccess::NonPixelShaderRead) // SKY-4b: the sun through the air
			.Write(ptAccumulation) // read-modify-write: UAV
			.SideEffects()
			.Execute([this, inputs, ptAccumulation, depth, sampleCount](RGPassContext& context)
			{
				CommandList& commandList = context.GetCommandList();
				m_pathTracerPSO->SetPipelineState(commandList);
				BindPathTracingResources(commandList, inputs, context.GetTexture(ptAccumulation), context.GetTexture(depth),
					sampleCount);
				commandList.Dispatch((inputs.frame.viewportW + 7) / 8, (inputs.frame.viewportH + 7) / 8, 1);
			});
	}

	return { ptDebug, ptAccumulation };
}

bool PathTracer::PathTracerSceneChanged(const PathTracerInputs& inputs)
{
	const std::vector<RaytracingInstanceInfo>& instanceTable = inputs.scene.GetInstanceTable();

	// This frame's state, the same fields as m_ptLastSnapshot.
	PtSceneSnapshot current;
	current.view = inputs.frame.camera.GetViewMatrix();
	current.projection = inputs.frame.camera.GetProjectionMatrix();
	current.instances = inputs.scene.GetInstances(); // filled by RaytracingScene::Gather before the graph is recorded
	current.environment = inputs.environment.GetCubemapSRV().get();
	current.shaderReloadCount = Application::Get().GetShaderLibrary().GetReloadCount();
	GetPtSunConstants(inputs, current.sun);
	current.pointLights = GetPtPointLights();
	// S0 1a: the material values the path tracer reads (an instance without a material keeps the zero key).
	current.materials.resize(instanceTable.size());
	for (size_t i = 0; i < instanceTable.size(); ++i)
	{
		if (const auto& material = instanceTable[i].material)
		{
			const EV::MaterialProperties& properties = material->GetMaterialProperties();
			current.materials[i].baseColor = properties.diffuse;
			current.materials[i].emissive = properties.emissive;
			current.materials[i].emissiveStrength = properties.emissiveStrength;
			current.materials[i].doubleSided = properties.doubleSided;
			current.materials[i].hasEmissiveTexture = properties.hasEmissiveTexture;
			current.materials[i].metallic = properties.metallic;
			current.materials[i].roughness = properties.roughness;
			// M3 6c: a texture added or removed in the Material panel resets the accumulation too.
			current.materials[i].hasDiffuseTexture = properties.hasDiffuseTexture;
			current.materials[i].hasMetallicRoughnessTexture = properties.hasMetallicRoughnessTexture;
			current.materials[i].hasNormalTexture = properties.hasNormalTexture;
			current.materials[i].transmission = properties.transmission;           // M3 6d
			current.materials[i].indexOfRefraction = properties.indexOfRefraction; // M3 6d
			current.materials[i].attenuationColor = properties.attenuationColor;       // M3 6e
			current.materials[i].attenuationDistance = properties.attenuationDistance; // M3 6e
		}
	}

	// Any byte different = changed. Matrices / instance descs have no ==, so memcmp; the instance bytes only when the
	// counts match (else memcmp would read past the shorter vector). Always store the new state, also when changed.
	bool changed = false;
	changed |= memcmp(&current.view, &m_ptLastSnapshot.view, sizeof(current.view)) != 0;
	changed |= memcmp(&current.projection, &m_ptLastSnapshot.projection, sizeof(current.projection)) != 0;
	changed |= current.instances.size() != m_ptLastSnapshot.instances.size();
	changed |= (changed == false) ? memcmp(current.instances.data(), m_ptLastSnapshot.instances.data(), current.instances.size() * sizeof(current.instances[0])) != 0 : changed;
	changed |= current.environment != m_ptLastSnapshot.environment;
	changed |= current.shaderReloadCount != m_ptLastSnapshot.shaderReloadCount;
	changed |= memcmp(current.sun, m_ptLastSnapshot.sun, sizeof(current.sun)) != 0; // M3 5d: sun moved / resized
	// M3 5d-3: a point light added, removed, moved or recolored (same count first, as for the instances).
	changed |= current.pointLights.size() != m_ptLastSnapshot.pointLights.size() ||
		memcmp(current.pointLights.data(), m_ptLastSnapshot.pointLights.data(),
			current.pointLights.size() * sizeof(PtPointLight)) != 0;
	// S0 1a: a material edited in the Material panel (same count first, as above).
	changed |= current.materials.size() != m_ptLastSnapshot.materials.size() ||
		memcmp(current.materials.data(), m_ptLastSnapshot.materials.data(),
			current.materials.size() * sizeof(PtMaterialKey)) != 0;
	m_ptLastSnapshot = std::move(current);

	return changed;
}

void PathTracer::BindPathTracingResources(CommandList& commandList, const PathTracerInputs& inputs,
	const std::shared_ptr<Texture>& output, const std::shared_ptr<Texture>& depth, uint32_t sampleCount)
{
	const std::vector<D3D12_RAYTRACING_INSTANCE_DESC>& rtInstances = inputs.scene.GetInstances();
	const std::vector<RaytracingInstanceInfo>& rtInstanceTable = inputs.scene.GetInstanceTable();

	// Everything "PT Debug" and "Path Tracer" share (PtDebugRoot, pt_common.hlsli). The caller set the PSO before.
	commandList.SetUnorderedAccessView(PtDebugRoot::OutputUAV, 0, output, 0);
	commandList.SetAccelerationStructure(PtDebugRoot::Tlas, inputs.scene.GetTlas().result);
	// The depth buffer is R32_TYPELESS (Texture makes depth buffers readable), its SRV reads R32_FLOAT.
	commandList.SetShaderResourceView(PtDebugRoot::RasterDepth, 0, depth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	// The skybox's own cube view (TextureCube, all mips), the same one the raster Skybox pass samples.
	commandList.SetShaderResourceView(PtDebugRoot::Environment, 0, inputs.environment.GetCubemapSRV(),
		D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	// The importance map, all mips.
	commandList.SetShaderResourceView(PtDebugRoot::EnvImportance, 0, inputs.environment.GetImportance(),
		D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	// SKY-4b: T from the camera's height towards the sun (used only while "Physical sky" is on, see CameraAltitude).
	commandList.SetShaderResourceView(PtDebugRoot::TransmittanceLut, 0, inputs.physicalSky.GetTransmittanceLut(),
		D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

	// Slot i of both tables = the vertex / index buffer of InstanceID i (instance table order). The table is copied
	// whole, so every unused slot gets the null view. Views are made per frame: cheap for a handful of instances, and
	// they never outlive a deleted mesh.
	std::vector<PtInstanceData> instanceData;
	std::vector<PtEmissiveLight> emissiveLights; // M3 4a
	uint32_t emissiveTriangles = 0;
	for (uint32_t i = 0; i < g_maxRtInstances; ++i)
	{
		// S0 1b: every texture slot starts as the null view (the table is copied whole); the material code below
		// replaces the slots that have a texture.
		for (uint32_t slot = 0; slot < g_ptTextureSlots; ++slot)
		{
			commandList.SetShaderResourceView(PtDebugRoot::MaterialTextures, i * g_ptTextureSlots + slot, m_ptNullTextureSrv);
		}
		const Mesh* mesh = i < rtInstanceTable.size() ? rtInstanceTable[i].mesh : nullptr;
		if (!mesh)
		{
			commandList.SetShaderResourceView(PtDebugRoot::InstanceVertices, i, m_ptNullBufferSrv);
			commandList.SetShaderResourceView(PtDebugRoot::InstanceIndices, i, m_ptNullBufferSrv);
			continue;
		}
		const auto vertexBuffer = mesh->GetVertexBuffer(0);
		const auto indexBuffer = mesh->GetIndexBuffer();
		const auto vertexDesc = RawBufferSrvDesc(vertexBuffer->GetD3D12ResourceDesc().Width);
		const auto indexDesc = RawBufferSrvDesc(indexBuffer->GetD3D12ResourceDesc().Width);
		commandList.SetShaderResourceView(PtDebugRoot::InstanceVertices, i,
			Application::Get().CreateShaderResourceView(vertexBuffer, &vertexDesc),
			D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		commandList.SetShaderResourceView(PtDebugRoot::InstanceIndices, i,
			Application::Get().CreateShaderResourceView(indexBuffer, &indexDesc),
			D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		PtInstanceData data = {};
		data.indexSize = indexBuffer->GetIndexFormat() == DXGI_FORMAT_R16_UINT ? 2u : 4u;
		data.vertexStride = static_cast<uint32_t>(vertexBuffer->GetVertexStride());

		// The instance's material (no material means mid grey). S0 1b: its emissive texture goes into its slot of
		// MaterialTextures (else the null view stays); the shader multiplies it in (glTF: factor × texture × strength).
		const auto& material = rtInstanceTable[i].material;
		if (material && material->GetTexture(Material::TextureType::Emissive))
		{
			commandList.SetShaderResourceView(PtDebugRoot::MaterialTextures, i * g_ptTextureSlots + g_ptTextureSlotEmissive, material->GetTexture(Material::TextureType::Emissive), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			data.hasEmissiveTexture = 1u;
		}
		// M3 6c: the same for base color, metal-rough and normal map (each slot keeps the null view without one).
		const auto bindMaterialTexture = [&](Material::TextureType type, uint32_t slot) -> uint32_t
		{
			const auto texture = material ? material->GetTexture(type) : nullptr;
			if (!texture)
			{
				return 0u;
			}
			commandList.SetShaderResourceView(PtDebugRoot::MaterialTextures, i * g_ptTextureSlots + slot, texture,
				D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			return 1u;
		};
		data.hasBaseColorTexture = bindMaterialTexture(Material::TextureType::Diffuse, g_ptTextureSlotBaseColor);
		data.hasMetallicRoughnessTexture = bindMaterialTexture(Material::TextureType::MetallicRoughness,
			g_ptTextureSlotMetallicRoughness);
		data.hasNormalTexture = bindMaterialTexture(Material::TextureType::Normal, g_ptTextureSlotNormal);
		data.baseColor = material ? material->GetDiffuseColor() : XMFLOAT4(0.7f, 0.7f, 0.7f, 1.0f);
		XMFLOAT4 emission = material ? material->GetEmissiveColor() : XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
		const float emissionStrength = (material ? material->GetEmissiveStrength() : 1.0f);
		data.emission =  XMFLOAT4(emission.x * emissionStrength, emission.y * emissionStrength,emission.z * emissionStrength, 1.0f);
		data.doubleSided = (material ? (material->IsDoubleSided() ? 1u : 0u) : 0u);
		// M3 6a: the GGX factors (6c: the shader multiplies the metal-rough texture in). No material = rough dielectric.
		data.metallic = material ? material->GetMetallic() : 0.0f;
		data.roughness = material ? material->GetRoughness() : 1.0f;
		// M3 6d: glass. glTF's IOR default is 1.5 (KHR_materials_ior); 0 = not set (OBJ, no extension, or a .evscene
		// saved before the loader fix), and anything outside 1 … 3 is treated the same way.
		data.transmission = material ? material->GetTransmission() : 0.0f;
		const float ior = material ? material->GetIndexOfRefraction() : 0.0f;
		data.ior = (ior >= 1.0f && ior <= 3.0f) ? ior : 1.5f;
		// M3 6e: the tint inside the glass (0 = no absorption, also without a material).
		data.attenuationColor = material ? material->GetAttenuationColor() : XMFLOAT3(1.0f, 1.0f, 1.0f);
		data.attenuationDistance = material ? material->GetAttenuationDistance() : 0.0f;
		// S0 1a: glTF's emitted radiance = emissive color × strength (× the texture in the shader, S0 1b);
		// doubleSided = the emitter shines from both sides.
		// NEE samples points on lights without a ray hit, so the shader needs the transform itself (a hit gets it from
		// RayQuery). rtInstances[i] is the same instance as rtInstanceTable[i] (RaytracingSceneVisitor).
		if (i < rtInstances.size())
		{
			std::memcpy(data.objectToWorld, rtInstances[i].Transform, sizeof(data.objectToWorld));
		}

		// Any channel above 0 makes the instance a light: NEE (step 4) picks from this list.
		if (data.emission.x > 0.0f || data.emission.y > 0.0f || data.emission.z > 0.0f)
		{
			PtEmissiveLight light = {};
			light.instanceID = i;
			light.triangleCount = mesh->GetIndexCount() / 3;
			emissiveLights.push_back(light);
			emissiveTriangles += light.triangleCount;
			data.emissiveTriangleCount = light.triangleCount;
		}
		instanceData.push_back(data);
	}
	if (instanceData.empty())
	{
		instanceData.push_back({}); // a root SRV must point at something
	}
	commandList.SetComputeDynamicStructuredBuffer(PtDebugRoot::InstanceData, instanceData);

	// The real count goes to the shader + panel BEFORE the placeholder entry is added.
	m_ptEmissiveLightCount = static_cast<uint32_t>(emissiveLights.size());
	m_ptEmissiveTriangleCount = emissiveTriangles;
	if (emissiveLights.empty())
	{
		emissiveLights.push_back({}); // a root SRV must point at something; EmissiveLightCount = 0 keeps NEE off
	}
	commandList.SetComputeDynamicStructuredBuffer(PtDebugRoot::EmissiveLights, emissiveLights);

	// M3 5d-3: the enabled point lights; the count goes to the shader before the placeholder is added (as above).
	std::vector<PtPointLight> pointLights = GetPtPointLights();
	const uint32_t pointLightCount = static_cast<uint32_t>(pointLights.size());
	if (pointLights.empty())
	{
		pointLights.push_back({}); // a root SRV must point at something; PointLightCount = 0 skips the loop
	}
	commandList.SetComputeDynamicStructuredBuffer(PtDebugRoot::PointLights, pointLights);

	// The same camera as the raster passes this frame, so traced and raster images line up.
	PtDebugConstants constants = {};
	constants.inverseView = inputs.frame.camera.GetInverseViewMatrix();
	constants.inverseProjection = inputs.frame.camera.GetInverseProjectionMatrix();
	constants.outputSize[0] = inputs.frame.viewportW;
	constants.outputSize[1] = inputs.frame.viewportH;
	constants.viewMode = static_cast<uint32_t>(m_ptDebugView);
	constants.frameIndex = m_ptFrameIndex;
	constants.sampleCount = sampleCount;
	constants.emissiveLightCount = m_ptEmissiveLightCount;
	constants.pointLightCount = pointLightCount;
	GetPtSunConstants(inputs, constants.sun);
	commandList.SetCompute32BitConstants(PtDebugRoot::Constants, constants);
}

std::vector<PathTracer::PtPointLight> PathTracer::GetPtPointLights() const
{
	// Color × intensity = I per channel; disabled lights are left out (the shader only loops over what it gets).
	std::vector<PtPointLight> lights;
	for (const PtPointLightSettings& settings : m_ptPointLights)
	{
		if (!settings.enabled)
		{
			continue;
		}
		PtPointLight light = {};
		light.position = settings.position;
		light.intensity = XMFLOAT3(settings.color.x * settings.intensity, settings.color.y * settings.intensity,
			settings.color.z * settings.intensity);
		lights.push_back(light);
	}
	return lights;
}

void PathTracer::GetPtSunConstants(const PathTracerInputs& inputs, float sun[8]) const
{
	// Direction, cos θ_max and the disk's radiance: Sun::GetState (systems/sun.cpp), taken by the app this frame.
	const SunState& state = inputs.frame.sunState;
	// SKY-4b: [7] = the camera's height in km while "Physical sky" is on (the path tracer then dims the sun by the
	// air's T from there, like the raster sun disk), −1 with the HDR sky (no atmosphere: T = 1). In the snapshot too,
	// so ticking "Physical sky" or changing height restarts the average.
	XMFLOAT3 cameraPosition;
	XMStoreFloat3(&cameraPosition, inputs.frame.camera.GetTranslation());
	const float cameraAltitude = inputs.physicalSky.IsEnabled() ? std::max(cameraPosition.y, 0.0f) * 0.001f : -1.0f; // metres to km
	const float values[8] = { state.direction.x, state.direction.y, state.direction.z, state.cosThetaMax,
		state.diskRadiance.x, state.diskRadiance.y, state.diskRadiance.z, cameraAltitude };
	std::copy(values, values + 8, sun);
}

// ── Panel ────────────────────────────────────────────────────────────────────────────────────────────────────────────

bool PathTracer::DrawEnablePanel()
{
	const RenderCaps& caps = Application::Get().GetRenderCaps();
	bool pathTracingSupported = caps.SupportsPathTracing();
	ImGui::BeginDisabled(!pathTracingSupported);
	const bool toggled = ImGui::Checkbox("Enable Path Tracing", &m_pathTracingEnabled);
	ImGui::EndDisabled();
	if (!pathTracingSupported)
	{
		ImGui::TextWrapped("Path tracing is not supported on this device. Reason: %s", caps.GetPathTracingUnsupportedReason());
	}
	ImGui::Text("Adapter: %ls", caps.adapterName.c_str());
	ImGui::Text("Raytracing Tier: %d.%d", caps.raytracingTier / 10, caps.raytracingTier % 10);
	ImGui::Text("Shader Model: %d.%d", caps.highestShaderModel >> 4, caps.highestShaderModel & 0xF);
	return toggled;
}

void PathTracer::DrawPanel(const RaytracingScene& scene)
{
	// M2: what pt_debug.hlsl writes.
	ImGui::SeparatorText("PT Debug");
	ImGui::Combo("View", &m_ptDebugView, g_ptDebugViews, IM_ARRAYSIZE(g_ptDebugViews));

	// M3: samples in the running average, and starting it over by hand.
	ImGui::SeparatorText("Path tracer");
	if (!m_pathTracingEnabled)
	{
		ImGui::TextDisabled("Off: tick \"Enable Path Tracing\" above");
	}
	ImGui::Text("Samples per pixel: %u", m_ptSampleCount);
	const uint32_t instancesFound = scene.GetInstancesFound();
	if (instancesFound > g_maxRtInstances)
	{
		ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "Instances: %u / %u (%u left out of the TLAS)",
			instancesFound, g_maxRtInstances, instancesFound - g_maxRtInstances);
	}
	else
	{
		ImGui::Text("Instances: %u / %u", instancesFound, g_maxRtInstances);
	}
	ImGui::Text("Emissive lights: %u (%u triangles)", m_ptEmissiveLightCount, m_ptEmissiveTriangleCount);
}

void PathTracer::DrawResetButton()
{
	if (ImGui::Button("Reset accumulation"))
	{
		m_ptResetRequested = true;
	}
}

void PathTracer::DrawPointLightsPanel()
{
	// M3 5d-3: the path tracer's point lights (the raster doesn't use these). Any change restarts the accumulation
	// (PathTracerSceneChanged).
	if (ImGui::CollapsingHeader("  Point Lights (path tracer only)", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::Indent();
		if (ImGui::Button("Add point light"))
		{
			m_ptPointLights.push_back({});
		}
		for (size_t i = 0; i < m_ptPointLights.size(); ++i)
		{
			PtPointLightSettings& light = m_ptPointLights[i];
			ImGui::PushID(static_cast<int>(i));
			ImGui::Checkbox("##on", &light.enabled);
			ImGui::SameLine();
			ImGui::Text("Point light %zu", i);
			ImGui::SameLine();
			const bool remove = ImGui::SmallButton("Remove");
			ImGui::DragFloat3("Position", &light.position.x, 0.01f);
			ImGui::ColorEdit3("Colour", &light.color.x);
			ImGui::DragFloat("Intensity", &light.intensity, 0.01f, 0.0f, 1000.0f);
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("I in W/sr per unit of colour: a surface at distance d facing the light gets E = I / d^2.");
			ImGui::PopID();
			if (remove)
			{
				m_ptPointLights.erase(m_ptPointLights.begin() + static_cast<std::ptrdiff_t>(i));
				break; // the list changed under the loop; the rest is drawn next frame
			}
		}
		ImGui::Unindent();
	}
}

}
