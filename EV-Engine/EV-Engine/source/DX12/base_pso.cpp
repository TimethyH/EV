#include "DX12/dx12_includes.h"

#include "DX12/base_pso.h"

#include "core/application.h"

using namespace EV;

void BasePSO::LoadShaders(const std::wstring& vertexPath, const std::wstring& pixelPath)
{
    auto& app = Application::Get();
    SetShaders(app.LoadShader(vertexPath), app.LoadShader(pixelPath));
}

void BasePSO::SetShaders(std::shared_ptr<Shader> vertexShader, std::shared_ptr<Shader> pixelShader)
{
    m_vertexShader = std::move(vertexShader);
    m_pixelShader = std::move(pixelShader);
    m_pipelineShaders = PipelineShaders({ m_vertexShader, m_pixelShader });
}

void BasePSO::UpdatePipelineState()
{
    m_pipelineShaders.Update([this]() { CreatePipelineState(); });
}
