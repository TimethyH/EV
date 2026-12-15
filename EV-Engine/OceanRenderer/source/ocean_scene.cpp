#include "ocean_scene.h"


#include <iostream>

#include "core/EV.h"

#include <DirectXColors.h>
#include <cstring>
#include <filesystem>
#include <random>

#include "ocean_compute.h"
#include "DX12/compute_pso.h"
#include "DX12/shader_library.h"
#include "ocean_pso.h"
#include "rc_toy.h"
#include "fog.h"
#include "DX12/root_signature.h"
#include "DX12/sdr_pso.h"

using namespace DirectX;
using namespace EV;

namespace
{
    // What the Scene panel shows (Path Tracing panel).
    enum SceneView { SceneViewRaster, SceneViewPtDebug, SceneViewPathTracer };
    constexpr const char* g_sceneViews[] = { "Raster", "PT Debug", "Path tracer (M3)" };
}

namespace
{
    constexpr const char* g_defaultSkybox = "assets/sky4k.hdr";
}

Ocean::Ocean(const std::wstring& name, uint32_t width, uint32_t height, bool bVSync)
    : super(name, width, height, bVSync)
    , m_cameraController(m_camera)
    , m_width(width)
    , m_height(height)
    , m_vSync(bVSync)
    , m_contentLoaded(false)
{
    m_pWindow = Application::Get().CreateRenderWindow(name, width, height);

    // Hookup Window callbacks. Update, keys and the mouse reach the game through Window::RegisterCallbacks (the
    // window calls Game::OnUpdate etc. directly); only Resize and DPIScaleChanged are fired as events.
    m_pWindow->Resize += ResizeEvent::slot(&Ocean::OnResize, this);
    m_pWindow->DPIScaleChanged += DPIScaleEvent::slot(&Ocean::OnDPIScaleChanged, this);

    XMVECTOR cameraPos = XMVectorSet(0, 5, -20, 1);
    XMVECTOR cameraTarget = XMVectorSet(0, 5, 0, 1);
    XMVECTOR cameraUp = XMVectorSet(0, 1, 0, 0);

    m_camera.SetLookAt(cameraPos, cameraTarget, cameraUp);
    m_cameraController.Initialize(); // remembers this pose for R

    // Init();
}

Ocean::~Ocean()
{
}

void Ocean::OnDPIScaleChanged(DPIScaleEventArgs& e)
{
    m_GUI->SetScaling(e.DPIScale);
}

void Ocean::OnResize(ResizeEventArgs& e)
{
    m_width = std::max(1, e.width);
    m_height = std::max(1, e.height);

    // The scene itself is rendered at the size of the editor's Scene panel, see ResizeViewport.
    m_swapChain->Resize(m_width, m_height);
}

void Ocean::ResizeViewport(uint32_t width, uint32_t height)
{
    m_viewportWidth = std::max(1u, width);
    m_viewportHeight = std::max(1u, height);

    float aspectRatio = m_viewportWidth / (float)m_viewportHeight;
    m_camera.SetProjection(45.0f, aspectRatio, CAMERA_NEAR_PLANE, CAMERA_FAR_PLANE);

    // The HDR color and depth buffers are render graph textures, created at the size RecordRenderGraph asks for.
    if (m_viewportTexture)
    {
        m_viewportTexture->Resize(m_viewportWidth, m_viewportHeight);
    }
    m_pathTracer.Resize(m_viewportWidth, m_viewportHeight); // its accumulation, which then starts over
}

bool Ocean::LoadContent()
{
    auto& app = Application::Get();
    auto device = app.GetDevice();

    // Create Swapchain
    m_swapChain = app.CreateSwapchain(m_pWindow->GetWindowHandle(), DXGI_FORMAT_R8G8B8A8_UNORM);
    m_swapChain->SetVSync(m_vSync);

    m_GUI = app.CreateGUI(m_pWindow->GetWindowHandle(), m_swapChain->GetRenderTarget());

    // This magic here allows ImGui to process window messages.(TODO: not sure how this works yet)
    app.wndProcHandler += WndProcEvent::slot(&GUI::WndProcHandler, m_GUI);

    // Editor UI: the scene is shown in a dockable viewport, the parameter windows become docked panels.
    m_editor = std::make_unique<Editor>(m_GUI);
    m_editor->SetCamera(&m_camera);
    m_editor->SetCameraClipPlanes(CAMERA_NEAR_PLANE, CAMERA_FAR_PLANE);
    // OnUpdate rebuilds the camera rotation from pitch and yaw, so follow the editor when it moves the camera
    // (a scene file was opened or play mode stopped).
    m_editor->SetCameraChangedCallback([this]() { m_cameraController.SyncFromCamera(); });
    m_editor->AddMenuCallback([this]() { DrawMenu(); });
    m_editor->AddPanel("Ocean Parameters", [this]() { DrawOceanParameters(); }, Editor::DockSlot::Right, m_showOceanParams);
    m_editor->AddPanel("Light Parameters", [this]() { DrawLightParameters(); }, Editor::DockSlot::Right, m_showLightParams);
    m_editor->AddPanel("Path Tracing", [this]() { DrawPathTracingPanel(); }, Editor::DockSlot::Right, m_showPathTracingPanel);

    // RC-0 (2D radiance cascades toy): its canvas is a tab next to the Scene view.
    m_rcToy = std::make_shared<RcToy>();
    m_rcToy->Initialize();
    m_editor->AddPanel("RC-0", [this]() { m_rcToy->DrawPanel(*m_editor); }, Editor::DockSlot::Center, m_showRcToyPanel);

    // Volumetric Fog
    m_volumetricFog = std::make_shared<VolumetricFog>();
    m_volumetricFog->Initialize();

    auto& commandQueue = app.GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COPY);
    auto commandList = commandQueue.GetCommandList();

    m_oceanPlane = commandList->CreatePlane(OCEAN_PLANE_SIZE, OCEAN_PLANE_SIZE, OCEAN_SUBRES, OCEAN_SUBRES, false);

    // The environment (systems/environment.h): its skybox cube goes on this copy list, plus its pipelines + textures.
    m_environment.Initialize(*commandList);
    // Turned into the skybox cubemap and image based lighting by SetEnvironment, once the PSOs exist.
    auto skyPanorama = commandList->LoadTextureFromFile(std::filesystem::path(g_defaultSkybox).wstring(), true);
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

    auto fence = commandQueue.ExecuteCommandList(commandList);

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

    // Engine shaders (EV-Engine/shaders/raster, ibl, post) are compiled at runtime since refactor step 1 (hot reload).
    ShaderLibrary& shaderLibrary = app.GetShaderLibrary();
    m_unlitPSO = std::make_shared<EffectPSO>(m_camera, shaderLibrary.LoadSource("vertex", L"vs_6_6"),
        shaderLibrary.LoadSource("pixel", L"ps_6_6"));
    m_displacementPSO = std::make_shared<OceanPSO>(m_camera, L"/ocean_vertex.cso", L"/ocean_pixel.cso", m_oceanCascadesNumber, m_oceanPatchSizes);
    m_displacementPSO->SetFoamDetailTexture(m_foamDetailTexture);
    m_oceanPSO = std::make_shared<OceanCompute>(L"/animate_waves.cso", H0RootParameters, _countof(H0RootParameters));
    m_fftPSO = std::make_shared<OceanCompute>(L"/fft.cso", FFTRootParameters, _countof(FFTRootParameters));
    m_permutePSO = std::make_shared<OceanCompute>(L"/permute.cso", permuteRootParameters, _countof(permuteRootParameters));
    m_mipChainPSO = std::make_shared<OceanCompute>(L"/ocean_mips.cso", mipChainRootParameters, _countof(mipChainRootParameters));

    // The path tracer (systems/path_tracer.h): PT Debug + path tracer pipelines, null views, its accumulation (Scene
    // panel sized: ResizeViewport below resizes it).
    m_pathTracer.Initialize(m_width, m_height);

    // The physical sky (systems/physical_sky.h): its LUT, panorama, raster sky and aerial perspective pipelines + textures.
    m_physicalSky.Initialize();
    // Committed resources start zeroed, as the shader expects.
    m_mipChainCounters = Application::Get().CreateBuffer(
        CD3DX12_RESOURCE_DESC::Buffer(m_oceanCascadesNumber * sizeof(uint32_t), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS));
    m_mipChainCounters->SetName(L"Ocean Mip Chain Counters");
    m_sdrPSO = std::make_shared<SDRPSO>(shaderLibrary.LoadSource("HDR_to_SDR_VS", L"vs_6_6"), shaderLibrary.LoadSource("HDR_to_SDR_PS", L"ps_6_6"));


    commandQueue.WaitForFenceValue(fence);

    auto& computeQueue = app.GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);
    auto computeCommandList = computeQueue.GetCommandList();

    // The BRDF lookup table does not depend on the environment.
    m_environment.CreateBRDFLUT();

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
        float deltaTime; // set in OnUpdate
    } cbv;
    cbv.foamDecay = 0.4f;
    cbv.foamBias = 0.3f;
    cbv.foamAdd = 5.0f;
    cbv.foamRange = 0.3f;
    cbv.deltaTime = 0.0f;

    m_foamParameters = { cbv.foamDecay, cbv.foamBias, cbv.foamAdd, cbv.foamRange, cbv.deltaTime };
    
    // Tonemapped output shown in the editor's Scene panel (same format as the swapchain for the SDR pass).
    auto viewportDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R8G8B8A8_UNORM, m_width, m_height, 1, 1, 1, 0,
        D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    m_viewportTexture = Application::Get().CreateTexture(viewportDesc);
    m_viewportTexture->SetName(L"Scene Viewport (LDR)");
    ResizeViewport(m_editor->GetViewportWidth(), m_editor->GetViewportHeight());

    auto convolutionFence = computeQueue.ExecuteCommandList(computeCommandList);
    computeQueue.WaitForFenceValue(convolutionFence);

    // Skybox cubemap and image based lighting (also when an HDR file is dropped into the editor). Every new environment
    // hands its image based lighting to the two raster PSOs.
    m_environment.SetChangedCallback([this](const std::shared_ptr<ShaderResourceView>& diffuse,
        const std::shared_ptr<ShaderResourceView>& specular, const std::shared_ptr<ShaderResourceView>& brdfLut)
    {
        m_unlitPSO->SetIBLTextures(diffuse, specular, brdfLut);
        m_displacementPSO->SetIBLTextures(diffuse, specular, brdfLut);
    });
    m_environment.SetEnvironment(skyPanorama);
    m_editor->SetEnvironmentPath(g_defaultSkybox);
    m_editor->SetDefaultEnvironmentPath(g_defaultSkybox); // File > New Scene starts with this sky
    m_editor->SetEnvironmentCallback([this](const std::shared_ptr<Texture>& panorama) { m_environment.SetEnvironment(panorama); });
    m_editor->SetRenderGraph(&m_renderGraph);

    // The sun (systems/sun.h): one directional light at the PC clock's sun. A "--preset" below sets its own sun.
    m_sun.Initialize();

    // The values above are the Default preset. "--preset <name>" on the command line starts with another one.
    m_presets.Initialize([this](const std::string& name) { return CaptureOceanPreset(name); },
        [this](const OceanPreset& preset) { ApplyOceanPreset(preset); });
    int argumentCount = 0;
    if (LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount))
    {
        for (int i = 1; i + 1 < argumentCount; ++i)
        {
            if (std::wstring(arguments[i]) == L"--preset")
            {
                const std::string name = ConvertString(arguments[++i]);
                m_presets.SelectOceanPreset(name);
            }
        }
        LocalFree(arguments);
    }

    m_pWindow->RegisterCallbacks(shared_from_this());
    m_pWindow->Show();

    return true;
}

void Ocean::OnUpdate(UpdateEventArgs& e)
{
    static uint64_t frameCount = 0;
    static double totalTime = 0.0;
    static double oceanTime = 0.0;

    // super::OnUpdate(e);

    totalTime += e.deltaTime;
    oceanTime += e.deltaTime;
    frameCount++;

    if (totalTime > 1.0)
    {
        m_FPS = frameCount / totalTime;

        // char buffer[512];
        // sprintf_s(buffer, "FPS: %f\n", m_FPS);
        // OutputDebugStringA(buffer);

        frameCount = 0;
        totalTime = 0.0;
    }

    m_swapChain->WaitForSwapChain();

    m_environment.UpdateImageBasedLighting();
    m_physicalSky.UpdatePhysicalSkyEnvironment(m_environment);

    m_cameraController.Update(e.deltaTime);
    // Time of day, then the light's directions (view space needs the camera's new pose). Before the sky reads the sun.
    m_sun.Update(e.deltaTime, m_camera);

    // The Skybox pass's cube view + camera matrices (after UpdatePhysicalSkyEnvironment, which may swap the cube).
    m_environment.Update(m_camera);

    // The ocean simulation runs in the render graph (RecordRenderGraph).
    m_oceanTime = oceanTime;
    // Clamped: a hitch (breakpoint, window drag) would add or remove all foam at once.
    m_foamParameters[4] = static_cast<float>(std::min(e.deltaTime, 0.1));
    // Crest foam in the pixel shader uses the same thresholds.
    m_displacementPSO->m_oceanRenderParams.foamBias = m_foamParameters[1];
    m_displacementPSO->m_oceanRenderParams.foamRange = m_foamParameters[3];

    m_unlitPSO->SetDirectionalLights(m_sun.GetDirectionalLights());
    m_displacementPSO->SetDirectionalLights(m_sun.GetDirectionalLights());
    // m_lightingPSO->SetDirectionalLights(m_DirectionalLights);
    // m_decalPSO->SetDirectionalLights(m_DirectionalLights);


    // No raster point lights: pixel.hlsl still reads PointLights[0] through a root SRV (no bounds check), so one black
    // light stays bound (refactor step 0 removed the blue test light that was here). Set every frame: the PSOs' dirty
    // flags clear after each Apply.
    m_pointLights.resize(1);
    m_pointLights[0].color = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    m_unlitPSO->SetPointLights(m_pointLights);
    m_displacementPSO->SetPointLights(m_pointLights);

    // Update heightmap
    // UpdateSpectrum(time);

    OnRender();

}

void Ocean::OnRender()
{
    // Full screen toggles requested by the menu or F11 are applied here, before the frame is recorded:
    // switching resizes the swap chain. (The window itself also enters full screen when it is maximized.)
    if (m_toggleFullscreen)
    {
        m_pWindow->ToggleFullScreen();
        m_toggleFullscreen = false;
    }

    // Follow the size of the editor's Scene panel (known from the previous frame).
    if (m_editor->ConsumeViewportResize())
    {
        ResizeViewport(m_editor->GetViewportWidth(), m_editor->GetViewportHeight());
    }

    auto& commandQueue = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_DIRECT);
    auto commandList = commandQueue.GetCommandList();

    {
        // Ray tracing scene (systems/raytracing_scene.cpp): instances = everything the Objects pass draws (the
        // editor's spawned scenes), at most as many as the path tracer's per-instance tables hold.
        m_rtScene.Gather(*commandList, m_editor->GetSpawnedScenes(), g_maxRtInstances);

        RecordRenderGraph(commandList);
    }

    // The scene is shown inside the editor, so the back buffer only holds the GUI.
    {
        FLOAT clearColor[] = { 0.078f, 0.078f, 0.078f, 1.0f };
        commandList->ClearTexture(m_swapChain->GetRenderTarget().GetTexture(AttachmentPoint::Color0), clearColor);
    }

	    // Render the GUI on the render target
	    OnGUI(commandList, m_swapChain->GetRenderTarget());
	    commandQueue.ExecuteCommandList(commandList);

    m_swapChain->Present();
}

void Ocean::RecordRenderGraph(const std::shared_ptr<CommandList>& commandList)
{
    RenderGraph& rg = m_renderGraph;

    // "Build BLASes" (this frame's new meshes) + "Build TLAS" (every frame). The TLAS handle is read by the path
    // tracer's passes further down; invalid when the scene has no meshes.
    const RGBuffer tlas = m_rtScene.AddBuildPasses(rg);

    // No ocean placed (File > New Scene, or deleted): none of its passes are added, so the simulation costs nothing
    // and doesn't show up in the Render Graph timings of other systems.
    const bool oceanPlaced = !m_editor->GetBuiltInObjects("Ocean").empty();
    if (oceanPlaced && m_spectrumDirty)
    {
        RegenerateSpectrum(); // a slider/preset changed the spectrum while there was no ocean
    }

    // Ocean simulation, per cascade: animate the spectrum, inverse FFT (horizontal, then vertical) the displacement
    // and slope, then permute and accumulate foam. The cascade textures are simulation state that lives across
    // frames, so they are imported. The graph adds the UAV barriers between the passes.
    struct CascadeTextures
    {
        RGTexture h0, slope, displacement, foam;
    } cascades[m_oceanCascadesNumber];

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

    // The skybox cube, image based lighting and the importance map (+ "Env Importance" when the sky changed).
    const EnvironmentFrame env = m_environment.AddPasses(rg);

    // The physical sky's lookup tables (+ the panorama bake and the aerial perspective volume while it's on). The
    // path tracer reads the transmittance LUT even with the HDR sky (SKY-4b).
    const SkyFrame sky = m_physicalSky.AddLutPasses(rg, m_camera, m_sun.GetState(), m_environment);

    // The scene is rendered at the size of the editor's Scene panel. These only live during the frame: the graph
    // creates them (again when the panel is resized) and reuses them in the next frames.
    const RGTexture hdrColor = rg.Create("HDR Color", RGTextureDesc::Tex2D(DXGI_FORMAT_R16G16B16A16_FLOAT, m_viewportWidth, m_viewportHeight));
    const RGTexture depth = rg.Create("Depth Render Target", RGTextureDesc::Tex2D(DXGI_FORMAT_D32_FLOAT, m_viewportWidth, m_viewportHeight));

    // The background: the physical sky (sky view LUT + sun disk) or the environment's skybox cube.
    if (m_physicalSky.IsEnabled())
    {
        m_physicalSky.AddBackgroundPass(rg, sky, hdrColor, depth, m_camera, m_sun.GetState());
    }
    else
    {
        m_environment.AddSkyboxPass(rg, env, hdrColor, depth, m_camera);
    }

    // The ocean's vertex shader displaces the plane, its pixel shader shades it: both read the cascades.
    if (oceanPlaced)
    {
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
            .RenderTarget(hdrColor)
            .DepthStencil(depth)
            .Execute([this](RGPassContext& context)
            {
                for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
                {
                    m_displacementPSO->SetOceanTextures(m_oceanCascades[i].displacementTexture, m_oceanCascades[i].slopeTexture,
                        m_oceanCascades[i].foamTexture, i);
                }
                SceneVisitor oceanVisitor(context.GetCommandList(), m_camera, *m_displacementPSO, false);
                for (const auto& ocean : m_editor->GetBuiltInObjects("Ocean"))
                {
                    ocean->Accept(oceanVisitor);
                }
            });
    }

    rg.AddPass("Objects")
        .Read(env.diffuseIrradiance, RGAccess::PixelShaderRead)
        .Read(env.specularIrradiance, RGAccess::PixelShaderRead)
        .Read(env.brdfLut, RGAccess::PixelShaderRead)
        .RenderTarget(hdrColor)
        .DepthStencil(depth)
        .Execute([this](RGPassContext& context)
        {
            SceneVisitor visitor(context.GetCommandList(), m_camera, *m_unlitPSO, false);

            // Models dropped into the scene from the editor's Assets panel.
            for (const auto& scene : m_editor->GetSpawnedScenes())
            {
                scene->Accept(visitor);
            }

        });

    // SKY-5: the air between the camera and every surface drawn above (nothing while the aerial perspective is off).
    m_physicalSky.AddAerialApplyPass(rg, sky, hdrColor, depth, m_camera, m_viewportWidth, m_viewportHeight);

    // FOG-1a: the volumetric fog on top of everything drawn (needs HDR Color + depth), before the tonemap.
    m_volumetricFog->AddPasses(rg);

    // "PT Debug" (one camera ray per pixel) + "Path Tracer" (one sample per pixel per frame into its running average,
    // while "Enable Path Tracing" is on), systems/path_tracer.cpp. Both need the TLAS; both read the raster depth, so
    // they come after "Objects".
    const PathTracerFrame pt = m_pathTracer.AddPasses(rg, PathTracerInputs{
        .scene = m_rtScene, .tlas = tlas,
        .environment = m_environment, .env = env,
        .physicalSky = m_physicalSky, .sky = sky,
        .depth = depth, .camera = m_camera, .sun = m_sun.GetState(),
        .viewportWidth = m_viewportWidth, .viewportHeight = m_viewportHeight });

    // HDR -> SDR into the image the editor's Scene panel shows (Path Tracing panel: raster / PT Debug / path tracer).
    const RGTexture viewport = rg.Import("Scene Viewport", m_viewportTexture);
    RGTexture shown = hdrColor;
    if (m_sceneView == SceneViewPtDebug && pt.ptDebug.IsValid())
    {
        shown = pt.ptDebug;
    }
    else if (m_sceneView == SceneViewPathTracer && pt.ptAccumulation.IsValid())
    {
        shown = pt.ptAccumulation; // the running average is already an HDR image
    }
    rg.AddPass("Tonemap")
        .Read(shown, RGAccess::PixelShaderRead)
        .RenderTarget(viewport)
        .Execute([this, shown](RGPassContext& context)
        {
            m_sdrPSO->SetHDRTexture(context.GetTexture(shown));
            m_sdrPSO->Apply(context.GetCommandList());
        });

    // RC-0's passes (nothing while its panel's Enable box is off).
    m_rcToy->AddPasses(rg);

    rg.Execute(commandList);
}

void Ocean::OnGUI(const std::shared_ptr<CommandList>& commandList, const RenderTarget& renderTarget)
{
    m_editor->BeginFrame();
    m_editor->SetSceneTexture(m_viewportTexture);

    // "Path Tracing" and "RC-0" share a dock tab bar; ImGui selects the last tab added (RC-0) when it rebuilds the bar
    // at startup. Focusing the window once selects its tab. Frame 1, not 0: the window only exists after its first Begin.
    if (m_guiFrameCount < 2 && ++m_guiFrameCount == 2) // counts to 2, then stops
    {
        ImGui::SetWindowFocus("Path Tracing");
    }

    m_cameraController.DrawSpeedTooltip();

    m_editor->EndFrame(commandList, renderTarget);
}

void Ocean::DrawMenu()
{
    if (ImGui::BeginMenu("File"))
    {
        if (ImGui::MenuItem("Exit", "Esc"))
            Application::Get().Stop();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Options"))
    {
        bool vSync = m_swapChain->GetVSync();
        if (ImGui::MenuItem("V-Sync", "V", &vSync))
            m_swapChain->SetVSync(vSync);
        if (ImGui::MenuItem("Full screen", "F11", m_pWindow->IsFullScreen()))
            m_toggleFullscreen = true;
        ImGui::EndMenu();
    }
}

// ── Ocean Parameters ─────────────────────────────────────────────────────
void Ocean::DrawOceanParameters()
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

    // Every setting here can be changed without a placed ocean; the simulation (and a spectrum rebuild) only runs
    // once one is placed (RecordRenderGraph).
    if (m_editor->GetBuiltInObjects("Ocean").empty())
    {
        ImGui::TextDisabled("No ocean in the scene: add one from the Assets panel (\"Ocean\").");
        ImGui::TextDisabled("These settings apply to it once it's placed.");
    }

    m_presets.DrawOceanPresets();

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

        float objectIBL = m_unlitPSO->GetIBLIntensity();
        if (ImGui::SliderFloat("Object IBL", &objectIBL, 0.0f, 2.0f))
        {
            m_unlitPSO->SetIBLIntensity(objectIBL);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Image-based lighting strength of the objects (models), 1 = physically based");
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

void Ocean::RegenerateSpectrum()
{
    m_jonswapParams.angle = m_jonswapParams.windDirection / 180.0f * XM_PI;
    m_jonswapParams.alpha = JonswapAlpha(m_jonswapParams.fetch, m_jonswapParams.windSpeed);
    m_jonswapParams.peakOmega = JonswapPeakFequency(m_jonswapParams.fetch, m_jonswapParams.windSpeed);

    // Rebuilding H0 is the hitch you feel after a slider/preset change. Without an ocean it waits until one is
    // placed (RecordRenderGraph checks m_spectrumDirty).
    if (m_editor->GetBuiltInObjects("Ocean").empty())
    {
        m_spectrumDirty = true;
        return;
    }
    m_spectrumDirty = false;

    auto& cq = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COPY);
    auto cl = cq.GetCommandList();
    for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
        GenerateH0(cl, i);
    cq.ExecuteCommandList(cl);
}

OceanPreset Ocean::CaptureOceanPreset(const std::string& name) const
{
    const auto& params = m_displacementPSO->m_oceanRenderParams;
    OceanPreset preset;
    preset.name = name;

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

    preset.skybox = ConvertString(m_editor->GetEnvironmentPath().generic_wstring());
    preset.sunPosition = m_sun.GetPosition();
    preset.sunColor = m_sun.GetColor();
    return preset;
}

void Ocean::ApplyOceanPreset(const OceanPreset& preset)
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

    m_sun.ApplyPreset(preset.sunPosition, preset.sunColor); // also turns "Sun from time of day" off

    // The wind and spectrum parameters only take effect in a new H0, like when their sliders are released.
    RegenerateSpectrum();

    // Loaded in the background like a skybox dropped into the Scene, which also bakes the image based lighting again.
    if (!preset.skybox.empty() && std::filesystem::path(preset.skybox) != m_editor->GetEnvironmentPath())
    {
        m_editor->LoadEnvironment(preset.skybox);
    }
}

// ── Light Parameters ─────────────────────────────────────────────────────
void Ocean::DrawLightParameters()
{
    // "Directional Light" + "Time of day": the sun's own sections (systems/sun.cpp).
    m_sun.DrawPanel();

    // M3 5d-3: "Point Lights (path tracer only)" (systems/path_tracer.cpp).
    m_pathTracer.DrawPointLightsPanel();
}

// ── Path Tracing ─────────────────────────────────────────────────────────
void Ocean::DrawPathTracingPanel()
{
    // The device lines + "Enable Path Tracing" (systems/path_tracer.cpp). Ticking it also switches the Scene panel to
    // the path tracer, unticking back to raster (one click instead of two).
    if (m_pathTracer.DrawEnablePanel())
    {
        m_sceneView = m_pathTracer.IsEnabled() ? SceneViewPathTracer : SceneViewRaster;
    }

    // What the Scene panel shows: the raster image, the PT Debug view or the path tracer's running average.
    ImGui::Combo("Scene panel shows", &m_sceneView, g_sceneViews, IM_ARRAYSIZE(g_sceneViews));

    // "PT Debug" view, "Path tracer" samples / instances / emissive lights (systems/path_tracer.cpp).
    m_pathTracer.DrawPanel(m_rtScene);
    m_environment.DrawPanel(); // "Env importance map: … built N x"
    // SKY: "Physical sky", its bake counter, "Aerial perspective", "Distance scale" (systems/physical_sky.cpp).
    m_physicalSky.DrawPanel(m_environment);
    // FOG-1a: local fog in front of the camera (raster only), the VolumetricFog's own lines.
    m_volumetricFog->DrawPanel();
    // M3 5d: the sun disk lines (systems/sun.cpp).
    m_sun.DrawSunDiskPanel();
    m_pathTracer.DrawResetButton(); // "Reset accumulation"

    // "BLAS cache", "Instances", "TLAS" (systems/raytracing_scene.cpp).
    m_rtScene.DrawPanel();
}

void Ocean::UnloadContent()
{
    m_oceanPlane.reset();

    m_unlitPSO.reset();
    m_displacementPSO.reset();
    m_sdrPSO.reset();
    m_oceanPSO.reset();
    m_fftPSO.reset();
    m_permutePSO.reset();
    m_mipChainPSO.reset();
    m_mipChainCounters.reset();
    if (m_rcToy)
    {
        m_rcToy->Release();
        m_rcToy.reset();
    }
    for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
    {
    	m_oceanCascades[i].H0Texture.reset();
        m_oceanCascades[i].slopeTexture.reset();
        m_oceanCascades[i].displacementTexture.reset();
        m_oceanCascades[i].foamTexture.reset();
    }
    m_foamDetailTexture.reset();
    m_environment.Release();
    m_physicalSky.Release();
    m_pathTracer.Release();

    m_editor.reset();
    m_viewportTexture.reset();

    if (m_volumetricFog)
    {
        m_volumetricFog->Release();
        m_volumetricFog.reset();
    }
    // m_GUI.reset();
    // m_swapChain.reset();

}

float DispersionRelation(float kMag)
{
    return sqrt(9.81f * kMag * tanh(std::min(kMag * OCEAN_DEPTH, 20.0f)));
}

float DispersionDerivative(float kMag)
{
    float th = tanh(std::min(kMag * OCEAN_DEPTH, 20.0f));
    float ch = cosh(kMag * 20.0f);
    return 9.81f * (OCEAN_DEPTH * kMag / ch / ch + th) / DispersionRelation(kMag) / 2.0f;
}

float NormalizationFactor(float s)
{
    float s2 = s * s;
    float s3 = s2 * s;
    float s4 = s3 * s;
    if (s < 5) return -0.000564f * s4 + 0.00776f * s3 - 0.044f * s2 + 0.192f * s + 0.163f;
    else return -4.80e-08f * s4 + 1.07e-05f * s3 - 9.53e-04f * s2 + 5.90e-02f * s + 3.93e-01f;
}

float Cosine2s(float theta, float s)
{
    return NormalizationFactor(s) * pow(abs(cos(0.5f * theta)), 2.0f * s);
}

float SpreadPower(float omega, float peakOmega)
{
    if (omega > peakOmega)
        return 9.77f * pow(abs(omega / peakOmega), -2.5f);
    else
        return 6.97f * pow(abs(omega / peakOmega), 5.0f);
}

float Ocean::DirectionSpectrum(float theta, float omega)
{
    float s = SpreadPower(omega, m_jonswapParams.peakOmega) + 16 * tanh(std::min(omega / m_jonswapParams.peakOmega, 20.0f)) * m_jonswapParams.swell * m_jonswapParams.swell;

    return std::lerp(2.0f / 3.1415f * cos(theta - m_jonswapParams.angle) * cos(theta - m_jonswapParams.angle),
                     Cosine2s(theta - m_jonswapParams.angle, s), m_jonswapParams.spreadBlend);
}

float Ocean::ShortWavesFade(float kLength)
{
    return exp(-m_jonswapParams.shortWavesFade * m_jonswapParams.shortWavesFade * kLength * kLength);
}


void Ocean::GenerateH0(std::shared_ptr<CommandList> commandList, const UINT cascade) {

    float patchSize = m_oceanPatchSizes[cascade];
    float deltaK = 2.0f * XM_PI / patchSize;
    float highestK = (OCEAN_SUBRES / 2.0f) * deltaK; // nyquist limit

    // moved to heap to avoid stack overflow
    std::vector<std::complex<float>> H0(OCEAN_SUBRES * OCEAN_SUBRES, { 0,0 });
    std::vector<std::complex<float>> H0Conj(OCEAN_SUBRES * OCEAN_SUBRES, { 0,0 });

    // Boundary between cascades i and i+1 at 6 wavelengths per patch of i+1: every wave is >= ~6 texels long in its
    // cascade (gasgiant's FFT-Ocean split). At the Nyquist limit the shortest waves were 2 texels long and their
    // derivatives (normals, Jacobian, foam) aliased.
    const float boundaryFactor = 6.0f;
    auto boundaryK = [&](UINT i) { return boundaryFactor * 2.0f * XM_PI / m_oceanPatchSizes[i + 1]; };
    const float lowCutoff = cascade == 0 ? 0.001f : boundaryK(cascade - 1);
    const float highCutoff = cascade + 1 < m_oceanCascadesNumber ? boundaryK(cascade) : highestK;
    for (int m = 0; m < OCEAN_SUBRES; m++) {
        for (int n = 0; n < OCEAN_SUBRES; n++) {
            // Get wave vector for this frequency
            float kx = (n - OCEAN_SUBRES / 2.0f) * deltaK;
            float ky = (m - OCEAN_SUBRES / 2.0f) * deltaK;
            float k(sqrtf(kx * kx + ky * ky));

            if (k >= lowCutoff && k <= highCutoff)
            {
	            
            float kAngle = atan2(ky, kx);
            float omega = DispersionRelation(k);
            float dOmegadk = DispersionDerivative(k);

            float spectrum = JONSWAP(omega) * DirectionSpectrum(kAngle, omega) * ShortWavesFade(k);
            
            // Generate two independent gaussian random numbers
            float xiR = GaussianRandom();
            float xiI = GaussianRandom();

            // Equation 42: h0(k) = (1/√2) * (gausRandom + i*gausRandomI) * sqrt(Ph(k))
            // H0[m][n] = (1.0f / sqrtf(2.0f)) * std::complex<float>(xiR, xiI) * sqrtf(Ph);
            float amplitude = sqrtf(2.0f * spectrum * fabsf(dOmegadk) / k * deltaK * deltaK);
            H0[m * OCEAN_SUBRES + n] = std::complex<float>(xiR * amplitude, xiI * amplitude);
            }
        }
    }

    // Needs its own loop since the conjugate needs all data of H0 to be valid
    for (int m = 0; m < OCEAN_SUBRES; m++) {
        for (int n = 0; n < OCEAN_SUBRES; n++) {
            int m_minus = (OCEAN_SUBRES - m) % OCEAN_SUBRES;
            int n_minus = (OCEAN_SUBRES - n) % OCEAN_SUBRES;
            H0Conj[m * OCEAN_SUBRES + n] = std::conj(H0[m_minus * OCEAN_SUBRES + n_minus]);
        }
    }
	
    // TODO: the tex formats can probably be 16bit rather than 32
    // Input texture SRV
    DXGI_FORMAT H0Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    auto H0Desc = CD3DX12_RESOURCE_DESC::Tex2D(H0Format, OCEAN_SUBRES, OCEAN_SUBRES);
    
    // output phase texture UAV
    DXGI_FORMAT phaseFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    auto phaseDesc = CD3DX12_RESOURCE_DESC::Tex2D(phaseFormat, OCEAN_SUBRES, OCEAN_SUBRES);
    phaseDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    // r = foam, g = lambda * Dxz. Needs typed UAV loads of R32G32_FLOAT (TypedUAVLoadAdditionalFormats).
    DXGI_FORMAT foamFormat = DXGI_FORMAT_R32G32_FLOAT;
    auto foamDesc = CD3DX12_RESOURCE_DESC::Tex2D(foamFormat, OCEAN_SUBRES, OCEAN_SUBRES);
    foamDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;


	// Copy H0 texture data
    m_oceanCascades[cascade].H0Texture = Application::Get().CreateTexture(H0Desc);
    m_oceanCascades[cascade].H0Texture->SetName(L"H0 Texture" + std::to_wstring(cascade));

    std::vector<uint16_t> combinedData(OCEAN_SUBRES * OCEAN_SUBRES * 4);

    for (int m = 0; m < OCEAN_SUBRES; m++) {
        for (int n = 0; n < OCEAN_SUBRES; n++) {
            int index = (m * OCEAN_SUBRES + n) * 4;
            combinedData[index + 0] = FloatToHalf(H0[m * OCEAN_SUBRES + n].real());       // R: H0 real
            combinedData[index + 1] = FloatToHalf(H0[m * OCEAN_SUBRES + n].imag());       // G: H0 imaginary
            combinedData[index + 2] = FloatToHalf(H0Conj[m * OCEAN_SUBRES + n].real());   // B: H0_conj real
            combinedData[index + 3] = FloatToHalf(H0Conj[m * OCEAN_SUBRES + n].imag());   // A: H0_conj imaginary
        }
    }

    D3D12_SUBRESOURCE_DATA subData = {};
    subData.pData = combinedData.data();
    subData.RowPitch = OCEAN_SUBRES * 4 * sizeof(uint16_t); // 4 channels * 2 bytes
    subData.SlicePitch = subData.RowPitch * OCEAN_SUBRES;


    // TODO clean this up... separate the jobs properly
    // TODO also use one application get rather than keep calling it

    // Create slope output texture
    m_oceanCascades[cascade].slopeTexture = Application::Get().CreateTexture(phaseDesc);
    m_oceanCascades[cascade].slopeTexture->SetName(L"Slope Output Texture" + std::to_wstring(cascade));

    // Create phase output texture
    m_oceanCascades[cascade].displacementTexture = Application::Get().CreateTexture(phaseDesc);
    m_oceanCascades[cascade].displacementTexture->SetName(L"Displacement Output Texture" + std::to_wstring(cascade));

    // foam texture
    m_oceanCascades[cascade].foamTexture = Application::Get().CreateTexture(foamDesc);
    m_oceanCascades[cascade].foamTexture->SetName(L"Jacobian foam Texture" + std::to_wstring(cascade));



    commandList->CopyTextureSubresource(m_oceanCascades[cascade].H0Texture, 0, 1, &subData);
}

float Ocean::GaussianRandom() {
    static std::random_device rd;
    static std::mt19937 gen(rd());
    static std::normal_distribution<float> dist(0.0f, 1.0f); // mean=0, std=1

    return dist(gen);
}

float TMACorrection(float omega)
{
    // Acerola uses 20 for depth
    float omegaH = omega * sqrt(OCEAN_DEPTH / 9.81f);
    if (omegaH <= 1.0f)
        return 0.5f * omegaH * omegaH;
    if (omegaH < 2.0f)
        return 1.0f - 0.5f * (2.0f - omegaH) * (2.0f - omegaH);

    return 1.0f;
}

float Ocean::JONSWAP(float omega)
{
    float sigma = (omega <= m_jonswapParams.peakOmega) ? 0.07f : 0.09f;
    float r = exp(-(omega - m_jonswapParams.peakOmega) * (omega - m_jonswapParams.peakOmega) / 2.0f / sigma / sigma / m_jonswapParams.peakOmega / m_jonswapParams.peakOmega);
    float g = 9.81f;

    float oneOverOmega = 1.0f / (omega + 1e-6f);
    float peakOmegaOverOmega = m_jonswapParams.peakOmega / omega;

    return m_jonswapParams.scale * TMACorrection(omega) * m_jonswapParams.alpha * g * g * oneOverOmega * oneOverOmega * oneOverOmega * oneOverOmega * oneOverOmega 
			* exp(-1.25f * peakOmegaOverOmega * peakOmegaOverOmega * peakOmegaOverOmega * peakOmegaOverOmega) * pow(abs(m_jonswapParams.gamma), r);
}
float Ocean::JonswapAlpha(float fetch, float windSpeed)
{
    return 0.076f * pow(9.81f * fetch / windSpeed / windSpeed, - 0.22f);
}

float Ocean::JonswapPeakFequency(float fetch, float windSpeed)
{
    return 22.0f * pow(windSpeed * fetch / 9.81f / 9.81f, -0.33f);
}

void Ocean::UpdateSpectrumParameters()
{
    // Parameter vvalues taken from: https://github.com/gasgiant/FFT-Ocean/tree/main
    m_jonswapParams.scale = 1.0f; // Used to scale the Spectrum [1.0f, 5.0f] --> Value Range
    m_jonswapParams.spreadBlend = 1.0f; // Used to blend between agitated water motion, and windDirection [0.0f, 1.0f]
    m_jonswapParams.swell = 0.198f; // Influences wave choppines, the bigger the swell, the longer the wave length [0.0f, 1.0f]
    m_jonswapParams.gamma = 3.3f; // Defines the Spectrum Peak [0.0f, 7.0f]
    m_jonswapParams.shortWavesFade = 0.01f; // [0.0f, 1.0f]
    
    m_jonswapParams.windDirection = 0.0f; // [0.0f, 360.0f]
    m_jonswapParams.fetch = 100000.0f; // Distance over which Wind impacts Wave Formation [0.0f, 10000.0f]
    m_jonswapParams.windSpeed = 0.5f; // [0.0f, 100.0f]

    m_jonswapParams.angle = m_jonswapParams.windDirection / 180.0f * XM_PI;
    m_jonswapParams.alpha = JonswapAlpha(m_jonswapParams.fetch, m_jonswapParams.windSpeed);
    m_jonswapParams.peakOmega = JonswapPeakFequency(m_jonswapParams.fetch, m_jonswapParams.windSpeed);
}

void Ocean::OnKeyPress(KeyEventArgs& e)
{
    super::OnKeyPress(e);

    // Only react to keys when the scene viewport has focus (not while typing in a panel).
    if (m_editor && !m_editor->IsViewportKeyboardActive())
    {
        return;
    }

    switch (e.key)
    {
    case KeyCode::Escape:
        // While playing, Esc goes back to the editor (or quits a game started with --play); the editor handles it.
        if (!m_editor || !m_editor->IsPlaying())
        {
            Application::Get().Stop();
        }
        break;
    case KeyCode::Enter:
        if (e.alt)
        {
    case KeyCode::F11:
        m_toggleFullscreen = true;
        break;
        }
    case KeyCode::V:
        m_pWindow->ToggleVSync();
        break;
    case KeyCode::Space:
        // m_animateLights = !m_AnimateLights;
        break;
    }

    // Movement keys + R (reset camera transform).
    m_cameraController.OnKeyPress(e);
}

void Ocean::OnKeyRelease(KeyEventArgs& e)
{
    super::OnKeyRelease(e);

    m_cameraController.OnKeyRelease(e);
}

void Ocean::OnMouseMove(MouseMotionEventArgs& e)
{
    Game::OnMouseMove(e);

    if (m_editor && m_editor->IsViewportMouseActive())
    {
        m_cameraController.OnMouseMove(e);
    }
}

void Ocean::OnMouseWheel(MouseWheelEventArgs& e)
{
    if (m_editor && m_editor->IsViewportMouseActive())
    {
        m_cameraController.OnMouseWheel(e); // Ctrl + scroll: speed; scroll: field of view
    }
}



