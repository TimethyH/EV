#include "DX12/dx12_includes.h"

#include <UI/GUI.h>

#include <DX12/command_list.h>
#include <DX12/command_queue.h>
// #include <Device.h>
#include <DX12/render_target.h>
#include <DX12/root_signature.h>
#include <DX12/shader_resource_view.h>
#include <resources/texture.h>

// Include compiled shaders for ImGui.
#include <../shaders/imGUI_PS.h>
#include <../shaders/imGUI_VS.h>
#include <imgui_impl_win32.h>

#include "core/application.h"

#include <filesystem>
#include <string>

using namespace EV;

// Root parameters for the ImGui root signature.
enum RootParameters
{
    MatrixCB,     // cbuffer vertexBuffer : register(b0)
    FontTexture,  // Texture2D texture0 : register(t0);
    NumRootParameters
};

//--------------------------------------------------------------------------------------
// Get surface information for a particular format
//--------------------------------------------------------------------------------------
void GetSurfaceInfo(_In_ size_t width, _In_ size_t height, _In_ DXGI_FORMAT fmt, size_t* outNumBytes,
    _Out_opt_ size_t* outRowBytes, _Out_opt_ size_t* outNumRows);

// Windows message handler for ImGui.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

GUI::GUI(HWND hWnd, const RenderTarget& renderTarget)
	: m_hWnd(hWnd)
    , m_pImGuiCtx(nullptr)
{
    auto& app = Application::Get();
    m_pImGuiCtx = ImGui::CreateContext();
    ImGui::SetCurrentContext(m_pImGuiCtx);
    if (!ImGui_ImplWin32_Init(m_hWnd))
    {
        throw std::exception("Failed to initialize ImGui");
    }

    ImGuiIO& io = ImGui::GetIO();

    // The layout file as an absolute path (fixed at startup): the editor's Open/Save Scene dialog can change the
    // working directory while it is open, and a relative "imgui.ini" was then written next to the scene files.
    // ImGui keeps the pointer, so the string must live as long as the context.
    static const std::string s_iniPath = std::filesystem::absolute("imgui.ini").string();
    io.IniFilename = s_iniPath.c_str();

    // Docked editor layout. Multi-viewports are not supported by this renderer.
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    // No Ctrl+Mouse Wheel UI scaling: Ctrl+wheel over the Scene view sets the camera speed instead.
    io.FontAllowUserScaling = false;

    // Rasterize the font at the window's DPI so text stays sharp. Prefer Segoe UI, fall back to the built-in font.
    m_fontDPIScale = ::GetDpiForWindow(m_hWnd) / 96.0f;
    ImFontConfig fontConfig;
    fontConfig.OversampleH = 2;
    ImFont* font = nullptr;
    if (GetFileAttributesW(L"C:\\Windows\\Fonts\\segoeui.ttf") != INVALID_FILE_ATTRIBUTES)
    {
        font = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 16.0f * m_fontDPIScale, &fontConfig);
    }
    if (!font)
    {
        fontConfig.SizePixels = 13.0f * m_fontDPIScale;
        io.Fonts->AddFontDefault(&fontConfig);
    }
    ImGui::GetStyle().ScaleAllSizes(m_fontDPIScale);

    // Build texture atlas
    unsigned char* pixelData = nullptr;
    int            width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixelData, &width, &height);

    auto& commandQueue = app.GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COPY);
    auto  commandList = commandQueue.GetCommandList();

    auto fontTextureDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R8G8B8A8_UNORM, width, height);

    // TODO: Doesnt work.. resource states break
     m_fontTexture = app.CreateTexture(fontTextureDesc);
     m_fontTexture->SetName(L"ImGui Font Texture");
     m_fontSRV = app.CreateShaderResourceView(m_fontTexture);
    
     size_t rowPitch, slicePitch;
     GetSurfaceInfo(width, height, DXGI_FORMAT_R8G8B8A8_UNORM, &slicePitch, &rowPitch, nullptr);
    
     D3D12_SUBRESOURCE_DATA subresourceData;
     subresourceData.pData = pixelData;
     subresourceData.RowPitch = rowPitch;
     subresourceData.SlicePitch = slicePitch;
    
     commandList->CopyTextureSubresource(m_fontTexture, 0, 1, &subresourceData);
     commandList->GenerateMips(m_fontTexture);
    
     commandQueue.ExecuteCommandList(commandList);

    // This renderer uses the legacy (pre 1.92) font atlas path: upload once, refer to it by ID.
    io.Fonts->SetTexID(FontTextureID);

    auto d3d12Device = app.GetDevice();

    // Create the root signature for the ImGUI shaders.

    // Allow input layout and deny unnecessary access to certain pipeline stages.
    D3D12_ROOT_SIGNATURE_FLAGS rootSignatureFlags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
        D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;

    CD3DX12_DESCRIPTOR_RANGE1 descriptorRage(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0);

    CD3DX12_ROOT_PARAMETER1 rootParameters[RootParameters::NumRootParameters];
    rootParameters[RootParameters::MatrixCB].InitAsConstants(
        sizeof(DirectX::XMMATRIX) / 4, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE, D3D12_SHADER_VISIBILITY_VERTEX);
    rootParameters[RootParameters::FontTexture].InitAsDescriptorTable(1, &descriptorRage,
        D3D12_SHADER_VISIBILITY_PIXEL);

    CD3DX12_STATIC_SAMPLER_DESC linearRepeatSampler(0, D3D12_FILTER_COMPARISON_MIN_MAG_MIP_POINT);
    linearRepeatSampler.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    linearRepeatSampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDescription;
    rootSignatureDescription.Init_1_1(RootParameters::NumRootParameters, rootParameters, 1, &linearRepeatSampler,
        rootSignatureFlags);

    m_rootSignature = app.CreateRootSignature(rootSignatureDescription.Desc_1_1);

    // clang-format off
    const D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(ImDrawVert, pos), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(ImDrawVert, uv), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(ImDrawVert, col), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };
    // clang-format on

    D3D12_BLEND_DESC blendDesc = {};
    blendDesc.RenderTarget[0].BlendEnable = true;
    blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
    blendDesc.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    D3D12_RASTERIZER_DESC rasterizerDesc = {};
    rasterizerDesc.FillMode = D3D12_FILL_MODE_SOLID;
    rasterizerDesc.CullMode = D3D12_CULL_MODE_NONE;
    rasterizerDesc.FrontCounterClockwise = FALSE;
    rasterizerDesc.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
    rasterizerDesc.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
    rasterizerDesc.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
    rasterizerDesc.DepthClipEnable = true;
    rasterizerDesc.MultisampleEnable = FALSE;
    rasterizerDesc.AntialiasedLineEnable = FALSE;
    rasterizerDesc.ForcedSampleCount = 0;
    rasterizerDesc.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

    D3D12_DEPTH_STENCIL_DESC depthStencilDesc = {};
    depthStencilDesc.DepthEnable = false;
    depthStencilDesc.StencilEnable = false;

    // Setup the pipeline state.
    struct PipelineStateStream
    {
        CD3DX12_PIPELINE_STATE_STREAM_ROOT_SIGNATURE        pRootSignature;
        CD3DX12_PIPELINE_STATE_STREAM_INPUT_LAYOUT          InputLayout;
        CD3DX12_PIPELINE_STATE_STREAM_PRIMITIVE_TOPOLOGY    PrimitiveTopologyType;
        CD3DX12_PIPELINE_STATE_STREAM_VS                    VS;
        CD3DX12_PIPELINE_STATE_STREAM_PS                    PS;
        CD3DX12_PIPELINE_STATE_STREAM_RENDER_TARGET_FORMATS RTVFormats;
        CD3DX12_PIPELINE_STATE_STREAM_SAMPLE_DESC           SampleDesc;
        CD3DX12_PIPELINE_STATE_STREAM_BLEND_DESC            BlendDesc;
        CD3DX12_PIPELINE_STATE_STREAM_RASTERIZER            RasterizerState;
        CD3DX12_PIPELINE_STATE_STREAM_DEPTH_STENCIL         DepthStencilState;
    } pipelineStateStream;

    pipelineStateStream.pRootSignature = m_rootSignature->GetRootSignature().Get();
    pipelineStateStream.InputLayout = { inputLayout, 3 };
    pipelineStateStream.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pipelineStateStream.VS = { g_ImGUI_VS, sizeof(g_ImGUI_VS) };
    pipelineStateStream.PS = { g_ImGUI_PS, sizeof(g_ImGUI_PS) };
    pipelineStateStream.RTVFormats = renderTarget.GetRenderTargetFormats();
    pipelineStateStream.SampleDesc = renderTarget.GetSampleDesc();
    pipelineStateStream.BlendDesc = CD3DX12_BLEND_DESC(blendDesc);
    pipelineStateStream.RasterizerState = CD3DX12_RASTERIZER_DESC(rasterizerDesc);
    pipelineStateStream.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC(depthStencilDesc);

    m_pipelineState = app.CreatePipelineStateObject(pipelineStateStream);
}

GUI::~GUI()
{
    Destroy();
}

void GUI::NewFrame()
{
    ImGui::SetCurrentContext(m_pImGuiCtx);
    m_frameTextures.clear();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
}

ImTextureID GUI::GetTextureID(const std::shared_ptr<Texture>& texture)
{
    if (!texture)
    {
        return FontTextureID;
    }
    m_frameTextures.push_back({ texture, nullptr });
    return FirstFrameTextureID + static_cast<ImTextureID>(m_frameTextures.size() - 1);
}

ImTextureID GUI::GetTextureID(const std::shared_ptr<ShaderResourceView>& srv)
{
    if (!srv)
    {
        return FontTextureID;
    }
    m_frameTextures.push_back({ nullptr, srv });
    return FirstFrameTextureID + static_cast<ImTextureID>(m_frameTextures.size() - 1);
}

void GUI::Render(const std::shared_ptr<CommandList>& commandList, const RenderTarget& renderTarget)
{
    assert(commandList);

    ImGui::SetCurrentContext(m_pImGuiCtx);
    ImGui::Render();

    ImGuiIO& io = ImGui::GetIO();
    ImDrawData* drawData = ImGui::GetDrawData();

    // Check if there is anything to render.
    if (!drawData || drawData->CmdListsCount == 0)
        return;

    ImVec2 displayPos = drawData->DisplayPos;

    commandList->SetPipelineState(m_pipelineState);
    commandList->SetGraphicsRootSignature(m_rootSignature);
    commandList->SetRenderTarget(renderTarget);

    // Set root arguments.
    //    DirectX::XMMATRIX projectionMatrix = DirectX::XMMatrixOrthographicRH( drawData->DisplaySize.x,
    //    drawData->DisplaySize.y, 0.0f, 1.0f );
    float L = drawData->DisplayPos.x;
    float R = drawData->DisplayPos.x + drawData->DisplaySize.x;
    float T = drawData->DisplayPos.y;
    float B = drawData->DisplayPos.y + drawData->DisplaySize.y;
    float mvp[4][4] = {
        { 2.0f / (R - L), 0.0f, 0.0f, 0.0f },
        { 0.0f, 2.0f / (T - B), 0.0f, 0.0f },
        { 0.0f, 0.0f, 0.5f, 0.0f },
        { (R + L) / (L - R), (T + B) / (B - T), 0.5f, 1.0f },
    };

    commandList->SetGraphics32BitConstants(RootParameters::MatrixCB, mvp);

    // Bind the texture referenced by a draw command (font atlas or an ImGui::Image() texture).
    ImTextureID boundTexture = ImTextureID_Invalid;
    auto bindTexture = [&](ImTextureID textureID)
    {
        if (textureID == boundTexture)
        {
            return;
        }
        boundTexture = textureID;

        const size_t index = static_cast<size_t>(textureID - FirstFrameTextureID);
        if (textureID >= FirstFrameTextureID && index < m_frameTextures.size())
        {
            const auto& frameTexture = m_frameTextures[index];
            if (frameTexture.srv)
            {
                commandList->SetShaderResourceView(RootParameters::FontTexture, 0, frameTexture.srv,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            }
            else
            {
                commandList->SetShaderResourceView(RootParameters::FontTexture, 0, frameTexture.texture,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            }
        }
        else
        {
            commandList->SetShaderResourceView(RootParameters::FontTexture, 0, m_fontSRV,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
    };
    bindTexture(FontTextureID);

    D3D12_VIEWPORT viewport = {};
    viewport.Width = drawData->DisplaySize.x;
    viewport.Height = drawData->DisplaySize.y;
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;

    commandList->SetViewport(viewport);
    commandList->SetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    const DXGI_FORMAT indexFormat = sizeof(ImDrawIdx) == 2 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;

    // It may happen that ImGui doesn't actually render anything. In this case,
    // any pending resource barriers in the commandList will not be flushed (since
    // resource barriers are only flushed when a draw command is executed).
    // In that case, manually flushing the resource barriers will ensure that
    // they are properly flushed before exiting this function.
    commandList->FlushResourceBarriers();

    for (int i = 0; i < drawData->CmdListsCount; ++i)
    {
        const ImDrawList* drawList = drawData->CmdLists[i];

        commandList->SetDynamicVertexBuffer(0, drawList->VtxBuffer.size(), sizeof(ImDrawVert),
            drawList->VtxBuffer.Data);
        commandList->SetDynamicIndexBuffer(drawList->IdxBuffer.size(), indexFormat, drawList->IdxBuffer.Data);

        for (int j = 0; j < drawList->CmdBuffer.size(); ++j)
        {
            const ImDrawCmd& drawCmd = drawList->CmdBuffer[j];
            if (drawCmd.UserCallback == ImDrawCallback_ResetRenderState)
            {
                // Sentinel value, not a function: our render state is set once per frame, nothing to reset.
                continue;
            }
            if (drawCmd.UserCallback)
            {
                drawCmd.UserCallback(drawList, &drawCmd);
            }
            else
            {
                ImVec4     clipRect = drawCmd.ClipRect;
                D3D12_RECT scissorRect;
                scissorRect.left = static_cast<LONG>(clipRect.x - displayPos.x);
                scissorRect.top = static_cast<LONG>(clipRect.y - displayPos.y);
                scissorRect.right = static_cast<LONG>(clipRect.z - displayPos.x);
                scissorRect.bottom = static_cast<LONG>(clipRect.w - displayPos.y);

                if (scissorRect.right - scissorRect.left > 0.0f && scissorRect.bottom - scissorRect.top > 0.0)
                {
                    bindTexture(drawCmd.GetTexID());
                    commandList->SetScissorRect(scissorRect);
                    commandList->DrawIndexed(drawCmd.ElemCount, 1, drawCmd.IdxOffset, drawCmd.VtxOffset);
                }
            }
        }
    }
}

void GUI::Destroy()
{
    ImGui::EndFrame();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext(m_pImGuiCtx);
    m_pImGuiCtx = nullptr;
}

void GUI::SetScaling(float scale)
{
    // The atlas is rasterized at m_fontDPIScale; scale relative to that.
    ImGui::GetStyle().FontScaleMain = scale / m_fontDPIScale;
}

LRESULT GUI::WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    return ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam);
}

//--------------------------------------------------------------------------------------
// Get surface information for a particular format
//--------------------------------------------------------------------------------------
void GetSurfaceInfo(_In_ size_t width, _In_ size_t height, _In_ DXGI_FORMAT fmt, size_t* outNumBytes,
    _Out_opt_ size_t* outRowBytes, _Out_opt_ size_t* outNumRows)
{
    size_t numBytes = 0;
    size_t rowBytes = 0;
    size_t numRows = 0;

    bool   bc = false;
    bool   packed = false;
    bool   planar = false;
    size_t bpe = 0;
    switch (fmt)
    {
    case DXGI_FORMAT_BC1_TYPELESS:
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB:
    case DXGI_FORMAT_BC4_TYPELESS:
    case DXGI_FORMAT_BC4_UNORM:
    case DXGI_FORMAT_BC4_SNORM:
        bc = true;
        bpe = 8;
        break;

    case DXGI_FORMAT_BC2_TYPELESS:
    case DXGI_FORMAT_BC2_UNORM:
    case DXGI_FORMAT_BC2_UNORM_SRGB:
    case DXGI_FORMAT_BC3_TYPELESS:
    case DXGI_FORMAT_BC3_UNORM:
    case DXGI_FORMAT_BC3_UNORM_SRGB:
    case DXGI_FORMAT_BC5_TYPELESS:
    case DXGI_FORMAT_BC5_UNORM:
    case DXGI_FORMAT_BC5_SNORM:
    case DXGI_FORMAT_BC6H_TYPELESS:
    case DXGI_FORMAT_BC6H_UF16:
    case DXGI_FORMAT_BC6H_SF16:
    case DXGI_FORMAT_BC7_TYPELESS:
    case DXGI_FORMAT_BC7_UNORM:
    case DXGI_FORMAT_BC7_UNORM_SRGB:
        bc = true;
        bpe = 16;
        break;

    case DXGI_FORMAT_R8G8_B8G8_UNORM:
    case DXGI_FORMAT_G8R8_G8B8_UNORM:
    case DXGI_FORMAT_YUY2:
        packed = true;
        bpe = 4;
        break;

    case DXGI_FORMAT_Y210:
    case DXGI_FORMAT_Y216:
        packed = true;
        bpe = 8;
        break;

    case DXGI_FORMAT_NV12:
    case DXGI_FORMAT_420_OPAQUE:
        planar = true;
        bpe = 2;
        break;

    case DXGI_FORMAT_P010:
    case DXGI_FORMAT_P016:
        planar = true;
        bpe = 4;
        break;
    }

    if (bc)
    {
        size_t numBlocksWide = 0;
        if (width > 0)
        {
            numBlocksWide = std::max<size_t>(1, (width + 3) / 4);
        }
        size_t numBlocksHigh = 0;
        if (height > 0)
        {
            numBlocksHigh = std::max<size_t>(1, (height + 3) / 4);
        }
        rowBytes = numBlocksWide * bpe;
        numRows = numBlocksHigh;
        numBytes = rowBytes * numBlocksHigh;
    }
    else if (packed)
    {
        rowBytes = ((width + 1) >> 1) * bpe;
        numRows = height;
        numBytes = rowBytes * height;
    }
    else if (fmt == DXGI_FORMAT_NV11)
    {
        rowBytes = ((width + 3) >> 2) * 4;
        numRows = height * 2;  // Direct3D makes this simplifying assumption, although it is larger than the 4:1:1 data
        numBytes = rowBytes * numRows;
    }
    else if (planar)
    {
        rowBytes = ((width + 1) >> 1) * bpe;
        numBytes = (rowBytes * height) + ((rowBytes * height + 1) >> 1);
        numRows = height + ((height + 1) >> 1);
    }
    else
    {
        size_t bpp = BitsPerPixel(fmt);
        rowBytes = (width * bpp + 7) / 8;  // round up to nearest byte
        numRows = height;
        numBytes = rowBytes * height;
    }

    if (outNumBytes)
    {
        *outNumBytes = numBytes;
    }
    if (outRowBytes)
    {
        *outRowBytes = rowBytes;
    }
    if (outNumRows)
    {
        *outNumRows = numRows;
    }
}
