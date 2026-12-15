#include "DX12/dx12_includes.h"

#include "editor/editor.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

#include "DX12/render_graph.h"
#include "resources/texture.h"

#include <cstring>
#include "UI/format_utils.h"

#include "editor_internal.h"

using namespace EV;
using namespace EV::EditorInternal;

namespace
{
    // Timeline cell colors: what a pass does with a texture.
    const ImU32 g_writeColor = IM_COL32(214, 120, 72, 255);
    const ImU32 g_readColor = IM_COL32(76, 150, 212, 255);
    const ImU32 g_lifetimeColor = IM_COL32(255, 255, 255, 18);

    // Passes tab row order. GPU times jitter every frame, so sorting by them each frame shuffles the rows too fast to
    // read: the order is redone once a second (by each pass's average over that second) or when a header is clicked.
    struct PassSortState
    {
        std::vector<int> order;    // row → pass index
        std::vector<double> sum;   // GPU ms per pass since the last sort
        std::vector<int> count;    // frames with a time per pass since the last sort
        double lastSortTime = -1.0;
    };
    PassSortState g_passSort;      // one Render Graph window, so one state
    constexpr double g_passSortInterval = 1.0; // seconds between re-sorts

    const char* GetPassType(const RenderGraphDebugInfo::Pass& pass)
    {
        if (pass.raster)
        {
            return "Raster";
        }
        // AS builds first: they also write a UAV scratch.
		const bool asBuild = std::any_of(pass.accesses.begin(), pass.accesses.end(),
			[](const RenderGraphDebugInfo::Access& access) { return access.access == RGAccess::AccelerationStructureWrite; });

        const bool uav = std::any_of(pass.accesses.begin(), pass.accesses.end(),
            [](const RenderGraphDebugInfo::Access& access) { return access.access == RGAccess::UnorderedAccess; });
        return asBuild ? "AS build" : (uav ? "Compute" : "Other");
    }

    std::string DescribeTexture(const RGTextureDesc& desc);

    std::string DescribeResource(const RenderGraphDebugInfo::Resource& resource)
    {
        if (!resource.isBuffer)
        {
            return DescribeTexture(resource.desc);
        }
        const auto& desc = resource.bufferDesc;
        if (desc.stride > 0)
        {
            char text[96];
            snprintf(text, sizeof(text), "%s, %llu x %u B", FormatBytes(desc.size).c_str(),
                static_cast<unsigned long long>(desc.size / desc.stride), desc.stride);
            return text;
        }
        return FormatBytes(desc.size) + ", raw";
    }

    std::string DescribeTexture(const RGTextureDesc& desc)
    {
        char text[96];
        if (desc.depthOrArraySize > 1)
        {
            snprintf(text, sizeof(text), "%ux%ux%u  %s", desc.width, desc.height, desc.depthOrArraySize, FormatUtils::GetName(desc.format));
        }
        else
        {
            snprintf(text, sizeof(text), "%ux%u  %s", desc.width, desc.height, FormatUtils::GetName(desc.format));
        }
        return text;
    }
}

void Editor::CaptureRenderGraphResource(const std::string& pass, const std::string& resource, bool isBuffer)
{
    // The copy is made while the next frame executes. A texture opens in the Texture Viewer once it exists,
    // a buffer in the Buffer tab.
    m_renderGraph->SetCapture(pass, resource);
    m_inspectRenderGraphCapture = !isBuffer;
    m_selectBufferCaptureTab = isBuffer;
    m_bufferViewFormat = -1;
    m_bufferViewColumns = 0;
}

void Editor::DrawRenderGraph()
{
    if (!m_showRenderGraph || !m_renderGraph)
    {
        return;
    }
    if (!ImGui::Begin(g_renderGraphWindow, &m_showRenderGraph))
    {
        ImGui::End();
        return;
    }

    const RenderGraphDebugInfo& info = m_renderGraph->GetDebugInfo();

    if (m_inspectRenderGraphCapture && info.captureFound && !info.captureIsBuffer && m_renderGraph->GetCapturedTexture())
    {
        InspectTexture(m_renderGraph->GetCapturedTexture());
        m_inspectRenderGraphCapture = false;
    }
    const bool bufferCapture = !m_renderGraph->GetCapturePass().empty() && info.captureIsBuffer;

    // Summary
    const auto culledCount = std::count_if(info.passes.begin(), info.passes.end(), [](const auto& pass) { return pass.culled; });
    bool profiling = m_renderGraph->IsProfilingEnabled();
    if (ImGui::Checkbox("GPU timings", &profiling))
    {
        m_renderGraph->SetProfilingEnabled(profiling);
    }
    ImGui::SameLine();
    ImGui::TextColored(g_colorTextDim, "%zu passes (%zu skipped), %zu resources, %s transient",
        info.passes.size(), static_cast<size_t>(culledCount), info.resources.size(), FormatBytes(info.transientMemory).c_str());
    if (profiling)
    {
        ImGui::SameLine();
        ImGui::TextColored(g_colorTextDim, "  GPU %.2f ms", info.gpuMilliseconds);
    }

    // Capture: a texture as it was right after a pass.
    if (!m_renderGraph->GetCapturePass().empty())
    {
        ImGui::TextColored(info.captureFound ? g_colorAccent : g_colorError, "Capturing '%s' after '%s'%s",
            m_renderGraph->GetCaptureResource().c_str(), m_renderGraph->GetCapturePass().c_str(),
            info.captureFound ? "" : " (that pass did not use it this frame)");
        ImGui::SameLine();
        if (ImGui::SmallButton("View"))
        {
            if (bufferCapture)
            {
                m_selectBufferCaptureTab = true;
            }
            else if (m_renderGraph->GetCapturedTexture())
            {
                InspectTexture(m_renderGraph->GetCapturedTexture());
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Stop"))
        {
            m_renderGraph->ClearCapture();
            m_inspectRenderGraphCapture = false;
        }
    }
    else
    {
        ImGui::TextColored(g_colorTextDim, "Click a cell in the Timeline (or Capture in a pass) to see a texture or buffer as it was after that pass");
    }

    if (ImGui::BeginTabBar("##rendergraphtabs"))
    {
        if (ImGui::BeginTabItem("Passes"))
        {
            DrawRenderGraphPasses(info);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Timeline"))
        {
            DrawRenderGraphTimeline(info);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Resources"))
        {
            DrawRenderGraphResources(info);
            ImGui::EndTabItem();
        }
        if (bufferCapture)
        {
            const ImGuiTabItemFlags flags = m_selectBufferCaptureTab ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
            if (ImGui::BeginTabItem("Buffer", nullptr, flags))
            {
                DrawRenderGraphBufferCapture();
                ImGui::EndTabItem();
            }
            m_selectBufferCaptureTab = false;
        }
        ImGui::EndTabBar();
    }

    ImGui::End();
}

void Editor::DrawRenderGraphPasses(const RenderGraphDebugInfo& info)
{
    if (m_selectedGraphPass >= static_cast<int>(info.passes.size()))
    {
        m_selectedGraphPass = -1;
    }

    float maxMilliseconds = 0.0f;
    for (const auto& pass : info.passes)
    {
        maxMilliseconds = std::max(maxMilliseconds, pass.gpuMilliseconds);
    }

    const float availableHeight = ImGui::GetContentRegionAvail().y;
    const float tableHeight = m_selectedGraphPass >= 0 ? std::max(availableHeight * 0.55f, ImGui::GetFrameHeightWithSpacing() * 4.0f) : availableHeight;

    const ImGuiTableFlags tableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
        ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Sortable;
    if (ImGui::BeginTable("##passes", 4, tableFlags, ImVec2(0.0f, tableHeight)))
    {
        // Sortable by "#" (the graph's pass order) or "GPU" (slowest first, the default, so the heavy passes are on
        // top even when the panel is small). Click a header to switch; "#" keeps each pass's index in the graph.
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("000").x);
        ImGui::TableSetupColumn("Pass", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 3.0f);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 0.8f);
        ImGui::TableSetupColumn("GPU", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_DefaultSort |
            ImGuiTableColumnFlags_PreferSortDescending, 2.0f);
        ImGui::TableHeadersRow();

        // Row order: pass indices, sorted by the active column (skipped passes, -1 ms, end up last when slowest first).
        // Each frame adds its times to the running sums; the order itself only changes once a second (g_passSort).
        PassSortState& sortState = g_passSort;
        const size_t passCount = info.passes.size();
        if (sortState.sum.size() != passCount) // another graph (scene change): start over
        {
            sortState.sum.assign(passCount, 0.0);
            sortState.count.assign(passCount, 0);
            sortState.order.clear();
        }
        for (size_t i = 0; i < passCount; ++i)
        {
            if (info.passes[i].gpuMilliseconds >= 0.0f)
            {
                sortState.sum[i] += info.passes[i].gpuMilliseconds;
                ++sortState.count[i];
            }
        }

        ImGuiTableSortSpecs* sortSpecs = ImGui::TableGetSortSpecs();
        const double now = ImGui::GetTime();
        bool resort = sortState.order.size() != passCount || now - sortState.lastSortTime >= g_passSortInterval;
        if (sortSpecs && sortSpecs->SpecsDirty) // a header was clicked
        {
            resort = true;
            sortSpecs->SpecsDirty = false;
        }
        if (resort)
        {
            std::vector<float> averageMilliseconds(passCount);
            for (size_t i = 0; i < passCount; ++i)
            {
                averageMilliseconds[i] = sortState.count[i] > 0
                    ? static_cast<float>(sortState.sum[i] / sortState.count[i]) : info.passes[i].gpuMilliseconds;
            }

            sortState.order.resize(passCount);
            std::iota(sortState.order.begin(), sortState.order.end(), 0);
            if (sortSpecs && sortSpecs->SpecsCount > 0)
            {
                const ImGuiTableColumnSortSpecs& spec = sortSpecs->Specs[0];
                const bool descending = spec.SortDirection == ImGuiSortDirection_Descending;
                if (spec.ColumnIndex == 3)
                {
                    std::stable_sort(sortState.order.begin(), sortState.order.end(), [&](int a, int b)
                    {
                        return descending ? averageMilliseconds[a] > averageMilliseconds[b]
                                          : averageMilliseconds[a] < averageMilliseconds[b];
                    });
                }
                else if (descending)
                {
                    std::reverse(sortState.order.begin(), sortState.order.end());
                }
            }

            std::fill(sortState.sum.begin(), sortState.sum.end(), 0.0);
            std::fill(sortState.count.begin(), sortState.count.end(), 0);
            sortState.lastSortTime = now;
        }

        for (const int i : sortState.order)
        {
            const auto& pass = info.passes[i];
            ImGui::PushID(i);
            ImGui::TableNextRow();

            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(g_colorTextDim, "%d", i);

            ImGui::TableSetColumnIndex(1);
            if (pass.culled)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, g_colorTextDim);
            }
            if (ImGui::Selectable(pass.name.c_str(), m_selectedGraphPass == i, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap))
            {
                m_selectedGraphPass = m_selectedGraphPass == i ? -1 : i;
            }
            if (pass.culled)
            {
                ImGui::PopStyleColor();
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Skipped: nothing uses what this pass writes");
                }
            }

            ImGui::TableSetColumnIndex(2);
            ImGui::TextColored(g_colorTextDim, "%s", pass.culled ? "Skipped" : GetPassType(pass));

            ImGui::TableSetColumnIndex(3);
            if (pass.gpuMilliseconds >= 0.0f)
            {
                // A bar relative to the slowest pass, with the time on it.
                const float fraction = maxMilliseconds > 0.0f ? pass.gpuMilliseconds / maxMilliseconds : 0.0f;
                char label[32];
                snprintf(label, sizeof(label), "%.3f ms", pass.gpuMilliseconds);
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, g_colorAccent);
                ImGui::ProgressBar(fraction, ImVec2(-1.0f, ImGui::GetTextLineHeight()), label);
                ImGui::PopStyleColor();
            }
            else
            {
                ImGui::TextColored(g_colorTextDim, "-");
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    if (m_selectedGraphPass < 0)
    {
        return;
    }

    // The textures the selected pass uses.
    const auto& pass = info.passes[m_selectedGraphPass];
    ImGui::Separator();
    ImGui::Text("%s", pass.name.c_str());
    ImGui::SameLine();
    ImGui::TextColored(g_colorTextDim, "(%s)", pass.culled ? "skipped" : GetPassType(pass));

    for (size_t i = 0; i < pass.accesses.size(); ++i)
    {
        const auto& access = pass.accesses[i];
        const auto& resource = info.resources[access.resource];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TextColored(IsWriteAccess(access.access) ? ImGui::ColorConvertU32ToFloat4(g_writeColor) : ImGui::ColorConvertU32ToFloat4(g_readColor),
            "%s", IsWriteAccess(access.access) ? "Write" : "Read ");
        ImGui::SameLine();
        ImGui::Text("%s", resource.name.c_str());
        ImGui::SameLine();
        ImGui::TextColored(g_colorTextDim, "%s, %s%s", GetAccessName(access.access), DescribeResource(resource).c_str(),
            resource.imported ? ", imported" : "");
        if (!pass.culled)
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Capture"))
            {
                CaptureRenderGraphResource(pass.name, resource.name, resource.isBuffer);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Show %s as it is right after this pass", resource.name.c_str());
            }
        }
        ImGui::PopID();
    }
}

void Editor::DrawRenderGraphTimeline(const RenderGraphDebugInfo& info)
{
    // Rows are textures, columns are passes in execution order (like the Frostbite FrameGraph visualization).
    const float cell = std::floor(ImGui::GetTextLineHeight() * 1.2f);
    float nameWidth = 0.0f;
    for (const auto& resource : info.resources)
    {
        nameWidth = std::max(nameWidth, ImGui::CalcTextSize(resource.name.c_str()).x);
    }
    nameWidth += ImGui::GetStyle().ItemSpacing.x * 2.0f;

    const float width = nameWidth + cell * info.passes.size();
    const float height = cell * (info.resources.size() + 1);

    ImGui::BeginChild("##timeline", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##timelinecanvas", ImVec2(width, height));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    const ImVec2 mouse = ImGui::GetIO().MousePos;

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 dimColor = ImGui::ColorConvertFloat4ToU32(g_colorTextDim);

    // Header: pass numbers (hover for the name).
    for (size_t p = 0; p < info.passes.size(); ++p)
    {
        char number[8];
        snprintf(number, sizeof(number), "%zu", p);
        const ImVec2 position(origin.x + nameWidth + cell * p + 2.0f, origin.y);
        drawList->AddText(position, info.passes[p].culled ? dimColor : textColor, number);
    }

    int hoveredPass = -1;
    int hoveredResource = -1;
    if (hovered && mouse.x >= origin.x + nameWidth)
    {
        hoveredPass = static_cast<int>((mouse.x - origin.x - nameWidth) / cell);
        hoveredResource = static_cast<int>((mouse.y - origin.y) / cell) - 1;
        if (hoveredPass >= static_cast<int>(info.passes.size()))
        {
            hoveredPass = -1;
        }
        if (hoveredResource >= static_cast<int>(info.resources.size()))
        {
            hoveredResource = -1;
        }
    }

    for (size_t r = 0; r < info.resources.size(); ++r)
    {
        const auto& resource = info.resources[r];
        const float y = origin.y + cell * (r + 1);
        drawList->AddText(ImVec2(origin.x, y), resource.imported ? textColor : ImGui::ColorConvertFloat4ToU32(g_colorAccent), resource.name.c_str());

        // How long the texture is in use.
        if (resource.firstPass >= 0)
        {
            drawList->AddRectFilled(ImVec2(origin.x + nameWidth + cell * resource.firstPass, y + 1.0f),
                ImVec2(origin.x + nameWidth + cell * (resource.lastPass + 1), y + cell - 1.0f), g_lifetimeColor);
        }
    }

    for (size_t p = 0; p < info.passes.size(); ++p)
    {
        const auto& pass = info.passes[p];
        for (const auto& access : pass.accesses)
        {
            const float x = origin.x + nameWidth + cell * p;
            const float y = origin.y + cell * (access.resource + 1);
            ImU32 color = IsWriteAccess(access.access) ? g_writeColor : g_readColor;
            if (pass.culled)
            {
                color = (color & 0x00FFFFFF) | 0x50000000;
            }
            drawList->AddRectFilled(ImVec2(x + 2.0f, y + 2.0f), ImVec2(x + cell - 2.0f, y + cell - 2.0f), color, 2.0f);
        }
    }

    // Highlight the capture.
    for (size_t p = 0; p < info.passes.size(); ++p)
    {
        if (info.passes[p].name != m_renderGraph->GetCapturePass())
        {
            continue;
        }
        for (size_t r = 0; r < info.resources.size(); ++r)
        {
            if (info.resources[r].name == m_renderGraph->GetCaptureResource())
            {
                const ImVec2 min(origin.x + nameWidth + cell * p, origin.y + cell * (r + 1));
                drawList->AddRect(min, ImVec2(min.x + cell, min.y + cell), IM_COL32(255, 255, 0, 255), 2.0f, 0, 2.0f);
            }
        }
    }

    // Hover: what the cell is; click: capture it.
    if (hoveredPass >= 0)
    {
        const auto& pass = info.passes[hoveredPass];
        const RenderGraphDebugInfo::Access* access = nullptr;
        if (hoveredResource >= 0)
        {
            for (const auto& candidate : pass.accesses)
            {
                if (candidate.resource == static_cast<uint32_t>(hoveredResource))
                {
                    access = &candidate;
                }
            }
        }

        ImGui::BeginTooltip();
        ImGui::Text("%d: %s%s", hoveredPass, pass.name.c_str(), pass.culled ? " (skipped)" : "");
        if (pass.gpuMilliseconds >= 0.0f)
        {
            ImGui::TextColored(g_colorTextDim, "%.3f ms", pass.gpuMilliseconds);
        }
        if (access)
        {
            ImGui::Text("%s (%s): %s", info.resources[hoveredResource].name.c_str(),
                info.resources[hoveredResource].isBuffer ? "buffer" : "texture", GetAccessName(access->access));
            if (!pass.culled)
            {
                ImGui::TextColored(g_colorTextDim, "Click to see it as it is after this pass");
            }
        }
        ImGui::EndTooltip();

        if (clicked && access && !pass.culled)
        {
            CaptureRenderGraphResource(pass.name, info.resources[hoveredResource].name, info.resources[hoveredResource].isBuffer);
        }
    }

    ImGui::EndChild();
}

void Editor::DrawRenderGraphResources(const RenderGraphDebugInfo& info)
{
    const ImGuiTableFlags tableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
        ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    if (!ImGui::BeginTable("##resources", 5, tableFlags))
    {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Resource", ImGuiTableColumnFlags_WidthStretch, 2.5f);
    ImGui::TableSetupColumn("Size / format", ImGuiTableColumnFlags_WidthStretch, 2.5f);
    ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthStretch, 0.8f);
    ImGui::TableSetupColumn("Used by passes", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("View").x + ImGui::GetStyle().FramePadding.x * 2.0f);
    ImGui::TableHeadersRow();

    for (size_t i = 0; i < info.resources.size(); ++i)
    {
        const auto& resource = info.resources[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(resource.name.c_str());
        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted(DescribeResource(resource).c_str());
        ImGui::TableSetColumnIndex(2);
        ImGui::TextColored(resource.imported ? g_colorTextDim : g_colorAccent, "%s %s", resource.imported ? "Imported" : "Transient",
            resource.isBuffer ? "buffer" : "texture");
        ImGui::TableSetColumnIndex(3);
        if (resource.firstPass >= 0)
        {
            ImGui::Text("%d - %d", resource.firstPass, resource.lastPass);
        }
        else
        {
            ImGui::TextColored(g_colorTextDim, "unused");
        }
        ImGui::TableSetColumnIndex(4);
        if (resource.isBuffer)
        {
            // Buffers are read back: capture them after the last pass that uses them.
            if (resource.lastPass >= 0 && ImGui::SmallButton("View"))
            {
                CaptureRenderGraphResource(info.passes[resource.lastPass].name, resource.name, true);
            }
        }
        else if (const auto texture = resource.texture.lock(); texture && ImGui::SmallButton("View"))
        {
            // The texture as it is at the end of the frame.
            InspectTexture(texture);
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void Editor::DrawRenderGraphBufferCapture()
{
    const auto& data = m_renderGraph->GetCapturedBufferData();
    const auto& desc = m_renderGraph->GetCapturedBufferDesc();
    if (data.empty())
    {
        ImGui::TextColored(g_colorTextDim, "Waiting for the GPU: buffer data arrives a few frames after it is copied");
        return;
    }

    // 32 bit values, or 16 bit values for buffers with a 2 byte stride (16 bit index buffers).
    static const char* formats[] = { "Float", "Int", "Uint", "Hex", "Uint16", "Hex16" };
    if (m_bufferViewFormat < 0)
    {
        m_bufferViewFormat = desc.stride == 2 ? 4 : 0;
    }
    ImGui::SetNextItemWidth(100.0f);
    ImGui::Combo("View as", &m_bufferViewFormat, formats, IM_ARRAYSIZE(formats));
    ImGui::SameLine();
    const uint32_t valueSize = m_bufferViewFormat >= 4 ? 2 : 4;

    // One element per row for structured buffers (when the stride is a whole number of values).
    const bool elementRows = desc.stride > 0 && desc.stride % valueSize == 0 && desc.stride / valueSize > 1;
    const int strideColumns = elementRows ? static_cast<int>(desc.stride / valueSize) : (valueSize == 2 ? 8 : 4);
    int columns = m_bufferViewColumns > 0 ? m_bufferViewColumns : strideColumns;
    ImGui::SetNextItemWidth(100.0f);
    if (ImGui::InputInt("Values per row", &columns))
    {
        m_bufferViewColumns = std::clamp(columns, 1, 64);
    }
    columns = std::clamp(columns, 1, 64);
    ImGui::SameLine();
    ImGui::TextColored(g_colorTextDim, "%s of %s%s", FormatBytes(data.size()).c_str(), FormatBytes(desc.size).c_str(),
        desc.size > data.size() ? " (shows the start)" : "");

    const bool showElements = elementRows && columns == strideColumns;
    const size_t valueCount = (data.size() + valueSize - 1) / valueSize;
    const int rowCount = static_cast<int>((valueCount + columns - 1) / columns);

    const ImGuiTableFlags tableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY |
        ImGuiTableFlags_ScrollX | ImGuiTableFlags_SizingFixedFit;
    if (!ImGui::BeginTable("##buffer", columns + 1, tableFlags))
    {
        return;
    }
    ImGui::TableSetupScrollFreeze(1, 1);
    ImGui::TableSetupColumn(showElements ? "Element" : "Offset");
    for (int c = 0; c < columns; ++c)
    {
        char label[16];
        snprintf(label, sizeof(label), "+%u", c * valueSize);
        ImGui::TableSetupColumn(label);
    }
    ImGui::TableHeadersRow();

    ImGuiListClipper clipper;
    clipper.Begin(rowCount);
    while (clipper.Step())
    {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
        {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            if (showElements)
            {
                ImGui::TextColored(g_colorTextDim, "%d", row);
            }
            else
            {
                ImGui::TextColored(g_colorTextDim, "0x%08zX", static_cast<size_t>(row) * columns * valueSize);
            }

            for (int c = 0; c < columns; ++c)
            {
                const size_t index = static_cast<size_t>(row) * columns + c;
                if (index >= valueCount)
                {
                    break;
                }
                // The last value may be cut off by the end of the data; the missing bytes read as zero.
                uint32_t value = 0;
                const size_t offset = index * valueSize;
                memcpy(&value, data.data() + offset, std::min<size_t>(valueSize, data.size() - offset));

                ImGui::TableSetColumnIndex(c + 1);
                switch (m_bufferViewFormat)
                {
                case 0:
                {
                    float f = 0.0f;
                    memcpy(&f, &value, sizeof(f));
                    ImGui::Text("%g", f);
                    break;
                }
                case 1: ImGui::Text("%d", static_cast<int32_t>(value)); break;
                case 2: ImGui::Text("%u", value); break;
                case 3: ImGui::Text("%08X", value); break;
                case 4: ImGui::Text("%u", value & 0xFFFF); break;
                default: ImGui::Text("%04X", value & 0xFFFF); break;
                }
            }
        }
    }
    ImGui::EndTable();
}
