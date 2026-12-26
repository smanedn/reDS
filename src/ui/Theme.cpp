#include "ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace reDS::UI
{

namespace
{
ThemePalette g_palette{};
Fonts g_fonts{};
}

const ThemePalette& Palette() { return g_palette; }
const Fonts& GetFonts() { return g_fonts; }

Fonts& LoadAppFonts(ImGuiIO& io)
{
    io.Fonts->Clear();
    const char* regCandidates[] = {
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf"
    };
    const char* boldCandidates[] = {
        "C:/Windows/Fonts/seguisb.ttf",
        "C:/Windows/Fonts/segoeuib.ttf",
        "C:/Windows/Fonts/arialbd.ttf"
    };

    const char* regPath = nullptr;
    for (const char* p : regCandidates)
    {
        if (std::filesystem::exists(p)) { regPath = p; break; }
    }
    const char* boldPath = nullptr;
    for (const char* p : boldCandidates)
    {
        if (std::filesystem::exists(p)) { boldPath = p; break; }
    }

    if (regPath)
    {
        g_fonts.regular = io.Fonts->AddFontFromFileTTF(regPath, 16.5f);
        g_fonts.small = io.Fonts->AddFontFromFileTTF(regPath, 13.5f);
    }
    else
    {
        g_fonts.regular = io.Fonts->AddFontDefault();
        g_fonts.small = g_fonts.regular;
    }

    if (boldPath)
    {
        g_fonts.bold = io.Fonts->AddFontFromFileTTF(boldPath, 16.5f);
        g_fonts.title = io.Fonts->AddFontFromFileTTF(boldPath, 26.0f);
    }
    else
    {
        g_fonts.bold = g_fonts.regular;
        g_fonts.title = g_fonts.regular;
    }

    io.FontDefault = g_fonts.regular;
    return g_fonts;
}

void ApplyTheme(bool darkMode)
{
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 14.0f;
    s.ChildRounding = 14.0f;
    s.FrameRounding = 10.0f;
    s.PopupRounding = 12.0f;
    s.ScrollbarRounding = 10.0f;
    s.GrabRounding = 12.0f;
    s.TabRounding = 10.0f;

    s.WindowPadding = ImVec2(18, 16);
    s.FramePadding = ImVec2(12, 7);
    s.ItemSpacing = ImVec2(10, 10);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.WindowBorderSize = 1.0f;
    s.ChildBorderSize = 1.0f;
    s.FrameBorderSize = 0.0f;
    s.ScrollbarSize = 10.0f;

    if (!darkMode)
    {
        // Authentic reDS Light Apple Glass aesthetic (from video frames 00:50-00:54 & 02:56!)
        g_palette.bgCanvas      = ImVec4(0.93f, 0.96f, 0.995f, 1.00f);
        g_palette.cardBg        = ImVec4(0.99f, 0.995f, 1.00f, 0.92f);
        g_palette.cardBgHover   = ImVec4(0.95f, 0.975f, 1.00f, 0.98f);
        g_palette.panelGlass    = ImVec4(0.96f, 0.98f, 1.00f, 0.90f);
        g_palette.border        = ImVec4(0.82f, 0.87f, 0.93f, 0.85f);
        g_palette.accent        = ImVec4(0.06f, 0.45f, 0.96f, 1.00f); // Crisp Apple Blue
        g_palette.accentHover   = ImVec4(0.14f, 0.53f, 1.00f, 1.00f);
        g_palette.textPrimary   = ImVec4(0.10f, 0.13f, 0.18f, 1.00f);
        g_palette.textSecondary = ImVec4(0.42f, 0.48f, 0.56f, 1.00f);
        g_palette.trackOff      = ImVec4(0.80f, 0.84f, 0.89f, 1.00f);
        g_palette.danger        = ImVec4(0.90f, 0.24f, 0.24f, 1.00f);
        g_palette.success       = ImVec4(0.14f, 0.68f, 0.36f, 1.00f);
    }
    else
    {
        g_palette.bgCanvas      = ImVec4(0.08f, 0.10f, 0.13f, 1.00f);
        g_palette.cardBg        = ImVec4(0.13f, 0.16f, 0.20f, 0.94f);
        g_palette.cardBgHover   = ImVec4(0.18f, 0.22f, 0.28f, 0.98f);
        g_palette.panelGlass    = ImVec4(0.11f, 0.13f, 0.17f, 0.92f);
        g_palette.border        = ImVec4(0.24f, 0.29f, 0.36f, 0.80f);
        g_palette.accent        = ImVec4(0.16f, 0.55f, 1.00f, 1.00f);
        g_palette.accentHover   = ImVec4(0.26f, 0.62f, 1.00f, 1.00f);
        g_palette.textPrimary   = ImVec4(0.94f, 0.96f, 0.99f, 1.00f);
        g_palette.textSecondary = ImVec4(0.60f, 0.66f, 0.74f, 1.00f);
        g_palette.trackOff      = ImVec4(0.28f, 0.32f, 0.38f, 1.00f);
        g_palette.danger        = ImVec4(0.94f, 0.32f, 0.32f, 1.00f);
        g_palette.success       = ImVec4(0.20f, 0.78f, 0.46f, 1.00f);
    }

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]                 = g_palette.textPrimary;
    c[ImGuiCol_TextDisabled]         = g_palette.textSecondary;
    c[ImGuiCol_WindowBg]             = g_palette.panelGlass;
    c[ImGuiCol_ChildBg]              = g_palette.cardBg;
    c[ImGuiCol_PopupBg]              = g_palette.cardBg;
    c[ImGuiCol_Border]               = g_palette.border;
    c[ImGuiCol_BorderShadow]         = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg]              = darkMode ? ImVec4(0.18f, 0.21f, 0.27f, 1.0f) : ImVec4(0.92f, 0.94f, 0.97f, 1.0f);
    c[ImGuiCol_FrameBgHovered]       = darkMode ? ImVec4(0.22f, 0.26f, 0.33f, 1.0f) : ImVec4(0.87f, 0.91f, 0.96f, 1.0f);
    c[ImGuiCol_FrameBgActive]        = darkMode ? ImVec4(0.25f, 0.30f, 0.38f, 1.0f) : ImVec4(0.83f, 0.88f, 0.95f, 1.0f);
    c[ImGuiCol_TitleBg]              = g_palette.panelGlass;
    c[ImGuiCol_TitleBgActive]        = g_palette.panelGlass;
    c[ImGuiCol_MenuBarBg]            = g_palette.panelGlass;
    c[ImGuiCol_ScrollbarBg]          = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab]        = g_palette.trackOff;
    c[ImGuiCol_ScrollbarGrabHovered] = g_palette.textSecondary;
    c[ImGuiCol_ScrollbarGrabActive]  = g_palette.accent;
    c[ImGuiCol_CheckMark]            = g_palette.accent;
    c[ImGuiCol_SliderGrab]           = g_palette.accent;
    c[ImGuiCol_SliderGrabActive]     = g_palette.accentHover;
    c[ImGuiCol_Button]               = darkMode ? ImVec4(0.20f, 0.24f, 0.30f, 1.0f) : ImVec4(0.96f, 0.97f, 0.99f, 1.0f);
    c[ImGuiCol_ButtonHovered]        = g_palette.cardBgHover;
    c[ImGuiCol_ButtonActive]         = g_palette.accent;
    c[ImGuiCol_Header]               = ImVec4(g_palette.accent.x, g_palette.accent.y, g_palette.accent.z, 0.16f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(g_palette.accent.x, g_palette.accent.y, g_palette.accent.z, 0.26f);
    c[ImGuiCol_HeaderActive]         = ImVec4(g_palette.accent.x, g_palette.accent.y, g_palette.accent.z, 0.36f);
    c[ImGuiCol_Separator]            = g_palette.border;
}

bool ToggleSwitch(const char* id, bool* v)
{
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float h = 24.0f;
    const float w = 44.0f;
    const float r = h * 0.5f;

    ImGui::InvisibleButton(id, ImVec2(w, h));
    bool clicked = ImGui::IsItemClicked();
    if (clicked) *v = !(*v);

    ImU32 bgCol = ImGui::ColorConvertFloat4ToU32(*v ? g_palette.accent : g_palette.trackOff);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), bgCol, r);

    float knobX = *v ? (p.x + w - r) : (p.x + r);
    // Subtle drop shadow under knob
    dl->AddCircleFilled(ImVec2(knobX, p.y + r + 1.0f), r - 2.5f, IM_COL32(0, 0, 0, 35));
    dl->AddCircleFilled(ImVec2(knobX, p.y + r), r - 2.5f, IM_COL32(255, 255, 255, 255));
    return clicked;
}

bool SettingToggleRow(const char* title, const char* subtitle, bool* v)
{
    ImGui::PushID(title);
    float availW = ImGui::GetContentRegionAvail().x;
    ImVec2 start = ImGui::GetCursorPos();

    ImGui::BeginGroup();
    if (g_fonts.bold) ImGui::PushFont(g_fonts.bold);
    ImGui::TextUnformatted(title);
    if (g_fonts.bold) ImGui::PopFont();
    if (subtitle && *subtitle)
    {
        if (g_fonts.small) ImGui::PushFont(g_fonts.small);
        ImGui::TextColored(g_palette.textSecondary, "%s", subtitle);
        if (g_fonts.small) ImGui::PopFont();
    }
    ImGui::EndGroup();

    float rowH = ImGui::GetItemRectSize().y;
    ImGui::SetCursorPos(ImVec2(start.x + availW - 46.0f, start.y + std::max(0.0f, (rowH - 24.0f) * 0.5f)));
    bool changed = ToggleSwitch("##sw", v);

    ImGui::SetCursorPos(ImVec2(start.x, start.y + std::max(rowH, 28.0f) + 8.0f));
    ImGui::PopID();
    return changed;
}

bool SegmentedControl(const char* id, int* current, const char* const* labels, int count)
{
    if (count <= 0) return false;
    ImGui::PushID(id);
    float totalW = ImGui::GetContentRegionAvail().x;
    float h = 34.0f;
    float segW = totalW / static_cast<float>(count);

    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Outer pill container
    ImU32 bgCol = ImGui::ColorConvertFloat4ToU32(
        ImVec4(g_palette.trackOff.x, g_palette.trackOff.y, g_palette.trackOff.z, 0.45f));
    dl->AddRectFilled(pos, ImVec2(pos.x + totalW, pos.y + h), bgCol, h * 0.5f);
    dl->AddRect(pos, ImVec2(pos.x + totalW, pos.y + h),
                ImGui::ColorConvertFloat4ToU32(g_palette.border), h * 0.5f, 0, 1.0f);

    bool changed = false;
    for (int i = 0; i < count; ++i)
    {
        ImVec2 segMin(pos.x + i * segW + 2.0f, pos.y + 2.0f);
        ImVec2 segMax(pos.x + (i + 1) * segW - 2.0f, pos.y + h - 2.0f);

        ImGui::SetCursorScreenPos(segMin);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##seg", ImVec2(segMax.x - segMin.x, segMax.y - segMin.y)))
        {
            if (*current != i)
            {
                *current = i;
                changed = true;
            }
        }
        bool active = (*current == i);
        bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();

        if (active)
        {
            dl->AddRectFilled(segMin, segMax, ImGui::ColorConvertFloat4ToU32(g_palette.accent), (h - 4.0f) * 0.5f);
        }
        else if (hovered)
        {
            dl->AddRectFilled(segMin, segMax, IM_COL32(128, 150, 180, 35), (h - 4.0f) * 0.5f);
        }

        if (g_fonts.bold && active) ImGui::PushFont(g_fonts.bold);
        ImVec2 ts = ImGui::CalcTextSize(labels[i]);
        ImVec2 textPos(segMin.x + (segMax.x - segMin.x - ts.x) * 0.5f,
                       segMin.y + (segMax.y - segMin.y - ts.y) * 0.5f);
        ImU32 txtCol = active ? IM_COL32(255, 255, 255, 255)
                              : ImGui::ColorConvertFloat4ToU32(g_palette.textPrimary);
        dl->AddText(textPos, txtCol, labels[i]);
        if (g_fonts.bold && active) ImGui::PopFont();
    }

    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + h + 8.0f));
    ImGui::PopID();
    return changed;
}

bool CleanSliderFloat(const char* label, float* v, float minV, float maxV, const char* fmt)
{
    ImGui::PushID(label);
    if (g_fonts.small) ImGui::PushFont(g_fonts.small);
    ImGui::TextColored(g_palette.textSecondary, "%s", label);
    if (g_fonts.small) ImGui::PopFont();

    float availW = ImGui::GetContentRegionAvail().x;
    char valBuf[32];
    std::snprintf(valBuf, sizeof(valBuf), fmt, *v);

    ImVec2 rowStart = ImGui::GetCursorScreenPos();
    ImGui::TextUnformatted(valBuf);
    float valW = 46.0f;

    float trackX = rowStart.x + valW;
    float trackW = std::max(60.0f, availW - valW - 4.0f);
    float trackH = 22.0f;

    ImGui::SetCursorScreenPos(ImVec2(trackX, rowStart.y));
    ImGui::InvisibleButton("##sl", ImVec2(trackW, trackH));
    bool changed = false;
    if (ImGui::IsItemActive())
    {
        float mx = ImGui::GetIO().MousePos.x;
        float t = std::clamp((mx - trackX) / trackW, 0.0f, 1.0f);
        float newV = minV + t * (maxV - minV);
        if (std::fabs(newV - *v) > 1e-5f)
        {
            *v = newV;
            changed = true;
        }
    }

    float t = std::clamp((*v - minV) / std::max(maxV - minV, 1e-5f), 0.0f, 1.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float cy = rowStart.y + trackH * 0.5f;
    float knobX = trackX + t * trackW;

    dl->AddRectFilled(ImVec2(trackX, cy - 3.0f), ImVec2(trackX + trackW, cy + 3.0f),
                      ImGui::ColorConvertFloat4ToU32(g_palette.trackOff), 3.0f);
    dl->AddRectFilled(ImVec2(trackX, cy - 3.0f), ImVec2(knobX, cy + 3.0f),
                      ImGui::ColorConvertFloat4ToU32(g_palette.accent), 3.0f);

    dl->AddCircleFilled(ImVec2(knobX, cy + 1.0f), 9.0f, IM_COL32(0, 0, 0, 40));
    dl->AddCircleFilled(ImVec2(knobX, cy), 8.5f, IM_COL32(255, 255, 255, 255));
    dl->AddCircle(ImVec2(knobX, cy), 8.5f, ImGui::ColorConvertFloat4ToU32(g_palette.border), 0, 1.2f);

    ImGui::SetCursorScreenPos(ImVec2(rowStart.x, rowStart.y + trackH + 8.0f));
    ImGui::PopID();
    return changed;
}

bool CleanSliderInt(const char* label, int* v, int minV, int maxV, const char* fmt)
{
    float fv = static_cast<float>(*v);
    char buf[32];
    std::snprintf(buf, sizeof(buf), fmt, *v);
    bool ch = CleanSliderFloat(label, &fv, static_cast<float>(minV), static_cast<float>(maxV), "%.0f");
    int nv = static_cast<int>(std::lround(fv));
    if (nv != *v)
    {
        *v = nv;
        return true;
    }
    return ch;
}

bool PillButton(const char* label, bool primary, ImVec2 size)
{
    if (primary)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, g_palette.accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, g_palette.accentHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, g_palette.accent);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    }
    else
    {
        ImGui::PushStyleColor(ImGuiCol_Border, g_palette.border);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.0f);
    bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleVar();

    if (primary)
        ImGui::PopStyleColor(4);
    else
    {
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(1);
    }
    return clicked;
}

void BeginGlassCard(const char* id, ImVec2 size)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, g_palette.cardBg);
    ImGui::PushStyleColor(ImGuiCol_Border, g_palette.border);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 14));
    ImGui::BeginChild(id, size, ImGuiChildFlags_Border | ImGuiChildFlags_AlwaysUseWindowPadding);
}

void EndGlassCard()
{
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

} // namespace reDS::UI
