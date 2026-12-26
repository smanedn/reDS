#include "ui/Theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace reDS::UI
{

namespace
{
ThemePalette g_palette{};
Fonts g_fonts{};
int g_cursorPalette = 0;

constexpr float kPi = 3.14159265358979323846f;

std::array<ImVec4, 4> GetActiveStops()
{
    switch (g_cursorPalette)
    {
    case 1: // 3DS Blue
        return {{
            ImVec4(0.133f, 0.827f, 0.933f, 1.0f), // #22D3EE
            ImVec4(0.055f, 0.647f, 0.914f, 1.0f), // #0EA5E9
            ImVec4(0.145f, 0.388f, 0.922f, 1.0f), // #2563EB
            ImVec4(0.220f, 0.741f, 0.973f, 1.0f)  // #38BDF8
        }};
    case 2: // Sunset
        return {{
            ImVec4(0.984f, 0.749f, 0.141f, 1.0f), // #FBBF24
            ImVec4(0.976f, 0.451f, 0.086f, 1.0f), // #F97316
            ImVec4(0.925f, 0.282f, 0.600f, 1.0f), // #EC4899
            ImVec4(0.659f, 0.333f, 0.969f, 1.0f)  // #A855F7
        }};
    case 3: // Mint
        return {{
            ImVec4(0.204f, 0.827f, 0.600f, 1.0f), // #34D399
            ImVec4(0.063f, 0.725f, 0.506f, 1.0f), // #10B981
            ImVec4(0.024f, 0.714f, 0.831f, 1.0f), // #06B6D4
            ImVec4(0.220f, 0.741f, 0.973f, 1.0f)  // #38BDF8
        }};
    default: // Koji Gradient
        return {{
            ImVec4(0.220f, 0.741f, 0.973f, 1.0f), // #38BDF8
            ImVec4(0.231f, 0.510f, 0.965f, 1.0f), // #3B82F6
            ImVec4(0.659f, 0.333f, 0.969f, 1.0f), // #A855F7
            ImVec4(0.925f, 0.282f, 0.600f, 1.0f)  // #EC4899
        }};
    }
}

ImU32 SampleGradientColor(float t, float alphaScale)
{
    t = t - std::floor(t);
    auto stops = GetActiveStops();
    float scaled = t * 4.0f;
    int i0 = static_cast<int>(scaled) & 3;
    int i1 = (i0 + 1) & 3;
    float f = scaled - std::floor(scaled);
    ImVec4 c(
        stops[i0].x + (stops[i1].x - stops[i0].x) * f,
        stops[i0].y + (stops[i1].y - stops[i0].y) * f,
        stops[i0].z + (stops[i1].z - stops[i0].z) * f,
        std::clamp(alphaScale, 0.0f, 1.0f)
    );
    return ImGui::ColorConvertFloat4ToU32(c);
}

void BuildRoundedRectPoints(ImVec2 min, ImVec2 max, float rounding, std::vector<ImVec2>& pts)
{
    pts.clear();
    float w = max.x - min.x;
    float h = max.y - min.y;
    if (w <= 1.0f || h <= 1.0f) return;

    float r = std::clamp(rounding, 0.0f, std::min(w, h) * 0.5f);
    constexpr int arcSteps = 10;
    constexpr int edgeSteps = 5;

    auto pushArc = [&](ImVec2 c, float a0, float a1) {
        for (int i = 0; i <= arcSteps; ++i)
        {
            float a = a0 + (a1 - a0) * (static_cast<float>(i) / arcSteps);
            pts.push_back(ImVec2(c.x + std::cos(a) * r, c.y + std::sin(a) * r));
        }
    };
    auto pushEdge = [&](ImVec2 p0, ImVec2 p1) {
        for (int i = 1; i < edgeSteps; ++i)
        {
            float f = static_cast<float>(i) / edgeSteps;
            pts.push_back(ImVec2(p0.x + (p1.x - p0.x) * f, p0.y + (p1.y - p0.y) * f));
        }
    };

    // Top-right -> Bottom-right -> Bottom-left -> Top-left
    pushArc(ImVec2(max.x - r, min.y + r), -kPi * 0.5f, 0.0f);
    pushEdge(ImVec2(max.x, min.y + r), ImVec2(max.x, max.y - r));
    pushArc(ImVec2(max.x - r, max.y - r), 0.0f, kPi * 0.5f);
    pushEdge(ImVec2(max.x - r, max.y), ImVec2(min.x + r, max.y));
    pushArc(ImVec2(min.x + r, max.y - r), kPi * 0.5f, kPi);
    pushEdge(ImVec2(min.x, max.y - r), ImVec2(min.x, min.y + r));
    pushArc(ImVec2(min.x + r, min.y + r), kPi, kPi * 1.5f);
    pushEdge(ImVec2(min.x + r, min.y), ImVec2(max.x - r, min.y));
}

void DrawStarPolygon(ImDrawList* dl, ImVec2 center, float outerR, float innerR, ImU32 col)
{
    ImVec2 pts[10];
    for (int i = 0; i < 10; ++i)
    {
        float r = (i % 2 == 0) ? outerR : innerR;
        float a = -kPi * 0.5f + i * (kPi / 5.0f);
        pts[i] = ImVec2(center.x + std::cos(a) * r, center.y + std::sin(a) * r);
    }
    dl->AddConvexPolyFilled(pts, 10, col);
}

void DrawGearShape(ImDrawList* dl, ImVec2 c, float r, ImU32 col, ImU32 holeCol)
{
    const int teeth = 8;
    for (int i = 0; i < teeth; ++i)
    {
        float a = static_cast<float>(i) * (2.0f * kPi / teeth);
        float tx = c.x + std::cos(a) * r * 0.80f;
        float ty = c.y + std::sin(a) * r * 0.80f;
        dl->AddCircleFilled(ImVec2(tx, ty), r * 0.28f, col, 10);
    }
    dl->AddCircleFilled(c, r * 0.74f, col, 20);
    dl->AddCircleFilled(c, r * 0.31f, holeCol, 16);
}

void DrawStickerBackdrop(ImDrawList* dl, ImVec2 c, float r, bool stickerOutline)
{
    if (!stickerOutline) return;
    ImU32 shadowCol = g_palette.isDark ? IM_COL32(0, 0, 0, 90) : IM_COL32(100, 118, 150, 38);
    ImU32 ringCol = g_palette.isDark ? IM_COL32(42, 48, 66, 230) : IM_COL32(255, 255, 255, 245);
    dl->AddCircleFilled(ImVec2(c.x, c.y + 1.8f), r, shadowCol, 20);
    dl->AddCircleFilled(c, r, ringCol, 20);
}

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

    const char* regPath = nullptr;
    for (const char* p : regCandidates)
        if (std::filesystem::exists(p)) { regPath = p; break; }
    const char* semiPath = nullptr;
    for (const char* p : semiCandidates)
        if (std::filesystem::exists(p)) { semiPath = p; break; }
    const char* boldPath = nullptr;
    for (const char* p : boldCandidates)
        if (std::filesystem::exists(p)) { boldPath = p; break; }

    if (regPath)
    {
        g_fonts.regular = io.Fonts->AddFontFromFileTTF(regPath, 16.0f);
        g_fonts.small = io.Fonts->AddFontFromFileTTF(regPath, 13.5f);
    }
    else
    {
        g_fonts.regular = io.Fonts->AddFontDefault();
        g_fonts.small = g_fonts.regular;
    }

    if (semiPath)
    {
        g_fonts.bold = io.Fonts->AddFontFromFileTTF(semiPath, 16.0f);
        g_fonts.heading = io.Fonts->AddFontFromFileTTF(semiPath, 20.0f);
    }
    else
    {
        g_fonts.bold = g_fonts.regular;
        g_fonts.heading = g_fonts.regular;
    }

    if (boldPath)
        g_fonts.title = io.Fonts->AddFontFromFileTTF(boldPath, 26.0f);
    else
        g_fonts.title = g_fonts.heading;

    io.FontDefault = g_fonts.regular;
    return g_fonts;
}

void ApplyTheme(bool darkMode)
{
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 20.0f;
    s.ChildRounding = 20.0f;
    s.FrameRounding = 14.0f;
    s.PopupRounding = 16.0f;
    s.ScrollbarRounding = 10.0f;
    s.GrabRounding = 12.0f;
    s.TabRounding = 12.0f;

    s.WindowPadding = ImVec2(18, 16);
    s.FramePadding = ImVec2(12, 7);
    s.ItemSpacing = ImVec2(10, 10);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.WindowBorderSize = 1.0f;
    s.ChildBorderSize = 1.0f;
    s.FrameBorderSize = 0.0f;
    s.ScrollbarSize = 9.0f;

    g_palette.isDark = darkMode;
    if (!darkMode)
    {
        // Koji Light palette
        g_palette.bgCanvas      = ImVec4(0.953f, 0.961f, 0.976f, 1.00f); // #F3F5F9
        g_palette.cardBg        = ImVec4(1.000f, 1.000f, 1.000f, 0.98f); // #FFFFFF
        g_palette.cardBgHover   = ImVec4(0.976f, 0.984f, 1.000f, 1.00f);
        g_palette.rowBg         = ImVec4(0.937f, 0.949f, 0.969f, 1.00f); // #EFF2F7
        g_palette.rowBgHover    = ImVec4(1.000f, 1.000f, 1.000f, 1.00f);
        g_palette.panelGlass    = ImVec4(0.980f, 0.984f, 0.996f, 0.96f); // #FAFBFE
        g_palette.border        = ImVec4(0.882f, 0.902f, 0.941f, 0.95f); // #E1E6F0
        g_palette.accent        = ImVec4(0.231f, 0.510f, 0.965f, 1.00f); // #3B82F6
        g_palette.accentHover   = ImVec4(0.145f, 0.388f, 0.922f, 1.00f); // #2563EB
        g_palette.sliderFill    = ImVec4(0.561f, 0.820f, 0.996f, 1.00f); // #8FD1FE
        g_palette.textPrimary   = ImVec4(0.141f, 0.161f, 0.212f, 1.00f); // #242936
        g_palette.textSecondary = ImVec4(0.431f, 0.467f, 0.549f, 1.00f); // #6E778C
        g_palette.trackOff      = ImVec4(0.863f, 0.882f, 0.925f, 1.00f); // #DCE1EC
        g_palette.danger        = ImVec4(0.902f, 0.224f, 0.275f, 1.00f); // #E63946
        g_palette.success       = ImVec4(0.118f, 0.722f, 0.525f, 1.00f);
    }
    else
    {
        // Koji OLED Dark palette
        g_palette.bgCanvas      = ImVec4(0.039f, 0.043f, 0.063f, 1.00f); // #0A0B10
        g_palette.cardBg        = ImVec4(0.082f, 0.094f, 0.133f, 0.98f); // #151822
        g_palette.cardBgHover   = ImVec4(0.122f, 0.141f, 0.200f, 1.00f);
        g_palette.rowBg         = ImVec4(0.118f, 0.133f, 0.188f, 1.00f); // #1E2230
        g_palette.rowBgHover    = ImVec4(0.145f, 0.169f, 0.235f, 1.00f); // #252B3C
        g_palette.panelGlass    = ImVec4(0.067f, 0.075f, 0.110f, 0.96f); // #11131C
        g_palette.border        = ImVec4(0.153f, 0.176f, 0.247f, 0.95f); // #272D3F
        g_palette.accent        = ImVec4(0.376f, 0.647f, 0.980f, 1.00f); // #60A5FA
        g_palette.accentHover   = ImVec4(0.231f, 0.510f, 0.965f, 1.00f); // #3B82F6
        g_palette.sliderFill    = ImVec4(0.376f, 0.647f, 0.980f, 1.00f); // #60A5FA
        g_palette.textPrimary   = ImVec4(0.957f, 0.965f, 0.984f, 1.00f); // #F4F6FB
        g_palette.textSecondary = ImVec4(0.580f, 0.627f, 0.722f, 1.00f); // #94A0B8
        g_palette.trackOff      = ImVec4(0.173f, 0.196f, 0.267f, 1.00f); // #2C3244
        g_palette.danger        = ImVec4(0.953f, 0.345f, 0.388f, 1.00f);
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
    c[ImGuiCol_Button]               = g_palette.rowBg;
    c[ImGuiCol_ButtonHovered]        = g_palette.rowBgHover;
    c[ImGuiCol_ButtonActive]         = g_palette.accent;
    c[ImGuiCol_Header]               = ImVec4(g_palette.accent.x, g_palette.accent.y, g_palette.accent.z, 0.16f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(g_palette.accent.x, g_palette.accent.y, g_palette.accent.z, 0.25f);
    c[ImGuiCol_HeaderActive]         = ImVec4(g_palette.accent.x, g_palette.accent.y, g_palette.accent.z, 0.35f);
    c[ImGuiCol_Separator]            = g_palette.border;
}

void DrawKojiBackgroundPattern(ImDrawList* dl, ImVec2 min, ImVec2 max, bool darkMode)
{
    if (!dl) return;
    dl->PushClipRect(min, max, true);

    const float spacing = 46.0f;
    const float w = max.x - min.x;
    const float h = max.y - min.y;
    const ImU32 lineCol = darkMode ? IM_COL32(34, 40, 56, 130) : IM_COL32(212, 219, 232, 115);
    const ImU32 dotCol  = darkMode ? IM_COL32(46, 54, 76, 155) : IM_COL32(204, 212, 228, 140);

    // 45-degree diagonal lattice lines
    for (float d = -h; d < w + h; d += spacing)
    {
        dl->AddLine(ImVec2(min.x + d, min.y), ImVec2(min.x + d + h, max.y), lineCol, 1.0f);
        dl->AddLine(ImVec2(min.x + d, min.y), ImVec2(min.x + d - h, max.y), lineCol, 1.0f);
    }

    // Soft diamond dots aligned on lattice intersections
    const float halfStep = spacing * 0.5f;
    int row = 0;
    for (float y = min.y; y <= max.y + spacing; y += halfStep, ++row)
    {
        float xStart = min.x + ((row & 1) ? halfStep : 0.0f);
        for (float x = xStart; x <= max.x + spacing; x += spacing)
        {
            ImVec2 q[4] = {
                ImVec2(x, y - 2.6f),
                ImVec2(x + 2.6f, y),
                ImVec2(x, y + 2.6f),
                ImVec2(x - 2.6f, y)
            };
            dl->AddConvexPolyFilled(q, 4, dotCol);
        }
    }

    dl->PopClipRect();
}

void DrawKojiGradientBorder(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding,
                            float thickness, float timeSec, bool withGlow)
{
    if (!dl) return;
    static thread_local std::vector<ImVec2> pts;
    BuildRoundedRectPoints(min, max, rounding, pts);
    const size_t n = pts.size();
    if (n < 3) return;

    const float phase = timeSec * 0.35f;

    auto drawPass = [&](float passThickness, float alpha) {
        for (size_t i = 0; i < n; ++i)
        {
            size_t next = (i + 1) % n;
            float t = static_cast<float>(i) / static_cast<float>(n) + phase;
            ImU32 col = SampleGradientColor(t, alpha);
            dl->AddLine(pts[i], pts[next], col, passThickness);
        }
    };

    if (withGlow)
    {
        drawPass(thickness + 7.0f, 36.0f / 255.0f);
        drawPass(thickness + 3.0f, 82.0f / 255.0f);
    }
    drawPass(thickness, 1.0f);
}

void DrawKojiShadowCard(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding,
                        ImU32 fillCol, bool darkMode, bool gradientHighlight)
{
    if (!dl) return;
    if (!darkMode)
    {
        dl->AddRectFilled(ImVec2(min.x, min.y + 9.0f), ImVec2(max.x, max.y + 9.0f),
                          IM_COL32(72, 92, 130, 18), rounding + 2.0f);
        dl->AddRectFilled(ImVec2(min.x, min.y + 4.0f), ImVec2(max.x, max.y + 4.0f),
                          IM_COL32(60, 80, 118, 28), rounding);
    }
    else
    {
        dl->AddRectFilled(ImVec2(min.x, min.y + 6.0f), ImVec2(max.x, max.y + 6.0f),
                          IM_COL32(0, 0, 0, 95), rounding + 1.0f);
    }

    dl->AddRectFilled(min, max, fillCol, rounding);

    if (gradientHighlight)
    {
        DrawKojiGradientBorder(dl, min, max, rounding, 3.6f, static_cast<float>(ImGui::GetTime()), true);
    }
    else
    {
        ImU32 bcol = darkMode ? IM_COL32(39, 45, 63, 220) : IM_COL32(225, 230, 240, 210);
        dl->AddRect(min, max, bcol, rounding, 0, 1.2f);
    }
}

void DrawKojiBrokenAccentBorder(ImDrawList* dl, ImVec2 min, ImVec2 max,
                                float rounding, float thickness)
{
    if (!dl) return;
    static thread_local std::vector<ImVec2> pts;
    BuildRoundedRectPoints(min, max, rounding, pts);
    const size_t n = pts.size();
    if (n < 12) return;

    const ImU32 pink   = IM_COL32(236, 72, 153, 255); // #EC4899
    const ImU32 purple = IM_COL32(147, 51, 234, 255); // #9333EA
    const ImU32 blue   = IM_COL32(56, 189, 248, 255); // #38BDF8

    auto drawArcSlice = [&](size_t start, size_t count, ImU32 col) {
        for (size_t k = 0; k < count; ++k)
        {
            size_t i0 = (start + k) % n;
            size_t i1 = (i0 + 1) % n;
            dl->AddLine(pts[i0], pts[i1], col, thickness);
        }
    };

    // Points run: TR->BR->BL->TL around perimeter
    size_t gap = std::max<size_t>(2, n / 28);
    size_t third = n / 3;
    drawArcSlice(0, third - gap, blue);              // right & lower-right
    drawArcSlice(third, third - gap, purple);        // bottom-left & left
    drawArcSlice(2 * third, n - 2 * third - gap, pink); // top-left & top
}

void DrawKojiIcon(ImDrawList* dl, KojiIcon icon, ImVec2 c, float size, bool stickerOutline)
{
    if (!dl) return;
    float r = size * 0.44f;
    float s = size * 0.34f;
    ImU32 bgHole = g_palette.isDark ? IM_COL32(34, 39, 54, 255) : IM_COL32(255, 255, 255, 255);

    switch (icon)
    {
    case KojiIcon::Games:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(76, 166, 250, 255);
        float q = s * 0.56f;
        float g = s * 0.16f;
        dl->AddRectFilled(ImVec2(c.x - q - g, c.y - q - g), ImVec2(c.x - g, c.y - g), col, 3.0f);
        dl->AddRectFilled(ImVec2(c.x + g, c.y - q - g), ImVec2(c.x + q + g, c.y - g), IM_COL32(56, 189, 248, 255), 3.0f);
        dl->AddRectFilled(ImVec2(c.x - q - g, c.y + g), ImVec2(c.x - g, c.y + q + g), IM_COL32(59, 130, 246, 255), 3.0f);
        dl->AddRectFilled(ImVec2(c.x + g, c.y + g), ImVec2(c.x + q + g, c.y + q + g), col, 3.0f);
        break;
    }
    case KojiIcon::States:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        dl->AddRectFilled(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), IM_COL32(250, 200, 92, 255), 5.0f);
        DrawStarPolygon(dl, c, s * 0.78f, s * 0.36f, IM_COL32(255, 255, 255, 255));
        break;
    }
    case KojiIcon::Clips:
    case KojiIcon::Record:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(230, 57, 70, 255);
        dl->AddRectFilled(ImVec2(c.x - s * 1.05f, c.y - s * 0.65f), ImVec2(c.x + s * 0.35f, c.y + s * 0.65f), col, 3.5f);
        ImVec2 tri[3] = {
            ImVec2(c.x + s * 0.25f, c.y),
            ImVec2(c.x + s * 1.05f, c.y - s * 0.56f),
            ImVec2(c.x + s * 1.05f, c.y + s * 0.56f)
        };
        dl->AddTriangleFilled(tri[0], tri[1], tri[2], col);
        break;
    }
    case KojiIcon::Display:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(34, 184, 154, 255);
        dl->AddRectFilled(ImVec2(c.x - s * 1.05f, c.y - s * 0.78f), ImVec2(c.x + s * 1.05f, c.y + s * 0.45f), col, 3.5f);
        dl->AddRectFilled(ImVec2(c.x - s * 0.76f, c.y - s * 0.50f), ImVec2(c.x + s * 0.76f, c.y + s * 0.18f), IM_COL32(210, 252, 244, 240), 2.0f);
        dl->AddRectFilled(ImVec2(c.x - s * 0.42f, c.y + s * 0.58f), ImVec2(c.x + s * 0.42f, c.y + s * 0.80f), col, 2.0f);
        break;
    }
    case KojiIcon::Graphics:
    case KojiIcon::Lighting:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(124, 92, 252, 255);
        dl->AddCircleFilled(c, s * 0.88f, col, 20);
        dl->AddCircleFilled(ImVec2(c.x - s * 0.32f, c.y - s * 0.25f), s * 0.19f, IM_COL32(253, 224, 71, 255), 10);
        dl->AddCircleFilled(ImVec2(c.x + s * 0.28f, c.y - s * 0.22f), s * 0.18f, IM_COL32(244, 114, 182, 255), 10);
        dl->AddCircleFilled(ImVec2(c.x - s * 0.18f, c.y + s * 0.30f), s * 0.18f, IM_COL32(56, 189, 248, 255), 10);
        dl->AddCircleFilled(ImVec2(c.x + s * 0.35f, c.y + s * 0.26f), s * 0.15f, bgHole, 10);
        break;
    }
    case KojiIcon::Sound:
    case KojiIcon::SoundMuted:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(59, 130, 246, 255);
        dl->AddRectFilled(ImVec2(c.x - s * 0.90f, c.y - s * 0.35f), ImVec2(c.x - s * 0.35f, c.y + s * 0.35f), col, 2.0f);
        ImVec2 cone[3] = {
            ImVec2(c.x - s * 0.45f, c.y - s * 0.30f),
            ImVec2(c.x + s * 0.18f, c.y - s * 0.80f),
            ImVec2(c.x + s * 0.18f, c.y + s * 0.80f)
        };
        dl->AddTriangleFilled(cone[0], cone[1], cone[2], col);
        ImVec2 cone2[3] = {
            ImVec2(c.x - s * 0.45f, c.y + s * 0.30f),
            ImVec2(c.x - s * 0.45f, c.y - s * 0.30f),
            ImVec2(c.x + s * 0.18f, c.y + s * 0.80f)
        };
        dl->AddTriangleFilled(cone2[0], cone2[1], cone2[2], col);

        if (icon == KojiIcon::Sound)
        {
            dl->PathArcTo(ImVec2(c.x + s * 0.12f, c.y), s * 0.45f, -0.75f, 0.75f, 8);
            dl->PathStroke(col, 0, 2.0f);
            dl->PathArcTo(ImVec2(c.x + s * 0.12f, c.y), s * 0.78f, -0.78f, 0.78f, 10);
            dl->PathStroke(IM_COL32(96, 165, 250, 255), 0, 2.0f);
        }
        else
        {
            ImU32 xcol = IM_COL32(230, 57, 70, 255);
            dl->AddLine(ImVec2(c.x + s * 0.38f, c.y - s * 0.32f), ImVec2(c.x + s * 0.94f, c.y + s * 0.32f), xcol, 2.4f);
            dl->AddLine(ImVec2(c.x + s * 0.94f, c.y - s * 0.32f), ImVec2(c.x + s * 0.38f, c.y + s * 0.32f), xcol, 2.4f);
        }
        break;
    }
    case KojiIcon::Controls:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(99, 102, 241, 255);
        dl->AddRectFilled(ImVec2(c.x - s * 1.05f, c.y - s * 0.60f), ImVec2(c.x + s * 1.05f, c.y + s * 0.62f), col, s * 0.55f);
        // D-pad
        dl->AddRectFilled(ImVec2(c.x - s * 0.70f, c.y - s * 0.12f), ImVec2(c.x - s * 0.22f, c.y + s * 0.12f), IM_COL32(255, 255, 255, 245), 1.0f);
        dl->AddRectFilled(ImVec2(c.x - s * 0.58f, c.y - s * 0.24f), ImVec2(c.x - s * 0.34f, c.y + s * 0.24f), IM_COL32(255, 255, 255, 245), 1.0f);
        // AB buttons
        dl->AddCircleFilled(ImVec2(c.x + s * 0.56f, c.y - s * 0.14f), s * 0.13f, IM_COL32(251, 191, 36, 255), 8);
        dl->AddCircleFilled(ImVec2(c.x + s * 0.34f, c.y + s * 0.16f), s * 0.13f, IM_COL32(244, 114, 182, 255), 8);
        break;
    }
    case KojiIcon::Cheats:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        DrawStarPolygon(dl, c, s * 1.02f, s * 0.46f, IM_COL32(245, 158, 11, 255));
        DrawStarPolygon(dl, c, s * 0.52f, s * 0.24f, IM_COL32(254, 243, 199, 220));
        break;
    }
    case KojiIcon::Packs:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(249, 115, 22, 255);
        dl->PathArcTo(ImVec2(c.x, c.y - s * 0.36f), s * 0.42f, kPi, 2.0f * kPi, 10);
        dl->PathStroke(col, 0, 2.4f);
        dl->AddRectFilled(ImVec2(c.x - s * 0.85f, c.y - s * 0.32f), ImVec2(c.x + s * 0.85f, c.y + s * 0.86f), col, 4.0f);
        dl->AddRectFilled(ImVec2(c.x - s * 0.65f, c.y - s * 0.18f), ImVec2(c.x + s * 0.65f, c.y + s * 0.12f), IM_COL32(253, 186, 116, 200), 2.5f);
        break;
    }
    case KojiIcon::Assets:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 topC = IM_COL32(252, 129, 129, 255);
        ImU32 lftC = IM_COL32(240, 82, 82, 255);
        ImU32 rgtC = IM_COL32(220, 53, 69, 255);
        ImVec2 tq[4] = {ImVec2(c.x, c.y - s * 0.86f), ImVec2(c.x + s * 0.88f, c.y - s * 0.36f),
                        ImVec2(c.x, c.y + s * 0.12f), ImVec2(c.x - s * 0.88f, c.y - s * 0.36f)};
        ImVec2 lq[4] = {ImVec2(c.x - s * 0.88f, c.y - s * 0.36f), ImVec2(c.x, c.y + s * 0.12f),
                        ImVec2(c.x, c.y + s * 0.90f), ImVec2(c.x - s * 0.88f, c.y + s * 0.42f)};
        ImVec2 rq[4] = {ImVec2(c.x, c.y + s * 0.12f), ImVec2(c.x + s * 0.88f, c.y - s * 0.36f),
                        ImVec2(c.x + s * 0.88f, c.y + s * 0.42f), ImVec2(c.x, c.y + s * 0.90f)};
        dl->AddConvexPolyFilled(lq, 4, lftC);
        dl->AddConvexPolyFilled(rq, 4, rgtC);
        dl->AddConvexPolyFilled(tq, 4, topC);
        break;
    }
    case KojiIcon::Home:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(59, 130, 246, 255);
        ImVec2 roof[3] = {
            ImVec2(c.x, c.y - s * 0.92f),
            ImVec2(c.x + s * 1.00f, c.y - s * 0.08f),
            ImVec2(c.x - s * 1.00f, c.y - s * 0.08f)
        };
        dl->AddTriangleFilled(roof[0], roof[1], roof[2], col);
        dl->AddRectFilled(ImVec2(c.x - s * 0.68f, c.y - s * 0.14f), ImVec2(c.x + s * 0.68f, c.y + s * 0.82f), col, 2.5f);
        dl->AddRectFilled(ImVec2(c.x - s * 0.22f, c.y + s * 0.20f), ImVec2(c.x + s * 0.22f, c.y + s * 0.82f), bgHole, 1.5f);
        break;
    }
    case KojiIcon::Settings:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        DrawGearShape(dl, c, s * 0.98f, IM_COL32(107, 130, 184, 255), bgHole);
        break;
    }
    case KojiIcon::Screenshot:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(38, 166, 154, 255);
        float d = s * 0.62f;
        float t = 2.6f;
        // Crop L brackets
        dl->AddLine(ImVec2(c.x - d - 3.0f, c.y - d), ImVec2(c.x + d, c.y - d), col, t);
        dl->AddLine(ImVec2(c.x - d, c.y - d - 3.0f), ImVec2(c.x - d, c.y + d), col, t);
        dl->AddLine(ImVec2(c.x - d, c.y + d), ImVec2(c.x + d + 3.0f, c.y + d), col, t);
        dl->AddLine(ImVec2(c.x + d, c.y - d), ImVec2(c.x + d, c.y + d + 3.0f), col, t);
        break;
    }
    case KojiIcon::Moon:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        dl->AddCircleFilled(c, s * 0.82f, IM_COL32(124, 92, 252, 255), 20);
        dl->AddCircleFilled(ImVec2(c.x + s * 0.38f, c.y - s * 0.28f), s * 0.68f, bgHole, 20);
        break;
    }
    case KojiIcon::Sun:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(245, 183, 0, 255);
        dl->AddCircleFilled(c, s * 0.48f, col, 16);
        for (int i = 0; i < 8; ++i)
        {
            float a = static_cast<float>(i) * (kPi * 0.25f);
            dl->AddLine(ImVec2(c.x + std::cos(a) * s * 0.68f, c.y + std::sin(a) * s * 0.68f),
                        ImVec2(c.x + std::cos(a) * s * 1.00f, c.y + std::sin(a) * s * 1.00f), col, 2.2f);
        }
        break;
    }
    case KojiIcon::Power:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(230, 57, 70, 255);
        dl->PathArcTo(c, s * 0.72f, -kPi * 0.26f, kPi * 1.26f, 20);
        dl->PathStroke(col, 0, 2.8f);
        dl->AddLine(ImVec2(c.x, c.y - s * 0.90f), ImVec2(c.x, c.y - s * 0.05f), col, 2.8f);
        break;
    }
    case KojiIcon::Search:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(107, 116, 137, 255);
        dl->AddCircle(ImVec2(c.x - s * 0.14f, c.y - s * 0.14f), s * 0.56f, col, 18, 2.4f);
        dl->AddLine(ImVec2(c.x + s * 0.26f, c.y + s * 0.26f), ImVec2(c.x + s * 0.84f, c.y + s * 0.84f), col, 2.6f);
        break;
    }
    case KojiIcon::Play:
    {
        ImU32 col = stickerOutline ? IM_COL32(59, 130, 246, 255) : IM_COL32(255, 255, 255, 255);
        ImVec2 tri[3] = {
            ImVec2(c.x - s * 0.45f, c.y - s * 0.72f),
            ImVec2(c.x + s * 0.76f, c.y),
            ImVec2(c.x - s * 0.45f, c.y + s * 0.72f)
        };
        dl->AddTriangleFilled(tri[0], tri[1], tri[2], col);
        break;
    }
    case KojiIcon::Folder:
    {
        DrawStickerBackdrop(dl, c, r + 3.0f, stickerOutline);
        ImU32 col = IM_COL32(56, 189, 248, 255);
        dl->AddRectFilled(ImVec2(c.x - s * 0.90f, c.y - s * 0.72f), ImVec2(c.x - s * 0.12f, c.y - s * 0.28f), col, 2.5f);
        dl->AddRectFilled(ImVec2(c.x - s * 0.90f, c.y - s * 0.45f), ImVec2(c.x + s * 0.90f, c.y + s * 0.72f), IM_COL32(59, 130, 246, 255), 3.5f);
        break;
    }
    }
}

void DrawKojiLogoBlocks(ImDrawList* dl, ImVec2 pos, float tileSize)
{
    if (!dl) return;
    static const char* letters[4] = {"r", "e", "D", "S"};
    static const ImU32 colors[4] = {
        IM_COL32(56, 189, 248, 255), // #38BDF8
        IM_COL32(59, 130, 246, 255), // #3B82F6
        IM_COL32(147, 51, 234, 255), // #9333EA
        IM_COL32(236, 72, 153, 255)  // #EC4899
    };

    const float gap = std::max(3.0f, tileSize * 0.14f);
    const float rounding = tileSize * 0.28f;
    ImFont* f = g_fonts.bold ? g_fonts.bold : ImGui::GetFont();
    float fontSize = tileSize * 0.64f;

    for (int i = 0; i < 4; ++i)
    {
        float x0 = pos.x + i * (tileSize + gap);
        ImVec2 tmin(x0, pos.y);
        ImVec2 tmax(x0 + tileSize, pos.y + tileSize);

        // Soft shadow
        dl->AddRectFilled(ImVec2(tmin.x, tmin.y + 2.5f), ImVec2(tmax.x, tmax.y + 2.5f),
                          IM_COL32(40, 60, 100, 48), rounding);
        dl->AddRectFilled(tmin, tmax, colors[i], rounding);
        // Top gloss highlight
        dl->AddRectFilled(ImVec2(tmin.x + 2.0f, tmin.y + 1.5f),
                          ImVec2(tmax.x - 2.0f, tmin.y + tileSize * 0.42f),
                          IM_COL32(255, 255, 255, 58), rounding * 0.8f);

        ImVec2 ts = f->CalcTextSizeA(fontSize, 1000.0f, 0.0f, letters[i]);
        dl->AddText(f, fontSize,
                    ImVec2(tmin.x + (tileSize - ts.x) * 0.5f, tmin.y + (tileSize - ts.y) * 0.5f - 0.5f),
                    IM_COL32(255, 255, 255, 255), letters[i]);
    }
}

void DrawKojiActionHint(ImDrawList* dl, ImVec2 pos, const char* keyText, ImU32 badgeCol,
                        const char* label, ImU32 labelCol)
{
    if (!dl) return;
    const float r = 12.0f;
    ImVec2 c(pos.x + r, pos.y + r);
    dl->AddCircleFilled(ImVec2(c.x, c.y + 1.5f), r, IM_COL32(0, 0, 0, 90), 20);
    dl->AddCircleFilled(c, r, badgeCol, 20);

    ImFont* fb = g_fonts.bold ? g_fonts.bold : ImGui::GetFont();
    float badgeFS = 13.5f;
    ImVec2 ks = fb->CalcTextSizeA(badgeFS, 200.0f, 0.0f, keyText);
    dl->AddText(fb, badgeFS, ImVec2(c.x - ks.x * 0.5f, c.y - ks.y * 0.5f - 0.5f),
                IM_COL32(255, 255, 255, 255), keyText);

    if (label && *label)
    {
        float lblFS = 15.0f;
        ImVec2 ls = fb->CalcTextSizeA(lblFS, 400.0f, 0.0f, label);
        dl->AddText(fb, lblFS, ImVec2(pos.x + r * 2.0f + 8.0f, c.y - ls.y * 0.5f - 0.5f),
                    labelCol, label);
    }
}

bool KojiSliderFloat(const char* id, float* v, float minV, float maxV,
                     float width, float height)
{
    ImGui::PushID(id);
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float trackW = std::max(40.0f, width);

    ImGui::InvisibleButton("##ksl", ImVec2(trackW, height));
    bool changed = false;
    if (ImGui::IsItemActive())
    {
        float t = std::clamp((ImGui::GetIO().MousePos.x - pos.x) / trackW, 0.0f, 1.0f);
        float nv = minV + t * (maxV - minV);
        if (std::fabs(nv - *v) > 1e-5f)
        {
            *v = nv;
            changed = true;
        }
    }

    float t = std::clamp((*v - minV) / std::max(maxV - minV, 1e-5f), 0.0f, 1.0f);
    float cy = pos.y + height * 0.5f;
    float trackHalf = 5.0f;
    float thumbX = pos.x + 5.0f + t * std::max(1.0f, trackW - 10.0f);

    // Track
    dl->AddRectFilled(ImVec2(pos.x, cy - trackHalf), ImVec2(pos.x + trackW, cy + trackHalf),
                      ImGui::ColorConvertFloat4ToU32(g_palette.trackOff), trackHalf);
    if (t > 0.002f)
    {
        dl->AddRectFilled(ImVec2(pos.x, cy - trackHalf), ImVec2(thumbX + 3.0f, cy + trackHalf),
                          ImGui::ColorConvertFloat4ToU32(g_palette.sliderFill), trackHalf);
    }

    // Vertical white pill thumb (exact match to k_03.png)
    const float thW = 10.0f;
    const float thH = 22.0f;
    ImVec2 tmin(thumbX - thW * 0.5f, cy - thH * 0.5f);
    ImVec2 tmax(thumbX + thW * 0.5f, cy + thH * 0.5f);
    dl->AddRectFilled(ImVec2(tmin.x, tmin.y + 2.0f), ImVec2(tmax.x, tmax.y + 2.0f),
                      IM_COL32(30, 45, 80, g_palette.isDark ? 110 : 42), 5.0f);
    dl->AddRectFilled(tmin, tmax, IM_COL32(255, 255, 255, 255), 5.0f);
    dl->AddRect(tmin, tmax, ImGui::ColorConvertFloat4ToU32(g_palette.border), 5.0f, 0, 1.0f);

    ImGui::PopID();
    return changed;
}

bool ToggleSwitch(const char* id, bool* v)
{
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float h = 26.0f;
    const float w = 46.0f;
    const float r = h * 0.5f;

    ImGui::InvisibleButton(id, ImVec2(w, h));
    bool clicked = ImGui::IsItemClicked();
    if (clicked) *v = !(*v);

    ImU32 bgCol = ImGui::ColorConvertFloat4ToU32(*v ? g_palette.accent : g_palette.trackOff);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), bgCol, r);

    float knobX = *v ? (p.x + w - r) : (p.x + r);
    dl->AddCircleFilled(ImVec2(knobX, p.y + r + 1.5f), r - 2.6f, IM_COL32(0, 0, 0, g_palette.isDark ? 95 : 42));
    dl->AddCircleFilled(ImVec2(knobX, p.y + r), r - 2.6f, IM_COL32(255, 255, 255, 255));
    return clicked;
}

bool SettingToggleRow(const char* title, const char* subtitle, bool* v)
{
    ImGui::PushID(title);
    const float availW = std::max(120.0f, ImGui::GetContentRegionAvail().x);
    const float padX = 14.0f;
    const float padY = 9.0f;
    const float switchW = 46.0f;
    const float textMaxW = std::max(60.0f, availW - padX * 2.0f - switchW - 14.0f);

    ImFont* fBold = g_fonts.bold ? g_fonts.bold : ImGui::GetFont();
    ImFont* fSmall = g_fonts.small ? g_fonts.small : ImGui::GetFont();
    ImVec2 titleSize = fBold->CalcTextSizeA(fBold->FontSize, textMaxW, textMaxW, title);
    ImVec2 subSize = (subtitle && *subtitle)
        ? fSmall->CalcTextSizeA(fSmall->FontSize, textMaxW, textMaxW, subtitle)
        : ImVec2(0.0f, 0.0f);

    float contentH = titleSize.y + (subSize.y > 0.0f ? 2.0f + subSize.y : 0.0f);
    float rowH = std::max(46.0f, contentH + padY * 2.0f);

    ImVec2 rmin = ImGui::GetCursorScreenPos();
    ImVec2 rmax(rmin.x + availW, rmin.y + rowH);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImGui::InvisibleButton("##kojirow", ImVec2(availW, rowH));
    bool hovered = ImGui::IsItemHovered();
    bool clicked = ImGui::IsItemClicked();
    if (clicked) *v = !(*v);

    ImU32 fillCol = ImGui::ColorConvertFloat4ToU32(hovered ? g_palette.rowBgHover : g_palette.rowBg);
    dl->AddRectFilled(rmin, rmax, fillCol, 14.0f);
    if (hovered)
    {
        DrawKojiGradientBorder(dl, rmin, rmax, 14.0f, 2.8f, static_cast<float>(ImGui::GetTime()), true);
    }

    // Left title + subtitle
    float tx = rmin.x + padX;
    float ty = rmin.y + (rowH - contentH) * 0.5f;
    dl->AddText(fBold, fBold->FontSize, ImVec2(tx, ty),
                ImGui::ColorConvertFloat4ToU32(g_palette.textPrimary), title, nullptr, textMaxW);
    if (subSize.y > 0.0f)
    {
        dl->AddText(fSmall, fSmall->FontSize, ImVec2(tx, ty + titleSize.y + 2.0f),
                    ImGui::ColorConvertFloat4ToU32(g_palette.textSecondary), subtitle, nullptr, textMaxW);
    }

    // Right toggle visual
    float swW = 46.0f;
    float swH = 26.0f;
    float swR = swH * 0.5f;
    ImVec2 sp(rmax.x - padX - swW, rmin.y + (rowH - swH) * 0.5f);
    dl->AddRectFilled(sp, ImVec2(sp.x + swW, sp.y + swH),
                      ImGui::ColorConvertFloat4ToU32(*v ? g_palette.accent : g_palette.trackOff), swR);
    float knobX = *v ? (sp.x + swW - swR) : (sp.x + swR);
    dl->AddCircleFilled(ImVec2(knobX, sp.y + swR + 1.5f), swR - 2.6f, IM_COL32(0, 0, 0, g_palette.isDark ? 95 : 42));
    dl->AddCircleFilled(ImVec2(knobX, sp.y + swR), swR - 2.6f, IM_COL32(255, 255, 255, 255));

    ImGui::PopID();
    return clicked;
}

bool SegmentedControl(const char* id, int* current, const char* const* labels, int count)
{
    if (count <= 0) return false;
    ImGui::PushID(id);
    float totalW = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    float h = 38.0f;
    float segW = totalW / static_cast<float>(count);

    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(pos, ImVec2(pos.x + totalW, pos.y + h),
                      ImGui::ColorConvertFloat4ToU32(g_palette.rowBg), 14.0f);
    dl->AddRect(pos, ImVec2(pos.x + totalW, pos.y + h),
                ImGui::ColorConvertFloat4ToU32(g_palette.border), 14.0f, 0, 1.0f);

    bool changed = false;
    for (int i = 0; i < count; ++i)
    {
        ImVec2 segMin(pos.x + i * segW + 3.0f, pos.y + 3.0f);
        ImVec2 segMax(pos.x + (i + 1) * segW - 3.0f, pos.y + h - 3.0f);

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
            dl->AddRectFilled(ImVec2(segMin.x, segMin.y + 1.5f), ImVec2(segMax.x, segMax.y + 1.5f),
                              IM_COL32(30, 50, 90, g_palette.isDark ? 90 : 30), 11.0f);
            dl->AddRectFilled(segMin, segMax, ImGui::ColorConvertFloat4ToU32(g_palette.accent), 11.0f);
        }
        else if (hovered)
        {
            dl->AddRectFilled(segMin, segMax, ImGui::ColorConvertFloat4ToU32(g_palette.rowBgHover), 11.0f);
        }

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

    ImGui::SetCursorScreenPos(ImVec2(rowStart.x, rowStart.y + fSmall->FontSize + 2.0f));
    bool changed = KojiSliderFloat("##track", v, minV, maxV, availW, 22.0f);

    ImGui::SetCursorScreenPos(ImVec2(rowStart.x, rowStart.y + fSmall->FontSize + 26.0f));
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

    float fv = static_cast<float>(*v);
    ImGui::SetCursorScreenPos(ImVec2(rowStart.x, rowStart.y + fSmall->FontSize + 2.0f));
    bool ch = KojiSliderFloat("##tracki", &fv, static_cast<float>(minV), static_cast<float>(maxV), availW, 22.0f);
    int nv = static_cast<int>(std::lround(fv));
    bool changed = ch && (nv != *v);
    if (nv != *v) *v = nv;

    ImGui::SetCursorScreenPos(ImVec2(rowStart.x, rowStart.y + fSmall->FontSize + 26.0f));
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
        ImGui::PushStyleColor(ImGuiCol_Button, g_palette.rowBg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, g_palette.rowBgHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, g_palette.cardBgHover);
        ImGui::PushStyleColor(ImGuiCol_Border, g_palette.border);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 14.0f);
    bool clicked = ImGui::Button(label, size);
    bool hovered = ImGui::IsItemHovered();
    ImVec2 bmin = ImGui::GetItemRectMin();
    ImVec2 bmax = ImGui::GetItemRectMax();
    ImGui::PopStyleVar();

    if (primary)
        ImGui::PopStyleColor(4);
    else
    {
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(4);
    }

    if (hovered)
    {
        DrawKojiGradientBorder(ImGui::GetWindowDrawList(), bmin, bmax, 14.0f,
                               primary ? 2.5f : 2.8f, static_cast<float>(ImGui::GetTime()), true);
    }
    return clicked;
}

void BeginGlassCard(const char* id, ImVec2 size)
{
    // Draw soft pillowy outer shadow on the parent window before BeginChild
    ImVec2 pmin = ImGui::GetCursorScreenPos();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float sw = (size.x > 0.0f) ? size.x : avail.x;
    float sh = (size.y > 0.0f) ? size.y : avail.y;
    if (sw > 4.0f && sh > 4.0f)
    {
        ImDrawList* pdl = ImGui::GetWindowDrawList();
        ImVec2 pmax(pmin.x + sw, pmin.y + sh);
        if (!g_palette.isDark)
        {
            pdl->AddRectFilled(ImVec2(pmin.x, pmin.y + 8.0f), ImVec2(pmax.x, pmax.y + 8.0f),
                               IM_COL32(72, 92, 130, 14), 23.0f);
            pdl->AddRectFilled(ImVec2(pmin.x, pmin.y + 4.0f), ImVec2(pmax.x, pmax.y + 4.0f),
                               IM_COL32(60, 80, 118, 22), 22.0f);
        }
        else
        {
            pdl->AddRectFilled(ImVec2(pmin.x, pmin.y + 5.0f), ImVec2(pmax.x, pmax.y + 5.0f),
                               IM_COL32(0, 0, 0, 80), 22.0f);
        }
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, g_palette.cardBg);
    ImGui::PushStyleColor(ImGuiCol_Border, g_palette.border);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 22.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20, 18));
    ImGui::BeginChild(id, size, ImGuiChildFlags_Border | ImGuiChildFlags_AlwaysUseWindowPadding);
}

void EndGlassCard()
{
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

} // namespace reDS::UI
