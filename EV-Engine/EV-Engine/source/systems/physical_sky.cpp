/**
 *  @file physical_sky.cpp
 *
 *  @brief The physical sky (see physical_sky.h). Moved from ocean_scene.cpp in refactor step 6: the sky constants +
 *  Root enums, the SKY part of LoadContent (pipelines, root signatures, textures), UpdatePhysicalSkyEnvironment,
 *  CreateSkyRasterPipelineState, CreateSkyAerialApplyPipelineState, the sky passes of RecordRenderGraph (LUTs, panorama,
 *  aerial volume, "Physical Sky", "Aerial Perspective") and the sky lines of the Path Tracing panel. Bodies as they were.
 */

#include "DX12/dx12_includes.h"

#include "systems/physical_sky.h"

#include <d3dx12.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/application.h"
#include "core/camera.h"
#include "DX12/command_list.h"
#include "DX12/compute_pso.h"
#include "DX12/pipeline_state_object.h"
#include "DX12/root_signature.h"
#include "DX12/shader.h"
#include "DX12/shader_library.h"
#include "resources/texture.h"
#include "systems/sun.h"
#include "systems/frame_context.h"
#include "imgui.h"

using namespace DirectX;

namespace
{
	// SKY milestone: the sky LUT passes (u0 = the LUT being written). Sizes must match sky_common.hlsli.
	namespace SkyLutRoot
	{
		enum { Output, Count };
	}
	constexpr uint32_t g_skyTransmittanceLutWidth = 256; // view zenith cos
	constexpr uint32_t g_skyTransmittanceLutHeight = 64; // height above the ground
	// SKY-2: the multiple scattering LUT reads the transmittance LUT (t0 + linear clamp s0) and writes u0.
	namespace SkyMultiScatRoot
	{
		enum { Output, TransmittanceLut, Count };
	}
	constexpr uint32_t g_skyMultiScatLutSize = 32; // x = cos sun zenith, y = height ([H] §5.5: 32 × 32)
	constexpr uint32_t g_skyMultiScatDirections = 64; // threads per texel = sphere directions; numthreads(1, 1, 64)
	// SKY-3: the sky view LUT reads both LUTs (t0, t1 + linear clamp s0) and writes u0, every frame (camera + sun).
	namespace SkyViewRoot
	{
		enum { Output, TransmittanceLut, MultiScatLut, Constants, Count };
	}
	constexpr uint32_t g_skyViewLutWidth = 192;  // x = view azimuth measured from the sun's ([H] §5.3: 192 × 108)
	constexpr uint32_t g_skyViewLutHeight = 108; // y = view zenith angle, the horizon in the middle
	// b0 of sky_view.hlsl: must match its SkyViewConstants (8 floats = 8 root constants).
	struct SkyViewConstants
	{
		float cameraAltitude;    // km above the ground (EV's world is metres with y up; the ocean sits at y = 0)
		float sunDirection[3];   // unit vector TOWARDS the sun, world space
		float sunIlluminance[3]; // the sun's irradiance facing it, per color (Light Parameters color × PT "irradiance")
		float padding;
	};
	// SKY-3c: the raster sky (a full-screen triangle) reads the sky view LUT (t0) + transmittance (t1) in its pixel
	// shader; b0 goes to the vertex shader, b1 to the pixel shader.
	namespace SkyRasterRoot
	{
		enum { VsConstants, PsConstants, SkyViewLut, TransmittanceLut, Count };
	}
	// b0 of sky_raster_vs.hlsl (16 root constants).
	struct SkyRasterVsConstants
	{
		XMMATRIX inverseViewProjection; // inverse(view without translation × projection): screen to world directions
	};
	// b1 of sky_raster.hlsl: must match its SkyRasterConstants (8 root constants).
	struct SkyRasterConstants
	{
		float cameraAltitude;     // km above the ground
		float sunDirection[3];    // unit vector TOWARDS the sun, world space
		float sunCosRadius;       // cos of the disk's angular radius (SunState::cosThetaMax)
		float sunDiskRadiance[3]; // E / Ω per color above the atmosphere, 0 when "Sun disk" is off (SunState::diskRadiance)
	};
	// SKY-4: the physical sky baked into an equirectangular panorama (sky_panorama.hlsl), which then goes through
	// BuildEnvironment like an HDR file: skybox cube, image based lighting, the path tracer's importance map.
	// u0 = the panorama, t0 = the sky view LUT, b0 = SkyPanoramaConstants, s0 = linear clamp.
	namespace SkyPanoramaRoot
	{
		enum { Output, SkyViewLut, Constants, Count };
	}
	constexpr uint32_t g_skyPanoramaWidth = 2048; // 2:1 like an HDR panorama; 0.18° per row, finer than the cube's 1024
	constexpr uint32_t g_skyPanoramaHeight = 1024;
	constexpr uint32_t g_skyPanoramaStableFrames = 8; // bake only once the sun / height stopped changing (no stutter while dragging)
	// b0 of sky_panorama.hlsl: must match its SkyPanoramaConstants (4 root constants).
	struct SkyPanoramaConstants
	{
		float cameraAltitude;  // km above the ground
		float sunDirection[3]; // unit vector TOWARDS the sun, world space
	};
	// SKY-5: the aerial perspective volume (sky_aerial_perspective.hlsl), every frame while "Physical sky" is on.
	// u0 = the volume, t0 = transmittance, t1 = multiple scattering, b0 = constants, s0 = linear clamp (as SkyViewRoot).
	namespace SkyAerialPerspectiveRoot
	{
		enum { Output, TransmittanceLut, MultiScatLut, Constants, Count };
	}
	constexpr uint32_t g_skyAerialPerspectiveSize = 32; // x, y = screen froxels, z = distance slices; = sky_common.hlsli
	// b0 of sky_aerial_perspective.hlsl: must match its AerialPerspectiveConstants (24 root constants).
	struct SkyAerialPerspectiveConstants
	{
		XMMATRIX inverseViewProjection; // inverse(view without translation × projection): NDC to world directions
		float cameraAltitude;           // km above the ground, × the distance scale
		float sunDirection[3];          // unit vector TOWARDS the sun, world space
		float sunIlluminance[3];        // as SkyViewConstants
		float padding;
	};
	// SKY-5: the volume put on top of the raster image (sky_raster_vs.hlsl + sky_aerial_apply.hlsl, a full-screen
	// triangle blended into "HDR Color"). b0 (vertex) = SkyRasterVsConstants, b1 (pixel) = SkyAerialApplyConstants,
	// t0 = the volume, t1 = the depth buffer, s0 = linear clamp.
	namespace SkyAerialApplyRoot
	{
		enum { VsConstants, PsConstants, AerialPerspective, SceneDepth, Count };
	}
	// b1 of sky_aerial_apply.hlsl: must match its AerialApplyConstants (20 root constants).
	struct SkyAerialApplyConstants
	{
		XMMATRIX inverseProjection; // clip to view space
		float viewportSize[2];      // pixels
		float distanceScale;        // Path Tracing panel "Distance scale"
		float padding;
	};
}

namespace EV
{

// ── Initialize ───────────────────────────────────────────────────────────────────────────────────────────────────────

void PhysicalSky::Initialize()
{
	auto& app = Application::Get();

	// s0 of every sky pass: linear clamp (the LUTs are filtered), the same one the path tracer and the environment use.
	const CD3DX12_STATIC_SAMPLER_DESC ptLinearClamp(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR,
		D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP);

	// SKY-1: the transmittance LUT. Only u0: the atmosphere's values are constants in sky_common.hlsli for now.
	CD3DX12_DESCRIPTOR_RANGE1 skyLutOutputRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0); // u0
	CD3DX12_ROOT_PARAMETER1 skyLutRootParameters[SkyLutRoot::Count];
	skyLutRootParameters[SkyLutRoot::Output].InitAsDescriptorTable(1, &skyLutOutputRange);
	m_skyTransmittanceShader = app.GetShaderLibrary().LoadSource("sky_transmittance", L"cs_6_6");
	m_skyTransmittancePSO = std::make_shared<ComputePSO>(m_skyTransmittanceShader, skyLutRootParameters,
		_countof(skyLutRootParameters));
	// SKY-2: u0 = the multiple scattering LUT, t0 = the transmittance LUT, s0 = linear clamp (the LUT is filtered).
	CD3DX12_DESCRIPTOR_RANGE1 skyMultiScatTransmittanceRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0); // t0
	CD3DX12_ROOT_PARAMETER1 skyMultiScatRootParameters[SkyMultiScatRoot::Count];
	skyMultiScatRootParameters[SkyMultiScatRoot::Output].InitAsDescriptorTable(1, &skyLutOutputRange);
	skyMultiScatRootParameters[SkyMultiScatRoot::TransmittanceLut].InitAsDescriptorTable(1, &skyMultiScatTransmittanceRange);
	m_skyMultiScatShader = app.GetShaderLibrary().LoadSource("sky_multiscattering", L"cs_6_6");
	m_skyMultiScatPSO = std::make_shared<ComputePSO>(m_skyMultiScatShader, skyMultiScatRootParameters,
		_countof(skyMultiScatRootParameters), &ptLinearClamp, 1);
	// SKY-3: u0 = the sky view LUT, t0 = transmittance, t1 = multiple scattering, b0 = SkyViewConstants, s0 = linear clamp.
	CD3DX12_DESCRIPTOR_RANGE1 skyViewMultiScatRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1); // t1
	CD3DX12_ROOT_PARAMETER1 skyViewRootParameters[SkyViewRoot::Count];
	skyViewRootParameters[SkyViewRoot::Output].InitAsDescriptorTable(1, &skyLutOutputRange);
	skyViewRootParameters[SkyViewRoot::TransmittanceLut].InitAsDescriptorTable(1, &skyMultiScatTransmittanceRange);
	skyViewRootParameters[SkyViewRoot::MultiScatLut].InitAsDescriptorTable(1, &skyViewMultiScatRange);
	skyViewRootParameters[SkyViewRoot::Constants].InitAsConstants(sizeof(SkyViewConstants) / sizeof(uint32_t), 0);
	m_skyViewShader = app.GetShaderLibrary().LoadSource("sky_view", L"cs_6_6");
	m_skyViewPSO = std::make_shared<ComputePSO>(m_skyViewShader, skyViewRootParameters,
		_countof(skyViewRootParameters), &ptLinearClamp, 1);
	// SKY-4: u0 = the panorama, t0 = the sky view LUT, b0 = SkyPanoramaConstants, s0 = linear clamp.
	CD3DX12_ROOT_PARAMETER1 skyPanoramaRootParameters[SkyPanoramaRoot::Count];
	skyPanoramaRootParameters[SkyPanoramaRoot::Output].InitAsDescriptorTable(1, &skyLutOutputRange);
	skyPanoramaRootParameters[SkyPanoramaRoot::SkyViewLut].InitAsDescriptorTable(1, &skyMultiScatTransmittanceRange); // t0
	skyPanoramaRootParameters[SkyPanoramaRoot::Constants].InitAsConstants(sizeof(SkyPanoramaConstants) / sizeof(uint32_t), 0);
	m_skyPanoramaShader = app.GetShaderLibrary().LoadSource("sky_panorama", L"cs_6_6");
	m_skyPanoramaPSO = std::make_shared<ComputePSO>(m_skyPanoramaShader, skyPanoramaRootParameters,
		_countof(skyPanoramaRootParameters), &ptLinearClamp, 1);
	// SKY-3c: the raster sky. b0 (vertex) = SkyRasterVsConstants, b1 (pixel) = SkyRasterConstants, t0 = the sky view
	// LUT, t1 = transmittance, s0 = linear clamp. Both shaders are source-only (hot reload, like the LUT passes).
	m_skyRasterVS = app.GetShaderLibrary().LoadSource("sky_raster_vs", L"vs_6_6");
	m_skyRasterPS = app.GetShaderLibrary().LoadSource("sky_raster", L"ps_6_6");
	m_skyRasterShaders = std::make_shared<PipelineShaders>(
		std::initializer_list<std::shared_ptr<Shader>>{ m_skyRasterVS, m_skyRasterPS });
	CD3DX12_DESCRIPTOR_RANGE1 skyRasterViewRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0);          // t0
	CD3DX12_DESCRIPTOR_RANGE1 skyRasterTransmittanceRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1); // t1
	CD3DX12_ROOT_PARAMETER1 skyRasterRootParameters[SkyRasterRoot::Count];
	skyRasterRootParameters[SkyRasterRoot::VsConstants].InitAsConstants(sizeof(SkyRasterVsConstants) / sizeof(uint32_t),
		0, 0, D3D12_SHADER_VISIBILITY_VERTEX);
	skyRasterRootParameters[SkyRasterRoot::PsConstants].InitAsConstants(sizeof(SkyRasterConstants) / sizeof(uint32_t),
		1, 0, D3D12_SHADER_VISIBILITY_PIXEL);
	skyRasterRootParameters[SkyRasterRoot::SkyViewLut].InitAsDescriptorTable(1, &skyRasterViewRange,
		D3D12_SHADER_VISIBILITY_PIXEL);
	skyRasterRootParameters[SkyRasterRoot::TransmittanceLut].InitAsDescriptorTable(1, &skyRasterTransmittanceRange,
		D3D12_SHADER_VISIBILITY_PIXEL);
	CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC skyRasterRootSignatureDesc;
	skyRasterRootSignatureDesc.Init_1_1(SkyRasterRoot::Count, skyRasterRootParameters, 1, &ptLinearClamp,
		D3D12_ROOT_SIGNATURE_FLAG_NONE); // no input layout: the vertex shader makes its corners from SV_VertexID
	m_skyRasterRootSignature = app.CreateRootSignature(skyRasterRootSignatureDesc.Desc_1_1);
	CreateSkyRasterPipelineState();
	// SKY-5: the aerial perspective volume, bound like the sky view LUT (u0, t0, t1, b0, s0) with bigger constants.
	CD3DX12_ROOT_PARAMETER1 skyAerialRootParameters[SkyAerialPerspectiveRoot::Count];
	skyAerialRootParameters[SkyAerialPerspectiveRoot::Output].InitAsDescriptorTable(1, &skyLutOutputRange);
	skyAerialRootParameters[SkyAerialPerspectiveRoot::TransmittanceLut].InitAsDescriptorTable(1, &skyMultiScatTransmittanceRange);
	skyAerialRootParameters[SkyAerialPerspectiveRoot::MultiScatLut].InitAsDescriptorTable(1, &skyViewMultiScatRange);
	skyAerialRootParameters[SkyAerialPerspectiveRoot::Constants].InitAsConstants(
		sizeof(SkyAerialPerspectiveConstants) / sizeof(uint32_t), 0);
	m_skyAerialPerspectiveShader = app.GetShaderLibrary().LoadSource("sky_aerial_perspective", L"cs_6_6");
	m_skyAerialPerspectivePSO = std::make_shared<ComputePSO>(m_skyAerialPerspectiveShader, skyAerialRootParameters,
		_countof(skyAerialRootParameters), &ptLinearClamp, 1);
	// SKY-5: applying it. The vertex shader is the raster sky's full-screen triangle (same b0).
	m_skyAerialApplyPS = app.GetShaderLibrary().LoadSource("sky_aerial_apply", L"ps_6_6");
	m_skyAerialApplyShaders = std::make_shared<PipelineShaders>(
		std::initializer_list<std::shared_ptr<Shader>>{ m_skyRasterVS, m_skyAerialApplyPS });
	CD3DX12_DESCRIPTOR_RANGE1 skyAerialVolumeRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0); // t0
	CD3DX12_DESCRIPTOR_RANGE1 skyAerialDepthRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1);  // t1
	CD3DX12_ROOT_PARAMETER1 skyAerialApplyRootParameters[SkyAerialApplyRoot::Count];
	skyAerialApplyRootParameters[SkyAerialApplyRoot::VsConstants].InitAsConstants(
		sizeof(SkyRasterVsConstants) / sizeof(uint32_t), 0, 0, D3D12_SHADER_VISIBILITY_VERTEX);
	skyAerialApplyRootParameters[SkyAerialApplyRoot::PsConstants].InitAsConstants(
		sizeof(SkyAerialApplyConstants) / sizeof(uint32_t), 1, 0, D3D12_SHADER_VISIBILITY_PIXEL);
	skyAerialApplyRootParameters[SkyAerialApplyRoot::AerialPerspective].InitAsDescriptorTable(1, &skyAerialVolumeRange,
		D3D12_SHADER_VISIBILITY_PIXEL);
	skyAerialApplyRootParameters[SkyAerialApplyRoot::SceneDepth].InitAsDescriptorTable(1, &skyAerialDepthRange,
		D3D12_SHADER_VISIBILITY_PIXEL);
	CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC skyAerialApplyRootSignatureDesc;
	skyAerialApplyRootSignatureDesc.Init_1_1(SkyAerialApplyRoot::Count, skyAerialApplyRootParameters, 1, &ptLinearClamp,
		D3D12_ROOT_SIGNATURE_FLAG_NONE);
	m_skyAerialApplyRootSignature = app.CreateRootSignature(skyAerialApplyRootSignatureDesc.Desc_1_1);
	CreateSkyAerialApplyPipelineState();

	// SKY-1: 32-bit floats like Hillaire's high-quality setting (transmittance along the horizon gets very small).
	auto skyTransmittanceDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32G32B32A32_FLOAT, g_skyTransmittanceLutWidth,
		g_skyTransmittanceLutHeight, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	m_skyTransmittanceLut = Application::Get().CreateTexture(skyTransmittanceDesc);
	m_skyTransmittanceLut->SetName(L"Sky Transmittance LUT");
	auto skyMultiScatDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32G32B32A32_FLOAT, g_skyMultiScatLutSize,
		g_skyMultiScatLutSize, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	m_skyMultiScatLut = Application::Get().CreateTexture(skyMultiScatDesc);
	m_skyMultiScatLut->SetName(L"Sky Multiple Scattering LUT");
	auto skyViewDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32G32B32A32_FLOAT, g_skyViewLutWidth,
		g_skyViewLutHeight, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	m_skyViewLut = Application::Get().CreateTexture(skyViewDesc);
	m_skyViewLut->SetName(L"Sky View LUT");
	// SKY-4: fp16 like the HDR files' cube (sky radiance stays far below fp16's 65504); mip levels 0 = the full chain,
	// which PanoToCubemap reads (GenerateMips fills it in the environment build).
	auto skyPanoramaDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R16G16B16A16_FLOAT, g_skyPanoramaWidth,
		g_skyPanoramaHeight, 1, 0, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	m_skyPanorama = Application::Get().CreateTexture(skyPanoramaDesc);
	m_skyPanorama->SetName(L"Physical Sky Panorama");
	// SKY-5: fp16 is enough (haze radiance like the sky's; a = 0 … 1). 32 × 32 × 32 × 8 bytes = 256 KB.
	auto skyAerialDesc = CD3DX12_RESOURCE_DESC::Tex3D(DXGI_FORMAT_R16G16B16A16_FLOAT, g_skyAerialPerspectiveSize,
		g_skyAerialPerspectiveSize, g_skyAerialPerspectiveSize, 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	m_skyAerialPerspective = Application::Get().CreateTexture(skyAerialDesc);
	m_skyAerialPerspective->SetName(L"Sky Aerial Perspective");
}

void PhysicalSky::Release()
{
	m_physicalSkyMaps[0] = {};
	m_physicalSkyMaps[1] = {};
}

// SKY-3c: the raster sky's pipeline state, from the current bytecode (again after a hot reload of either shader).
// Draws into "HDR Color" behind everything: depth test LESS_EQUAL against the cleared 1.0, no depth writes.
void PhysicalSky::CreateSkyRasterPipelineState()
{
	struct SkyRasterPipelineStateStream
	{
		CD3DX12_PIPELINE_STATE_STREAM_ROOT_SIGNATURE        rootSignature;
		CD3DX12_PIPELINE_STATE_STREAM_PRIMITIVE_TOPOLOGY    primitiveTopologyType;
		CD3DX12_PIPELINE_STATE_STREAM_VS                    vs;
		CD3DX12_PIPELINE_STATE_STREAM_PS                    ps;
		CD3DX12_PIPELINE_STATE_STREAM_RASTERIZER            rasterizer;
		CD3DX12_PIPELINE_STATE_STREAM_RENDER_TARGET_FORMATS rtvFormats;
		CD3DX12_PIPELINE_STATE_STREAM_DEPTH_STENCIL_FORMAT  dsvFormat;
		CD3DX12_PIPELINE_STATE_STREAM_DEPTH_STENCIL         depthStencil;
	} stream;

	CD3DX12_RASTERIZER_DESC rasterizer(D3D12_DEFAULT);
	rasterizer.CullMode = D3D12_CULL_MODE_NONE; // one triangle: no need to care which way it winds
	D3D12_RT_FORMAT_ARRAY rtvFormats = {};
	rtvFormats.NumRenderTargets = 1;
	rtvFormats.RTFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT; // "HDR Color"
	CD3DX12_DEPTH_STENCIL_DESC depthStencil(D3D12_DEFAULT);
	depthStencil.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
	depthStencil.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL; // depth 1 passes against the cleared 1

	stream.rootSignature = m_skyRasterRootSignature->GetRootSignature().Get();
	stream.primitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	stream.vs = m_skyRasterVS->GetBytecode();
	stream.ps = m_skyRasterPS->GetBytecode();
	stream.rasterizer = rasterizer;
	stream.rtvFormats = rtvFormats;
	stream.dsvFormat = DXGI_FORMAT_D32_FLOAT; // "Depth Render Target"
	stream.depthStencil = depthStencil;
	m_skyRasterPSO = Application::Get().CreatePipelineStateObject(stream);
}

// SKY-5: the aerial perspective apply pass's pipeline state (again after a hot reload). No depth buffer bound (the
// pixel shader reads it as a texture instead); blended into "HDR Color": color = src + dst × (1 − src.a), so a pixel
// that returns (haze, 1 − T) leaves surface × T + haze. The target's alpha stays as it was.
void PhysicalSky::CreateSkyAerialApplyPipelineState()
{
	struct SkyAerialApplyPipelineStateStream
	{
		CD3DX12_PIPELINE_STATE_STREAM_ROOT_SIGNATURE        rootSignature;
		CD3DX12_PIPELINE_STATE_STREAM_PRIMITIVE_TOPOLOGY    primitiveTopologyType;
		CD3DX12_PIPELINE_STATE_STREAM_VS                    vs;
		CD3DX12_PIPELINE_STATE_STREAM_PS                    ps;
		CD3DX12_PIPELINE_STATE_STREAM_RASTERIZER            rasterizer;
		CD3DX12_PIPELINE_STATE_STREAM_BLEND_DESC            blend;
		CD3DX12_PIPELINE_STATE_STREAM_RENDER_TARGET_FORMATS rtvFormats;
		CD3DX12_PIPELINE_STATE_STREAM_DEPTH_STENCIL         depthStencil;
	} stream;

	CD3DX12_RASTERIZER_DESC rasterizer(D3D12_DEFAULT);
	rasterizer.CullMode = D3D12_CULL_MODE_NONE;
	CD3DX12_BLEND_DESC blend(D3D12_DEFAULT);
	D3D12_RENDER_TARGET_BLEND_DESC& target = blend.RenderTarget[0];
	target.BlendEnable = TRUE;
	target.SrcBlend = D3D12_BLEND_ONE;            // + the haze
	target.DestBlend = D3D12_BLEND_INV_SRC_ALPHA; // the surface × (1 − a) = × T
	target.BlendOp = D3D12_BLEND_OP_ADD;
	target.SrcBlendAlpha = D3D12_BLEND_ZERO;      // alpha: keep the target's
	target.DestBlendAlpha = D3D12_BLEND_ONE;
	target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
	D3D12_RT_FORMAT_ARRAY rtvFormats = {};
	rtvFormats.NumRenderTargets = 1;
	rtvFormats.RTFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT; // "HDR Color"
	CD3DX12_DEPTH_STENCIL_DESC depthStencil(D3D12_DEFAULT);
	depthStencil.DepthEnable = FALSE; // no depth buffer bound
	depthStencil.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

	stream.rootSignature = m_skyAerialApplyRootSignature->GetRootSignature().Get();
	stream.primitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	stream.vs = m_skyRasterVS->GetBytecode();
	stream.ps = m_skyAerialApplyPS->GetBytecode();
	stream.rasterizer = rasterizer;
	stream.blend = blend;
	stream.rtvFormats = rtvFormats;
	stream.depthStencil = depthStencil;
	m_skyAerialApplyPSO = Application::Get().CreatePipelineStateObject(stream);
}

// ── Update ───────────────────────────────────────────────────────────────────────────────────────────────────────────

// SKY-4: called before the frame is recorded. Fix B: no CPU waits: the environment builds the baked panorama on the
// compute queue and swaps it in once done (Environment::StartPendingBuild / UpdatePendingBuild). Until then the old
// environment stays and no new bake starts (it would overwrite the panorama the build is reading).
void PhysicalSky::UpdatePhysicalSkyEnvironment(Environment& environment)
{
	if (!m_physicalSky)
	{
		m_skyPanoramaBakePending = false; // unticked between the bake and now: that panorama isn't wanted any more
	}

	// A finished build: swap it in, unless "Physical sky" was unticked meanwhile (then it's dropped).
	if (environment.UpdatePendingBuild(m_physicalSky))
	{
		++m_skyPanoramaBakes;
	}

	if (m_physicalSky && m_skyPanoramaBakePending)
	{
		// Phase 2: rewrite the set that isn't the environment (frames in flight keep reading the other).
		EnvironmentMaps& target = m_physicalSkyMaps[m_physicalSkyMaps[0].cubemap == environment.GetCubemap() ? 1 : 0];
		environment.StartPendingBuild(m_skyPanorama, true, target);
		m_skyPanoramaBakePending = false;
	}
	else if (!m_physicalSky)
	{
		environment.RestoreHdrEnvironment(); // the last HDR file again, once (rare and user-triggered, so it may wait)
	}
}

// ── Passes ───────────────────────────────────────────────────────────────────────────────────────────────────────────

SkyFrame PhysicalSky::AddLutPasses(RenderGraph& rg, const FrameContext& frame, const Environment& environment)
{
	// SKY-1: the transmittance LUT, rebuilt only when sky_transmittance.hlsl or sky_common.hlsli was saved (the
	// atmosphere itself doesn't change yet). SKY-2's pass reads it.
	const RGTexture skyTransmittance = rg.Import("Sky Transmittance LUT", m_skyTransmittanceLut);
	const uint64_t skyTransmittanceSerial = m_skyTransmittanceShader->GetReloadSerial();
	if (m_skyTransmittanceDirty || skyTransmittanceSerial != m_skyTransmittanceShaderSerial)
	{
		m_skyMultiScatDirty = true; // the multiple scattering LUT reads this one
		rg.AddPass("Sky Transmittance LUT")
			.Write(skyTransmittance)
			.Execute([this, skyTransmittance, skyTransmittanceSerial](RGPassContext& context)
			{
				CommandList& commandList = context.GetCommandList();
				m_skyTransmittancePSO->SetPipelineState(commandList);
				commandList.SetUnorderedAccessView(SkyLutRoot::Output, 0, context.GetTexture(skyTransmittance), 0);
				commandList.Dispatch((g_skyTransmittanceLutWidth + 7) / 8, (g_skyTransmittanceLutHeight + 7) / 8, 1);
				m_skyTransmittanceDirty = false;
				m_skyTransmittanceShaderSerial = skyTransmittanceSerial;
			});
	}

	// SKY-2: the multiple scattering LUT, one thread group (64 sphere directions) per texel. Rebuilt when its shader
	// was saved or the transmittance LUT was rebuilt (the graph orders the two passes by the read).
	const RGTexture skyMultiScat = rg.Import("Sky Multiple Scattering LUT", m_skyMultiScatLut);
	const uint64_t skyMultiScatSerial = m_skyMultiScatShader->GetReloadSerial();
	if (m_skyMultiScatDirty || skyMultiScatSerial != m_skyMultiScatShaderSerial)
	{
		rg.AddPass("Sky Multiple Scattering LUT")
			.Read(skyTransmittance, RGAccess::NonPixelShaderRead)
			.Write(skyMultiScat)
			.Execute([this, skyTransmittance, skyMultiScat, skyMultiScatSerial](RGPassContext& context)
			{
				CommandList& commandList = context.GetCommandList();
				m_skyMultiScatPSO->SetPipelineState(commandList);
				commandList.SetUnorderedAccessView(SkyMultiScatRoot::Output, 0, context.GetTexture(skyMultiScat), 0);
				commandList.SetShaderResourceView(SkyMultiScatRoot::TransmittanceLut, 0,
					context.GetTexture(skyTransmittance), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				commandList.Dispatch(g_skyMultiScatLutSize, g_skyMultiScatLutSize, 1);
				m_skyMultiScatDirty = false;
				m_skyMultiScatShaderSerial = skyMultiScatSerial;
			});
	}

	// SKY-3: the sky view LUT, every frame: it depends on the camera's height and the sun, which can change any frame
	// (192 × 108 texels, cheap). Reads both LUTs above, so the graph puts it after them.
	const RGTexture skyView = rg.Import("Sky View LUT", m_skyViewLut);
	// SKY-5: screen to world DIRECTIONS (the view without its translation, as the raster sky's vertex shader gets).
	XMMATRIX skyRotationOnlyView = frame.camera.GetViewMatrix();
	skyRotationOnlyView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
	const XMMATRIX skyInverseViewProjection = XMMatrixInverse(nullptr, skyRotationOnlyView * frame.camera.GetProjectionMatrix());
	RGTexture skyAerialPerspective; // SKY-5: stays invalid while the physical sky or its aerial perspective is off
	{
		SkyViewConstants skyViewConstants = {};
		XMFLOAT3 cameraPosition;
		XMStoreFloat3(&cameraPosition, frame.camera.GetTranslation());
		skyViewConstants.cameraAltitude = std::max(cameraPosition.y, 0.0f) * 0.001f; // metres to km
		// sun = the same sun as the path tracer's (Sun::GetState)
		for (int i = 0; i < 3; ++i)
		{
			skyViewConstants.sunDirection[i] = (&frame.sunState.direction.x)[i];
			// Not switched off with the PT sun disk: the sky glow is there even when the disk itself isn't drawn.
			skyViewConstants.sunIlluminance[i] = (&frame.sunState.illuminance.x)[i];
		}
		rg.AddPass("Sky View LUT")
			.Read(skyTransmittance, RGAccess::NonPixelShaderRead)
			.Read(skyMultiScat, RGAccess::NonPixelShaderRead)
			.Write(skyView)
			.Execute([this, skyTransmittance, skyMultiScat, skyView, skyViewConstants](RGPassContext& context)
			{
				CommandList& commandList = context.GetCommandList();
				m_skyViewPSO->SetPipelineState(commandList);
				commandList.SetUnorderedAccessView(SkyViewRoot::Output, 0, context.GetTexture(skyView), 0);
				commandList.SetShaderResourceView(SkyViewRoot::TransmittanceLut, 0,
					context.GetTexture(skyTransmittance), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				commandList.SetShaderResourceView(SkyViewRoot::MultiScatLut, 0,
					context.GetTexture(skyMultiScat), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				commandList.SetCompute32BitConstants(SkyViewRoot::Constants, skyViewConstants);
				commandList.Dispatch((g_skyViewLutWidth + 7) / 8, (g_skyViewLutHeight + 7) / 8, 1);
			});

		// SKY-4: bake the sky view LUT into the panorama, but only once its inputs (sun direction + illuminance, the
		// camera's height in 500 m steps) stayed the same for g_skyPanoramaStableFrames frames, or sky_panorama.hlsl was
		// saved. 500 m, not 50: every bake costs a full environment build (4096-sample convolution), and below ~1 km
		// the sky barely changes with height; the live raster sky (Sky View LUT) still follows the exact height. The
		// next frame's UpdatePhysicalSkyEnvironment starts its environment build (cube, IBL, importance), which swaps
		// in when done; no new bake while that build still reads the panorama.
		if (m_physicalSky)
		{
			SkyPanoramaKey key = {};
			for (int i = 0; i < 3; ++i)
			{
				key.values[i] = skyViewConstants.sunDirection[i];
				key.values[3 + i] = skyViewConstants.sunIlluminance[i];
			}
			key.values[6] = std::round(skyViewConstants.cameraAltitude * 2.0f); // km × 2 = steps of 500 m
			if (memcmp(&key, &m_skyPanoramaSeenKey, sizeof(key)) != 0)
			{
				m_skyPanoramaSeenKey = key;
				m_skyPanoramaStableCount = 0;
			}
			else if (m_skyPanoramaStableCount < g_skyPanoramaStableFrames)
			{
				++m_skyPanoramaStableCount;
			}

			const uint64_t panoramaSerial = m_skyPanoramaShader->GetReloadSerial();
			const bool outdated = !environment.IsPhysicalSkyEnvironmentActive() || panoramaSerial != m_skyPanoramaShaderSerial ||
				memcmp(&key, &m_skyPanoramaBakedKey, sizeof(key)) != 0;
			// SKY-6a: a playing time of day never stands still for 8 frames, so it bakes whenever the last build is
			// done (Fix B: builds run on the compute queue, so that's "as often as the GPU keeps up").
			const bool sunPlaying = frame.sunState.playing;
			if (outdated && !m_skyPanoramaBakePending && !environment.IsBuildPending() &&
				(m_skyPanoramaStableCount >= g_skyPanoramaStableFrames || sunPlaying))
			{
				SkyPanoramaConstants panoramaConstants = {};
				panoramaConstants.cameraAltitude = skyViewConstants.cameraAltitude;
				std::copy(skyViewConstants.sunDirection, skyViewConstants.sunDirection + 3, panoramaConstants.sunDirection);
				const RGTexture skyPanorama = rg.Import("Physical Sky Panorama", m_skyPanorama);
				rg.AddPass("Physical Sky Panorama")
					.Read(skyView, RGAccess::NonPixelShaderRead)
					.Write(skyPanorama)
					.Execute([this, skyView, skyPanorama, panoramaConstants](RGPassContext& context)
					{
						CommandList& commandList = context.GetCommandList();
						m_skyPanoramaPSO->SetPipelineState(commandList);
						commandList.SetUnorderedAccessView(SkyPanoramaRoot::Output, 0, context.GetTexture(skyPanorama), 0);
						commandList.SetShaderResourceView(SkyPanoramaRoot::SkyViewLut, 0, context.GetTexture(skyView),
							D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
						commandList.SetCompute32BitConstants(SkyPanoramaRoot::Constants, panoramaConstants);
						commandList.Dispatch(g_skyPanoramaWidth / 8, g_skyPanoramaHeight / 8, 1);
					});
				m_skyPanoramaBakedKey = key;
				m_skyPanoramaShaderSerial = panoramaSerial;
				m_skyPanoramaBakePending = true;
			}
		}

		// SKY-5: the aerial perspective volume, every frame: it hangs in front of the camera, so it changes when the
		// camera turns, not only when the sun or the height does (32³ froxels, cheap). The whole scene is read as
		// m_skyAerialDistanceScale times bigger, so the camera's height is scaled too.
		if (m_physicalSky && m_skyAerialPerspectiveEnabled)
		{
			SkyAerialPerspectiveConstants aerialConstants = {};
			aerialConstants.inverseViewProjection = skyInverseViewProjection;
			aerialConstants.cameraAltitude = skyViewConstants.cameraAltitude * m_skyAerialDistanceScale;
			std::copy(skyViewConstants.sunDirection, skyViewConstants.sunDirection + 3, aerialConstants.sunDirection);
			std::copy(skyViewConstants.sunIlluminance, skyViewConstants.sunIlluminance + 3, aerialConstants.sunIlluminance);
			skyAerialPerspective = rg.Import("Sky Aerial Perspective", m_skyAerialPerspective);
			rg.AddPass("Sky Aerial Perspective")
				.Read(skyTransmittance, RGAccess::NonPixelShaderRead)
				.Read(skyMultiScat, RGAccess::NonPixelShaderRead)
				.Write(skyAerialPerspective)
				.Execute([this, skyTransmittance, skyMultiScat, skyAerialPerspective, aerialConstants](RGPassContext& context)
				{
					CommandList& commandList = context.GetCommandList();
					m_skyAerialPerspectivePSO->SetPipelineState(commandList);
					commandList.SetUnorderedAccessView(SkyAerialPerspectiveRoot::Output, 0,
						context.GetTexture(skyAerialPerspective), 0);
					commandList.SetShaderResourceView(SkyAerialPerspectiveRoot::TransmittanceLut, 0,
						context.GetTexture(skyTransmittance), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
					commandList.SetShaderResourceView(SkyAerialPerspectiveRoot::MultiScatLut, 0,
						context.GetTexture(skyMultiScat), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
					commandList.SetCompute32BitConstants(SkyAerialPerspectiveRoot::Constants, aerialConstants);
					// numthreads(8, 8, 1): 4 × 4 groups cover a 32 × 32 slice, one group row per slice.
					commandList.Dispatch(g_skyAerialPerspectiveSize / 8, g_skyAerialPerspectiveSize / 8,
						g_skyAerialPerspectiveSize);
				});
		}
	}

	return { skyTransmittance, skyMultiScat, skyView, skyAerialPerspective };
}

void PhysicalSky::AddBackgroundPass(RenderGraph& rg, const FrameContext& frame, const SkyFrame& sky)
{
	const RGTexture skyView = sky.skyView;
	const RGTexture skyTransmittance = sky.transmittance;

	// SKY-3c: the background from the sky view LUT + the sun disk, one full-screen triangle at the far plane.
	// The view matrix without its translation: only directions matter (the sky is infinitely far away).
	SkyRasterVsConstants vsConstants;
	XMMATRIX rotationOnlyView = frame.camera.GetViewMatrix();
	rotationOnlyView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
	vsConstants.inverseViewProjection = XMMatrixInverse(nullptr, rotationOnlyView * frame.camera.GetProjectionMatrix());

	SkyRasterConstants psConstants = {};
	XMFLOAT3 cameraPosition;
	XMStoreFloat3(&cameraPosition, frame.camera.GetTranslation());
	psConstants.cameraAltitude = std::max(cameraPosition.y, 0.0f) * 0.001f; // metres to km, as the Sky View LUT pass
	// sun = the path tracer's sun: direction, cos of its radius, E / Ω (0 with "Sun disk" off)
	for (int i = 0; i < 3; ++i)
	{
		psConstants.sunDirection[i] = (&frame.sunState.direction.x)[i];
		psConstants.sunDiskRadiance[i] = (&frame.sunState.diskRadiance.x)[i];
	}
	psConstants.sunCosRadius = frame.sunState.cosThetaMax;

	rg.AddPass("Physical Sky")
		.Read(skyView, RGAccess::PixelShaderRead)
		.Read(skyTransmittance, RGAccess::PixelShaderRead)
		.RenderTarget(frame.hdrColor, RGClear::Color(0.4f, 0.6f, 0.9f, 1.0f))
		.DepthStencil(frame.depth, RGClear::Depth(1.0f))
		.Execute([this, skyView, skyTransmittance, vsConstants, psConstants](RGPassContext& context)
		{
			CommandList& commandList = context.GetCommandList();
			// Create the pipeline state again if either shader was recompiled since the last frame.
			m_skyRasterShaders->Update([this]() { CreateSkyRasterPipelineState(); });
			commandList.SetPipelineState(m_skyRasterPSO);
			commandList.SetGraphicsRootSignature(m_skyRasterRootSignature);
			commandList.SetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			commandList.SetGraphics32BitConstants(SkyRasterRoot::VsConstants, vsConstants);
			commandList.SetGraphics32BitConstants(SkyRasterRoot::PsConstants, psConstants);
			commandList.SetShaderResourceView(SkyRasterRoot::SkyViewLut, 0, context.GetTexture(skyView),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			commandList.SetShaderResourceView(SkyRasterRoot::TransmittanceLut, 0,
				context.GetTexture(skyTransmittance), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			commandList.Draw(3); // no vertex buffer: sky_raster_vs makes the corners from SV_VertexID
		});
}

void PhysicalSky::AddAerialApplyPass(RenderGraph& rg, const FrameContext& frame, const SkyFrame& sky)
{
	const RGTexture skyAerialPerspective = sky.aerialPerspective;
	const RGTexture depth = frame.depth;
	if (!skyAerialPerspective.IsValid())
	{
		return;
	}

	// SKY-5: screen to world DIRECTIONS, the same matrix as the volume's (AddLutPasses).
	XMMATRIX skyRotationOnlyView = frame.camera.GetViewMatrix();
	skyRotationOnlyView.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
	const XMMATRIX skyInverseViewProjection = XMMatrixInverse(nullptr, skyRotationOnlyView * frame.camera.GetProjectionMatrix());

	// SKY-5: the air between the camera and every surface drawn above (ocean + models), from the volume: one
	// full-screen triangle that reads the depth buffer and blends into "HDR Color" (sky pixels are skipped).
	SkyRasterVsConstants aerialVsConstants;
	aerialVsConstants.inverseViewProjection = skyInverseViewProjection;
	SkyAerialApplyConstants aerialPsConstants = {};
	aerialPsConstants.inverseProjection = frame.camera.GetInverseProjectionMatrix();
	aerialPsConstants.viewportSize[0] = static_cast<float>(frame.viewportW);
	aerialPsConstants.viewportSize[1] = static_cast<float>(frame.viewportH);
	aerialPsConstants.distanceScale = m_skyAerialDistanceScale;
	rg.AddPass("Aerial Perspective")
		.Read(skyAerialPerspective, RGAccess::PixelShaderRead)
		.Read(depth, RGAccess::PixelShaderRead)
		.RenderTarget(frame.hdrColor)
		.Execute([this, skyAerialPerspective, depth, aerialVsConstants, aerialPsConstants](RGPassContext& context)
		{
			CommandList& commandList = context.GetCommandList();
			// Create the pipeline state again if either shader was recompiled since the last frame.
			m_skyAerialApplyShaders->Update([this]() { CreateSkyAerialApplyPipelineState(); });
			commandList.SetPipelineState(m_skyAerialApplyPSO);
			commandList.SetGraphicsRootSignature(m_skyAerialApplyRootSignature);
			commandList.SetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			commandList.SetGraphics32BitConstants(SkyAerialApplyRoot::VsConstants, aerialVsConstants);
			commandList.SetGraphics32BitConstants(SkyAerialApplyRoot::PsConstants, aerialPsConstants);
			commandList.SetShaderResourceView(SkyAerialApplyRoot::AerialPerspective, 0,
				context.GetTexture(skyAerialPerspective), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			// The depth buffer is R32_TYPELESS (Texture makes depth buffers readable), its SRV reads R32_FLOAT.
			commandList.SetShaderResourceView(SkyAerialApplyRoot::SceneDepth, 0, context.GetTexture(depth),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			commandList.Draw(3); // sky_raster_vs makes the corners from SV_VertexID
		});
}

// ── Panel ────────────────────────────────────────────────────────────────────────────────────────────────────────────

void PhysicalSky::DrawPanel(const Environment& environment)
{
	// SKY-3c + 4: the sky from the LUTs (SKY-1 to 3) instead of the HDR file: the raster background + sun disk, and
	// (SKY-4) the environment = the baked panorama: skybox cube, image based lighting, path tracer + importance map.
	ImGui::Checkbox("Physical sky", &m_physicalSky);
	if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off = the HDR file. On = Hillaire's sky for the background, the ocean's reflections and the path tracer.");
	ImGui::Text("Physical sky bakes: %u%s", m_skyPanoramaBakes, environment.IsBuildPending() ? " (building)" : "");
	// SKY-5: the air between the camera and the ocean / models (raster only; the path tracer has none yet).
	ImGui::BeginDisabled(!m_physicalSky);
	ImGui::Checkbox("Aerial perspective", &m_skyAerialPerspectiveEnabled);
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Haze + dimming by the air between the camera and every raster surface (needs Physical sky). Raster only.");
	ImGui::SliderFloat("Distance scale", &m_skyAerialDistanceScale, 1.0f, 32.0f, "%.1f x");
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("1 = real air (EV's ocean ends at ~1 km, so barely visible). 20 = the scene is read as 20 times bigger: distant water hazes blue.");
	ImGui::EndDisabled();
}

}
