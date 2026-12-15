/**
 *  @file ocean_simulation.cpp
 *
 *  @brief The ocean (see ocean_simulation.h). Moved from ocean_scene.cpp in refactor step 8: the ocean part of
 *  LoadContent (plane, foam texture, built-in "Ocean" object, patch sizes + H0, the compute root parameters + PSOs,
 *  the surface PSO, the mip chain counters, the Default render + foam parameters), the ocean lines of OnUpdate, the
 *  simulation passes + "Ocean Surface" of RecordRenderGraph, DrawOceanParameters (Wind, Spectrum, Lighting, Foam), the
 *  ocean half of CaptureOceanPreset / ApplyOceanPreset and the ocean part of UnloadContent. Bodies as they were.
 */

#include "ocean_simulation.h"

#include <algorithm>
#include <string>

#include "core/EV.h"
#include "systems/frame_context.h"
#include "ocean_compute.h"
#include "ocean_pso.h"

using namespace DirectX;

namespace EV
{

// ── Initialize ───────────────────────────────────────────────────────────────────────────────────────────────────────

void OceanSimulation::Initialize(const std::shared_ptr<CommandList>& copyCommandList, Editor& editor,
	const Camera& camera)
{
	m_editor = &editor;
	const std::shared_ptr<CommandList>& commandList = copyCommandList;

	m_oceanPlane = commandList->CreatePlane(OCEAN_PLANE_SIZE, OCEAN_PLANE_SIZE, OCEAN_SUBRES, OCEAN_SUBRES, false);
	// Linear data, not color.
	m_foamDetailTexture = commandList->LoadTextureFromFile(L"assets/ocean/foam.png", false);

	// The ocean is a built-in object: placed like a model (Assets panel, then "Ocean"), saved in scene files by type,
	// at most one (there is one wave simulation). m_oceanPlane only holds the plane's mesh; every placed ocean is a
	// new Scene sharing that mesh, so placing one costs no GPU work. The default scene starts with one.
	m_editor->RegisterBuiltInObject("Ocean", [this]()
	{
		auto root = std::make_shared<SceneNode>();
		root->SetName("Ocean");
		for (const auto& mesh : m_oceanPlane->GetRootNode()->GetMeshes())
		{
			root->AddMesh(mesh);
		}
		auto scene = std::make_shared<Scene>();
		scene->SetRootNode(root);
		return scene;
	}, 1);
	m_editor->PlaceBuiltInObject("Ocean");

	// Set the patch sizes for the cascades.
	m_oceanPatchSizes.resize(m_oceanCascadesNumber);
	m_oceanPatchSizes[0] = 1500.0f;
	m_oceanPatchSizes[1] = 250.0f;
	m_oceanPatchSizes[2] = 17.0f;
	m_oceanPatchSizes[3] = 5.0f;
	UpdateSpectrumParameters();
	for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
	{
		GenerateH0(commandList, i);
	}

	// RootParams to update H0 each frame
	CD3DX12_DESCRIPTOR_RANGE1 h0DescriptorRangeSRV(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0,
		D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);
	CD3DX12_DESCRIPTOR_RANGE1 h0DescriptorRangeUAV(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 2, 0, 0,
		D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE); // Volatile was needed because fft shader would have varying shaders. Sometimes SRV sometimes not, which causes UAV to be bound to SRV.

	CD3DX12_ROOT_PARAMETER1 H0RootParameters[OceanCompute::RootParameters::NumRootParameters];
	H0RootParameters[OceanCompute::RootParameters::ReadTextures].InitAsDescriptorTable(1, &h0DescriptorRangeSRV); // SRV t0
	H0RootParameters[OceanCompute::RootParameters::WriteTextures].InitAsDescriptorTable(1, &h0DescriptorRangeUAV); // UAV u0
	H0RootParameters[OceanCompute::RootParameters::Constants].InitAsConstants(2, 0); // CBV b0

	// FFT
	CD3DX12_DESCRIPTOR_RANGE1 FFTDescriptorRangeUAV(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0,
		D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);

	CD3DX12_ROOT_PARAMETER1 FFTRootParameters[2];
	FFTRootParameters[0].InitAsDescriptorTable(1, &FFTDescriptorRangeUAV); // UAV u0
	FFTRootParameters[1].InitAsConstants(1, 0); // CBV b0

	// Permute
	CD3DX12_DESCRIPTOR_RANGE1 permuteDescriptorRangeUAV(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 3, 0);
	CD3DX12_ROOT_PARAMETER1 permuteRootParameters[2];
	permuteRootParameters[0].InitAsDescriptorTable(1, &permuteDescriptorRangeUAV); // UAV
	permuteRootParameters[1].InitAsConstants(5, 0); // foam parameters + delta time, b0

	// Mip chains (ocean_mips.hlsl)
	CD3DX12_DESCRIPTOR_RANGE1 mipChainRangeUAV(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 2 * OceanCompute::MipChainLevels, 0, 0,
		D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE);
	CD3DX12_ROOT_PARAMETER1 mipChainRootParameters[2];
	mipChainRootParameters[0].InitAsDescriptorTable(1, &mipChainRangeUAV); // u0-u19: slope, foam mips
	mipChainRootParameters[1].InitAsUnorderedAccessView(2 * OceanCompute::MipChainLevels); // u20: counter

	m_displacementPSO = std::make_shared<OceanPSO>(camera, L"/ocean_vertex.cso", L"/ocean_pixel.cso", m_oceanCascadesNumber, m_oceanPatchSizes);
	m_displacementPSO->SetFoamDetailTexture(m_foamDetailTexture);
	m_oceanPSO = std::make_shared<OceanCompute>(L"/animate_waves.cso", H0RootParameters, _countof(H0RootParameters));
	m_fftPSO = std::make_shared<OceanCompute>(L"/fft.cso", FFTRootParameters, _countof(FFTRootParameters));
	m_permutePSO = std::make_shared<OceanCompute>(L"/permute.cso", permuteRootParameters, _countof(permuteRootParameters));
	m_mipChainPSO = std::make_shared<OceanCompute>(L"/ocean_mips.cso", mipChainRootParameters, _countof(mipChainRootParameters));

	// Committed resources start zeroed, as the shader expects.
	m_mipChainCounters = Application::Get().CreateBuffer(
		CD3DX12_RESOURCE_DESC::Buffer(m_oceanCascadesNumber * sizeof(uint32_t), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS));
	m_mipChainCounters->SetName(L"Ocean Mip Chain Counters");

	// Update Render params for the ocean.
	m_displacementPSO->m_oceanRenderParams.scatterColor = XMFLOAT4(20.0f / 255.0f, 11.0f / 255.0f, 1.0f / 255.0f, 1.0f); // #140B01
	m_displacementPSO->m_oceanRenderParams.oceanrColor = XMFLOAT4(0.0f, 0.15f, 0.3f, 1.0f);
	m_displacementPSO->m_oceanRenderParams.IBLIntensity = 0.9f;
	m_displacementPSO->m_oceanRenderParams.heightMod = 2.0f;
	m_displacementPSO->m_oceanRenderParams.peakScatterIntensity = 0.6f;
	// Trailing foam per cascade (1500 m, 250 m, 17 m, 5 m): the small ones only hold ripples and tile visibly.
	m_displacementPSO->m_oceanRenderParams.foamCascadeWeights = XMFLOAT4(1.0f, 1.0f, 0.5f, 0.25f);
	m_displacementPSO->m_oceanRenderParams.foamTextureSize = 6.0f;
	m_displacementPSO->m_oceanRenderParams.foamSharpness = 4.0f;
	m_displacementPSO->m_oceanRenderParams.foamAlbedo = 0.9f;
	m_displacementPSO->m_oceanRenderParams.foamDebugView = 0.0f;

	// permute.hlsl b0. Per second, so frame-rate independent.
	struct Constants
	{
		float foamDecay; // per second
		float foamBias;  // foam forms below this Jacobian
		float foamAdd;   // per second at full strength
		float foamRange; // ramp width below foamBias
		float deltaTime; // set in Update
	} cbv;
	cbv.foamDecay = 0.4f;
	cbv.foamBias = 0.3f;
	cbv.foamAdd = 5.0f;
	cbv.foamRange = 0.3f;
	cbv.deltaTime = 0.0f;

	m_foamParameters = { cbv.foamDecay, cbv.foamBias, cbv.foamAdd, cbv.foamRange, cbv.deltaTime };
}

void OceanSimulation::Release()
{
	m_oceanPlane.reset();
	m_displacementPSO.reset();
	m_oceanPSO.reset();
	m_fftPSO.reset();
	m_permutePSO.reset();
	m_mipChainPSO.reset();
	m_mipChainCounters.reset();
	for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
	{
		m_oceanCascades[i].H0Texture.reset();
		m_oceanCascades[i].slopeTexture.reset();
		m_oceanCascades[i].displacementTexture.reset();
		m_oceanCascades[i].foamTexture.reset();
	}
	m_foamDetailTexture.reset();
}

// ── Update ───────────────────────────────────────────────────────────────────────────────────────────────────────────

void OceanSimulation::Update(double deltaTime)
{
	// The ocean simulation runs in the render graph (AddSimulationPasses).
	m_oceanTime += deltaTime;
	// Clamped: a hitch (breakpoint, window drag) would add or remove all foam at once.
	m_foamParameters[4] = static_cast<float>(std::min(deltaTime, 0.1));
	// Crest foam in the pixel shader uses the same thresholds.
	m_displacementPSO->m_oceanRenderParams.foamBias = m_foamParameters[1];
	m_displacementPSO->m_oceanRenderParams.foamRange = m_foamParameters[3];
}

bool OceanSimulation::IsPlaced() const
{
	return !m_editor->GetBuiltInObjects("Ocean").empty();
}

// ── Passes ───────────────────────────────────────────────────────────────────────────────────────────────────────────

OceanSimulation::SimulationFrame OceanSimulation::AddSimulationPasses(RenderGraph& rg)
{
	SimulationFrame frame;

	// No ocean placed (File > New Scene, or deleted): none of its passes are added, so the simulation costs nothing
	// and doesn't show up in the Render Graph timings of other systems.
	const bool oceanPlaced = !m_editor->GetBuiltInObjects("Ocean").empty();
	frame.placed = oceanPlaced;
	if (oceanPlaced && m_spectrumDirty)
	{
		RegenerateSpectrum(); // a slider/preset changed the spectrum while there was no ocean
	}

	// Ocean simulation, per cascade: animate the spectrum, inverse FFT (horizontal, then vertical) the displacement
	// and slope, then permute and accumulate foam. The cascade textures are simulation state that lives across
	// frames, so they are imported. The graph adds the UAV barriers between the passes.
	CascadeTextures (&cascades)[m_oceanCascadesNumber] = frame.cascades;

	const uint32_t phaseGroups = OCEAN_SUBRES / 16;
	const UINT simulatedCascades = oceanPlaced ? m_oceanCascadesNumber : 0;
	for (UINT i = 0; i < simulatedCascades; ++i)
	{
		const std::string cascade = " " + std::to_string(i);
		CascadeTextures& c = cascades[i];
		c.h0 = rg.Import("H0" + cascade, m_oceanCascades[i].H0Texture);
		c.slope = rg.Import("Slope" + cascade, m_oceanCascades[i].slopeTexture);
		c.displacement = rg.Import("Displacement" + cascade, m_oceanCascades[i].displacementTexture);
		c.foam = rg.Import("Foam" + cascade, m_oceanCascades[i].foamTexture);

		rg.AddPass("Ocean Spectrum" + cascade)
			.Read(c.h0, RGAccess::NonPixelShaderRead)
			.Write(c.slope)
			.Write(c.displacement)
			.Execute([this, i, c, phaseGroups](RGPassContext& context)
			{
				m_oceanPSO->Dispatch(context.GetCommandListPtr(), context.GetTexture(c.h0), context.GetTexture(c.slope),
					context.GetTexture(c.displacement), static_cast<float>(m_oceanTime), m_oceanPatchSizes[i],
					XMUINT3(phaseGroups, phaseGroups, 1));
			});

		const std::pair<const char*, RGTexture> ffts[] = { { "Displacement", c.displacement }, { "Slope", c.slope } };
		for (const auto& fft : ffts)
		{
			const RGTexture texture = fft.second;
			for (uint32_t direction = 0; direction < 2; ++direction)
			{
				rg.AddPass(std::string("FFT ") + fft.first + (direction == 0 ? " Horizontal" : " Vertical") + cascade)
					.Write(texture)
					.Execute([this, texture, direction](RGPassContext& context)
					{
						m_fftPSO->Dispatch(context.GetCommandListPtr(), context.GetTexture(texture), XMUINT3(OCEAN_SUBRES, 1, 1), direction);
					});
			}
		}

		rg.AddPass("Ocean Permute" + cascade)
			.Write(c.slope)
			.Write(c.displacement)
			.Write(c.foam)
			.Execute([this, c, phaseGroups](RGPassContext& context)
			{
				m_permutePSO->Dispatch(context.GetCommandListPtr(), context.GetTexture(c.slope), context.GetTexture(c.displacement),
					context.GetTexture(c.foam), m_foamParameters, XMUINT3(phaseGroups, phaseGroups, 1));
			});

		// The pixel shader samples slope and foam with mips; the passes above only write mip 0.
		rg.AddPass("Ocean Mips" + cascade)
			.Write(c.slope)
			.Write(c.foam)
			.Execute([this, c, i](RGPassContext& context)
			{
				m_mipChainPSO->DispatchMipChain(context.GetCommandList(), context.GetTexture(c.slope),
					context.GetTexture(c.foam), m_mipChainCounters, i);
			});
	}
	return frame;
}

void OceanSimulation::AddSurfacePass(RenderGraph& rg, const FrameContext& frame, const SimulationFrame& simulation,
	const EnvironmentFrame& env)
{
	// The ocean's vertex shader displaces the plane, its pixel shader shades it: both read the cascades.
	if (simulation.placed)
	{
		const auto& cascades = simulation.cascades;
		auto oceanPass = rg.AddPass("Ocean Surface");
		for (const auto& c : cascades)
		{
			oceanPass.Read(c.displacement).Read(c.slope).Read(c.foam);
		}
		// The plane's geometry, so its vertices and indices can be inspected in the editor (Render Graph > Buffer).
		for (const auto& mesh : m_oceanPlane->GetRootNode()->GetMeshes())
		{
			for (const auto& [slot, vertexBuffer] : mesh->GetVertexBuffers())
			{
				// Captures find resources by name, so every slot gets its own.
				const std::string name = slot == 0 ? "Ocean Plane Vertices" : "Ocean Plane Vertices " + std::to_string(slot);
				oceanPass.Read(rg.Import(name, vertexBuffer, static_cast<uint32_t>(vertexBuffer->GetVertexStride())), RGAccess::VertexBuffer);
			}
			if (const auto indexBuffer = mesh->GetIndexBuffer())
			{
				const uint32_t indexSize = indexBuffer->GetIndexFormat() == DXGI_FORMAT_R16_UINT ? 2 : 4;
				oceanPass.Read(rg.Import("Ocean Plane Indices", indexBuffer, indexSize), RGAccess::IndexBuffer);
			}
		}
		oceanPass
			.Read(env.diffuseIrradiance)
			.Read(env.specularIrradiance)
			.Read(env.brdfLut)
			.RenderTarget(frame.hdrColor)
			.DepthStencil(frame.depth)
			.Execute([this, &camera = frame.camera](RGPassContext& context)
			{
				for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
				{
					m_displacementPSO->SetOceanTextures(m_oceanCascades[i].displacementTexture, m_oceanCascades[i].slopeTexture,
						m_oceanCascades[i].foamTexture, i);
				}
				SceneVisitor oceanVisitor(context.GetCommandList(), camera, *m_displacementPSO, false);
				for (const auto& ocean : m_editor->GetBuiltInObjects("Ocean"))
				{
					ocean->Accept(oceanVisitor);
				}
			});
	}
}

// ── Panel ────────────────────────────────────────────────────────────────────────────────────────────────────────────

void OceanSimulation::DrawPanel(const std::function<void()>& drawObjectLighting)
{
	bool paramsChanged = false;

	auto Slider = [&](const char* label, float* v, float vmin, float vmax, const char* tooltip = nullptr,
					  const char* format = "%.3f", ImGuiSliderFlags flags = 0) -> bool
		{
			bool changed = ImGui::SliderFloat(label, v, vmin, vmax, format, flags);
			if (tooltip && ImGui::IsItemHovered())
				ImGui::SetTooltip("%s", tooltip);
			return ImGui::IsItemDeactivatedAfterEdit();
		};

	auto SectionHeader = [](const char* label, ImVec4 color)
		{
			ImGui::Spacing();
			ImGui::TextColored(color, label);
			ImGui::Separator();
		};

	// ── Wind ──
	if (ImGui::CollapsingHeader("  Wind", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::Indent();
		// Logarithmic: every factor 10 gets a third of the slider, so calm values are fine-grained but storms still reachable.
		paramsChanged |= Slider("Speed (m/s)", &m_jonswapParams.windSpeed, 0.1f, 100.0f, "Wind speed in metres per second",
								"%.2f", ImGuiSliderFlags_Logarithmic);
		paramsChanged |= Slider("Direction (deg)", &m_jonswapParams.windDirection, 0.0f, 360.0f, "Wind direction in degrees");
		paramsChanged |= Slider("Fetch (m)", &m_jonswapParams.fetch, 1000.0f, 1000000.0f, "Distance over which wind acts on the surface",
								"%.0f", ImGuiSliderFlags_Logarithmic);
		ImGui::Unindent();
	}

	// ── Spectrum ──
	if (ImGui::CollapsingHeader("  Spectrum", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::Indent();
		paramsChanged |= Slider("Scale", &m_jonswapParams.scale, 0.0f, 5.0f, "Overall wave amplitude scale");
		paramsChanged |= Slider("Gamma", &m_jonswapParams.gamma, 0.0f, 7.0f, "Peak sharpness of the JONSWAP spectrum");
		paramsChanged |= Slider("Swell", &m_jonswapParams.swell, 0.0f, 1.0f, "Swell influence on wave choppiness");
		paramsChanged |= Slider("Spread Blend", &m_jonswapParams.spreadBlend, 0.0f, 1.0f, "Blend between directional and isotropic spreading");
		paramsChanged |= Slider("Short Wave Fade", &m_jonswapParams.shortWavesFade, 0.0f, 1.0f, "Fade out short high-frequency waves");

		ImGui::Spacing();
		ImGui::TextDisabled("Alpha:      %.6f", m_jonswapParams.alpha);
		ImGui::TextDisabled("Peak Omega: %.4f", m_jonswapParams.peakOmega);
		ImGui::Unindent();
	}

	// ── Lighting ──
	if (ImGui::CollapsingHeader("  Lighting", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::Indent();
		ImGui::ColorEdit4("Ocean Color", &m_displacementPSO->m_oceanRenderParams.oceanrColor.x,
			ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);
		ImGui::ColorEdit4("Scatter Color", &m_displacementPSO->m_oceanRenderParams.scatterColor.x,
			ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);

		ImGui::Spacing();
		Slider("Height Modifier", &m_displacementPSO->m_oceanRenderParams.heightMod, 0.0f, 5.0f, "Vertical scale of SSS wave height proxy");
		Slider("Peak Scatter", &m_displacementPSO->m_oceanRenderParams.peakScatterIntensity, 0.0f, 1.0f, "Subsurface scatter intensity at wave crests");
		Slider("IBL Intensity", &m_displacementPSO->m_oceanRenderParams.IBLIntensity, 0.0f, 1.0f, "Image-based lighting contribution");

		// The app's lines in this section ("Object IBL": the models' pipeline is the app's).
		if (drawObjectLighting)
		{
			drawObjectLighting();
		}
		ImGui::Unindent();
	}

	// ── Foam ──
	if (ImGui::CollapsingHeader("  Foam", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::Indent();
		ImGui::SliderFloat("Decay", &m_foamParameters[0], 0.0f, 2.0f);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("How quickly foam fades, per second (lower = longer lasting)");
		ImGui::SliderFloat("Bias", &m_foamParameters[1], -1.0f, 1.0f);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Foam forms where the Jacobian drops below this, for both crest and trailing foam (higher = more foam)");
		ImGui::SliderFloat("Trailing Intensity", &m_foamParameters[2], 0.0f, 10.0f);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Trailing foam added per second where a wave breaks (crest foam ignores this)");
		ImGui::SliderFloat("Softness", &m_foamParameters[3], 0.01f, 1.0f);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Jacobian range below Bias over which foam forming ramps up (lower = harder onset)");

		auto& params = m_displacementPSO->m_oceanRenderParams;
		ImGui::Spacing();
		ImGui::SliderFloat4("Cascade Weights", &params.foamCascadeWeights.x, 0.0f, 2.0f);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Foam contribution of each cascade (1500 m, 250 m, 17 m, 5 m)");
		ImGui::SliderFloat("Texture Size (m)", &params.foamTextureSize, 0.5f, 30.0f);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Metres covered by one repeat of the foam texture (assets/ocean/foam.png)");
		ImGui::SliderFloat("Sharpness", &params.foamSharpness, 1.0f, 20.0f);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("How hard the edge between foam and water is");
		ImGui::SliderFloat("Albedo", &params.foamAlbedo, 0.0f, 1.0f);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Foam reflectance (real foam is about 0.8-0.9)");
		int debugView = static_cast<int>(params.foamDebugView);
		if (ImGui::Combo("Debug View", &debugView, "Off\0Foam amount\0Foam coverage\0Crest foam only\0"))
		{
			params.foamDebugView = static_cast<float>(debugView);
		}
		ImGui::Unindent();
	}

	if (paramsChanged)
	{
		RegenerateSpectrum();
	}
}

// ── Presets ──────────────────────────────────────────────────────────────────────────────────────────────────────────

void OceanSimulation::CapturePreset(OceanPreset& preset) const
{
	const auto& params = m_displacementPSO->m_oceanRenderParams;

	preset.windSpeed = m_jonswapParams.windSpeed;
	preset.windDirection = m_jonswapParams.windDirection;
	preset.fetch = m_jonswapParams.fetch;
	preset.scale = m_jonswapParams.scale;
	preset.gamma = m_jonswapParams.gamma;
	preset.swell = m_jonswapParams.swell;
	preset.spreadBlend = m_jonswapParams.spreadBlend;
	preset.shortWavesFade = m_jonswapParams.shortWavesFade;

	preset.oceanColor = params.oceanrColor;
	preset.scatterColor = params.scatterColor;
	preset.heightMod = params.heightMod;
	preset.peakScatterIntensity = params.peakScatterIntensity;
	preset.IBLIntensity = params.IBLIntensity;

	preset.foamDecay = m_foamParameters[0];
	preset.foamBias = m_foamParameters[1];
	preset.foamTrailingIntensity = m_foamParameters[2];
	preset.foamSoftness = m_foamParameters[3];
	preset.foamCascadeWeights = params.foamCascadeWeights;
	preset.foamTextureSize = params.foamTextureSize;
	preset.foamSharpness = params.foamSharpness;
	preset.foamAlbedo = params.foamAlbedo;
}

void OceanSimulation::ApplyPreset(const OceanPreset& preset)
{
	auto& params = m_displacementPSO->m_oceanRenderParams;

	m_jonswapParams.windSpeed = preset.windSpeed;
	m_jonswapParams.windDirection = preset.windDirection;
	m_jonswapParams.fetch = preset.fetch;
	m_jonswapParams.scale = preset.scale;
	m_jonswapParams.gamma = preset.gamma;
	m_jonswapParams.swell = preset.swell;
	m_jonswapParams.spreadBlend = preset.spreadBlend;
	m_jonswapParams.shortWavesFade = preset.shortWavesFade;

	params.oceanrColor = preset.oceanColor;
	params.scatterColor = preset.scatterColor;
	params.heightMod = preset.heightMod;
	params.peakScatterIntensity = preset.peakScatterIntensity;
	params.IBLIntensity = preset.IBLIntensity;

	m_foamParameters[0] = preset.foamDecay;
	m_foamParameters[1] = preset.foamBias;
	m_foamParameters[2] = preset.foamTrailingIntensity;
	m_foamParameters[3] = preset.foamSoftness;
	params.foamCascadeWeights = preset.foamCascadeWeights;
	params.foamTextureSize = preset.foamTextureSize;
	params.foamSharpness = preset.foamSharpness;
	params.foamAlbedo = preset.foamAlbedo;

	// The wind and spectrum parameters only take effect in a new H0, like when their sliders are released.
	RegenerateSpectrum();
}

}
