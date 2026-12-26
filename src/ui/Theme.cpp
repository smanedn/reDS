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
int g_cursorPalette = 0;
constexpr float kPi = 3.14159265358979323846f;
} // namespace

const ThemePalette& Palette() { return g_palette; }
const Fonts& GetFonts() { return g_fonts; }

void SetCursorPalette(int index) { g_cursorPalette = std::clamp(index, 0, 3); }
int GetCursorPalette() { return g_cursorPalette; }

Fonts& LoadAppFonts(ImGuiIO& io)
{
    io.Fonts->Clear();
    const char* regCandidates[] = {
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf"
    };
    const char* semiCandidates[] = {
        "C:/Windows/Fonts/seguisb.ttf",
        "C:/Windows/Fonts/segoeuib.ttf",
        "C:/Windows/Fonts/arialbd.ttf"
    };
    const char* boldCandidates[] = {
        "C:/Windows/Fonts/segoeuib.ttf",
        "C:/Windows/Fonts/seguisb.ttf",
        "C:/Windows/Fonts/arialbd.ttf"
    };
    const char* boldItalicCandidates[] = {
        "C:/Windows/Fonts/segoeuiz.ttf",
        "C:/Windows/Fonts/arialbi.ttf",
        "C:/Windows/Fonts/segoeuib.ttf"
    };

    auto pickFirst = [](const char* const* list, size_t n) -> const char* {
        for (size_t i = 0; i < n; ++i)
            if (std::filesystem::exists(list[i])) return list[i];
        return nullptr;
    };

    const char* regPath = pickFirst(regCandidates, 2);
    const char* semiPath = pickFirst(semiCandidates, 3);
    const char* boldPath = pickFirst(boldCandidates, 3);
    const char* biPath = pickFirst(boldItalicCandidates, 3);

    if (regPath)
    {
        g_fonts.regular = io.Fonts->AddFontFromFileTTF(regPath, 14.5f);
        g_fonts.small = io.Fonts->AddFontFromFileTTF(regPath, 12.5f);
    }
    else
    {
        g_fonts.regular = io.Fonts->AddFontDefault();
        g_fonts.small = g_fonts.regular;
    }

    if (semiPath)
    {
        g_fonts.bold = io.Fonts->AddFontFromFileTTF(semiPath, 14.5f);
        g_fonts.heading = io.Fonts->AddFontFromFileTTF(semiPath, 18.0f);
    }
    else
    {
        g_fonts.bold = g_fonts.regular;
        g_fonts.heading = g_fonts.regular;
    }

    if (boldPath)
        g_fonts.title = io.Fonts->AddFontFromFileTTF(boldPath, 24.0f);
    else
        g_fonts.title = g_fonts.heading;

    if (biPath)
        g_fonts.titleItalic = io.Fonts->AddFontFromFileTTF(biPath, 24.0f);
    else
        g_fonts.titleItalic = g_fonts.title;

    io.FontDefault = g_fonts.regular;
    return g_fonts;
}

void ApplyTheme(bool darkMode)
{
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 16.0f;
    s.ChildRounding = 12.0f;
    s.FrameRounding = 8.0f;
    s.PopupRounding = 12.0f;
    s.ScrollbarRounding = 8.0f;
    s.GrabRounding = 10.0f;
    s.TabRounding = 8.0f;

    s.WindowPadding = ImVec2(16, 14);
    s.FramePadding = ImVec2(12, 6);
    s.ItemSpacing = ImVec2(10, 9);
    s.ItemInnerSpacing = ImVec2(8, 5);
    s.WindowBorderSize = 1.0f;
    s.ChildBorderSize = 1.0f;
    s.FrameBorderSize = 0.0f;
    s.ScrollbarSize = 8.0f;

    g_palette.isDark = darkMode;
    if (!darkMode)
    {
        // Crisp clean white Apple/reDS palette matching reference screenshot
        g_palette.bgCanvas      = ImVec4(0.961f, 0.969f, 0.980f, 1.00f); // #F5F7FA
        g_palette.cardBg        = ImVec4(1.000f, 1.000f, 1.000f, 1.00f); // #FFFFFF
        g_palette.cardBgHover   = ImVec4(0.976f, 0.984f, 0.996f, 1.00f);
        g_palette.rowBg         = ImVec4(0.953f, 0.961f, 0.973f, 1.00f); // #F3F5F8
        g_palette.rowBgHover    = ImVec4(0.933f, 0.949f, 0.969f, 1.00f); // #EEF2F7
        g_palette.panelGlass    = ImVec4(1.000f, 1.000f, 1.000f, 0.98f);
        g_palette.border        = ImVec4(0.886f, 0.910f, 0.941f, 1.00f); // #E2E8F0
        g_palette.accent        = ImVec4(0.145f, 0.388f, 0.922f, 1.00f); // #2563EB
        g_palette.accentHover   = ImVec4(0.114f, 0.306f, 0.847f, 1.00f); // #1D4ED8
        g_palette.sliderFill    = ImVec4(0.145f, 0.388f, 0.922f, 1.00f);
        g_palette.textPrimary   = ImVec4(0.067f, 0.094f, 0.153f, 1.00f); // #111827
        g_palette.textSecondary = ImVec4(0.420f, 0.447f, 0.502f, 1.00f); // #6B7280
        g_palette.trackOff      = ImVec4(0.835f, 0.863f, 0.902f, 1.00f);
        g_palette.danger        = ImVec4(0.863f, 0.149f, 0.149f, 1.00f);
        g_palette.success       = ImVec4(0.086f, 0.639f, 0.290f, 1.00f);
    }
    else
    {
        g_palette.bgCanvas      = ImVec4(0.059f, 0.071f, 0.094f, 1.00f); // #0F1218
        g_palette.cardBg        = ImVec4(0.090f, 0.106f, 0.141f, 1.00f); // #171B24
        g_palette.cardBgHover   = ImVec4(0.122f, 0.145f, 0.192f, 1.00f);
        g_palette.rowBg         = ImVec4(0.118f, 0.137f, 0.184f, 1.00f);
        g_palette.rowBgHover    = ImVec4(0.145f, 0.173f, 0.231f, 1.00f);
        g_palette.panelGlass    = ImVec4(0.090f, 0.106f, 0.141f, 0.97f);
        g_palette.border        = ImVec4(0.149f, 0.176f, 0.239f, 1.00f); // #262D3D
        g_palette.accent        = ImVec4(0.231f, 0.510f, 0.965f, 1.00f); // #3B82F6
        g_palette.accentHover   = ImVec4(0.376f, 0.647f, 0.980f, 1.00f);
        g_palette.sliderFill    = ImVec4(0.231f, 0.510f, 0.965f, 1.00f);
        g_palette.textPrimary   = ImVec4(0.953f, 0.961f, 0.976f, 1.00f);
        g_palette.textSecondary = ImVec4(0.580f, 0.631f, 0.710f, 1.00f);
        g_palette.trackOff      = ImVec4(0.200f, 0.235f, 0.310f, 1.00f);
        g_palette.danger        = ImVec4(0.937f, 0.267f, 0.267f, 1.00f);
        g_palette.success       = ImVec4(0.204f, 0.827f, 0.600f, 1.00f);
    }

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]                 = g_palette.textPrimary;
    c[ImGuiCol_TextDisabled]         = g_palette.textSecondary;
    c[ImGuiCol_WindowBg]             = g_palette.panelGlass;
    c[ImGuiCol_ChildBg]              = g_palette.cardBg;
    c[ImGuiCol_PopupBg]              = g_palette.cardBg;
    c[ImGuiCol_Border]               = g_palette.border;
    c[ImGuiCol_BorderShadow]         = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg]              = g_palette.rowBg;
    c[ImGuiCol_FrameBgHovered]       = g_palette.rowBgHover;
    c[ImGuiCol_FrameBgActive]        = g_palette.cardBgHover;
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
    c[ImGuiCol_Button]               = g_palette.cardBg;
    c[ImGuiCol_ButtonHovered]        = g_palette.rowBg;
    c[ImGuiCol_ButtonActive]         = g_palette.accent;
    c[ImGuiCol_Header]               = ImVec4(g_palette.accent.x, g_palette.accent.y, g_palette.accent.z, 0.14f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(g_palette.accent.x, g_palette.accent.y, g_palette.accent.z, 0.22f);
    c[ImGuiCol_HeaderActive]         = ImVec4(g_palette.accent.x, g_palette.accent.y, g_palette.accent.z, 0.30f);
    c[ImGuiCol_Separator]            = g_palette.border;
}

void DrawSoftCardShadow(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, bool darkMode, bool strong)
{
    if (!dl) return;
    if (!darkMode)
    {
        dl->AddRectFilled(ImVec2(min.x, min.y + (strong ? 5.0f : 3.0f)),
                          ImVec2(max.x, max.y + (strong ? 6.0f : 4.0f)),
                          IM_COL32(15, 23, 42, strong ? 22 : 13), rounding + 1.0f);
        dl->AddRectFilled(ImVec2(min.x, min.y + 2.0f),
                          ImVec2(max.x, max.y + 2.0f),
                          IM_COL32(15, 23, 42, strong ? 14 : 9), rounding);
    }
    else
    {
        dl->AddRectFilled(ImVec2(min.x, min.y + 4.0f),
                          ImVec2(max.x, max.y + 4.0f),
                          IM_COL32(0, 0, 0, strong ? 110 : 72), rounding + 1.0f);
    }
}

void DrawPerforatedRibbon(ImDrawList* dl, ImVec2 min, ImVec2 max, bool darkMode)
{
    if (!dl) return;
    dl->PushClipRect(min, max, true);

    // Frosted translucent strip between header card and main body panel
    ImU32 stripBg = darkMode ? IM_COL32(20, 25, 36, 128) : IM_COL32(255, 255, 255, 92);
    dl->AddRectFilled(min, max, stripBg, 0.0f);

    // Subtle top/bottom hairline edges
    ImU32 edgeCol = darkMode ? IM_COL32(255, 255, 255, 18) : IM_COL32(255, 255, 255, 130);
    dl->AddLine(min, ImVec2(max.x, min.y), edgeCol, 1.0f);
    dl->AddLine(ImVec2(min.x, max.y - 1.0f), ImVec2(max.x, max.y - 1.0f), edgeCol, 1.0f);

    // Evenly spaced embossed circular perforations across the ribbon (exact screenshot match!)
    const float cy = (min.y + max.y) * 0.5f;
    const float spacing = 22.0f;
    const float r = 3.8f;
    const ImU32 innerShadow = darkMode ? IM_COL32(0, 0, 0, 125) : IM_COL32(80, 92, 112, 92);
    const ImU32 outerRim = darkMode ? IM_COL32(255, 255, 255, 42) : IM_COL32(255, 255, 255, 195);
    const ImU32 holeFill = darkMode ? IM_COL32(15, 18, 26, 75) : IM_COL32(226, 232, 240, 82);

    for (float x = min.x + 16.0f; x < max.x - 10.0f; x += spacing)
    {
        dl->AddCircleFilled(ImVec2(x, cy + 0.8f), r + 0.5f, outerRim, 16);
        dl->AddCircleFilled(ImVec2(x, cy), r, holeFill, 16);
        dl->PathArcTo(ImVec2(x, cy), r, kPi * 1.05f, kPi * 1.95f, 10);
        dl->PathStroke(innerShadow, 0, 1.2f);
        dl->AddCircle(ImVec2(x, cy), r, darkMode ? IM_COL32(0, 0, 0, 85) : IM_COL32(100, 116, 139, 65), 16, 0.9f);
    }

    dl->PopClipRect();
}

void DrawTabLineIcon(ImDrawList* dl, int tabIdx, ImVec2 c, float sz, ImU32 col)
{
    if (!dl) return;
    const float h = sz * 0.44f;
    const float t = 1.25f;

    switch (tabIdx)
    {
    case 0: // Games (dual-screen DS outline)
        dl->AddRect(ImVec2(c.x - h * 0.85f, c.y - h), ImVec2(c.x + h * 0.85f, c.y + h), col, 2.0f, 0, t);
        dl->AddLine(ImVec2(c.x - h * 0.85f, c.y), ImVec2(c.x + h * 0.85f, c.y), col, t);
        dl->AddCircleFilled(ImVec2(c.x - h * 0.42f, c.y - h * 0.48f), 1.0f, col);
        dl->AddCircleFilled(ImVec2(c.x + h * 0.42f, c.y + h * 0.48f), 1.0f, col);
        break;

    case 1: // States (stacked document/layers)
        dl->AddRect(ImVec2(c.x - h * 0.80f, c.y - h * 0.90f), ImVec2(c.x + h * 0.80f, c.y + h * 0.90f), col, 1.8f, 0, t);
        dl->AddLine(ImVec2(c.x - h * 0.42f, c.y - h * 0.32f), ImVec2(c.x + h * 0.42f, c.y - h * 0.32f), col, t);
        dl->AddLine(ImVec2(c.x - h * 0.42f, c.y + h * 0.12f), ImVec2(c.x + h * 0.42f, c.y + h * 0.12f), col, t);
        break;

    case 2: // Clips (play in rounded box)
    {
        dl->AddRect(ImVec2(c.x - h * 0.95f, c.y - h * 0.72f), ImVec2(c.x + h * 0.95f, c.y + h * 0.72f), col, 2.0f, 0, t);
        ImVec2 tri[3] = {
            ImVec2(c.x - h * 0.25f, c.y - h * 0.36f),
            ImVec2(c.x + h * 0.40f, c.y),
            ImVec2(c.x - h * 0.25f, c.y + h * 0.36f)
        };
        dl->AddTriangle(tri[0], tri[1], tri[2], col, t);
        break;
    }

    case 3: // Display (monitor / stacked screens)
        dl->AddRect(ImVec2(c.x - h * 0.90f, c.y - h * 0.78f), ImVec2(c.x + h * 0.90f, c.y - h * 0.08f), col, 1.5f, 0, t);
        dl->AddRect(ImVec2(c.x - h * 0.90f, c.y + h * 0.14f), ImVec2(c.x + h * 0.90f, c.y + h * 0.84f), col, 1.5f, 0, t);
        break;

    case 4: // Graphics (minimal sun)
        dl->AddCircle(c, h * 0.42f, col, 14, t);
        for (int i = 0; i < 8; ++i)
        {
            float a = static_cast<float>(i) * (kPi * 0.25f);
            dl->AddLine(ImVec2(c.x + std::cos(a) * h * 0.64f, c.y + std::sin(a) * h * 0.64f),
                        ImVec2(c.x + std::cos(a) * h * 0.94f, c.y + std::sin(a) * h * 0.94f), col, t);
        }
        break;

    case 5: // Sound (speaker + arc wave)
    {
        ImVec2 spk[4] = {
            ImVec2(c.x - h * 0.82f, c.y - h * 0.28f),
            ImVec2(c.x - h * 0.40f, c.y - h * 0.28f),
            ImVec2(c.x + h * 0.06f, c.y - h * 0.72f),
            ImVec2(c.x + h * 0.06f, c.y + h * 0.72f)
        };
        dl->AddLine(spk[0], spk[1], col, t);
        dl->AddLine(spk[1], spk[2], col, t);
        dl->AddLine(spk[2], spk[3], col, t);
        dl->AddLine(spk[3], ImVec2(c.x - h * 0.40f, c.y + h * 0.28f), col, t);
        dl->AddLine(ImVec2(c.x - h * 0.40f, c.y + h * 0.28f), ImVec2(c.x - h * 0.82f, c.y + h * 0.28f), col, t);
        dl->AddLine(ImVec2(c.x - h * 0.82f, c.y + h * 0.28f), spk[0], col, t);
        dl->PathArcTo(ImVec2(c.x + h * 0.05f, c.y), h * 0.45f, -0.8f, 0.8f, 8);
        dl->PathStroke(col, 0, t);
        dl->PathArcTo(ImVec2(c.x + h * 0.05f, c.y), h * 0.76f, -0.8f, 0.8f, 8);
        dl->PathStroke(col, 0, t);
        break;
    }

    case 6: // Controls (controller outline)
        dl->AddRect(ImVec2(c.x - h * 0.96f, c.y - h * 0.56f), ImVec2(c.x + h * 0.96f, c.y + h * 0.56f), col, h * 0.52f, 0, t);
        dl->AddLine(ImVec2(c.x - h * 0.58f, c.y), ImVec2(c.x - h * 0.20f, c.y), col, t);
        dl->AddLine(ImVec2(c.x - h * 0.39f, c.y - h * 0.20f), ImVec2(c.x - h * 0.39f, c.y + h * 0.20f), col, t);
        dl->AddCircleFilled(ImVec2(c.x + h * 0.46f, c.y - h * 0.12f), 1.1f, col);
        dl->AddCircleFilled(ImVec2(c.x + h * 0.28f, c.y + h * 0.14f), 1.1f, col);
        break;

    case 7: // Cheats (star outline)
    {
        ImVec2 pts[10];
        for (int i = 0; i < 10; ++i)
        {
            float rr = (i % 2 == 0) ? h * 0.92f : h * 0.40f;
            float a = -kPi * 0.5f + i * (kPi / 5.0f);
            pts[i] = ImVec2(c.x + std::cos(a) * rr, c.y + std::sin(a) * rr);
        }
        dl->AddPolyline(pts, 10, col, ImDrawFlags_Closed, t);
        break;
    }

    case 8: // Packs (folder outline)
        dl->AddLine(ImVec2(c.x - h * 0.88f, c.y - h * 0.65f), ImVec2(c.x - h * 0.22f, c.y - h * 0.65f), col, t);
        dl->AddLine(ImVec2(c.x - h * 0.22f, c.y - h * 0.65f), ImVec2(c.x - h * 0.04f, c.y - h * 0.40f), col, t);
        dl->AddLine(ImVec2(c.x - h * 0.04f, c.y - h * 0.40f), ImVec2(c.x + h * 0.88f, c.y - h * 0.40f), col, t);
        dl->AddLine(ImVec2(c.x + h * 0.88f, c.y - h * 0.40f), ImVec2(c.x + h * 0.88f, c.y + h * 0.68f), col, t);
        dl->AddLine(ImVec2(c.x + h * 0.88f, c.y + h * 0.68f), ImVec2(c.x - h * 0.88f, c.y + h * 0.68f), col, t);
        dl->AddLine(ImVec2(c.x - h * 0.88f, c.y + h * 0.68f), ImVec2(c.x - h * 0.88f, c.y - h * 0.65f), col, t);
        break;

    case 9: // Assets (image frame)
    {
        dl->AddRect(ImVec2(c.x - h * 0.88f, c.y - h * 0.72f), ImVec2(c.x + h * 0.88f, c.y + h * 0.72f), col, 2.0f, 0, t);
        dl->AddCircle(ImVec2(c.x - h * 0.34f, c.y - h * 0.26f), h * 0.16f, col, 10, t);
        ImVec2 mtn[3] = {
            ImVec2(c.x - h * 0.52f, c.y + h * 0.50f),
            ImVec2(c.x + h * 0.08f, c.y - h * 0.08f),
            ImVec2(c.x + h * 0.58f, c.y + h * 0.50f)
        };
        dl->AddPolyline(mtn, 3, col, 0, t);
        break;
    }

    case 10: // System (gear outline)
    default:
        dl->AddCircle(c, h * 0.58f, col, 12, t);
        dl->AddCircle(c, h * 0.24f, col, 10, t);
        for (int i = 0; i < 8; ++i)
        {
            float a = static_cast<float>(i) * (kPi * 0.25f);
            dl->AddLine(ImVec2(c.x + std::cos(a) * h * 0.58f, c.y + std::sin(a) * h * 0.58f),
                        ImVec2(c.x + std::cos(a) * h * 0.88f, c.y + std::sin(a) * h * 0.88f), col, t + 0.3f);
        }
        break;
    }
}

bool ToggleSwitch(const char* id, bool* v)
{
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float h = 22.0f;
    const float w = 40.0f;
    const float r = h * 0.5f;

    ImGui::InvisibleButton(id, ImVec2(w, h));
    bool clicked = ImGui::IsItemClicked();
    if (clicked) *v = !(*v);

    ImU32 bgCol = ImGui::ColorConvertFloat4ToU32(*v ? g_palette.accent : g_palette.trackOff);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), bgCol, r);

    float knobX = *v ? (p.x + w - r) : (p.x + r);
    dl->AddCircleFilled(ImVec2(knobX, p.y + r + 1.0f), r - 2.4f, IM_COL32(0, 0, 0, 35));
    dl->AddCircleFilled(ImVec2(knobX, p.y + r), r - 2.4f, IM_COL32(255, 255, 255, 255));
    return clicked;
}

bool SettingToggleRow(const char* title, const char* subtitle, bool* v)
{
    ImGui::PushID(title);
    const float availW = std::max(120.0f, ImGui::GetContentRegionAvail().x);
    const float padX = 12.0f;
    const float padY = 8.0f;
    const float switchW = 40.0f;
    const float textMaxW = std::max(60.0f, availW - padX * 2.0f - switchW - 14.0f);

    ImFont* fBold = g_fonts.bold ? g_fonts.bold : ImGui::GetFont();
    ImFont* fSmall = g_fonts.small ? g_fonts.small : ImGui::GetFont();
    ImVec2 titleSize = fBold->CalcTextSizeA(fBold->FontSize, textMaxW, textMaxW, title);
    ImVec2 subSize = (subtitle && *subtitle)
        ? fSmall->CalcTextSizeA(fSmall->FontSize, textMaxW, textMaxW, subtitle)
        : ImVec2(0.0f, 0.0f);

    float contentH = titleSize.y + (subSize.y > 0.0f ? 2.0f + subSize.y : 0.0f);
    float rowH = std::max(42.0f, contentH + padY * 2.0f);

    ImVec2 rmin = ImGui::GetCursorScreenPos();
    ImVec2 rmax(rmin.x + availW, rmin.y + rowH);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImGui::InvisibleButton("##redsrow", ImVec2(availW, rowH));
    bool hovered = ImGui::IsItemHovered();
    bool clicked = ImGui::IsItemClicked();
    if (clicked) *v = !(*v);

    ImU32 fillCol = ImGui::ColorConvertFloat4ToU32(hovered ? g_palette.rowBgHover : g_palette.rowBg);
    dl->AddRectFilled(rmin, rmax, fillCol, 10.0f);
    if (hovered)
        dl->AddRect(rmin, rmax, ImGui::ColorConvertFloat4ToU32(g_palette.accent), 10.0f, 0, 1.2f);
    else
        dl->AddRect(rmin, rmax, ImGui::ColorConvertFloat4ToU32(g_palette.border), 10.0f, 0, 0.8f);

    float tx = rmin.x + padX;
    float ty = rmin.y + (rowH - contentH) * 0.5f;
    dl->AddText(fBold, fBold->FontSize, ImVec2(tx, ty),
                ImGui::ColorConvertFloat4ToU32(g_palette.textPrimary), title, nullptr, textMaxW);
    if (subSize.y > 0.0f)
    {
        dl->AddText(fSmall, fSmall->FontSize, ImVec2(tx, ty + titleSize.y + 2.0f),
                    ImGui::ColorConvertFloat4ToU32(g_palette.textSecondary), subtitle, nullptr, textMaxW);
    }

    float swW = 40.0f;
    float swH = 22.0f;
    float swR = swH * 0.5f;
    ImVec2 sp(rmax.x - padX - swW, rmin.y + (rowH - swH) * 0.5f);
    dl->AddRectFilled(sp, ImVec2(sp.x + swW, sp.y + swH),
                      ImGui::ColorConvertFloat4ToU32(*v ? g_palette.accent : g_palette.trackOff), swR);
    float knobX = *v ? (sp.x + swW - swR) : (sp.x + swR);
    dl->AddCircleFilled(ImVec2(knobX, sp.y + swR + 1.0f), swR - 2.4f, IM_COL32(0, 0, 0, 35));
    dl->AddCircleFilled(ImVec2(knobX, sp.y + swR), swR - 2.4f, IM_COL32(255, 255, 255, 255));

    ImGui::PopID();
    return clicked;
}

bool SegmentedControl(const char* id, int* current, const char* const* labels, int count)
{
    if (count <= 0) return false;
    ImGui::PushID(id);
    float totalW = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    float h = 34.0f;
    float segW = totalW / static_cast<float>(count);

    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(pos, ImVec2(pos.x + totalW, pos.y + h),
                      ImGui::ColorConvertFloat4ToU32(g_palette.rowBg), 9.0f);
    dl->AddRect(pos, ImVec2(pos.x + totalW, pos.y + h),
                ImGui::ColorConvertFloat4ToU32(g_palette.border), 9.0f, 0, 1.0f);

    bool changed = false;
    for (int i = 0; i < count; ++i)
    {
        ImVec2 segMin(pos.x + i * segW + 2.5f, pos.y + 2.5f);
        ImVec2 segMax(pos.x + (i + 1) * segW - 2.5f, pos.y + h - 2.5f);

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
            dl->AddRectFilled(segMin, segMax, ImGui::ColorConvertFloat4ToU32(g_palette.accent), 7.0f);
        else if (hovered)
            dl->AddRectFilled(segMin, segMax, ImGui::ColorConvertFloat4ToU32(g_palette.rowBgHover), 7.0f);

        ImFont* f = (active && g_fonts.bold) ? g_fonts.bold : ImGui::GetFont();
        ImVec2 ts = f->CalcTextSizeA(f->FontSize, 400.0f, 0.0f, labels[i]);
        ImVec2 textPos(segMin.x + (segMax.x - segMin.x - ts.x) * 0.5f,
                       segMin.y + (segMax.y - segMin.y - ts.y) * 0.5f);
        ImU32 txtCol = active ? IM_COL32(255, 255, 255, 255)
                              : ImGui::ColorConvertFloat4ToU32(g_palette.textPrimary);
        dl->AddText(f, f->FontSize, textPos, txtCol, labels[i]);
    }

    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + h + 6.0f));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    ImGui::PopID();
    return changed;
}

bool CleanSliderFloat(const char* label, float* v, float minV, float maxV, const char* fmt)
{
    ImGui::PushID(label);
    float availW = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    char valBuf[32];
    std::snprintf(valBuf, sizeof(valBuf), fmt, *v);

    ImVec2 rowStart = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* fSmall = g_fonts.small ? g_fonts.small : ImGui::GetFont();
    ImFont* fBold = g_fonts.bold ? g_fonts.bold : ImGui::GetFont();

    dl->AddText(fSmall, fSmall->FontSize, rowStart,
                ImGui::ColorConvertFloat4ToU32(g_palette.textSecondary), label);
    ImVec2 vs = fBold->CalcTextSizeA(fSmall->FontSize, 200.0f, 0.0f, valBuf);
    dl->AddText(fBold, fSmall->FontSize, ImVec2(rowStart.x + availW - vs.x, rowStart.y),
                ImGui::ColorConvertFloat4ToU32(g_palette.textPrimary), valBuf);

    float trackY = rowStart.y + fSmall->FontSize + 3.0f;
    float trackH = 20.0f;
    ImGui::SetCursorScreenPos(ImVec2(rowStart.x, trackY));
    ImGui::InvisibleButton("##sl", ImVec2(availW, trackH));
    bool changed = false;
    if (ImGui::IsItemActive())
    {
        float t = std::clamp((ImGui::GetIO().MousePos.x - rowStart.x) / availW, 0.0f, 1.0f);
        float nv = minV + t * (maxV - minV);
        if (std::fabs(nv - *v) > 1e-5f) { *v = nv; changed = true; }
    }

    float t = std::clamp((*v - minV) / std::max(maxV - minV, 1e-5f), 0.0f, 1.0f);
    float cy = trackY + trackH * 0.5f;
    float knobX = rowStart.x + 8.0f + t * std::max(1.0f, availW - 16.0f);

    dl->AddRectFilled(ImVec2(rowStart.x, cy - 2.5f), ImVec2(rowStart.x + availW, cy + 2.5f),
                      ImGui::ColorConvertFloat4ToU32(g_palette.trackOff), 2.5f);
    dl->AddRectFilled(ImVec2(rowStart.x, cy - 2.5f), ImVec2(knobX, cy + 2.5f),
                      ImGui::ColorConvertFloat4ToU32(g_palette.accent), 2.5f);
    dl->AddCircleFilled(ImVec2(knobX, cy + 1.0f), 7.5f, IM_COL32(0, 0, 0, 38));
    dl->AddCircleFilled(ImVec2(knobX, cy), 7.2f, IM_COL32(255, 255, 255, 255));
    dl->AddCircle(ImVec2(knobX, cy), 7.2f, ImGui::ColorConvertFloat4ToU32(g_palette.border), 0, 1.2f);

    ImGui::SetCursorScreenPos(ImVec2(rowStart.x, trackY + trackH + 4.0f));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    ImGui::PopID();
    return changed;
}

bool CleanSliderInt(const char* label, int* v, int minV, int maxV, const char* fmt)
{
    ImGui::PushID(label);
    float availW = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    char valBuf[32];
    std::snprintf(valBuf, sizeof(valBuf), fmt, *v);

    ImVec2 rowStart = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* fSmall = g_fonts.small ? g_fonts.small : ImGui::GetFont();
    ImFont* fBold = g_fonts.bold ? g_fonts.bold : ImGui::GetFont();

    dl->AddText(fSmall, fSmall->FontSize, rowStart,
                ImGui::ColorConvertFloat4ToU32(g_palette.textSecondary), label);
    ImVec2 vs = fBold->CalcTextSizeA(fSmall->FontSize, 200.0f, 0.0f, valBuf);
    dl->AddText(fBold, fSmall->FontSize, ImVec2(rowStart.x + availW - vs.x, rowStart.y),
                ImGui::ColorConvertFloat4ToU32(g_palette.textPrimary), valBuf);

    float trackY = rowStart.y + fSmall->FontSize + 3.0f;
    float trackH = 20.0f;
    ImGui::SetCursorScreenPos(ImVec2(rowStart.x, trackY));
    ImGui::InvisibleButton("##sli", ImVec2(availW, trackH));
    bool changed = false;
    if (ImGui::IsItemActive())
    {
        float t = std::clamp((ImGui::GetIO().MousePos.x - rowStart.x) / availW, 0.0f, 1.0f);
        int nv = static_cast<int>(std::lround(minV + t * (maxV - minV)));
        if (nv != *v) { *v = nv; changed = true; }
    }

    float t = std::clamp(static_cast<float>(*v - minV) / std::max(static_cast<float>(maxV - minV), 1e-5f), 0.0f, 1.0f);
    float cy = trackY + trackH * 0.5f;
    float knobX = rowStart.x + 8.0f + t * std::max(1.0f, availW - 16.0f);

    dl->AddRectFilled(ImVec2(rowStart.x, cy - 2.5f), ImVec2(rowStart.x + availW, cy + 2.5f),
                      ImGui::ColorConvertFloat4ToU32(g_palette.trackOff), 2.5f);
    dl->AddRectFilled(ImVec2(rowStart.x, cy - 2.5f), ImVec2(knobX, cy + 2.5f),
                      ImGui::ColorConvertFloat4ToU32(g_palette.accent), 2.5f);
    dl->AddCircleFilled(ImVec2(knobX, cy + 1.0f), 7.5f, IM_COL32(0, 0, 0, 38));
    dl->AddCircleFilled(ImVec2(knobX, cy), 7.2f, IM_COL32(255, 255, 255, 255));
    dl->AddCircle(ImVec2(knobX, cy), 7.2f, ImGui::ColorConvertFloat4ToU32(g_palette.border), 0, 1.2f);

    ImGui::SetCursorScreenPos(ImVec2(rowStart.x, trackY + trackH + 4.0f));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    ImGui::PopID();
    return changed;
}

bool PillButton(const char* label, bool primary, ImVec2 size)
{
    if (primary)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, g_palette.accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, g_palette.accentHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, g_palette.accentHover);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    }
    else
    {
        ImGui::PushStyleColor(ImGuiCol_Button, g_palette.cardBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, g_palette.rowBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, g_palette.rowBgHover);
        ImGui::PushStyleColor(ImGuiCol_Border, g_palette.border);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
    bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleVar();

    if (primary)
        ImGui::PopStyleColor(4);
    else
    {
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(4);
    }
    return clicked;
}

void BeginGlassCard(const char* id, ImVec2 size)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, g_palette.cardBg);
    ImGui::PushStyleColor(ImGuiCol_Border, g_palette.border);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 12.0f);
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
