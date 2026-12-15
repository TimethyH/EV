/**
 *  @file environment.cpp
 *
 *  @brief The environment (see environment.h). Moved from ocean_scene.cpp in refactor step 5: CreateBRDFLUT,
 *  UpdateImageBasedLighting, SetEnvironment, BuildEnvironment, StartEnvironmentBuild, ApplyEnvironment, the generic
 *  half of UpdatePhysicalSkyEnvironment (the pending build, the HDR fallback), the skybox + IBL + importance parts of
 *  LoadContent, the skybox lines of OnUpdate, the imports + "Env Importance" + "Skybox" passes of RecordRenderGraph and
 *  the importance map's panel line. Bodies as they were.
 */

#include "DX12/dx12_includes.h"

#include "systems/environment.h"
#include "systems/frame_context.h"

#include <d3dx12.h>

#include "core/application.h"
#include "core/camera.h"
#include "DX12/command_list.h"
#include "DX12/command_queue.h"
#include "DX12/compute_pso.h"
#include "DX12/convolution_pso.h"
#include "DX12/scene.h"
#include "DX12/scene_visitor.h"
#include "DX12/shader_library.h"
#include "DX12/shader_resource_view.h"
#include "DX12/skybox_pso.h"
#include "resources/texture.h"
#include "imgui.h"

using namespace DirectX;

namespace
{
	// Image based lighting: resolution of the BRDF lookup table and the specular irradiance cubemap.
	constexpr uint32_t g_brdfTextureSize = 512;
	constexpr uint32_t g_specularMipLevels = 5;
	constexpr uint32_t g_skyboxCubemapSize = 1024;
	// Specular prefilter samples for mips 1-4 (mip 0 is a mirror and takes 1). Fix B phase 3, measured against 4096:
	// max display-space difference 0.018 (photo HDR with sun), 0.005 (physical sky); 16x less GPU work. Karis 2013
	// p. 6 uses 1024 as well, without the mip filtering.
	constexpr uint32_t g_specularSampleCount = 1024;

	// The "Env Importance" pass (env_importance.hlsl + env_importance_mips.hlsl share it).
	namespace EnvImportanceRoot
	{
		enum { Destination, Source, Environment, Count }; // u0 = mip being written, u1 = mip above it, t3 = sky cube
	}
	// ≈ the sun's size (0.5°) per texel in θ. Must match EnvImportanceSize in pt_common.hlsli.
	constexpr uint32_t g_envImportanceSize = 512;
	constexpr uint32_t g_envImportanceMips = 10;
}

namespace EV
{

// ── Initialize ───────────────────────────────────────────────────────────────────────────────────────────────────────

void Environment::Initialize(CommandList& copyCommandList)
{
	auto& app = Application::Get();
	ShaderLibrary& shaderLibrary = app.GetShaderLibrary();

	m_skybox = copyCommandList.CreateCube(1.0f, true);

	// Convolution
	CD3DX12_DESCRIPTOR_RANGE1 convolutionSRVRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0);
	CD3DX12_DESCRIPTOR_RANGE1 convolutionUAVRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0);

	CD3DX12_ROOT_PARAMETER1 convolutionRootParameters[3];
	convolutionRootParameters[0].InitAsConstants(4, 0);
	convolutionRootParameters[1].InitAsDescriptorTable(1, &convolutionSRVRange);
	convolutionRootParameters[2].InitAsDescriptorTable(1, &convolutionUAVRange);

	// brdf
	CD3DX12_DESCRIPTOR_RANGE1 brdfUAVRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0);
	CD3DX12_ROOT_PARAMETER1 brdfLutRootParameters[1];
	brdfLutRootParameters[0].InitAsDescriptorTable(1, &brdfUAVRange);

	// The importance map's two shaders share one root signature (u0, u1, t3 + a linear clamp sampler at s0, the same
	// one the path tracer and the sky use).
	const CD3DX12_STATIC_SAMPLER_DESC linearClamp(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR,
		D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
	CD3DX12_DESCRIPTOR_RANGE1 envDestinationRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0); // u0
	CD3DX12_DESCRIPTOR_RANGE1 envSourceRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 1);      // u1
	CD3DX12_DESCRIPTOR_RANGE1 envCubeRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 3);        // t3, as in pt_common.hlsli
	CD3DX12_ROOT_PARAMETER1 envImportanceRootParameters[EnvImportanceRoot::Count];
	envImportanceRootParameters[EnvImportanceRoot::Destination].InitAsDescriptorTable(1, &envDestinationRange);
	envImportanceRootParameters[EnvImportanceRoot::Source].InitAsDescriptorTable(1, &envSourceRange);
	envImportanceRootParameters[EnvImportanceRoot::Environment].InitAsDescriptorTable(1, &envCubeRange);
	m_envImportanceShader = shaderLibrary.LoadSource("env_importance", L"cs_6_6");
	m_envImportancePSO = std::make_shared<ComputePSO>(m_envImportanceShader, envImportanceRootParameters,
		_countof(envImportanceRootParameters), &linearClamp, 1);
	m_envImportanceMipsPSO = std::make_shared<ComputePSO>(
		shaderLibrary.LoadSource("env_importance_mips", L"cs_6_6"), envImportanceRootParameters,
		_countof(envImportanceRootParameters), &linearClamp, 1);

	m_convolutionPSO = std::make_shared<ConvolutionCompute>(shaderLibrary.LoadSource("ibl_convolution", L"cs_6_6"), convolutionRootParameters, _countof(convolutionRootParameters));
	m_specularConvolutionPSO = std::make_shared<ConvolutionCompute>(shaderLibrary.LoadSource("ibl_specular", L"cs_6_6"), convolutionRootParameters, _countof(convolutionRootParameters));
	m_brdfLutPSO = std::make_shared<ConvolutionCompute>(shaderLibrary.LoadSource("brdf_lut", L"cs_6_6"), brdfLutRootParameters, _countof(brdfLutRootParameters));
	m_skyboxPSO = std::make_shared<SkyboxPSO>(shaderLibrary.LoadSource("skybox_VS", L"vs_6_6"), shaderLibrary.LoadSource("skybox_PS", L"ps_6_6"));

	auto envImportanceDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32_FLOAT, g_envImportanceSize,
		g_envImportanceSize, 1, g_envImportanceMips, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	m_envImportance = app.CreateTexture(envImportanceDesc);
	m_envImportance->SetName(L"Env Importance");
}

void Environment::Release()
{
	m_skybox.reset();
	m_skyboxPSO.reset();
	m_skyboxTexture.reset();
	m_skyboxCubemap.reset();
	m_skyboxCubemapSRV.reset();
	m_pendingEnvironment = {}; // Application::Run flushed every queue before UnloadContent, so the build is done
	m_pendingEnvironmentFence = 0;
}

// ── Image based lighting ─────────────────────────────────────────────────────────────────────────────────────────────

void Environment::CreateBRDFLUT()
{
	auto& app = Application::Get();
	auto& computeQueue = app.GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);
	auto commandList = computeQueue.GetCommandList();

	DXGI_FORMAT brdfLutFormat = DXGI_FORMAT_R16G16_FLOAT; // TODO: less precision might also be fine
	auto BRDFDesc = CD3DX12_RESOURCE_DESC::Tex2D(brdfLutFormat, g_brdfTextureSize, g_brdfTextureSize);
	BRDFDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

	auto brdfLUT = app.CreateTexture(BRDFDesc);
	brdfLUT->SetName(L"BRDF LUT ");

	D3D12_SHADER_RESOURCE_VIEW_DESC brdfSRVDesc = {};
	brdfSRVDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
	brdfSRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	brdfSRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	brdfSRVDesc.Texture2D.MostDetailedMip = 0;
	brdfSRVDesc.Texture2D.MipLevels = 1;

	auto brdfLUTSRV = app.CreateShaderResourceView(brdfLUT, &brdfSRVDesc);

	m_brdfLutPSO->DispatchBRDFLUT(commandList, brdfLUT, g_brdfTextureSize);
	computeQueue.WaitForFenceValue(computeQueue.ExecuteCommandList(commandList));

	// A new texture instead of overwriting the old one, which frames still in flight may be reading.
	// SetEnvironment hands it to the PSOs.
	m_brdfLUT = brdfLUT;
	m_brdfLUTSRV = brdfLUTSRV;
}

void Environment::UpdateImageBasedLighting()
{
	const uint32_t shaderVersion = m_convolutionPSO->GetShaderVersion() + m_specularConvolutionPSO->GetShaderVersion() +
		m_brdfLutPSO->GetShaderVersion();
	if (shaderVersion == m_iblShaderVersion || !m_skyboxTexture)
	{
		return;
	}
	m_iblShaderVersion = shaderVersion;

	CreateBRDFLUT();
	BuildEnvironment(m_skyboxTexture, false); // the physical panorama already has its mips
}

void Environment::SetEnvironment(const std::shared_ptr<Texture>& panorama)
{
	// An HDR file (start-up or dropped into the editor). While the physical sky is the environment, only remember it:
	// unticking "Physical sky" brings it back (RestoreHdrEnvironment).
	m_hdrPanorama = panorama;
	if (!m_physicalSkyEnvironmentActive)
	{
		BuildEnvironment(panorama, false);
	}
}

// ── Builds ───────────────────────────────────────────────────────────────────────────────────────────────────────────

void Environment::BuildEnvironment(const std::shared_ptr<Texture>& panorama, bool generateMips)
{
	auto& computeQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);
	EnvironmentMaps maps;
	computeQueue.WaitForFenceValue(StartEnvironmentBuild(panorama, generateMips, maps));
	// The compute queue runs in order, so a pending build finished too; this newer one replaces it.
	m_pendingEnvironment = {};
	m_pendingEnvironmentFence = 0;
	ApplyEnvironment(maps);
}

uint64_t Environment::StartEnvironmentBuild(const std::shared_ptr<Texture>& panorama, bool generateMips, EnvironmentMaps& maps)
{
	auto& app = Application::Get();
	auto& computeQueue = app.GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);
	auto commandList = computeQueue.GetCommandList();

	// PanoToCubemap reads the panorama's mips (an HDR file is loaded with them; the baked sky gets them here).
	if (generateMips)
	{
		commandList->GenerateMips(panorama);
	}

	// The textures + views, once per set (phase 2: the physical sky's sets are reused, HDR files get new ones).
	if (!maps.cubemap)
	{
		auto cubemapDesc = panorama->GetD3D12ResourceDesc();
		cubemapDesc.Width = cubemapDesc.Height = g_skyboxCubemapSize;
		cubemapDesc.DepthOrArraySize = 6;
		cubemapDesc.MipLevels = 0;
		maps.cubemap = app.CreateTexture(cubemapDesc);
		maps.cubemap->SetName(L"Skybox Cubemap");

		D3D12_SHADER_RESOURCE_VIEW_DESC cubemapSRVDesc = {};
		cubemapSRVDesc.Format = cubemapDesc.Format;
		cubemapSRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		cubemapSRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
		cubemapSRVDesc.TextureCube.MipLevels = (UINT)-1;  // Use all mips.
		maps.cubemapSRV = app.CreateShaderResourceView(maps.cubemap, &cubemapSRVDesc);

		// Diffuse and specular irradiance cubemaps.
		DXGI_FORMAT irradianceFormat = DXGI_FORMAT_R16G16B16A16_FLOAT; // TODO: less precision might also be fine
		auto irradianceDesc = CD3DX12_RESOURCE_DESC::Tex2D(irradianceFormat, m_convolutionPlaneSize, m_convolutionPlaneSize, 6);
		irradianceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		auto specularDesc = CD3DX12_RESOURCE_DESC::Tex2D(irradianceFormat, g_brdfTextureSize, g_brdfTextureSize, 6, g_specularMipLevels);
		specularDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		maps.diffuseIrradiance = app.CreateTexture(irradianceDesc);
		maps.diffuseIrradiance->SetName(L"Diffuse Irradiance Texture");
		maps.specularIrradiance = app.CreateTexture(specularDesc);
		maps.specularIrradiance->SetName(L"Specular Irradiance Texture");

		D3D12_SHADER_RESOURCE_VIEW_DESC irradianceSRVDesc = {};
		irradianceSRVDesc.Format = irradianceFormat;
		irradianceSRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		irradianceSRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
		irradianceSRVDesc.TextureCube.MipLevels = 1;
		maps.diffuseSRV = app.CreateShaderResourceView(maps.diffuseIrradiance, &irradianceSRVDesc);
		irradianceSRVDesc.TextureCube.MipLevels = g_specularMipLevels;
		maps.specularSRV = app.CreateShaderResourceView(maps.specularIrradiance, &irradianceSRVDesc);
	}
	maps.panorama = panorama;

	// Convert the 2D panorama to a cubemap, then the two convolutions.
	commandList->PanoToCubemap(maps.cubemap, panorama, 0); // tweak mip quality to blur HDR
	m_convolutionPSO->Dispatch(commandList, maps.cubemapSRV, maps.diffuseIrradiance, m_convolutionPlaneSize, m_convolutionSampleCount);
	m_specularConvolutionPSO->DispatchSpecular(commandList, maps.cubemapSRV, maps.specularIrradiance, g_brdfTextureSize, g_specularSampleCount, g_specularMipLevels);

	// Touched only by the compute queue until ApplyEnvironment; the direct queue's first use after the swap
	// transitions them to PIXEL_SHADER_RESOURCE (a compute queue can't).
	return computeQueue.ExecuteCommandList(commandList);
}

void Environment::ApplyEnvironment(const EnvironmentMaps& maps)
{
	// Frames still in flight keep the previous textures alive (command lists track them).
	m_skyboxTexture = maps.panorama;
	m_skyboxCubemap = maps.cubemap;
	m_skyboxCubemapSRV = maps.cubemapSRV;
	m_diffuseIrradianceMap = maps.diffuseIrradiance;
	m_specularIrradianceMap = maps.specularIrradiance;
	m_diffuseCubemapSRV = maps.diffuseSRV;
	m_specularCubemapSRV = maps.specularSRV;
	m_envImportanceDirty = true;

	// The app's raster PSOs (the objects + the ocean) light with the new maps.
	if (m_changedCallback)
	{
		m_changedCallback(m_diffuseCubemapSRV, m_specularCubemapSRV, m_brdfLUTSRV);
	}
}

// SKY-4 / fix B: no CPU waits. The bake pass of the frame before wrote the panorama on the direct queue: the compute
// queue waits for that on the GPU, builds the environment, and a later frame swaps it in once its fence completed.
// Until then the old environment stays and no new bake starts (it would overwrite the panorama the build is reading).
void Environment::StartPendingBuild(const std::shared_ptr<Texture>& panorama, bool generateMips, EnvironmentMaps& maps)
{
	auto& directQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_DIRECT);
	auto& computeQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);

	// Frames already submitted may still read the set, and its state (PIXEL_SHADER_RESOURCE) is one a compute list
	// can't transition from, so a direct list moves it to COMMON after those frames. The Wait below then covers both:
	// the panorama's bake and that list.
	if (maps.cubemap)
	{
		auto releaseList = directQueue.GetCommandList();
		releaseList->TransitionBarrier(maps.cubemap, D3D12_RESOURCE_STATE_COMMON);
		releaseList->TransitionBarrier(maps.diffuseIrradiance, D3D12_RESOURCE_STATE_COMMON);
		releaseList->TransitionBarrier(maps.specularIrradiance, D3D12_RESOURCE_STATE_COMMON);
		directQueue.ExecuteCommandList(releaseList);
	}
	computeQueue.Wait(directQueue); // GPU-side: the build starts after the frame that baked the panorama
	m_pendingEnvironmentFence = StartEnvironmentBuild(panorama, generateMips, maps);
	m_pendingEnvironment = maps;
}

bool Environment::UpdatePendingBuild(bool keep)
{
	auto& computeQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);

	// A finished build: swap it in, unless "Physical sky" was unticked meanwhile (then it's dropped).
	bool applied = false;
	if (m_pendingEnvironmentFence != 0 && computeQueue.IsFenceComplete(m_pendingEnvironmentFence))
	{
		if (keep)
		{
			ApplyEnvironment(m_pendingEnvironment);
			m_physicalSkyEnvironmentActive = true;
			applied = true;
		}
		m_pendingEnvironment = {};
		m_pendingEnvironmentFence = 0;
	}
	return applied;
}

void Environment::RestoreHdrEnvironment()
{
	if (!m_physicalSkyEnvironmentActive || !m_hdrPanorama)
	{
		return;
	}
	auto& directQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_DIRECT);
	directQueue.Flush(); // frames in flight may still read the physical cube's views
	m_physicalSkyEnvironmentActive = false;
	BuildEnvironment(m_hdrPanorama, false); // rare and user-triggered, so it may wait
}

// ── Update ───────────────────────────────────────────────────────────────────────────────────────────────────────────

void Environment::Update(const Camera& camera)
{
	XMMATRIX viewMatrix = camera.GetViewMatrix();
	auto projMatrix = camera.GetProjectionMatrix();

	m_skyboxPSO->SetSkyboxSRV(m_skyboxCubemapSRV);
	m_skyboxPSO->SetViewMatrix(viewMatrix);
	m_skyboxPSO->SetProjectionMatrix(projMatrix);
}

// ── Passes ───────────────────────────────────────────────────────────────────────────────────────────────────────────

EnvironmentFrame Environment::AddPasses(RenderGraph& rg)
{
	// The skybox and image based lighting come from SetEnvironment. Imported so the graph shows who reads them.
	const RGTexture skyboxCubemap = rg.Import("Skybox Cubemap", m_skyboxCubemap);
	const RGTexture diffuseIrradiance = rg.Import("Diffuse Irradiance", m_diffuseIrradianceMap);
	const RGTexture specularIrradiance = rg.Import("Specular Irradiance", m_specularIrradianceMap);
	const RGTexture brdfLUT = rg.Import("BRDF LUT", m_brdfLUT);

	// The sky's importance map: rebuilt only when the sky changed or env_importance.hlsl was saved. Mip 0 from the
	// cubemap, then each mip from the one above it (UAV barrier in between).
	const RGTexture envImportance = rg.Import("Env Importance", m_envImportance);
	const uint64_t envShaderSerial = m_envImportanceShader->GetReloadSerial();
	if (m_envImportanceDirty || envShaderSerial != m_envImportanceShaderSerial)
	{
		rg.AddPass("Env Importance")
			.Read(skyboxCubemap, RGAccess::NonPixelShaderRead)
			.Write(envImportance)
			.Execute([this, envImportance, envShaderSerial](RGPassContext& context)
			{
				CommandList& commandList = context.GetCommandList();
				const auto& texture = context.GetTexture(envImportance);

				m_envImportancePSO->SetPipelineState(commandList);
				commandList.SetUnorderedAccessView(EnvImportanceRoot::Destination, 0, texture, 0);
				commandList.SetUnorderedAccessView(EnvImportanceRoot::Source, 0, texture, 0); // unused by mip 0
				commandList.SetShaderResourceView(EnvImportanceRoot::Environment, 0, m_skyboxCubemapSRV,
					D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
				commandList.Dispatch((g_envImportanceSize + 7) / 8, (g_envImportanceSize + 7) / 8, 1);

				m_envImportanceMipsPSO->SetPipelineState(commandList);
				for (uint32_t mip = 1; mip < g_envImportanceMips; ++mip)
				{
					commandList.UAVBarrier(texture);
					const uint32_t size = g_envImportanceSize >> mip;
					commandList.SetUnorderedAccessView(EnvImportanceRoot::Destination, 0, texture, mip);
					commandList.SetUnorderedAccessView(EnvImportanceRoot::Source, 0, texture, mip - 1);
					commandList.SetShaderResourceView(EnvImportanceRoot::Environment, 0, m_skyboxCubemapSRV,
						D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); // unused here, but the table must be set
					commandList.Dispatch((size + 7) / 8, (size + 7) / 8, 1);
				}

				m_envImportanceDirty = false;
				m_envImportanceShaderSerial = envShaderSerial;
				++m_envImportanceBuilds;
			});
	}

	return { skyboxCubemap, diffuseIrradiance, specularIrradiance, brdfLUT, envImportance };
}

void Environment::AddSkyboxPass(RenderGraph& rg, const FrameContext& frame, const EnvironmentFrame& env)
{
	rg.AddPass("Skybox")
		.Read(env.cubemap, RGAccess::PixelShaderRead)
		.RenderTarget(frame.hdrColor, RGClear::Color(0.4f, 0.6f, 0.9f, 1.0f))
		.DepthStencil(frame.depth, RGClear::Depth(1.0f))
		.Execute([this, &camera = frame.camera](RGPassContext& context)
		{
			SceneVisitor skyboxVisitor(context.GetCommandList(), camera, *m_skyboxPSO, false);
			m_skybox->Accept(skyboxVisitor);
		});
}

// ── Panel ────────────────────────────────────────────────────────────────────────────────────────────────────────────

void Environment::DrawPanel()
{
	ImGui::Text("Env importance map: %u x %u, built %u x", g_envImportanceSize, g_envImportanceSize,
		m_envImportanceBuilds);
}

}
