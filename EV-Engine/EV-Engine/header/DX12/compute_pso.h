#pragma once
#include <d3d12.h>
#include <memory>
#include <string>

#include "DX12/shader.h"

struct CD3DX12_ROOT_PARAMETER1;

namespace EV
{
	class PipelineStateObject;
	class RootSignature;
	class CommandList;

	// A compute shader with its own root signature (refactor step 1: was OceanCompute in OceanRenderer; the ocean's
	// Dispatch helpers stayed there as OceanCompute, ocean_compute.h). Bind it with SetPipelineState, then set the
	// root parameters and dispatch through the command list.
	class ComputePSO
	{
	public:
		ComputePSO(const std::wstring& computePath, CD3DX12_ROOT_PARAMETER1* rootParams, uint32_t numRootParams);
		// From a shader that is already loaded, e.g. ShaderLibrary::LoadSource (runtime-compiled engine shaders, M2).
		ComputePSO(std::shared_ptr<Shader> computeShader, CD3DX12_ROOT_PARAMETER1* rootParams, uint32_t numRootParams,
			const D3D12_STATIC_SAMPLER_DESC* staticSamplers = nullptr, uint32_t numStaticSamplers = 0);
		virtual ~ComputePSO() = default;

		// Binds the pipeline state and root signature, after creating the pipeline state again if the shader was recompiled.
		// Public for callers with their own bindings (RcToy).
		void SetPipelineState(CommandList& commandList);

	private:
		void CreatePipelineState();

		std::shared_ptr<Shader> m_computeShader;
		PipelineShaders m_pipelineShaders;
		std::shared_ptr<RootSignature> m_rootSignature;
		std::shared_ptr<PipelineStateObject> m_pipelineStateObject;
	};
}
