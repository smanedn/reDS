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

enum class KojiIcon : int
{
    Games = 0,
    States,
    Clips,
    Display,
    Graphics,
    Sound,
    SoundMuted,
    Controls,
    Cheats,
    Packs,
    Assets,
    Home,
    Settings,
    Screenshot,
    Record,
    Moon,
    Sun,
    Power,
    Search,
    Lighting,
    Play,
    Folder
};

void ApplyTheme(bool darkMode);
const ThemePalette& Palette();

// Koji animated focus cursor palette (0=Koji Gradient, 1=3DS Blue, 2=Sunset, 3=Mint)
void SetCursorPalette(int index);
int GetCursorPalette();

// Load crisp Windows system Segoe UI / Arial fonts (Regular, Bold, Heading, Title, Small)
struct Fonts
{
    ImFont* regular = nullptr;
    ImFont* bold = nullptr;
    ImFont* heading = nullptr;
    ImFont* title = nullptr;
    ImFont* small = nullptr;
};
Fonts& LoadAppFonts(ImGuiIO& io);
const Fonts& GetFonts();

// Koji Frontend procedural drawlist primitives
void DrawKojiBackgroundPattern(ImDrawList* dl, ImVec2 min, ImVec2 max, bool darkMode);
void DrawKojiGradientBorder(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding,
                            float thickness, float timeSec, bool withGlow = true);
void DrawKojiShadowCard(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding,
                        ImU32 fillCol, bool darkMode, bool gradientHighlight = false);
void DrawKojiBrokenAccentBorder(ImDrawList* dl, ImVec2 min, ImVec2 max,
                                float rounding, float thickness);
void DrawKojiIcon(ImDrawList* dl, KojiIcon icon, ImVec2 center, float size,
                  bool stickerOutline = true);
void DrawKojiLogoBlocks(ImDrawList* dl, ImVec2 pos, float tileSize);
void DrawKojiActionHint(ImDrawList* dl, ImVec2 pos, const char* keyText, ImU32 badgeCol,
                        const char* label, ImU32 labelCol);

// Koji horizontal slider (pastel sky-blue track + vertical white pill thumb)
bool KojiSliderFloat(const char* id, float* v, float minV, float maxV,
                     float width, float height = 26.0f);

// Custom Koji-styled reDS Widgets
bool ToggleSwitch(const char* id, bool* v);
bool SettingToggleRow(const char* title, const char* subtitle, bool* v);
bool SegmentedControl(const char* id, int* current, const char* const* labels, int count);
bool CleanSliderFloat(const char* label, float* v, float minV, float maxV, const char* fmt = "%.2f");
bool CleanSliderInt(const char* label, int* v, int minV, int maxV, const char* fmt = "%d");
bool PillButton(const char* label, bool primary = false, ImVec2 size = ImVec2(0, 0));
void BeginGlassCard(const char* id, ImVec2 size = ImVec2(0, 0));
void EndGlassCard();

} // namespace reDS::UI
