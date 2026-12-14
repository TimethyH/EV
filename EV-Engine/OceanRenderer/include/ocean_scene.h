#pragma once
#include <future>


#include "DirectXMath.h"
#include "core/camera.h"
#include "core/game.h"
#include "core/window.h"
#include "DX12/render_graph.h"
#include "DX12/render_target.h"
#include "raytracing/acceleration_structure.h"
#include "raytracing/raytracing_scene_visitor.h"
#include "sun_position.h"
#include <complex>

#define OCEAN_SUBRES 512
#define OCEAN_PLANE_SIZE 1024.0f
#define CAMERA_NEAR_PLANE 0.1f    // metres; keep small for close-ups (depth precision depends mostly on this)
#define CAMERA_FAR_PLANE 3000.0f  // metres: past the ocean's corners (724 m) + room to fly
#define OCEAN_DEPTH 20.0f

class ConvolutionCompute;
class OceanCompute;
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
	class SkyboxPSO;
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
}

// struct DirectionalLight;
// struct SpotLight;
// struct PointLight;
// class EffectPSO;
// class PipelineStateObject;
// class Scene;
// class GUI;
// class SwapChain;

namespace EV
{

// Everything the Ocean Parameters panel tunes, plus the skybox and the sun: applying a preset reproduces the whole look.
// Built-in presets are made in code; the user's are saved to presets/ocean_presets.json (see ocean_scene.cpp).
struct OceanPreset
{
	std::string name;
	bool builtIn = false;

	// Wind and spectrum (Ocean::JonswapParameters).
	float windSpeed = 0.0f;     // m/s
	float windDirection = 0.0f; // degrees
	float fetch = 0.0f;         // m
	float scale = 0.0f;
	float gamma = 0.0f;
	float swell = 0.0f;
	float spreadBlend = 0.0f;
	float shortWavesFade = 0.0f;

	// Lighting (OceanPSO::OceanRenderParams).
	DirectX::XMFLOAT4 oceanColor = {};
	DirectX::XMFLOAT4 scatterColor = {};
	float heightMod = 0.0f;
	float peakScatterIntensity = 0.0f;
	float IBLIntensity = 0.0f;

	// Foam (Ocean::m_foamParameters and OceanPSO::OceanRenderParams).
	float foamDecay = 0.0f;
	float foamBias = 0.0f;
	float foamTrailingIntensity = 0.0f;
	float foamSoftness = 0.0f;
	DirectX::XMFLOAT4 foamCascadeWeights = {};
	float foamTextureSize = 0.0f;
	float foamSharpness = 0.0f;
	float foamAlbedo = 0.0f;

	// HDR panorama for the skybox and image based lighting, relative to the working directory.
	std::string skybox;
	// The sun (directional light 0, Light Parameters panel), placed where the skybox has its sun. It shines from
	// sunPosition towards the origin.
	DirectX::XMFLOAT3 sunPosition = {};
	DirectX::XMFLOAT4 sunColor = {};
};

class Ocean : public EV::Game
{
public:
	using super = EV::Game;
	Ocean(const std::wstring& name, uint32_t width, uint32_t height, bool bVSync = false);
	virtual ~Ocean();
	void OnDPIScaleChanged(DPIScaleEventArgs& e);
	bool LoadContent() override;
	void UnloadContent() override;

	float InitPhillipsSpectrum(DirectX::XMFLOAT2 k, DirectX::XMFLOAT2 windDir, float windSpeed, float A = 0.05f);
	float DirectionSpectrum(float theta, float omega);
	float ShortWavesFade(float kLength);
	void GenerateH0(std::shared_ptr<CommandList> commandList, UINT cascade);
	float GaussianRandom();
	float JONSWAP(float omega);

	float JonswapAlpha(float fetch, float windSpeed);
	float JonswapPeakFequency(float fetch, float windSpeed);
	void UpdateSpectrumParameters();
	// Derive alpha, peak omega and the angle from the wind parameters and build H0 again for every cascade.
	void RegenerateSpectrum();

	// Ocean presets.
	OceanPreset CaptureOceanPreset(const std::string& name) const;
	void ApplyOceanPreset(const OceanPreset& preset);
	void LoadOceanPresets();
	void SaveOceanPresets();

	// An HDR panorama (start-up, or dropped into the editor) becomes the environment, unless the physical sky is it.
	void SetEnvironment(const std::shared_ptr<Texture>& panorama);
	// What one environment build makes from a panorama: the skybox cube + the image based lighting maps.
	struct EnvironmentMaps
	{
		std::shared_ptr<Texture> panorama;
		std::shared_ptr<Texture> cubemap;
		std::shared_ptr<Texture> diffuseIrradiance;
		std::shared_ptr<Texture> specularIrradiance;
		std::shared_ptr<EV::ShaderResourceView> cubemapSRV;
		std::shared_ptr<EV::ShaderResourceView> diffuseSRV;
		std::shared_ptr<EV::ShaderResourceView> specularSRV;
	};
	// Build the skybox cubemap, image based lighting and (next frame) the importance map from a panorama, waiting for
	// the GPU (HDR files, unticking "Physical sky", IBL shader reload). generateMips: fill its mip chain first.
	void BuildEnvironment(const std::shared_ptr<Texture>& panorama, bool generateMips);
	// Fix B: record + submit a build on the compute queue without waiting; returns its compute fence value.
	// maps: empty = new textures (HDR files), filled = rewrite them (phase 2: the physical sky's persistent sets).
	uint64_t StartEnvironmentBuild(const std::shared_ptr<Texture>& panorama, bool generateMips, EnvironmentMaps& maps);
	// Make finished maps the environment (skybox, IBL PSOs, importance map rebuilt by the next "Env Importance" pass).
	void ApplyEnvironment(const EnvironmentMaps& maps);
	// SKY-4: starts a build from last frame's bake, swaps it in once its fence completes (fix B: no CPU waits);
	// unticking "Physical sky" brings the HDR file back.
	void UpdatePhysicalSkyEnvironment();
	// Compute the BRDF lookup table of the image based lighting.
	void CreateBRDFLUT();
	// The image based lighting is computed once per environment. Compute it again when one of its shaders was hot reloaded.
	void UpdateImageBasedLighting();

protected:
	void OnUpdate(UpdateEventArgs& e) override;
	void OnRender() override;
	void OnGUI(const std::shared_ptr<EV::CommandList>& commandList, const EV::RenderTarget& renderTarget);
	// Declare the frame (ocean simulation, scene, tonemapping) in the render graph and record it.
	void RecordRenderGraph(const std::shared_ptr<EV::CommandList>& commandList);
	void DrawMenu();
	void DrawOceanParameters();
	void DrawOceanPresets();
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
	/// <summary>
	/// Gets the file path of the currently running executable.
	/// </summary>
	/// <returns>A wide string containing the full path to the running executable.</returns>
	static std::wstring GetModulePath();
	bool LoadingProgress(float loadingProgress);
	bool LoadScene(const std::wstring& sceneFile);

	std::shared_ptr<EV::Scene> m_cubeMesh;

	std::shared_ptr<EV::Scene> m_scene;
	EV::BlasCache m_blasCache;              // M1 task 3: one BLAS per mesh
	std::vector<D3D12_RAYTRACING_INSTANCE_DESC> m_rtInstances;     // per frame, input of the TLAS
	std::vector<EV::RaytracingInstanceInfo>     m_rtInstanceTable; // InstanceID gives the mesh + material
	uint32_t m_rtInstancesFound = 0; // meshes in the scene this frame, before the cap at g_maxRtInstances
	EV::Tlas m_tlas;                                               // rebuilt every frame
	EV::TlasBuild m_tlasBuild;                                     // recorded by the "Build TLAS" pass
	std::vector<EV::BlasBuild> m_blasBuilds;                       // this frame's new BLASes, "Build BLASes" pass
	std::shared_ptr<EV::Scene> m_chessboard;
	std::shared_ptr<EV::Scene> m_boat;

	std::shared_ptr<EV::Scene> m_oceanPlane;
	std::shared_ptr<EV::Scene> m_skybox;

	// ImGUI
	std::atomic_bool  m_isLoading;
	bool m_cancelLoading;
	std::string m_loadingText;
	float m_loadingProgress;
	bool m_showControls = false;
	bool m_toggleFullscreen = false; // Applied at the start of the next OnRender.
	double m_FPS;
	bool m_showOceanParams = true;
	bool m_showLightParams = true;
	bool m_showPathTracingPanel = true;
	// Not read yet (M2/M3). Must stay false when RenderCaps::SupportsPathTracing() is false.
	bool m_pathTracingEnabled = false;
	// RC-0, the 2D radiance cascades toy (GI track): its own "RC-0" panel and render-graph passes.
	bool m_showRcToyPanel = true;
	uint32_t m_guiFrameCount = 0; // first OnGUI calls (stops at 2): selects the "Path Tracing" tab once at startup
	bool m_spectrumDirty = false; // the spectrum changed while no ocean was placed: rebuild H0 when one is
	std::shared_ptr<RcToy> m_rcToy;

	// TODO: add textures
	std::shared_ptr<EV::Texture> m_defaultTexture;

	std::shared_ptr<EV::RootSignature> m_rootSignature = nullptr;

	std::shared_ptr<EV::PipelineStateObject> m_pipelineState;

	static EV::Camera m_camera;

	struct alignas(16) CameraData
	{
		DirectX::XMVECTOR m_initialPosition;
		DirectX::XMVECTOR m_initialRotation;
	};
	CameraData* m_pAlignedCameraData;

	std::vector<EV::PointLight> m_pointLights;
	// std::vector<SpotLight>  m_spotLights;
	std::vector<EV::DirectionalLight> m_directionalLights;

	// Camera Controls
	float m_forward;
	float m_backward;
	float m_left;
	float m_right;
	float m_up;
	float m_down;

	float m_pitch;
	float m_yaw;

	uint32_t m_width;
	uint32_t m_height;


	// void TransitionResource(Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList2> pCommandList, Microsoft::WRL::ComPtr<ID3D12Resource> pResource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
	// void ClearRTV(Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList2> pCommandList, D3D12_CPU_DESCRIPTOR_HANDLE RTV, FLOAT* clearColor);
	// void ClearDepth(Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList2> pCommandList, D3D12_CPU_DESCRIPTOR_HANDLE DSV, FLOAT depth = 1.0f);
	// // Create GPU buffer
	// void UpdateBufferResource(Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList2> pCommandList, ID3D12Resource** pDestination, ID3D12Resource** pIntermediate, size_t numElements, size_t elementSize, const void* pBufferData, D3D12_RESOURCE_FLAGS = D3D12_RESOURCE_FLAG_NONE);
	// void ResizeDepthBuffer(uint32_t width, uint32_t height);

	uint64_t m_fenceValues[EV::Window::BufferCount] = {};

	Microsoft::WRL::ComPtr<ID3D12Resource> m_vertexBuffer = nullptr;
	D3D12_VERTEX_BUFFER_VIEW m_vertexBufferView = {};

	Microsoft::WRL::ComPtr<ID3D12Resource> m_indexBuffer = nullptr;
	D3D12_INDEX_BUFFER_VIEW m_indexBufferView = {};

	Microsoft::WRL::ComPtr<ID3D12Resource> m_depthBuffer = nullptr;
	Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_depthDescriptorHeap = {};

	// Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature = {};
	// Microsoft::WRL::ComPtr<ID3D12PipelineState> m_pipelineState = {};


	// float m_fov = 0.0f;
	// DirectX::XMMATRIX m_model = {};
	// DirectX::XMMATRIX m_view = {};
	// DirectX::XMMATRIX m_projection = {};

	bool m_contentLoaded = false;
	bool m_shift = false;
	bool m_vSync = false;
	float m_cameraSpeed = 16.0f;             // m/s for WASD/QE (Shift = 4×); Ctrl + scroll changes it
	double m_cameraSpeedChangedTime = -10.0; // ImGui time of the last change: shows the speed for a moment


	std::shared_ptr<EV::Window> m_pWindow = nullptr;
	std::shared_ptr<EV::SwapChain> m_swapChain = nullptr;
	std::shared_ptr<EV::GUI> m_GUI = nullptr;
	std::unique_ptr<EV::Editor> m_editor;
	EV::RenderGraph m_renderGraph;
	double m_oceanTime = 0.0;

	// The tonemapped scene shown in the editor's Scene panel, sized to that panel.
	std::shared_ptr<EV::Texture> m_viewportTexture;
	uint32_t m_viewportWidth = 1;
	uint32_t m_viewportHeight = 1;

	std::shared_ptr<EV::EffectPSO> m_unlitPSO;
	std::shared_ptr<OceanPSO> m_displacementPSO;
	std::shared_ptr<SkyboxPSO> m_skyboxPSO;
	std::shared_ptr<SDRPSO> m_sdrPSO;
	std::shared_ptr<OceanCompute> m_oceanPSO;
	std::shared_ptr<OceanCompute> m_fftPSO;
	std::shared_ptr<OceanCompute> m_permutePSO;
	std::shared_ptr<OceanCompute> m_mipChainPSO;   // ocean_mips.hlsl
	std::shared_ptr<OceanCompute> m_ptDebugPSO;    // M2: engine pt_debug.hlsl, compiled at runtime (no .cso)
	int  m_ptDebugView = 1;                        // pt_debug.hlsl ViewMode (Path Tracing panel)
	std::shared_ptr<EV::ShaderResourceView> m_ptNullBufferSrv; // fills unused instance slots in PT Debug's SRV tables
	std::shared_ptr<EV::ShaderResourceView> m_ptNullTextureSrv; // S0 1b: fills MaterialTextures slots without a texture
	int  m_sceneView = 0;                          // what Tonemap shows: SceneView in ocean_scene.cpp (raster / PT Debug / path tracer)

	// M3 path tracer (path_tracer.hlsl): same root signature as PT Debug, its own output.
	std::shared_ptr<OceanCompute> m_pathTracerPSO;
	std::shared_ptr<EV::Texture>  m_ptAccumulation;   // RGBA32F running average, Scene panel size, lives across frames
	uint32_t m_ptSampleCount = 0;                     // samples in m_ptAccumulation; 0 = start over
	uint32_t m_ptFrameIndex = 0;                      // +1 every frame (random seeds)
	uint32_t m_ptEmissiveLightCount = 0;              // M3 4a: instances in the emissive light list (panel)
	uint32_t m_ptEmissiveTriangleCount = 0;           // M3 4a: their triangles together (panel)
	bool     m_ptResetRequested = true;               // set by resize / the Reset button; read once per frame

	// M3 5d: the sun disk (D17), Path Tracing panel. Direction + color: m_directionalLights[0].
	bool  m_ptSunEnabled = true;
	float m_ptSunRadiusDegrees = 0.2666f; // angular RADIUS (the real sun is ≈ 0.53° wide)
	float m_ptSunIrradiance = 5.0f;       // E facing the sun, per unit of the light's color
	// The 8 floats of the shader's Sun* constants (direction, cos θ_max, radiance, padding).
	void GetPtSunConstants(float sun[8]) const;

	// M3 5d-3: the path tracer's point lights (Light Parameters panel; the raster's m_pointLights are separate). Delta
	// lights: zero size, so only NEE finds them; a bounce ray or the camera never hits one.
	struct PtPointLightSettings
	{
		bool              enabled = true;
		DirectX::XMFLOAT3 position = { -0.15f, 5.0f, -12.9f }; // the middle of cornellBox.evscene's box
		DirectX::XMFLOAT3 color = { 1.0f, 1.0f, 1.0f };
		float             intensity = 1.0f; // I in W/sr per unit of color (≈ the ceiling lamp's power at 0.76)
	};
	std::vector<PtPointLightSettings> m_ptPointLights;
	// StructuredBuffer<PointLight> in pt_common.hlsli, one per ENABLED light (32 bytes).
	struct PtPointLight
	{
		DirectX::XMFLOAT3 position;  // world space
		float             padding0;
		DirectX::XMFLOAT3 intensity; // I = color × intensity (W/sr): irradiance at distance d facing it = I / d²
		float             padding1;
	};
	std::vector<PtPointLight> GetPtPointLights() const;

	// The sky's importance map (t5 EnvImportance), built by the "Env Importance" pass from the skybox cubemap.
	std::shared_ptr<OceanCompute> m_envImportancePSO;      // env_importance.hlsl: mip 0
	std::shared_ptr<OceanCompute> m_envImportanceMipsPSO;  // env_importance_mips.hlsl: the other mips
	std::shared_ptr<EV::Shader>   m_envImportanceShader;   // its reload serial triggers a rebuild
	std::shared_ptr<EV::Texture>  m_envImportance;         // 512 × 512 R32_FLOAT, 10 mips
	bool     m_envImportanceDirty = true;                  // set by SetEnvironment
	uint64_t m_envImportanceShaderSerial = 0;              // reload serial at the last build
	uint32_t m_envImportanceBuilds = 0;                    // panel counter

	// SKY milestone (Hillaire 2020): the sky's lookup tables. Shaders in EV-Engine/shaders/sky, compiled at runtime.
	std::shared_ptr<OceanCompute> m_skyTransmittancePSO;    // sky_transmittance.hlsl
	std::shared_ptr<EV::Shader>   m_skyTransmittanceShader; // its reload serial triggers a rebuild
	std::shared_ptr<EV::Texture>  m_skyTransmittanceLut;    // SKY-1: 256 × 64 RGBA32F, x = view zenith cos, y = height
	bool     m_skyTransmittanceDirty = true;                // first frame
	uint64_t m_skyTransmittanceShaderSerial = 0;            // reload serial at the last build
	std::shared_ptr<OceanCompute> m_skyMultiScatPSO;        // sky_multiscattering.hlsl
	std::shared_ptr<EV::Shader>   m_skyMultiScatShader;
	std::shared_ptr<EV::Texture>  m_skyMultiScatLut;        // SKY-2: 32 × 32 RGBA32F, x = cos sun zenith, y = height
	bool     m_skyMultiScatDirty = true;                    // first frame, or the transmittance LUT was rebuilt
	uint64_t m_skyMultiScatShaderSerial = 0;
	std::shared_ptr<OceanCompute> m_skyViewPSO;             // sky_view.hlsl (SKY-3), run every frame
	std::shared_ptr<EV::Shader>   m_skyViewShader;
	std::shared_ptr<EV::Texture>  m_skyViewLut;             // SKY-3: 192 × 108 RGBA32F, x = azimuth from the sun, y = view zenith
	// SKY-4: the physical sky baked into a panorama (sky_panorama.hlsl), then BuildEnvironment like an HDR file.
	std::shared_ptr<OceanCompute> m_skyPanoramaPSO;
	std::shared_ptr<EV::Shader>   m_skyPanoramaShader;
	std::shared_ptr<EV::Texture>  m_skyPanorama;            // 2048 × 1024 RGBA16F, full mip chain, equirectangular
	std::shared_ptr<EV::Texture>  m_hdrPanorama;            // the last HDR file, back when "Physical sky" is unticked
	struct SkyPanoramaKey { float values[7]; };             // sun direction, sun illuminance, camera height step
	SkyPanoramaKey m_skyPanoramaSeenKey = {};               // last frame's inputs
	SkyPanoramaKey m_skyPanoramaBakedKey = {};              // the inputs of the panorama that was baked last
	uint32_t m_skyPanoramaStableCount = 0;                  // frames the inputs stayed the same
	uint64_t m_skyPanoramaShaderSerial = 0;                 // reload serial at the last bake
	bool     m_skyPanoramaBakePending = false;              // baked this frame, its environment build starts next frame
	bool     m_physicalSkyEnvironmentActive = false;        // the cube / IBL / importance map are the physical sky's
	uint32_t m_skyPanoramaBakes = 0;                        // panel counter
	// Fix B: the build running on the compute queue (it reads m_skyPanorama, so no new bake until it's swapped in).
	EnvironmentMaps m_pendingEnvironment;
	uint64_t        m_pendingEnvironmentFence = 0;          // compute queue fence value; 0 = nothing pending
	// Fix B phase 2: two persistent sets for the physical sky (no allocations per bake); a build rewrites the one that
	// isn't the environment, so frames in flight keep reading the other.
	EnvironmentMaps m_physicalSkyMaps[2];
	// SKY-3c: the raster sky from the sky view LUT (sky_raster_vs.hlsl + sky_raster.hlsl, hot reload), drawn instead of
	// the skybox cube while m_physicalSky is on (SKY-4: the environment cube is the physical sky's then too).
	std::shared_ptr<EV::Shader>              m_skyRasterVS;
	std::shared_ptr<EV::Shader>              m_skyRasterPS;
	std::shared_ptr<EV::PipelineShaders>     m_skyRasterShaders; // creates the pipeline state again after a reload
	std::shared_ptr<EV::RootSignature>       m_skyRasterRootSignature;
	std::shared_ptr<EV::PipelineStateObject> m_skyRasterPSO;
	bool m_physicalSky = true; // Path Tracing panel, "Physical sky" (on at startup since SKY-6a: it fits the clock's sun)
	// SKY-6a: the sun from a place + a clock time (Light Parameters panel, "Time of day"). While on, it overwrites the
	// directional light's Position every frame; loading a preset turns it off (the preset's sun wins).
	bool      m_sunFromTimeOfDay = true;
	bool      m_timeOfDayFollowPcClock = true; // re-read the PC's clock every frame (off: the panel's time, or Play)
	bool      m_timeOfDayPlaying = false;      // the clock runs at m_timeOfDaySpeed
	float     m_timeOfDaySpeed = 600.0f;       // simulated seconds per real second (600 = 10 minutes per second)
	float     m_northDegrees = 0.0f;           // turns the compass around +y: 0 = north is +z, 90 = north is +x
	TimeOfDay m_timeOfDay;
	void UpdateSunFromTimeOfDay(float deltaSeconds);
	void CreateSkyRasterPipelineState();
	// SKY-5: aerial perspective. A 32³ froxel volume in front of the camera (sky_aerial_perspective.hlsl, every frame),
	// put on top of the raster image by a full-screen pass (sky_raster_vs.hlsl + sky_aerial_apply.hlsl, hot reload).
	std::shared_ptr<OceanCompute>            m_skyAerialPerspectivePSO;
	std::shared_ptr<EV::Shader>              m_skyAerialPerspectiveShader;
	std::shared_ptr<EV::Texture>             m_skyAerialPerspective;     // 32 × 32 × 32 RGBA16F: rgb = haze, a = 1 − mean T
	std::shared_ptr<EV::Shader>              m_skyAerialApplyPS;
	std::shared_ptr<EV::PipelineShaders>     m_skyAerialApplyShaders;    // creates the pipeline state again after a reload
	std::shared_ptr<EV::RootSignature>       m_skyAerialApplyRootSignature;
	std::shared_ptr<EV::PipelineStateObject> m_skyAerialApplyPSO;
	bool  m_skyAerialPerspectiveEnabled = true; // Path Tracing panel, "Aerial perspective" (only with "Physical sky")
	float m_skyAerialDistanceScale = 23.0f;      // the scene read as this many times bigger: 1 = real air
	void CreateSkyAerialApplyPipelineState();
	// FOG-1a: volumetric fog (fog.h). Its settings, textures and passes live in the class.
	std::shared_ptr<VolumetricFog> m_volumetricFog;

	// Everything the path tracer's image depends on, as of the last frame (M3 step 2b). A difference = start over.
	// S0 1a: the material values the path tracer reads, per instance, so an edit in the Material panel resets the
	// accumulation. Every byte is a named field (no hidden padding), so memcmp is safe; step 6 adds its fields here.
	struct PtMaterialKey
	{
		DirectX::XMFLOAT4 baseColor = {};
		DirectX::XMFLOAT4 emissive = {};
		float emissiveStrength = 0.0f;
		uint32_t doubleSided = 0;
		uint32_t hasEmissiveTexture = 0;
		float metallic = 0.0f;  // M3 6a
		float roughness = 0.0f; // M3 6a
		uint32_t hasDiffuseTexture = 0;           // M3 6c
		uint32_t hasMetallicRoughnessTexture = 0; // M3 6c
		uint32_t hasNormalTexture = 0;            // M3 6c
		float transmission = 0.0f;                // M3 6d
		float indexOfRefraction = 0.0f;           // M3 6d
		DirectX::XMFLOAT3 attenuationColor = {};  // M3 6e
		float attenuationDistance = 0.0f;         // M3 6e
	};
	static_assert(sizeof(PtMaterialKey) == 88, "PtMaterialKey must have no hidden padding (memcmp)");

	struct PtSceneSnapshot
	{
		DirectX::XMMATRIX view = DirectX::XMMatrixIdentity();
		DirectX::XMMATRIX projection = DirectX::XMMatrixIdentity();
		std::vector<D3D12_RAYTRACING_INSTANCE_DESC> instances; // transforms + BLAS addresses of every instance
		const void* environment = nullptr;                    // the skybox SRV object (SetEnvironment replaces it)
		uint64_t shaderReloadCount = 0;                       // ShaderLibrary: +1 per recompile (path_tracer, pt_common)
		float sun[8] = {};                                    // M3 5d: GetPtSunConstants
		std::vector<PtPointLight> pointLights;                // M3 5d-3: GetPtPointLights
		std::vector<PtMaterialKey> materials;                 // S0 1a: per m_rtInstanceTable entry
	};
	PtSceneSnapshot m_ptLastSnapshot;

	// True when something the path tracer sees changed since the last call (and remembers the new state).
	bool PathTracerSceneChanged();

	// Binds everything "PT Debug" and "Path Tracer" share (one root signature); output = the pass's u0.
	void BindPathTracingResources(EV::CommandList& commandList, const std::shared_ptr<EV::Texture>& output,
		const std::shared_ptr<EV::Texture>& depth, uint32_t sampleCount);
	std::shared_ptr<Buffer> m_mipChainCounters;    // one uint per cascade
	std::shared_ptr<ConvolutionCompute> m_convolutionPSO;
	std::shared_ptr<ConvolutionCompute> m_specularConvolutionPSO;
	std::shared_ptr<ConvolutionCompute> m_brdfLutPSO;

	std::future<bool> m_loadingTask;

	// Ocean

	// FFT and JONSWAP Implementation largely referenced from https://github.com/gasgiant/FFT-Ocean/
	struct JonswapParameters
	{
		float scale = 0.0f; // Used to scale the Spectrum [1.0f, 5.0f] --> Value Range
		float spreadBlend = 0.0f; // Used to blend between agitated water motion, and windDirection [0.0f, 1.0f]
		float swell = 0.0f; // Influences wave choppines, the bigger the swell, the longer the wave length [0.0f, 1.0f]
		float gamma = 0.0f; // Defines the Spectrum Peak [0.0f, 7.0f]
		float shortWavesFade = 0.0f; // [0.0f, 1.0f]

		float windDirection = 0.0f; // [0.0f, 360.0f]
		float fetch = 0.0f; // Distance over which Wind impacts Wave Formation [0.0f, 10000.0f]
		float windSpeed = 0.0f; // [0.0f, 100.0f]

		float angle = 0.0f;
		float alpha = 0.0f;
		float peakOmega = 0.0f;
	}m_jonswapParams;

	
	// skybox

	std::shared_ptr<Texture> m_skyboxTexture; 
	std::shared_ptr<Texture> m_skyboxCubemap; 
	std::shared_ptr<Texture> m_diffuseIrradianceMap; 
	std::shared_ptr<Texture> m_specularIrradianceMap; 
	std::shared_ptr<Texture> m_brdfLUT;
	std::shared_ptr<Texture> m_foamDetailTexture; // assets/ocean/foam.png

	std::shared_ptr<EV::ShaderResourceView> m_skyboxCubemapSRV; 
	std::shared_ptr<EV::ShaderResourceView> m_diffuseCubemapSRV; 
	std::shared_ptr<EV::ShaderResourceView> m_specularCubemapSRV; 
	std::shared_ptr<EV::ShaderResourceView> m_brdfLUTSRV;
	std::shared_ptr<ShaderResourceView> m_skyboxTextureMip1; 
	uint32_t m_iblShaderVersion = 0; // Sum of the IBL shaders' versions the maps were computed with.

	// Root signatures
	std::shared_ptr<RootSignature> m_skyboxSignature;
	std::shared_ptr<RootSignature> m_HDRRootSignature;
	std::shared_ptr<RootSignature> m_SDRRootSignature;

	// Pipeline state object.
	// Skybox PSO
	std::shared_ptr<PipelineStateObject> m_HDRPSO;
	// HDR -> SDR tone mapping PSO.
	std::shared_ptr<PipelineStateObject> m_SDRPipelineState;

	// IBL convolution
	uint32_t m_convolutionPlaneSize = 32;
	uint32_t m_convolutionSampleCount = 64;

	struct OceanH0Values
	{
		std::complex<float> H0[OCEAN_SUBRES][OCEAN_SUBRES];
		std::complex<float> heightMap[OCEAN_SUBRES][OCEAN_SUBRES];
		std::complex<float> H0Conj[OCEAN_SUBRES][OCEAN_SUBRES];
	};
	struct OceanData
	{
		std::shared_ptr<Texture> H0Texture;
		std::shared_ptr<Texture> slopeTexture;
		std::shared_ptr<Texture> displacementTexture;
		std::shared_ptr<Texture> foamTexture;
		// OceanH0Values data;
	};

	static const UINT m_oceanCascadesNumber = 4;
	OceanData m_oceanCascades[m_oceanCascadesNumber];
	std::vector<float> m_oceanPatchSizes;
	std::vector<float> m_foamParameters;

	// Built-in presets first, then the user's.
	std::vector<OceanPreset> m_oceanPresets;
	int m_selectedOceanPreset = 0;
	char m_oceanPresetName[64] = {};
	std::string m_oceanPresetStatus;

};

}