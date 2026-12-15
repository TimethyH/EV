#include "ocean_scene.h"


#include <iostream>

#include "core/EV.h"

#include <DirectXColors.h>
#include <cstring>
#include <filesystem>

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

    // The ocean (ocean_simulation.h): the plane mesh, its foam texture and H0 per cascade go on this copy list; it
    // registers + places the built-in "Ocean" object and makes its pipelines and the Default look.
    m_oceanSimulation.Initialize(commandList, *m_editor, m_camera);

    // The environment (systems/environment.h): its skybox cube goes on this copy list, plus its pipelines + textures.
    m_environment.Initialize(*commandList);
    // Turned into the skybox cubemap and image based lighting by SetEnvironment, once the PSOs exist.
    auto skyPanorama = commandList->LoadTextureFromFile(std::filesystem::path(g_defaultSkybox).wstring(), true);

    auto fence = commandQueue.ExecuteCommandList(commandList);

    // Engine shaders (EV-Engine/shaders/raster, ibl, post) are compiled at runtime since refactor step 1 (hot reload).
    ShaderLibrary& shaderLibrary = app.GetShaderLibrary();
    m_unlitPSO = std::make_shared<EffectPSO>(m_camera, shaderLibrary.LoadSource("vertex", L"vs_6_6"),
        shaderLibrary.LoadSource("pixel", L"ps_6_6"));

    // The path tracer (systems/path_tracer.h): PT Debug + path tracer pipelines, null views, its accumulation (Scene
    // panel sized: ResizeViewport below resizes it).
    m_pathTracer.Initialize(m_width, m_height);

    // The physical sky (systems/physical_sky.h): its LUT, panorama, raster sky and aerial perspective pipelines + textures.
    m_physicalSky.Initialize();
    m_sdrPSO = std::make_shared<SDRPSO>(shaderLibrary.LoadSource("HDR_to_SDR_VS", L"vs_6_6"), shaderLibrary.LoadSource("HDR_to_SDR_PS", L"ps_6_6"));


    commandQueue.WaitForFenceValue(fence);

    auto& computeQueue = app.GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE);
    auto computeCommandList = computeQueue.GetCommandList();

    // The BRDF lookup table does not depend on the environment.
    m_environment.CreateBRDFLUT();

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
        m_oceanSimulation.GetDisplacementPSO()->SetIBLTextures(diffuse, specular, brdfLut);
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

    // super::OnUpdate(e);

    totalTime += e.deltaTime;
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

    // The ocean's clock + foam time step (ocean_simulation.cpp); the simulation itself runs in the render graph.
    m_oceanSimulation.Update(e.deltaTime);

    m_unlitPSO->SetDirectionalLights(m_sun.GetDirectionalLights());
    m_oceanSimulation.GetDisplacementPSO()->SetDirectionalLights(m_sun.GetDirectionalLights());
    // m_lightingPSO->SetDirectionalLights(m_DirectionalLights);
    // m_decalPSO->SetDirectionalLights(m_DirectionalLights);


    // No raster point lights: pixel.hlsl still reads PointLights[0] through a root SRV (no bounds check), so one black
    // light stays bound (refactor step 0 removed the blue test light that was here). Set every frame: the PSOs' dirty
    // flags clear after each Apply.
    m_pointLights.resize(1);
    m_pointLights[0].color = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    m_unlitPSO->SetPointLights(m_pointLights);
    m_oceanSimulation.GetDisplacementPSO()->SetPointLights(m_pointLights);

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

    // The ocean simulation per cascade: spectrum, 4 FFTs, permute + foam, mips (ocean_simulation.cpp). Nothing while
    // no ocean is placed.
    const OceanSimulation::SimulationFrame ocean = m_oceanSimulation.AddSimulationPasses(rg);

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

    // "Ocean Surface": the displaced plane, shaded (only when an ocean is placed).
    m_oceanSimulation.AddSurfacePass(rg, ocean, env, hdrColor, depth, m_camera);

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
    // Every setting here can be changed without a placed ocean; the simulation (and a spectrum rebuild) only runs
    // once one is placed (RecordRenderGraph).
    if (!m_oceanSimulation.IsPlaced())
    {
        ImGui::TextDisabled("No ocean in the scene: add one from the Assets panel (\"Ocean\").");
        ImGui::TextDisabled("These settings apply to it once it's placed.");
    }

    m_presets.DrawOceanPresets();

    // Wind, Spectrum, Lighting, Foam (ocean_simulation.cpp). "Object IBL" is the models' pipeline, so the app adds it
    // to the Lighting section.
    m_oceanSimulation.DrawPanel([this]()
    {
        float objectIBL = m_unlitPSO->GetIBLIntensity();
        if (ImGui::SliderFloat("Object IBL", &objectIBL, 0.0f, 2.0f))
        {
            m_unlitPSO->SetIBLIntensity(objectIBL);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Image-based lighting strength of the objects (models), 1 = physically based");
        }
    });
}

OceanPreset Ocean::CaptureOceanPreset(const std::string& name) const
{
    OceanPreset preset;
    preset.name = name;

    // Wind, spectrum, lighting, foam (ocean_simulation.cpp).
    m_oceanSimulation.CapturePreset(preset);

    preset.skybox = ConvertString(m_editor->GetEnvironmentPath().generic_wstring());
    preset.sunPosition = m_sun.GetPosition();
    preset.sunColor = m_sun.GetColor();
    return preset;
}

void Ocean::ApplyOceanPreset(const OceanPreset& preset)
{
    // Wind, spectrum, lighting, foam, then a new H0 (ocean_simulation.cpp).
    m_oceanSimulation.ApplyPreset(preset);

    m_sun.ApplyPreset(preset.sunPosition, preset.sunColor); // also turns "Sun from time of day" off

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
    m_oceanSimulation.Release();

    m_unlitPSO.reset();
    m_sdrPSO.reset();
    if (m_rcToy)
    {
        m_rcToy->Release();
        m_rcToy.reset();
    }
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



