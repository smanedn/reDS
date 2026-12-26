#pragma once

#include <imgui.h>

namespace reDS::UI
{

struct ThemePalette
{
    ImVec4 bgCanvas;
    ImVec4 cardBg;
    ImVec4 cardBgHover;
    ImVec4 panelGlass;
    ImVec4 border;
    ImVec4 accent;
    ImVec4 accentHover;
    ImVec4 textPrimary;
    ImVec4 textSecondary;
    ImVec4 trackOff;
    ImVec4 danger;
    ImVec4 success;
};

void ApplyTheme(bool darkMode);
const ThemePalette& Palette();

// Load crisp Windows system Segoe UI / Arial fonts (Regular, Semibold, Heading)
struct Fonts
{
    ImFont* regular = nullptr;
    ImFont* bold = nullptr;
    ImFont* title = nullptr;
    ImFont* small = nullptr;
};
Fonts& LoadAppFonts(ImGuiIO& io);
const Fonts& GetFonts();

// Custom Apple-inspired reDS Widgets (matching video frames 00:50-00:54 & 02:48-02:56!)
bool ToggleSwitch(const char* id, bool* v);
bool SettingToggleRow(const char* title, const char* subtitle, bool* v);
bool SegmentedControl(const char* id, int* current, const char* const* labels, int count);
bool CleanSliderFloat(const char* label, float* v, float minV, float maxV, const char* fmt = "%.2f");
bool CleanSliderInt(const char* label, int* v, int minV, int maxV, const char* fmt = "%d");
bool PillButton(const char* label, bool primary = false, ImVec2 size = ImVec2(0, 0));
void BeginGlassCard(const char* id, ImVec2 size = ImVec2(0, 0));
void EndGlassCard();

} // namespace reDS::UI
