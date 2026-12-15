#include "DX12/dx12_includes.h"

#include "DX12/compute_pso.h"

#include <d3dx12.h>

#include "core/application.h"
#include "DX12/command_list.h"
#include "DX12/root_signature.h"

using namespace EV;

ComputePSO::ComputePSO(const std::wstring& computePath, CD3DX12_ROOT_PARAMETER1* rootParams, uint32_t numRootParams)
    // Load the compute shader. It is recompiled when its source is saved.
    : ComputePSO(Application::Get().LoadShader(computePath), rootParams, numRootParams)
{
}

ComputePSO::ComputePSO(std::shared_ptr<Shader> computeShader, CD3DX12_ROOT_PARAMETER1* rootParams, uint32_t numRootParams,
    const D3D12_STATIC_SAMPLER_DESC* staticSamplers, uint32_t numStaticSamplers)
{
    m_computeShader = std::move(computeShader);
    m_pipelineShaders = PipelineShaders({ m_computeShader });

    D3D12_ROOT_SIGNATURE_FLAGS computeFlags =
        D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;


    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDescription;
	rootSignatureDescription.Init_1_1(numRootParams, rootParams, numStaticSamplers, staticSamplers, computeFlags);

    m_rootSignature = Application::Get().CreateRootSignature(rootSignatureDescription.Desc_1_1);

    CreatePipelineState();
}

void ComputePSO::CreatePipelineState()
{
    struct PipelineStateStream
    {
        CD3DX12_PIPELINE_STATE_STREAM_ROOT_SIGNATURE        pRootSignature;
        CD3DX12_PIPELINE_STATE_STREAM_CS                    CS;
    } pipelineStateStream;

    pipelineStateStream.pRootSignature = m_rootSignature->GetRootSignature().Get();
    pipelineStateStream.CS = m_computeShader->GetBytecode();

    m_pipelineStateObject = Application::Get().CreatePipelineStateObject(pipelineStateStream);
}

void ComputePSO::SetPipelineState(CommandList& commandList)
{
    // Create the pipeline state again if the shader was recompiled.
    m_pipelineShaders.Update([this]() { CreatePipelineState(); });

    commandList.SetPipelineState(m_pipelineStateObject);
    commandList.SetComputeRootSignature(m_rootSignature);
}
