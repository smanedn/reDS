#pragma once

#include <imgui.h>

namespace reDS::UI
{

struct ThemePalette
{
    ImVec4 bgCanvas;
    ImVec4 cardBg;
    ImVec4 cardBgHover;
    ImVec4 rowBg;
    ImVec4 rowBgHover;
    ImVec4 panelGlass;
    ImVec4 border;
    ImVec4 accent;
    ImVec4 accentHover;
    ImVec4 sliderFill;
    ImVec4 textPrimary;
    ImVec4 textSecondary;
    ImVec4 trackOff;
    ImVec4 danger;
    ImVec4 success;
    bool isDark = false;
};

void ApplyTheme(bool darkMode);
const ThemePalette& Palette();

// Retained for config compatibility
void SetCursorPalette(int index);
int GetCursorPalette();

// Load crisp Windows system Segoe UI fonts (Regular, Bold, Heading, Title, Bold Italic Title, Small)
struct Fonts
{
    ImFont* regular = nullptr;
    ImFont* bold = nullptr;
    ImFont* heading = nullptr;
    ImFont* title = nullptr;
    ImFont* titleItalic = nullptr;
    ImFont* small = nullptr;
};
Fonts& LoadAppFonts(ImGuiIO& io);
const Fonts& GetFonts();

// Clean Apple/reDS UI primitives (matching reference screenshot)
void DrawPerforatedRibbon(ImDrawList* dl, ImVec2 min, ImVec2 max, bool darkMode);
void DrawTabLineIcon(ImDrawList* dl, int tabIdx, ImVec2 center, float size, ImU32 col);
void DrawSoftCardShadow(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, bool darkMode, bool strong = false);

// Custom Apple/reDS Widgets
bool ToggleSwitch(const char* id, bool* v);
bool SettingToggleRow(const char* title, const char* subtitle, bool* v);
bool SegmentedControl(const char* id, int* current, const char* const* labels, int count);
bool CleanSliderFloat(const char* label, float* v, float minV, float maxV, const char* fmt = "%.2f");
bool CleanSliderInt(const char* label, int* v, int minV, int maxV, const char* fmt = "%d");
bool PillButton(const char* label, bool primary = false, ImVec2 size = ImVec2(0, 0));
void BeginGlassCard(const char* id, ImVec2 size = ImVec2(0, 0));
void EndGlassCard();

} // namespace reDS::UI
