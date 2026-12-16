// FOG-r: volumetric fog (see fog.h).
#include "fog.h"

#include "core/EV.h"

// The froxel grid: 8 x 8 pixel froxels at 1080p, 64 distance slices (TLOU2's default grid). The fog shaders will
// hold a copy: keep both the same.
constexpr uint32_t g_fogGridWidth = 240;
constexpr uint32_t g_fogGridHeight = 135;
constexpr uint32_t g_fogSlices = 64;

using namespace EV;

void VolumetricFog::Initialize()
{
    CD3DX12_RESOURCE_DESC textureDesc = CD3DX12_RESOURCE_DESC::Tex3D(DXGI_FORMAT_R16G16B16A16_FLOAT, g_fogGridWidth, g_fogGridHeight, g_fogSlices, 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    m_scatteredFog = Application::Get().CreateTexture(textureDesc);
    m_integratedFog = Application::Get().CreateTexture(textureDesc);

    m_scatteredFog->SetName(L"Fog Scattered Texture");
    m_integratedFog->SetName(L"Fog Integrated Texture");
}

void VolumetricFog::AddPasses(EV::RenderGraph& rg)
{
}

// The Fog panel's lines (OceanApp::LoadContent registers the panel with AddPanel and calls this).
void VolumetricFog::DrawPanel()
{
    ImGui::Checkbox("Fog", &m_enabled);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Volumetric fog (froxel volume) on the raster image. Raster only.");
    ImGui::BeginDisabled(!m_enabled);
    ImGui::SliderFloat("Fog density", &m_density, 0.0f, 0.1f, "%.3f /m");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("sigma_t: light lost per metre. 0.02 = 18 %% gone over 10 m, 63 %% over 50 m.");
    ImGui::SliderFloat("Fog range", &m_range, 10.0f, 300.0f, "%.0f m");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("How far the 64 slices reach. Past it (and in front of the sky) the fog stops.");
    ImGui::ColorEdit3("Fog albedo", m_albedo);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("sigma_s / sigma_t per color. White = fog that only scatters; darker = it also absorbs (smoke).");
    ImGui::EndDisabled();
}

void VolumetricFog::Release()
{
    m_scatteredFog.reset();
    m_integratedFog.reset();
}
