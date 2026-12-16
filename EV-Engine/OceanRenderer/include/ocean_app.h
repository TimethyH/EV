#pragma once

#include "DirectXMath.h"
#include "core/camera.h"
#include "core/game.h"
#include "core/window.h"
#include "DX12/render_graph.h"
#include "DX12/render_target.h"
#include "systems/camera_controller.h"
#include "systems/environment.h"
#include "systems/path_tracer.h"
#include "systems/physical_sky.h"
#include "systems/raytracing_scene.h"
#include "systems/sun.h"
#include "ocean_presets.h"
#include "ocean_simulation.h"

#define CAMERA_NEAR_PLANE 0.1f    // metres; keep small for close-ups (depth precision depends mostly on this)
#define CAMERA_FAR_PLANE 3000.0f  // metres: past the ocean's corners (724 m) + room to fly

class RcToy;
class VolumetricFog;
class UpdateEventArgs;
class KeyEventArgs;
class MouseMotionEventArgs;
class MouseWheelEventArgs;
class ResizeEventArgs;

namespace EV
{
	class OceanPSO;
	class SDRPSO;
	class ShaderResourceView;
	class GUI;
	class SwapChain;
	class PipelineStateObject;
	struct DirectionalLight;
	struct PointLight;
	class EffectPSO;
	class Scene;
	class Game;
	class CommandList;
	class RootSignature;
	class Editor;
	class Texture;
	class Shader;
	class PipelineShaders;
	class ComputePSO;
}

namespace EV
{

class OceanApp : public EV::Game
{
public:
	using super = EV::Game;
	OceanApp(const std::wstring& name, uint32_t width, uint32_t height, bool bVSync = false);
	virtual ~OceanApp();
	void OnDPIScaleChanged(DPIScaleEventArgs& e);
	bool LoadContent() override;
	void UnloadContent() override;

	// Ocean presets (the list, file and panel block: OceanPresets). A preset to and from the ocean, sky and sun.
	OceanPreset CaptureOceanPreset(const std::string& name) const;
	void ApplyOceanPreset(const OceanPreset& preset);

protected:
	void OnUpdate(UpdateEventArgs& e) override;
	void OnRender() override;
	void OnGUI(const std::shared_ptr<EV::CommandList>& commandList, const EV::RenderTarget& renderTarget);
	// Declare the frame (ocean simulation, scene, tonemapping) in the render graph and record it.
	void RecordRenderGraph(const std::shared_ptr<EV::CommandList>& commandList);
	void DrawMenu();
	void DrawOceanParameters();
	void DrawLightParameters();
	// "Path Tracing" panel: toggle, greyed out with the reason when RenderCaps says no.
	void DrawPathTracingPanel();
	void ResizeViewport(uint32_t width, uint32_t height);
	void OnKeyPress(KeyEventArgs& e) override;
	void OnKeyRelease(KeyEventArgs& e) override;
	void OnMouseMove(MouseMotionEventArgs& e) override;
	void OnMouseWheel(MouseWheelEventArgs& e) override;
	void OnResize(ResizeEventArgs& e) override;

private:
	EV::RaytracingScene m_rtScene; // BLAS cache, instances, TLAS (systems/raytracing_scene.h)
	EV::OceanSimulation m_oceanSimulation; // the waves, the built-in "Ocean" object, its surface pass (ocean_simulation.h)

	// ImGUI
	bool m_toggleFullscreen = false; // Applied at the start of the next OnRender.
	double m_FPS;
	bool m_showOceanParams = true;
	bool m_showLightParams = true;
	bool m_showPathTracingPanel = true;
	bool m_showSkyPanel = true; // the physical sky's lines (systems/physical_sky.cpp)
	bool m_showFogPanel = true; // the volumetric fog's lines (fog.cpp)
	// RC-0, the 2D radiance cascades toy (GI track): its own "RC-0" panel and render-graph passes.
	bool m_showRcToyPanel = true;
	uint32_t m_guiFrameCount = 0; // first OnGUI calls (stops at 2): selects the "Path Tracing" tab once at startup
	std::shared_ptr<RcToy> m_rcToy;

	EV::Camera m_camera;                      // EffectPSO / OceanPSO / the editor keep a reference to it
	EV::CameraController m_cameraController; // WASD, mouse look, speed, R (systems/camera_controller.h)

	std::vector<EV::PointLight> m_pointLights;             // one black light: pixel.hlsl reads PointLights[0] (OnUpdate)
	EV::Sun m_sun; // the directional light, time of day, the sun disk (systems/sun.h)
	EV::Environment m_environment; // skybox cube, image based lighting, importance map, Skybox pass (systems/environment.h)
	EV::PhysicalSky m_physicalSky; // sky LUTs, raster sky, aerial perspective, panorama bake (systems/physical_sky.h)
	EV::PathTracer m_pathTracer; // PT Debug + the path tracer, its point lights + accumulation (systems/path_tracer.h)

	uint32_t m_width;
	uint32_t m_height;

	bool m_contentLoaded = false;
	bool m_vSync = false;


	std::shared_ptr<EV::Window> m_pWindow = nullptr;
	std::shared_ptr<EV::SwapChain> m_swapChain = nullptr;
	std::shared_ptr<EV::GUI> m_GUI = nullptr;
	std::unique_ptr<EV::Editor> m_editor;
	EV::RenderGraph m_renderGraph;

	// The tonemapped scene shown in the editor's Scene panel, sized to that panel.
	std::shared_ptr<EV::Texture> m_viewportTexture;
	uint32_t m_viewportWidth = 1;
	uint32_t m_viewportHeight = 1;

	std::shared_ptr<EV::EffectPSO> m_unlitPSO;
	std::shared_ptr<SDRPSO> m_sdrPSO;
	int  m_sceneView = 0;                          // what Tonemap shows: SceneView in ocean_app.cpp (raster / PT Debug / path tracer)

	// FOG-1a: volumetric fog (fog.h). Its settings, textures and passes live in the class.
	std::shared_ptr<VolumetricFog> m_volumetricFog;

	// Built-in presets first, then the user's; the "Presets" block of the Ocean Parameters panel.
	OceanPresets m_presets;

};

}