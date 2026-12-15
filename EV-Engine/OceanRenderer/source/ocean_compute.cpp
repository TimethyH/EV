#include "ocean_compute.h"

#include <cassert>

#include "DX12/command_list.h"

// TODO: make more clear which dispatch belongs to which pass since they are all different anyway
void OceanCompute::Dispatch(std::shared_ptr<CommandList> commandList, const std::shared_ptr<Texture>& inputTexture, std::shared_ptr<Texture> slopeTexture, std::shared_ptr<Texture> displacementTexture, float totalTime, float patchSize, DirectX::XMUINT3 dispatchDimension)
{
    SetPipelineState(*commandList);

    // Bind H0
    commandList->SetShaderResourceView(RootParameters::ReadTextures, 0, inputTexture,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    // Bind Phase UAV
    commandList->SetUnorderedAccessView(RootParameters::WriteTextures, 0, slopeTexture, 0);
    commandList->SetUnorderedAccessView(RootParameters::WriteTextures, 1, displacementTexture, 0);
    // Set Time
    struct constants
    {
        float time;
        float patchSize;
    }cbv;

    cbv.time = totalTime;
    cbv.patchSize = patchSize;
    commandList->SetCompute32BitConstants(RootParameters::Constants, 2, &cbv);

    commandList->Dispatch(dispatchDimension.x, dispatchDimension.y, dispatchDimension.z);

}

void OceanCompute::Dispatch(std::shared_ptr<CommandList> commandList, const std::shared_ptr<Texture>& RWTexture, DirectX::XMUINT3 dispatchDimension, uint32_t columnPhase)
{
    SetPipelineState(*commandList);

    // Bind Phase UAV
    commandList->SetUnorderedAccessView(0, 0, RWTexture, 0);
    // Set Time
    commandList->SetCompute32BitConstants(1, 1, &columnPhase);

    commandList->Dispatch(dispatchDimension.x, dispatchDimension.y, dispatchDimension.z);

}

void OceanCompute::Dispatch(std::shared_ptr<CommandList> commandList, const std::shared_ptr<Texture>& RWSlopeTexture, const std::shared_ptr<Texture>& RWDisplacementTexture, const std::shared_ptr<Texture>& foamTexture, std::vector<float> foamData, DirectX::XMUINT3 dispatchDimension)
{
    SetPipelineState(*commandList);

    // Bind Phase UAV
    commandList->SetUnorderedAccessView(0, 0, RWDisplacementTexture, 0);
    commandList->SetUnorderedAccessView(0, 1, RWSlopeTexture, 0);
    commandList->SetUnorderedAccessView(0, 2, foamTexture, 0);

    commandList->SetCompute32BitConstants(1, foamData.size(), foamData.data());
    commandList->Dispatch(dispatchDimension.x, dispatchDimension.y, dispatchDimension.z);

}

void OceanCompute::DispatchMipChain(CommandList& commandList, const std::shared_ptr<Texture>& slopeTexture,
    const std::shared_ptr<Texture>& foamTexture, const std::shared_ptr<Buffer>& counters, uint32_t cascade)
{
    assert(slopeTexture->GetD3D12ResourceDesc().MipLevels == MipChainLevels);
    assert(foamTexture->GetD3D12ResourceDesc().MipLevels == MipChainLevels);

    SetPipelineState(commandList);

    // u0-u9 slope mips, u10-u19 foam mips, u20 counter.
    for (uint32_t mip = 0; mip < MipChainLevels; ++mip)
    {
        commandList.SetUnorderedAccessView(0, mip, slopeTexture, mip);
        commandList.SetUnorderedAccessView(0, MipChainLevels + mip, foamTexture, mip);
    }

    commandList.SetUnorderedAccessView(1, counters, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, cascade * sizeof(uint32_t));

    // 64x64 texels per group.
    commandList.Dispatch(8, 8, 1);
}
