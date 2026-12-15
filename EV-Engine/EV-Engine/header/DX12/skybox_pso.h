#pragma once
#include <memory>
#include <string>

#include "base_pso.h"
#include "DX12/shader_resource_view.h"


namespace EV
{
	
	class SkyboxPSO : public BasePSO
	{
		public:
		
		SkyboxPSO(std::shared_ptr<Shader> vertexShader, std::shared_ptr<Shader> pixelShader);

		void Apply(CommandList& commandList) override;
		void SetMaterial(const std::shared_ptr<Material>& material) override;
		void XM_CALLCONV SetProjectionMatrix(DirectX::FXMMATRIX proj) override;
		void XM_CALLCONV SetViewMatrix(DirectX::FXMMATRIX view) override;
		void XM_CALLCONV SetWorldMatrix(DirectX::FXMMATRIX world) override;
		void SetSkyboxSRV(std::shared_ptr<ShaderResourceView> skyTexture);

		
	private:
		void CreatePipelineState() override;

		std::shared_ptr<ShaderResourceView> m_skyboxSRV = nullptr;
	};
}
