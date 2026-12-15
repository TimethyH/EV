#pragma once
#include <DirectXMath.h>
#include <memory>
#include <vector>

#include "DX12/compute_pso.h"
#include "resources/texture.h"

namespace EV
{
	class CommandList;
	class Buffer;
}

using namespace EV;

// The ocean simulation's compute passes: EV::ComputePSO + the ocean's Dispatch helpers (refactor step 1: the generic
// part of the old OceanCompute moved into the engine as ComputePSO; these helpers move into OceanSimulation in step 8).
class OceanCompute : public EV::ComputePSO
{
public:
    using ComputePSO::ComputePSO;

    void Dispatch(std::shared_ptr<CommandList> commandList, const std::shared_ptr<Texture>& inputTexture, std::shared_ptr<Texture> slopeTexture, std::shared_ptr<Texture> displacementTexture, float totalTime, float patchSize, DirectX::XMUINT3 dispatchDimension);
    void Dispatch(std::shared_ptr<CommandList> commandList, const std::shared_ptr<Texture>& RWTexture, DirectX::XMUINT3 dispatchDimension, uint32_t columnPhase);
    void Dispatch(std::shared_ptr<CommandList> commandList, const std::shared_ptr<Texture>& RWSlopeTexture, const std::shared_ptr<Texture>& RWDisplacementTexture, const std::shared_ptr<Texture>& foamTexture, std::vector<float> foamData, DirectX::XMUINT3 dispatchDimension);

    // Mips 1-9 of a cascade's 512x512 slope and foam textures in one dispatch. counters: one uint per cascade, 0
    // between dispatches (the shader resets it).
    void DispatchMipChain(CommandList& commandList, const std::shared_ptr<Texture>& slopeTexture,
        const std::shared_ptr<Texture>& foamTexture, const std::shared_ptr<Buffer>& counters, uint32_t cascade);
    static constexpr uint32_t MipChainLevels = 10;

    enum RootParameters
    {
        ReadTextures,
        WriteTextures,
        Constants,
        NumRootParameters
    };
};
