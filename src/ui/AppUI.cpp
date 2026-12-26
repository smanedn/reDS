#include "ui/AppUI.h"
#include "ui/Theme.h"

#include "NDS.h"
#include "core/GeometryCapture.h"
#include "platform/FileDialog.h"
#include "renderer/RemasterRenderer3D.h"

#include <SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>

namespace reDS
{

namespace
{
constexpr float kTopBarHeight = 66.0f;
constexpr float kLightingDrawerWidth = 368.0f;
constexpr float kReplayBarHeight = 114.0f;

const char* kTabNames[10] = {
    "Games", "States", "Clips", "Display", "Graphics",
    "Sound", "Controls", "Cheats", "Packs", "Assets"
};

const UI::KojiIcon kTabIcons[10] = {
    UI::KojiIcon::Games,
    UI::KojiIcon::States,
    UI::KojiIcon::Clips,
    UI::KojiIcon::Display,
    UI::KojiIcon::Graphics,
    UI::KojiIcon::Sound,
    UI::KojiIcon::Controls,
    UI::KojiIcon::Cheats,
    UI::KojiIcon::Packs,
    UI::KojiIcon::Assets
};

const char* kButtonNames[12] = {
    "A", "B", "Select", "Start", "D-Pad Right", "D-Pad Left",
    "D-Pad Up", "D-Pad Down", "R Shoulder", "L Shoulder", "X", "Y"
};

bool ContainsCaseInsensitive(const std::string& hay, const char* needle)
{
    if (!needle || !*needle) return true;
    std::string h = hay;
    std::string n = needle;
    std::transform(h.begin(), h.end(), h.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return h.find(n) != std::string::npos;
}

std::string FormatClipTime(uint32_t frames)
{
    double sec = static_cast<double>(frames) / 60.0;
    int mins = static_cast<int>(sec) / 60;
    double rem = sec - mins * 60.0;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d:%05.2f", mins, rem);
    return buf;
}

void FormatClockHHMM(char* buf, size_t bufSize)
{
    std::time_t now = std::time(nullptr);
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &now);
#else
    localtime_r(&now, &tmv);
#endif
    std::snprintf(buf, bufSize, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
}

std::string FormatGameFullTitle(const std::string& title, const std::string& subTitle)
{
    if (subTitle.empty()) return title;
    if (!title.empty() && title.back() == ':')
        return title + " " + subTitle;
    return title;
}

std::string ResolveActiveGameTitle(const Emulator& emulator, const GameLibrary& library)
{
    for (const auto& g : library.Games())
    {
        if (g.gameCode == emulator.CurrentGameCode() || g.romPath == emulator.CurrentRomPath())
            return FormatGameFullTitle(g.title, g.subTitle);
    }
    return emulator.CurrentGameTitle();
}

std::string TruncateLabel(const std::string& text, ImFont* font, float fontSize, float maxW)
{
    if (text.empty() || maxW <= 20.0f) return text;
    if (font->CalcTextSizeA(fontSize, 2000.0f, 0.0f, text.c_str()).x <= maxW)
        return text;
    std::string out = text;
    while (out.size() > 3)
    {
        out.pop_back();
        std::string cand = out + "...";
        if (font->CalcTextSizeA(fontSize, 2000.0f, 0.0f, cand.c_str()).x <= maxW)
            return cand;
    }
    return "...";
}

bool DrawKojiBadgePill(ImDrawList* dl, ImVec2 pos, const char* text, ImU32 bgCol, ImU32 textCol,
                       float* outWidth = nullptr)
{
    ImFont* f = UI::GetFonts().small ? UI::GetFonts().small : ImGui::GetFont();
    float fs = f->FontSize;
    ImVec2 ts = f->CalcTextSizeA(fs, 400.0f, 0.0f, text);
    float padX = 10.0f;
    float h = 22.0f;
    float w = ts.x + padX * 2.0f;
    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), bgCol, h * 0.5f);
    dl->AddText(f, fs, ImVec2(pos.x + padX, pos.y + (h - ts.y) * 0.5f), textCol, text);
    if (outWidth) *outWidth = w;
    return true;
}

bool DrawKojiToggleTile(const char* id, ImVec2 pos, ImVec2 size, UI::KojiIcon icon,
                        const char* label, bool active, bool darkMode)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::SetCursorScreenPos(pos);
    ImGui::InvisibleButton(id, size);
    bool hovered = ImGui::IsItemHovered();
    bool clicked = ImGui::IsItemClicked();

    ImVec2 maxPos(pos.x + size.x, pos.y + size.y);
    ImU32 fill = darkMode
        ? (hovered ? IM_COL32(34, 40, 58, 248) : IM_COL32(22, 26, 38, 244))
        : (hovered ? IM_COL32(255, 255, 255, 255) : IM_COL32(250, 251, 255, 248));

    UI::DrawKojiShadowCard(dl, pos, maxPos, 18.0f, fill, darkMode, hovered);

    // Soft pastel icon well on left
    float iconSize = std::min(size.y * 0.52f, 34.0f);
    ImVec2 iconCenter(pos.x + 28.0f, pos.y + size.y * 0.5f);
    UI::DrawKojiIcon(dl, icon, iconCenter, iconSize, true);

    ImFont* fb = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();
    ImU32 txtCol = darkMode ? IM_COL32(244, 246, 251, 255) : IM_COL32(36, 41, 54, 255);
    ImVec2 ts = fb->CalcTextSizeA(15.0f, size.x - 66.0f, 0.0f, label);
    dl->AddText(fb, 15.0f, ImVec2(pos.x + 54.0f, pos.y + (size.y - ts.y) * 0.5f), txtCol, label);

    // Status dot top-right
    ImU32 dotCol = active ? IM_COL32(34, 197, 94, 255)
                          : (darkMode ? IM_COL32(71, 85, 105, 180) : IM_COL32(203, 213, 225, 220));
    dl->AddCircleFilled(ImVec2(maxPos.x - 14.0f, pos.y + 14.0f), 4.5f, dotCol, 12);

    return clicked;
}

bool DrawKojiActionTile(const char* id, ImVec2 pos, ImVec2 size, UI::KojiIcon icon,
                        const char* label, bool darkMode, bool dangerHover = false)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::SetCursorScreenPos(pos);
    ImGui::InvisibleButton(id, size);
    bool hovered = ImGui::IsItemHovered();
    bool clicked = ImGui::IsItemClicked();

    ImVec2 maxPos(pos.x + size.x, pos.y + size.y);
    ImU32 fill = darkMode
        ? (hovered ? IM_COL32(34, 40, 58, 250) : IM_COL32(22, 26, 38, 244))
        : (hovered ? IM_COL32(255, 255, 255, 255) : IM_COL32(250, 251, 255, 248));

    UI::DrawKojiShadowCard(dl, pos, maxPos, 16.0f, fill, darkMode, hovered && !dangerHover);
    if (hovered && dangerHover)
        dl->AddRect(pos, maxPos, IM_COL32(230, 57, 70, 230), 16.0f, 0, 2.8f);

    bool hasLabel = (label && *label);
    if (hasLabel)
    {
        UI::DrawKojiIcon(dl, icon, ImVec2(pos.x + 28.0f, pos.y + size.y * 0.5f), 26.0f, true);
        ImFont* fb = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();
        ImU32 txtCol = darkMode ? IM_COL32(244, 246, 251, 255) : IM_COL32(36, 41, 54, 255);
        ImVec2 ts = fb->CalcTextSizeA(15.5f, size.x - 62.0f, 0.0f, label);
        dl->AddText(fb, 15.5f, ImVec2(pos.x + 54.0f, pos.y + (size.y - ts.y) * 0.5f), txtCol, label);
    }
    else
    {
        UI::DrawKojiIcon(dl, icon, ImVec2(pos.x + size.x * 0.5f, pos.y + size.y * 0.5f),
                         std::min(size.x, size.y) * 0.48f, true);
    }
    return clicked;
}

} // namespace

AppUI::AppUI(AppConfig& config,
             Emulator& emulator,
             GameLibrary& library,
             RemasterPackManager& packs,
             AssetManager& assets,
             ClipRecorder& clips,
             DisplayCompositor& compositor)
    : config_(config),
      emulator_(emulator),
      library_(library),
      packs_(packs),
      assets_(assets),
      clips_(clips),
      compositor_(compositor)
{
    for (int i = 0; i < 48; ++i)
        fpsHistory_[i] = 56.0f + 4.0f * std::sin(static_cast<float>(i) * 0.24f);
}

void AppUI::NotifyStatus(const std::string& msg)
{
    toastMsg_ = msg;
    toastExpireTime_ = ImGui::GetTime() + 3.2;
}

void AppUI::ToggleSoundMute()
{
    if (emulator_.IsSessionMuted())
    {
        emulator_.SetSessionMuted(false);
        config_.sound.muted = false;
    }
    else
    {
        config_.sound.muted = !config_.sound.muted;
    }
    config_.Save();
    NotifyStatus(emulator_.IsEffectivelyMuted() ? "Audio muted" : "Audio unmuted");
}

void AppUI::CloseActiveGame()
{
    if (config_.saveResumeOnExit) emulator_.SaveQuickSlot(0);
    clips_.StopPlayback();
    emulator_.UnloadROM();
    lightingDrawerOpen_ = false;
    inGameQuickMenu_ = false;
    activeTab_ = MainTab::Games;
    menuOpen_ = true;
    NotifyStatus("Closed game");
}

void AppUI::FinishRebindKey(int scancode)
{
    if (rebindingKeyIdx_ >= 0 && rebindingKeyIdx_ < 12)
    {
        config_.controls.keyBindings[rebindingKeyIdx_] = scancode;
        config_.Save();
        NotifyStatus(std::string("Bound ") + kButtonNames[rebindingKeyIdx_] + " -> " +
                     SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode)));
    }
    rebindingKeyIdx_ = -1;
}

void AppUI::GetGameViewportArea(int windowW, int windowH,
                                float& outX, float& outY, float& outW, float& outH) const
{
    outX = 0.0f;
    if (IsInGameQuickMenu())
    {
        // Keep the live 3D game full-screen behind the translucent Koji In-Game Overlay!
        outY = 0.0f;
        outW = static_cast<float>(windowW);
        outH = static_cast<float>(windowH);
        return;
    }

    outY = (menuOpen_ || !emulator_.IsLoaded()) ? kTopBarHeight : 0.0f;
    outW = static_cast<float>(windowW);
    outH = static_cast<float>(windowH) - outY;

    if (emulator_.IsLoaded() && !menuOpen_)
    {
        if (lightingDrawerOpen_)
            outW = std::max(320.0f, outW - kLightingDrawerWidth);
        if (clips_.IsPlaying())
            outH = std::max(240.0f, outH - kReplayBarHeight);
    }
}

bool AppUI::WantsKeyboardCapture() const
{
    return ImGui::GetIO().WantTextInput || rebindingKeyIdx_ >= 0;
}

bool AppUI::WantsMouseCapture() const
{
    return menuOpen_ || ImGui::GetIO().WantCaptureMouse;
}

void AppUI::Render(int windowW, int windowH)
{
    // Sample rolling FPS history every ~0.25s for the Koji Activity/Performance graph widget
    double now = ImGui::GetTime();
    if (lastFpsSampleTime_ < 0.0 || (now - lastFpsSampleTime_) >= 0.25)
    {
        lastFpsSampleTime_ = now;
        float sample = 60.0f;
        if (emulator_.IsLoaded() && emulator_.CurrentFps() > 1.0f)
            sample = std::clamp(emulator_.CurrentFps(), 0.0f, 65.0f);
        else
            sample = 54.0f + 5.0f * std::sin(static_cast<float>(now) * 0.9f);
        fpsHistory_[fpsHistoryHead_] = sample;
        fpsHistoryHead_ = (fpsHistoryHead_ + 1) % 48;
    }

    if (!emulator_.IsLoaded())
    {
        menuOpen_ = true;
        inGameQuickMenu_ = false;
    }

    if (menuOpen_)
    {
        if (inGameQuickMenu_ && emulator_.IsLoaded())
        {
            RenderInGameOverlay(windowW, windowH);
        }
        else
        {
            RenderTopNavBar(windowW);
            RenderControlCenter(windowW, windowH);
        }
    }
    else
    {
        if (lightingDrawerOpen_)
            RenderLiveLightingDrawer(windowW, windowH);
        if (clips_.IsPlaying())
            RenderReplayStudioBar(windowW, windowH);
        if (emulator_.IsPaused() || (clips_.IsPlaying() && clips_.IsPlaybackPaused()))
            RenderPausedBanner(windowW);
        if (config_.graphics.showFpsOverlay || clips_.IsRecording())
            RenderFpsBadge();
    }

    RenderToast(windowW, windowH);
}

// =============================================================================
// KOJI TOP STATUS BAR + FLOATING CANDY ICON DOCK
// =============================================================================
void AppUI::RenderTopNavBar(int windowW)
{
    const auto& pal = UI::Palette();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(static_cast<float>(windowW), kTopBarHeight));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.panelGlass);
    ImGui::PushStyleColor(ImGuiCol_Border, pal.border);

    if (ImGui::Begin("##TopNavBar", nullptr, flags))
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float winW = static_cast<float>(windowW);

        // Crisp bottom separator hairline
        dl->AddLine(ImVec2(0, kTopBarHeight - 1.0f), ImVec2(winW, kTopBarHeight - 1.0f),
                    ImGui::ColorConvertFloat4ToU32(pal.border), 1.0f);

        // Left: glossy candy [r][e][D][S] logo blocks
        UI::DrawKojiLogoBlocks(dl, ImVec2(18.0f, 20.0f), 26.0f);

        // Right cluster width calculation (clock + sound + theme + primary action + optional power)
        char clockBuf[16];
        FormatClockHHMM(clockBuf, sizeof(clockBuf));
        const float rightClusterW = emulator_.IsLoaded() ? 290.0f : 272.0f;
        const float leftReserved = 148.0f;
        const float dockAvail = std::max(540.0f, winW - leftReserved - rightClusterW - 24.0f);
        const float tabGap = 4.0f;
        const float tabW = std::clamp((dockAvail - tabGap * 9.0f) / 10.0f, 54.0f, 74.0f);
        const float tabH = 50.0f;
        const float totalDockW = tabW * 10.0f + tabGap * 9.0f;
        const float dockX = std::clamp((winW - totalDockW) * 0.5f, leftReserved,
                                       std::max(leftReserved, winW - rightClusterW - totalDockW - 12.0f));
        const float dockY = 8.0f;

        // Floating pill backing behind the 10-icon dock
        ImVec2 trayMin(dockX - 8.0f, dockY - 3.0f);
        ImVec2 trayMax(dockX + totalDockW + 8.0f, dockY + tabH + 3.0f);
        ImU32 trayBg = pal.isDark ? IM_COL32(20, 24, 34, 230) : IM_COL32(236, 240, 248, 225);
        dl->AddRectFilled(trayMin, trayMax, trayBg, 18.0f);
        dl->AddRect(trayMin, trayMax, ImGui::ColorConvertFloat4ToU32(pal.border), 18.0f, 0, 1.0f);

        ImFont* fSmall = UI::GetFonts().small ? UI::GetFonts().small : ImGui::GetFont();
        ImFont* fBold = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();

        for (int i = 0; i < 10; ++i)
        {
            ImVec2 tmin(dockX + i * (tabW + tabGap), dockY);
            ImVec2 tmax(tmin.x + tabW, tmin.y + tabH);
            ImGui::SetCursorScreenPos(tmin);
            ImGui::PushID(i);
            bool clicked = ImGui::InvisibleButton("##docktab", ImVec2(tabW, tabH));
            bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();

            bool active = (static_cast<int>(activeTab_) == i);
            if (active)
            {
                ImU32 aFill = pal.isDark ? IM_COL32(28, 33, 48, 255) : IM_COL32(255, 255, 255, 255);
                dl->AddRectFilled(ImVec2(tmin.x, tmin.y + 2.0f), ImVec2(tmax.x, tmax.y + 2.0f),
                                  IM_COL32(40, 60, 100, pal.isDark ? 90 : 28), 14.0f);
                dl->AddRectFilled(tmin, tmax, aFill, 14.0f);
                UI::DrawKojiGradientBorder(dl, tmin, tmax, 14.0f, 2.4f,
                                           static_cast<float>(ImGui::GetTime()), true);
            }
            else if (hovered)
            {
                ImU32 hFill = pal.isDark ? IM_COL32(32, 38, 54, 210) : IM_COL32(255, 255, 255, 190);
                dl->AddRectFilled(tmin, tmax, hFill, 14.0f);
            }

            UI::DrawKojiIcon(dl, kTabIcons[i], ImVec2((tmin.x + tmax.x) * 0.5f, tmin.y + 18.0f),
                             active ? 22.0f : 20.0f, true);

            ImFont* lf = active ? fBold : fSmall;
            float lfs = 11.5f;
            ImVec2 ls = lf->CalcTextSizeA(lfs, tabW + 10.0f, 0.0f, kTabNames[i]);
            ImU32 lcol = active ? ImGui::ColorConvertFloat4ToU32(pal.textPrimary)
                                : ImGui::ColorConvertFloat4ToU32(pal.textSecondary);
            dl->AddText(lf, lfs, ImVec2((tmin.x + tmax.x - ls.x) * 0.5f, tmin.y + 33.5f),
                        lcol, kTabNames[i]);

            if (clicked)
            {
                activeTab_ = static_cast<MainTab>(i);
                inGameQuickMenu_ = false;
                if (activeTab_ == MainTab::States) emulator_.RefreshSavedStates();
                if (activeTab_ == MainTab::Clips) clips_.ScanClips(config_.clipsDir, emulator_.CurrentGameCode());
                if (activeTab_ == MainTab::Packs) packs_.ScanPacks(config_.packsDir);
            }
        }

        // Right status cluster (from right edge leftward for zero clipping!)
        float rx = winW - 18.0f;

        if (emulator_.IsLoaded())
        {
            // Power/Close icon tile
            rx -= 36.0f;
            if (DrawKojiActionTile("##navPower", ImVec2(rx, 15.0f), ImVec2(36.0f, 36.0f),
                                   UI::KojiIcon::Power, nullptr, pal.isDark, true))
                CloseActiveGame();
            rx -= 8.0f;

            // Resume pill
            rx -= 86.0f;
            ImGui::SetCursorScreenPos(ImVec2(rx, 15.0f));
            if (UI::PillButton("Resume", true, ImVec2(86.0f, 36.0f)))
            {
                menuOpen_ = false;
                inGameQuickMenu_ = false;
            }
            rx -= 10.0f;
        }
        else
        {
            // Open .nds pill
            rx -= 108.0f;
            ImGui::SetCursorScreenPos(ImVec2(rx, 15.0f));
            if (UI::PillButton("Open .nds", true, ImVec2(108.0f, 36.0f)))
            {
                std::string rom = OpenFileDialog("Open Nintendo DS ROM",
                    "Nintendo DS ROMs (*.nds;*.srl)|*.nds;*.srl|All Files (*.*)|*.*");
                if (!rom.empty() && emulator_.LoadROM(rom))
                {
                    library_.AddSingleRom(rom, config_.packsDir);
                    config_.Save();
                    menuOpen_ = false;
                    inGameQuickMenu_ = false;
                    NotifyStatus("Loaded " + emulator_.CurrentGameTitle());
                }
            }
            rx -= 10.0f;
        }

        // Live Clock
        ImVec2 cs = fBold->CalcTextSizeA(15.0f, 100.0f, 0.0f, clockBuf);
        rx -= cs.x;
        dl->AddText(fBold, 15.0f, ImVec2(rx, (kTopBarHeight - cs.y) * 0.5f),
                    ImGui::ColorConvertFloat4ToU32(pal.textPrimary), clockBuf);
        rx -= 10.0f;

        // Theme Moon/Sun icon button
        rx -= 36.0f;
        if (DrawKojiActionTile("##navTheme", ImVec2(rx, 15.0f), ImVec2(36.0f, 36.0f),
                               config_.darkTheme ? UI::KojiIcon::Sun : UI::KojiIcon::Moon,
                               nullptr, pal.isDark))
        {
            config_.darkTheme = !config_.darkTheme;
            UI::ApplyTheme(config_.darkTheme);
            config_.Save();
        }
        rx -= 6.0f;

        // Sound Mute icon button
        rx -= 36.0f;
        if (DrawKojiActionTile("##navSound", ImVec2(rx, 15.0f), ImVec2(36.0f, 36.0f),
                               emulator_.IsEffectivelyMuted() ? UI::KojiIcon::SoundMuted : UI::KojiIcon::Sound,
                               nullptr, pal.isDark))
        {
            ToggleSoundMute();
        }

        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
}

// =============================================================================
// KOJI CONTROL CENTER CANVAS (WITH TILTED DOT-AND-LATTICE BACKGROUND)
// =============================================================================
void AppUI::RenderControlCenter(int windowW, int windowH)
{
    const auto& pal = UI::Palette();
    ImGui::SetNextWindowPos(ImVec2(0, kTopBarHeight));
    ImGui::SetNextWindowSize(ImVec2(static_cast<float>(windowW), static_cast<float>(windowH) - kTopBarHeight));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(28, 22));
    ImVec4 bg = pal.bgCanvas;
    if (emulator_.IsLoaded()) bg.w = 0.92f;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, bg);

    if (ImGui::Begin("##ControlCenter", nullptr, flags))
    {
        // Signature Koji tilted lattice & diamond-dot background pattern
        UI::DrawKojiBackgroundPattern(ImGui::GetWindowDrawList(),
                                      ImVec2(0.0f, kTopBarHeight),
                                      ImVec2(static_cast<float>(windowW), static_cast<float>(windowH)),
                                      pal.isDark);

        switch (activeTab_)
        {
        case MainTab::Games:    RenderTabGames(); break;
        case MainTab::States:   RenderTabStates(); break;
        case MainTab::Clips:    RenderTabClips(); break;
        case MainTab::Display:  RenderTabDisplay(); break;
        case MainTab::Graphics: RenderTabGraphics(); break;
        case MainTab::Sound:    RenderTabSound(); break;
        case MainTab::Controls: RenderTabControls(); break;
        case MainTab::Cheats:   RenderTabCheats(); break;
        case MainTab::Packs:    RenderTabPacks(); break;
        case MainTab::Assets:   RenderTabAssets(); break;
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// =============================================================================
// KOJI IN-GAME QUICK PAUSE OVERLAY (EXACT MATCH TO k_02.png + k_03.png!)
// =============================================================================
void AppUI::RenderInGameOverlay(int windowW, int windowH)
{
    const auto& pal = UI::Palette();
    const float winW = static_cast<float>(windowW);
    const float winH = static_cast<float>(windowH);

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(winW, winH));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));

    if (ImGui::Begin("##KojiInGameOverlay", nullptr, flags))
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* fBold = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();
        ImFont* fSmall = UI::GetFonts().small ? UI::GetFonts().small : ImGui::GetFont();

        // Translucent scrim over live paused 3D game
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(winW, winH), IM_COL32(10, 14, 24, 146));

        // Find active game icon texture if available
        uint32_t activeIconTex = 0;
        for (const auto& g : library_.Games())
        {
            if (g.gameCode == emulator_.CurrentGameCode() || g.romPath == emulator_.CurrentRomPath())
            {
                activeIconTex = g.iconTexId;
                break;
            }
        }

        // --- TOP STATUS BAR (y = 18) ---
        UI::DrawKojiLogoBlocks(dl, ImVec2(34.0f, 18.0f), 26.0f);

        // Game code pill beside logo
        std::string codePill = emulator_.CurrentGameCode();
        if (!codePill.empty())
        {
            ImVec2 ppos(158.0f, 20.0f);
            ImVec2 ts = fBold->CalcTextSizeA(13.5f, 200.0f, 0.0f, codePill.c_str());
            dl->AddRectFilled(ppos, ImVec2(ppos.x + ts.x + 20.0f, ppos.y + 24.0f),
                              IM_COL32(255, 255, 255, 38), 12.0f);
            dl->AddText(fBold, 13.5f, ImVec2(ppos.x + 10.0f, ppos.y + 4.0f),
                        IM_COL32(255, 255, 255, 245), codePill.c_str());
        }

        // Right top telemetry cluster
        char clockBuf[16];
        FormatClockHHMM(clockBuf, sizeof(clockBuf));
        float rx = winW - 34.0f;
        ImVec2 clkSize = fBold->CalcTextSizeA(22.0f, 120.0f, 0.0f, clockBuf);
        rx -= clkSize.x;
        dl->AddText(fBold, 22.0f, ImVec2(rx, 19.0f), IM_COL32(255, 255, 255, 250), clockBuf);
        rx -= 20.0f;

        // Audio icon indicator
        rx -= 28.0f;
        UI::DrawKojiIcon(dl, emulator_.IsEffectivelyMuted() ? UI::KojiIcon::SoundMuted : UI::KojiIcon::Sound,
                         ImVec2(rx + 14.0f, 32.0f), 22.0f, true);
        rx -= 16.0f;

        // Res + FPS pill
        char fpsPill[48];
        if (emulator_.CurrentFps() >= 1.0f)
            std::snprintf(fpsPill, sizeof(fpsPill), "%dx  |  %.0f FPS",
                          config_.graphics.internalScale, emulator_.CurrentFps());
        else if (emulator_.GetRenderer() && emulator_.GetRenderer()->LastInterpActive())
            std::snprintf(fpsPill, sizeof(fpsPill), "%dx  |  3D %u->60",
                          config_.graphics.internalScale, emulator_.GetRenderer()->LastNative3DRateHz());
        else
            std::snprintf(fpsPill, sizeof(fpsPill), "%dx Scale", config_.graphics.internalScale);
        ImVec2 fpsSz = fBold->CalcTextSizeA(14.0f, 200.0f, 0.0f, fpsPill);
        float pillW = fpsSz.x + 24.0f;
        rx -= pillW;
        dl->AddRectFilled(ImVec2(rx, 19.0f), ImVec2(rx + pillW, 45.0f),
                          IM_COL32(255, 255, 255, 38), 13.0f);
        dl->AddRect(ImVec2(rx, 19.0f), ImVec2(rx + pillW, 45.0f),
                    IM_COL32(255, 255, 255, 85), 13.0f, 0, 1.2f);
        dl->AddText(fBold, 14.0f, ImVec2(rx + 12.0f, 23.5f), IM_COL32(255, 255, 255, 250), fpsPill);
        rx -= 16.0f;

        // 4-bar green signal icon
        for (int b = 0; b < 4; ++b)
        {
            float bh = 7.0f + b * 4.5f;
            float bx = rx - 28.0f + b * 7.0f;
            dl->AddRectFilled(ImVec2(bx, 42.0f - bh), ImVec2(bx + 4.5f, 42.0f),
                              IM_COL32(74, 222, 128, 255), 2.0f);
        }

        const ImU32 cardFill = pal.isDark ? IM_COL32(22, 26, 38, 246) : IM_COL32(252, 253, 255, 248);
        const ImU32 textMain = pal.isDark ? IM_COL32(244, 246, 251, 255) : IM_COL32(36, 41, 54, 255);
        const ImU32 textSub  = pal.isDark ? IM_COL32(148, 160, 184, 255) : IM_COL32(110, 119, 140, 255);

        // --- LEFT FLOATING CARD STACK (k_02.png) ---
        const float lx = 34.0f;
        float ly = 84.0f;
        const float lw = 348.0f;

        // 1. Active Game Resume Card (animated Koji gradient border!)
        {
            ImVec2 cmin(lx, ly), cmax(lx + lw, ly + 86.0f);
            ImGui::SetCursorScreenPos(cmin);
            bool resumeClicked = ImGui::InvisibleButton("##kojiResumeCard", ImVec2(lw, 86.0f));
            UI::DrawKojiShadowCard(dl, cmin, cmax, 20.0f, cardFill, pal.isDark, true);

            ImVec2 ip(lx + 16.0f, ly + 15.0f);
            if (activeIconTex)
            {
                dl->AddImageRounded(static_cast<ImTextureID>(static_cast<intptr_t>(activeIconTex)),
                                    ip, ImVec2(ip.x + 56.0f, ip.y + 56.0f),
                                    ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 255), 12.0f);
            }
            else
            {
                dl->AddRectFilled(ip, ImVec2(ip.x + 56.0f, ip.y + 56.0f),
                                  pal.isDark ? IM_COL32(36, 42, 60, 255) : IM_COL32(236, 242, 255, 255), 12.0f);
                UI::DrawKojiIcon(dl, UI::KojiIcon::Games, ImVec2(ip.x + 28.0f, ip.y + 28.0f), 32.0f, true);
            }

            std::string fullActiveTitle = ResolveActiveGameTitle(emulator_, library_);
            std::string shortTitle = TruncateLabel(fullActiveTitle, fBold, 17.0f, lw - 98.0f);
            dl->AddText(fBold, 17.0f, ImVec2(lx + 84.0f, ly + 20.0f), textMain, shortTitle.c_str());

            auto* r = emulator_.GetRenderer();
            char statusLine[64];
            if (r && r->LastInterpActive())
                std::snprintf(statusLine, sizeof(statusLine), "Playing  |  3D %u->60 FPS", r->LastNative3DRateHz());
            else
                std::snprintf(statusLine, sizeof(statusLine), "Playing  |  Click to resume");
            dl->AddText(fSmall, 13.5f, ImVec2(lx + 84.0f, ly + 46.0f),
                        IM_COL32(34, 197, 94, 255), statusLine);

            if (resumeClicked)
            {
                menuOpen_ = false;
                inGameQuickMenu_ = false;
            }
            ly += 98.0f;
        }

        // 2. Save States Card (matching Achievements card in k_02.png)
        {
            ImVec2 cmin(lx, ly), cmax(lx + lw, ly + 74.0f);
            UI::DrawKojiShadowCard(dl, cmin, cmax, 18.0f, cardFill, pal.isDark, false);

            ImGui::SetCursorScreenPos(cmin);
            bool cardBodyClicked = ImGui::InvisibleButton("##kojiStatesBody", ImVec2(lw - 132.0f, 74.0f));
            if (cardBodyClicked)
            {
                activeTab_ = MainTab::States;
                inGameQuickMenu_ = false;
                emulator_.RefreshSavedStates();
            }

            UI::DrawKojiIcon(dl, UI::KojiIcon::States, ImVec2(lx + 36.0f, ly + 37.0f), 32.0f, true);
            dl->AddText(fBold, 16.0f, ImVec2(lx + 68.0f, ly + 17.0f), textMain, "Save States");
            dl->AddText(fSmall, 13.0f, ImVec2(lx + 68.0f, ly + 40.0f), textSub, "melonDS .mln | Slot 1");

            ImGui::SetCursorScreenPos(ImVec2(lx + lw - 128.0f, ly + 22.0f));
            if (UI::PillButton("Save", false, ImVec2(54.0f, 30.0f)))
            {
                if (emulator_.SaveQuickSlot(1))
                    NotifyStatus("Saved Quick Slot 1");
            }
            ImGui::SetCursorScreenPos(ImVec2(lx + lw - 68.0f, ly + 22.0f));
            if (UI::PillButton("Load", true, ImVec2(54.0f, 30.0f)))
            {
                if (emulator_.LoadQuickSlot(1))
                {
                    menuOpen_ = false;
                    inGameQuickMenu_ = false;
                    NotifyStatus("Loaded Quick Slot 1");
                }
            }
            ly += 86.0f;
        }

        // 3. Side-by-Side Home + Settings Pills (exact k_02.png!)
        {
            const float halfW = (lw - 12.0f) * 0.5f;
            if (DrawKojiActionTile("##kojiHomeBtn", ImVec2(lx, ly), ImVec2(halfW, 54.0f),
                                   UI::KojiIcon::Home, "Home", pal.isDark))
            {
                activeTab_ = MainTab::Games;
                inGameQuickMenu_ = false;
            }
            if (DrawKojiActionTile("##kojiSettingsBtn", ImVec2(lx + halfW + 12.0f, ly), ImVec2(halfW, 54.0f),
                                   UI::KojiIcon::Settings, "Settings", pal.isDark))
            {
                activeTab_ = MainTab::Graphics;
                inGameQuickMenu_ = false;
            }
            ly += 66.0f;
        }

        // 4. Lighting & Camera (F1)
        if (DrawKojiActionTile("##kojiLightingBtn", ImVec2(lx, ly), ImVec2(lw, 52.0f),
                               UI::KojiIcon::Lighting, "Lighting & Camera (F1)", pal.isDark))
        {
            menuOpen_ = false;
            inGameQuickMenu_ = false;
            lightingDrawerOpen_ = true;
        }
        ly += 64.0f;

        // 5. Take Screenshot (exact k_02.png!)
        if (DrawKojiActionTile("##kojiShotBtn", ImVec2(lx, ly), ImVec2(lw, 52.0f),
                               UI::KojiIcon::Screenshot, "Take Screenshot", pal.isDark))
        {
            screenshotRequested_ = true;
            NotifyStatus("Capturing screenshot...");
        }
        ly += 64.0f;

        // 6. Record Clip (exact k_02.png!)
        const char* recLabel = clips_.IsRecording() ? "Stop Recording" : "Record Clip";
        if (DrawKojiActionTile("##kojiRecBtn", ImVec2(lx, ly), ImVec2(lw, 52.0f),
                               UI::KojiIcon::Record, recLabel, pal.isDark))
        {
            if (clips_.IsRecording())
            {
                clips_.StopRecording(config_.clipsDir, emulator_.CurrentGameCode());
                NotifyStatus("Saved replay clip!");
            }
            else if (clips_.StartRecording(emulator_, config_.clipsDir, "QuickClip"))
            {
                menuOpen_ = false;
                inGameQuickMenu_ = false;
                NotifyStatus("Recording clip...");
            }
        }

        // --- RIGHT FLOATING QUICK CONTROL FLYOUT (k_03.png!) ---
        const float rw = 360.0f;
        const float fx = winW - rw - 34.0f;
        float fy = 84.0f;

        // 2x2 Candy Toggle Cards
        const float tw = (rw - 14.0f) * 0.5f;
        const float th = 68.0f;
        if (DrawKojiToggleTile("##qWs", ImVec2(fx, fy), ImVec2(tw, th),
                               UI::KojiIcon::Display, "Widescreen", config_.display.widescreen3D, pal.isDark))
        {
            config_.display.widescreen3D = !config_.display.widescreen3D;
            config_.Save();
            NotifyStatus(config_.display.widescreen3D ? "Widescreen 3D ON" : "Widescreen 3D OFF");
        }
        if (DrawKojiToggleTile("##q60", ImVec2(fx + tw + 14.0f, fy), ImVec2(tw, th),
                               UI::KojiIcon::Lighting, "60 FPS", config_.graphics.frameInterpolation60, pal.isDark))
        {
            config_.graphics.frameInterpolation60 = !config_.graphics.frameInterpolation60;
            config_.Save();
            NotifyStatus(config_.graphics.frameInterpolation60 ? "60 FPS Interp ON" : "60 FPS Interp OFF");
        }
        fy += th + 12.0f;

        bool soundOn = !emulator_.IsEffectivelyMuted();
        if (DrawKojiToggleTile("##qSnd", ImVec2(fx, fy), ImVec2(tw, th),
                               soundOn ? UI::KojiIcon::Sound : UI::KojiIcon::SoundMuted,
                               soundOn ? "Sound" : "Muted", soundOn, pal.isDark))
        {
            ToggleSoundMute();
        }
        if (DrawKojiToggleTile("##qOled", ImVec2(fx + tw + 14.0f, fy), ImVec2(tw, th),
                               config_.darkTheme ? UI::KojiIcon::Moon : UI::KojiIcon::Sun,
                               "OLED Dark", config_.darkTheme, pal.isDark))
        {
            config_.darkTheme = !config_.darkTheme;
            UI::ApplyTheme(config_.darkTheme);
            config_.Save();
        }
        fy += th + 14.0f;

        // Display Brightness Slider Card (exact k_03.png!)
        {
            ImVec2 smin(fx, fy), smax(fx + rw, fy + 76.0f);
            UI::DrawKojiShadowCard(dl, smin, smax, 18.0f, cardFill, pal.isDark, false);

            char pct[16];
            std::snprintf(pct, sizeof(pct), "%d%%",
                          static_cast<int>(std::lround(config_.graphics.lighting.brightness * 100.0f)));
            dl->AddText(fBold, 15.0f, ImVec2(fx + 18.0f, fy + 13.0f), textMain, "Display");
            ImVec2 ps = fBold->CalcTextSizeA(15.0f, 100.0f, 0.0f, pct);
            dl->AddText(fBold, 15.0f, ImVec2(smax.x - 18.0f - ps.x, fy + 13.0f), textSub, pct);

            UI::DrawKojiIcon(dl, UI::KojiIcon::Moon, ImVec2(fx + 30.0f, fy + 50.0f), 20.0f, true);
            ImGui::SetCursorScreenPos(ImVec2(fx + 52.0f, fy + 37.0f));
            if (UI::KojiSliderFloat("##kojiBright", &config_.graphics.lighting.brightness, 0.70f, 1.30f, rw - 104.0f, 26.0f))
                config_.Save();
            UI::DrawKojiIcon(dl, UI::KojiIcon::Sun, ImVec2(smax.x - 30.0f, fy + 50.0f), 20.0f, true);
            fy += 88.0f;
        }

        // Sound Volume Slider Card (exact k_03.png!)
        {
            ImVec2 smin(fx, fy), smax(fx + rw, fy + 76.0f);
            UI::DrawKojiShadowCard(dl, smin, smax, 18.0f, cardFill, pal.isDark, false);

            char pct[16];
            std::snprintf(pct, sizeof(pct), "%d%%",
                          static_cast<int>(std::lround(config_.sound.masterVolume * 100.0f)));
            dl->AddText(fBold, 15.0f, ImVec2(fx + 18.0f, fy + 13.0f), textMain, "Sound");
            ImVec2 ps = fBold->CalcTextSizeA(15.0f, 100.0f, 0.0f, pct);
            dl->AddText(fBold, 15.0f, ImVec2(smax.x - 18.0f - ps.x, fy + 13.0f), textSub, pct);

            UI::DrawKojiIcon(dl, UI::KojiIcon::SoundMuted, ImVec2(fx + 30.0f, fy + 50.0f), 20.0f, true);
            ImGui::SetCursorScreenPos(ImVec2(fx + 52.0f, fy + 37.0f));
            if (UI::KojiSliderFloat("##kojiVol", &config_.sound.masterVolume, 0.0f, 1.50f, rw - 104.0f, 26.0f))
                config_.Save();
            UI::DrawKojiIcon(dl, UI::KojiIcon::Sound, ImVec2(smax.x - 30.0f, fy + 50.0f), 20.0f, true);
            fy += 90.0f;
        }

        // Bottom Row of 5 Rounded-Square Icon Tiles (exact k_03.png!)
        const float sq = 64.0f;
        const float sqGap = (rw - sq * 5.0f) * 0.25f;
        if (DrawKojiActionTile("##qPow", ImVec2(fx + 0 * (sq + sqGap), fy), ImVec2(sq, sq),
                               UI::KojiIcon::Power, nullptr, pal.isDark, true))
            CloseActiveGame();
        if (DrawKojiActionTile("##qSet", ImVec2(fx + 1 * (sq + sqGap), fy), ImVec2(sq, sq),
                               UI::KojiIcon::Settings, nullptr, pal.isDark))
        {
            activeTab_ = MainTab::Graphics;
            inGameQuickMenu_ = false;
        }
        if (DrawKojiActionTile("##qLay", ImVec2(fx + 2 * (sq + sqGap), fy), ImVec2(sq, sq),
                               UI::KojiIcon::Display, nullptr, pal.isDark))
        {
            int next = (static_cast<int>(config_.display.layout) + 1) % 5;
            config_.display.layout = static_cast<ScreenLayoutMode>(next);
            const char* names[5] = {"Widescreen + PiP", "Unified Dual-Screen", "Side-by-Side", "Stacked", "Hybrid"};
            config_.Save();
            NotifyStatus(std::string("Layout: ") + names[next]);
        }
        if (DrawKojiActionTile("##qSh", ImVec2(fx + 3 * (sq + sqGap), fy), ImVec2(sq, sq),
                               UI::KojiIcon::Screenshot, nullptr, pal.isDark))
        {
            screenshotRequested_ = true;
            NotifyStatus("Capturing screenshot...");
        }
        if (DrawKojiActionTile("##qRc", ImVec2(fx + 4 * (sq + sqGap), fy), ImVec2(sq, sq),
                               UI::KojiIcon::Record, nullptr, pal.isDark))
        {
            if (clips_.IsRecording())
            {
                clips_.StopRecording(config_.clipsDir, emulator_.CurrentGameCode());
                NotifyStatus("Saved replay clip!");
            }
            else if (clips_.StartRecording(emulator_, config_.clipsDir, "QuickClip"))
            {
                menuOpen_ = false;
                inGameQuickMenu_ = false;
                NotifyStatus("Recording clip...");
            }
        }

        // --- BOTTOM-RIGHT ACTION HINTS (k_02.png) ---
        UI::DrawKojiActionHint(dl, ImVec2(winW - 248.0f, winH - 44.0f), "B",
                               IM_COL32(217, 160, 10, 255), "Resume", IM_COL32(255, 255, 255, 245));
        UI::DrawKojiActionHint(dl, ImVec2(winW - 122.0f, winH - 44.0f), "A",
                               IM_COL32(220, 53, 69, 255), "Select", IM_COL32(255, 255, 255, 245));

        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// =============================================================================
// LIVE LIGHTING DRAWER (F1)
// =============================================================================
void AppUI::RenderLiveLightingDrawer(int windowW, int windowH)
{
    const auto& pal = UI::Palette();
    float h = static_cast<float>(windowH) - (clips_.IsPlaying() ? kReplayBarHeight : 0.0f);
    ImGui::SetNextWindowPos(ImVec2(static_cast<float>(windowW) - kLightingDrawerWidth, 0));
    ImGui::SetNextWindowSize(ImVec2(kLightingDrawerWidth, h));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 16));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.bgCanvas);

    if (ImGui::Begin("##LiveLightingDrawer", nullptr, flags))
    {
        UI::DrawKojiBackgroundPattern(ImGui::GetWindowDrawList(),
                                      ImVec2(static_cast<float>(windowW) - kLightingDrawerWidth, 0),
                                      ImVec2(static_cast<float>(windowW), h),
                                      pal.isDark);

        if (UI::PillButton("Menu (Tab)", false, ImVec2(106, 30)))
        {
            menuOpen_ = true;
            inGameQuickMenu_ = true;
        }
        ImGui::SameLine(ImGui::GetWindowWidth() - 82.0f);
        if (UI::PillButton("Hide", false, ImVec2(64, 30)))
            lightingDrawerOpen_ = false;

        ImGui::Spacing();
        if (UI::GetFonts().title) ImGui::PushFont(UI::GetFonts().title);
        const char* heading = "Lighting";
        float tw = ImGui::CalcTextSize(heading).x;
        ImGui::SetCursorPosX((ImGui::GetWindowWidth() - tw) * 0.5f);
        ImGui::TextColored(pal.accent, "%s", heading);
        if (UI::GetFonts().title) ImGui::PopFont();
        ImGui::Spacing();

        auto& l = config_.graphics.lighting;
        bool changed = false;

        UI::BeginGlassCard("##LightingMainCard", ImVec2(0, 0));

        if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
        ImGui::TextUnformatted("Ambient occlusion");
        if (UI::GetFonts().bold) ImGui::PopFont();
        ImGui::Spacing();

        const char* aoLabels[3] = {"Off", "SSAO", "MXAO"};
        int aoVal = static_cast<int>(l.aoMode);
        if (UI::SegmentedControl("##AO", &aoVal, aoLabels, 3))
        {
            l.aoMode = static_cast<AOMode>(aoVal);
            changed = true;
        }

        if (l.aoMode != AOMode::Off)
            changed |= UI::CleanSliderFloat("Occlusion distance", &l.aoDistance, 0.2f, 3.0f, "%.1f");

        ImGui::Spacing();
        changed |= UI::SettingToggleRow("Smoothed models", "GPU PN-Triangles subdivision", &l.smoothedModels);
        if (l.smoothedModels)
        {
            ImGui::Spacing();
            changed |= UI::CleanSliderInt("Subdivision level", &l.smoothSubdivision, 2, 16, "%dx");
        }

        changed |= UI::SettingToggleRow("Billboard models", "Replace flat sprites with 3D", &l.billboardModels);
        changed |= UI::SettingToggleRow("Sun shadows", "Real-time PCF sun shadows", &l.sunShadows);
        if (l.sunShadows)
        {
            ImGui::Spacing();
            changed |= UI::CleanSliderFloat("Sun azimuth", &l.sunAzimuth, -180.0f, 180.0f, "%.0f");
            changed |= UI::CleanSliderFloat("Sun elevation", &l.sunElevation, 10.0f, 85.0f, "%.0f");
        }
        changed |= UI::SettingToggleRow("Rim light", "Soft edge lighting on characters", &l.rimLight);

        ImGui::Spacing();
        changed |= UI::SettingToggleRow("Widescreen 3D", "True 16:9 expanded 3D frustum", &config_.display.widescreen3D);
        changed |= UI::SettingToggleRow("Remaster pipeline", "Toggle before / after preview", &config_.graphics.useEnhancedRenderer);

        if (auto* r = emulator_.GetRenderer())
        {
            bool fc = r->FreeCamera().enabled;
            if (UI::SettingToggleRow("Free camera", "Orbit with Mouse + WASD", &fc))
                r->FreeCamera().enabled = fc;
            if (fc)
            {
                UI::SettingToggleRow("Hide 2D HUD", "Clean cinematic 3D view", &r->FreeCamera().hideHUD);
                if (UI::PillButton("Reset Camera", false, ImVec2(-1, 32)))
                    r->FreeCamera().Reset();
            }
        }

        UI::EndGlassCard();

        if (changed) config_.Save();
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// =============================================================================
// REPLAY STUDIO BOTTOM BAR
// =============================================================================
void AppUI::RenderReplayStudioBar(int windowW, int windowH)
{
    const auto& pal = UI::Palette();
    ImGui::SetNextWindowPos(ImVec2(16, static_cast<float>(windowH) - kReplayBarHeight + 6));
    ImGui::SetNextWindowSize(ImVec2(static_cast<float>(windowW) - 32, kReplayBarHeight - 14));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 20.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 12));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.cardBg);

    if (ImGui::Begin("##ReplayStudioBar", nullptr, flags))
    {
        if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
        ImGui::TextColored(pal.accent, "%s",
                           clips_.IsExporting() ? "Exporting..." : (clips_.IsPlaybackPaused() ? "Paused" : "Playing"));
        if (UI::GetFonts().bold) ImGui::PopFont();
        ImGui::SameLine(0, 12);
        ImGui::TextUnformatted(clips_.ActiveClipName().c_str());

        std::string timeStr = FormatClipTime(clips_.CurrentPlaybackFrame()) + " / " +
                              FormatClipTime(clips_.TotalPlaybackFrames());
        float tw = ImGui::CalcTextSize(timeStr.c_str()).x;
        ImGui::SameLine(ImGui::GetWindowWidth() - tw - 24);
        ImGui::TextColored(pal.textSecondary, "%s", timeStr.c_str());

        uint32_t total = std::max<uint32_t>(1, clips_.TotalPlaybackFrames());
        int curFrame = static_cast<int>(clips_.CurrentPlaybackFrame());
        ImVec2 barStart = ImGui::GetCursorScreenPos();
        float barW = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(barW);
        if (ImGui::SliderInt("##ClipScrub", &curFrame, 0, static_cast<int>(total - 1), ""))
            clips_.SeekToFrame(emulator_, static_cast<uint32_t>(curFrame));

        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (const auto& kf : clips_.Keyframes())
        {
            float t = static_cast<float>(kf.frame) / static_cast<float>(total);
            float kx = barStart.x + t * barW;
            float ky = barStart.y + 11.0f;
            dl->AddQuadFilled(ImVec2(kx, ky - 5), ImVec2(kx + 5, ky), ImVec2(kx, ky + 5), ImVec2(kx - 5, ky),
                              ImGui::ColorConvertFloat4ToU32(pal.accent));
        }

        if (UI::PillButton(clips_.IsPlaybackPaused() ? "Play" : "Pause", false, ImVec2(80, 30)))
        {
            if (clips_.IsPlaybackPaused() && clips_.CurrentPlaybackFrame() >= clips_.TotalPlaybackFrames())
                clips_.SeekToFrame(emulator_, 0);
            clips_.SetPlaybackPaused(!clips_.IsPlaybackPaused());
        }

        ImGui::SameLine(0, 8);
        if (UI::PillButton("Step (.)", false, ImVec2(78, 30)))
        {
            clips_.SetPlaybackPaused(true);
            emulator_.RequestStepFrame();
        }

        ImGui::SameLine();
        float midX = ImGui::GetWindowWidth() * 0.5f - 165.0f;
        if (midX > ImGui::GetCursorPosX()) ImGui::SetCursorPosX(midX);

        char keyLabel[64];
        std::snprintf(keyLabel, sizeof(keyLabel), "+ Camera key (%zu)", clips_.Keyframes().size());
        if (UI::PillButton(keyLabel, true, ImVec2(168, 30)))
        {
            if (auto* r = emulator_.GetRenderer())
            {
                r->FreeCamera().enabled = true;
                clips_.AddCameraKeyframe(r->FreeCamera());
                NotifyStatus("Saved camera keyframe at frame " + std::to_string(clips_.CurrentPlaybackFrame()));
            }
        }

        if (!clips_.Keyframes().empty())
        {
            ImGui::SameLine(0, 8);
            if (UI::PillButton("Clear keys", false, ImVec2(92, 30)))
            {
                clips_.ClearCameraKeyframes();
                NotifyStatus("Cleared camera keyframes");
            }
        }

        ImGui::SameLine(0, 8);
        if (!clips_.IsExporting())
        {
            if (UI::PillButton("Export MP4", false, ImVec2(106, 30)))
            {
                std::string outPath = SaveFileDialog("Export Replay MP4", "MP4 Video (*.mp4)|*.mp4", "mp4");
                if (!outPath.empty())
                {
                    int w = static_cast<int>(compositor_.MainRect().w);
                    int h = static_cast<int>(compositor_.MainRect().h);
                    if (clips_.BeginVideoExport(emulator_, outPath, w, h))
                        NotifyStatus("Exporting replay to MP4...");
                    else
                        NotifyStatus("Failed to start ffmpeg export (check ffmpeg in PATH)");
                }
            }
        }
        else
        {
            ImGui::TextColored(pal.accent, "%.0f%%", clips_.ExportProgress() * 100.0f);
        }

        ImGui::SameLine(ImGui::GetWindowWidth() - 102);
        if (UI::PillButton("Close", false, ImVec2(84, 30)))
        {
            clips_.StopPlayback();
            if (auto* r = emulator_.GetRenderer()) r->FreeCamera().enabled = false;
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void AppUI::RenderPausedBanner(int windowW)
{
    const auto& pal = UI::Palette();
    const char* txt = "Paused. Press . to step one frame";
    ImVec2 ts = ImGui::CalcTextSize(txt);
    float pillW = ts.x + 36.0f;
    float pillX = (static_cast<float>(windowW) - (lightingDrawerOpen_ ? kLightingDrawerWidth : 0.0f) - pillW) * 0.5f;

    ImGui::SetNextWindowPos(ImVec2(std::max(16.0f, pillX), 14.0f));
    ImGui::SetNextWindowSize(ImVec2(pillW, 34.0f));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 17.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 7));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.cardBg);
    if (ImGui::Begin("##PausedBanner", nullptr, flags))
    {
        ImGui::TextColored(pal.textPrimary, "%s", txt);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void AppUI::RenderFpsBadge()
{
    const auto& pal = UI::Palette();
    ImGui::SetNextWindowPos(ImVec2(14, 14));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 8));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.cardBg);
    if (ImGui::Begin("##FpsBadge", nullptr, flags))
    {
        if (clips_.IsRecording())
            ImGui::TextColored(pal.danger, "REC  %s", FormatClipTime(clips_.RecordedFrames()).c_str());

        if (config_.graphics.showFpsOverlay)
        {
            auto* r = emulator_.GetRenderer();
            uint32_t native3D = r ? r->LastNative3DRateHz() : 60u;
            bool interpOn = r && r->LastInterpActive();
            char rateBuf[48];
            if (interpOn)
                std::snprintf(rateBuf, sizeof(rateBuf), "3D %u->60 FPS (%d%%)", native3D, r->LastInterpMatchPercent());
            else
                std::snprintf(rateBuf, sizeof(rateBuf), "3D %u FPS", native3D);

            ImGui::Text("%.1f FPS | %s | %ux%u | %u polys",
                        emulator_.CurrentFps(),
                        rateBuf,
                        r ? r->GetInternalWidth() : 0,
                        r ? r->GetInternalHeight() : 0,
                        r ? r->LastPolyCount() : 0);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// Koji Top-Center Floating Notification Pill with Gradient Border
void AppUI::RenderToast(int windowW, int windowH)
{
    (void)windowH;
    if (toastMsg_.empty() || ImGui::GetTime() > toastExpireTime_) return;
    const auto& pal = UI::Palette();
    ImFont* fb = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();
    ImVec2 ts = fb->CalcTextSizeA(15.0f, 700.0f, 0.0f, toastMsg_.c_str());
    float w = ts.x + 42.0f;
    float h = 40.0f;
    float x = (static_cast<float>(windowW) - w) * 0.5f;
    float y = (menuOpen_ && !inGameQuickMenu_) ? (kTopBarHeight + 12.0f) : 16.0f;

    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoBackground;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 20.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (ImGui::Begin("##Toast", nullptr, flags))
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImU32 fill = pal.isDark ? IM_COL32(22, 26, 38, 250) : IM_COL32(255, 255, 255, 252);
        UI::DrawKojiShadowCard(dl, ImVec2(x, y), ImVec2(x + w, y + h), 20.0f, fill, pal.isDark, true);
        dl->AddText(fb, 15.0f, ImVec2(x + 21.0f, y + (h - ts.y) * 0.5f),
                    ImGui::ColorConvertFloat4ToU32(pal.textPrimary), toastMsg_.c_str());
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// =============================================================================
// TAB 1: GAMES — KOJI HOME SHOWCASE + BENTO TILE & WIDGET GRID (k_00 + k_01)
// =============================================================================
void AppUI::RenderTabGames()
{
    const auto& pal = UI::Palette();
    const auto& games = library_.Games();
    ImFont* fTitle = UI::GetFonts().title ? UI::GetFonts().title : ImGui::GetFont();
    ImFont* fHeading = UI::GetFonts().heading ? UI::GetFonts().heading : ImGui::GetFont();
    ImFont* fBold = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();
    ImFont* fSmall = UI::GetFonts().small ? UI::GetFonts().small : ImGui::GetFont();

    // Clamp / align selectedGameIdx_ with currently loaded game if user hasn't moved away
    if (!games.empty())
    {
        selectedGameIdx_ = std::clamp(selectedGameIdx_, 0, static_cast<int>(games.size()) - 1);
    }

    const GameEntry* selGame = (!games.empty()) ? &games[selectedGameIdx_] : nullptr;
    const float availW = ImGui::GetContentRegionAvail().x;

    // --- UPPER KOJI HERO SHOWCASE CARD ---
    {
        const float heroH = 162.0f;
        ImVec2 hmin = ImGui::GetCursorScreenPos();
        ImVec2 hmax(hmin.x + availW, hmin.y + heroH);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        ImU32 cardFill = ImGui::ColorConvertFloat4ToU32(pal.cardBg);
        UI::DrawKojiShadowCard(dl, hmin, hmax, 24.0f, cardFill, pal.isDark, false);

        // Soft rounded control panel backing on right side (clean, zero hard vertical cut!)
        const float rightCtrlW = 340.0f;
        const float rx0 = hmax.x - rightCtrlW - 24.0f;
        ImU32 panelBg = pal.isDark ? IM_COL32(28, 33, 48, 175) : IM_COL32(239, 244, 252, 200);
        dl->AddRectFilled(ImVec2(rx0 - 16.0f, hmin.y + 16.0f),
                          ImVec2(hmax.x - 10.0f, hmax.y - 16.0f), panelBg, 18.0f);

        // Left: glossy 112x112 game icon tile with animated Koji gradient border
        ImVec2 iconMin(hmin.x + 24.0f, hmin.y + 25.0f);
        ImVec2 iconMax(iconMin.x + 112.0f, iconMin.y + 112.0f);
        ImU32 wellCol = pal.isDark ? IM_COL32(30, 35, 50, 255) : IM_COL32(239, 243, 250, 255);
        dl->AddRectFilled(iconMin, iconMax, wellCol, 22.0f);
        if (selGame && selGame->iconTexId)
        {
            dl->AddImageRounded(static_cast<ImTextureID>(static_cast<intptr_t>(selGame->iconTexId)),
                                ImVec2(iconMin.x + 8.0f, iconMin.y + 8.0f),
                                ImVec2(iconMax.x - 8.0f, iconMax.y - 8.0f),
                                ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 255), 16.0f);
        }
        else
        {
            UI::DrawKojiIcon(dl, UI::KojiIcon::Games,
                             ImVec2((iconMin.x + iconMax.x) * 0.5f, (iconMin.y + iconMax.y) * 0.5f),
                             52.0f, true);
        }
        UI::DrawKojiGradientBorder(dl, iconMin, iconMax, 22.0f, 3.2f,
                                   static_cast<float>(ImGui::GetTime()), true);

        // Center metadata
        const float tx = iconMax.x + 26.0f;
        const float metaMaxW = std::max(180.0f, availW - 560.0f);
        if (selGame)
        {
            std::string fullHeroTitle = FormatGameFullTitle(selGame->title, selGame->subTitle);
            std::string titleDisp = TruncateLabel(fullHeroTitle, fTitle, 25.0f, metaMaxW);
            dl->AddText(fTitle, 25.0f, ImVec2(tx, hmin.y + 30.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.textPrimary), titleDisp.c_str());

            std::string sub = (!selGame->subTitle.empty() && !selGame->title.empty() && selGame->title.back() != ':')
                ? selGame->subTitle
                : "Nintendo DS Remastered with reDS";
            std::string subDisp = TruncateLabel(sub, fSmall, 14.5f, metaMaxW);
            dl->AddText(fSmall, 14.5f, ImVec2(tx, hmin.y + 64.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.textSecondary), subDisp.c_str());

            float px = tx;
            float py = hmin.y + 96.0f;
            float pw = 0.0f;
            ImU32 pillBg = pal.isDark ? IM_COL32(36, 42, 60, 255) : IM_COL32(236, 241, 250, 255);
            ImU32 pillTxt = ImGui::ColorConvertFloat4ToU32(pal.textPrimary);
            DrawKojiBadgePill(dl, ImVec2(px, py), selGame->gameCode.c_str(), pillBg, pillTxt, &pw);
            px += pw + 8.0f;
            if (!selGame->region.empty())
            {
                DrawKojiBadgePill(dl, ImVec2(px, py), selGame->region.c_str(), pillBg, pillTxt, &pw);
                px += pw + 8.0f;
            }
            if (selGame->hasRemasterPack)
            {
                DrawKojiBadgePill(dl, ImVec2(px, py), "Remaster Pack",
                                  IM_COL32(16, 185, 129, 38),
                                  pal.isDark ? IM_COL32(52, 211, 153, 255) : IM_COL32(5, 150, 105, 255), &pw);
                px += pw + 8.0f;
            }
            if (emulator_.IsLoaded() && emulator_.CurrentRomPath() == selGame->romPath)
            {
                DrawKojiBadgePill(dl, ImVec2(px, py), "Playing",
                                  IM_COL32(59, 130, 246, 42),
                                  ImGui::ColorConvertFloat4ToU32(pal.accent), &pw);
            }
        }
        else
        {
            dl->AddText(fTitle, 26.0f, ImVec2(tx, hmin.y + 30.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.textPrimary), "Welcome to reDS");
            dl->AddText(fSmall, 14.5f, ImVec2(tx, hmin.y + 68.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.textSecondary),
                        "Remastered Nintendo DS built on melonDS 1.1 with widescreen 3D,");
            dl->AddText(fSmall, 14.5f, ImVec2(tx, hmin.y + 88.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.textSecondary),
                        "MXAO, PCF sun shadows, 3D billboards, and replay camera studio.");
        }

        // Right controls: Search input + Add Folder / Open ROM + Play button
        ImGui::SetCursorScreenPos(ImVec2(rx0, hmin.y + 28.0f));
        ImGui::SetNextItemWidth(rightCtrlW);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 14.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14, 9));
        ImGui::InputTextWithHint("##GameSearch", "Search title or Game ID...", searchBuf_, sizeof(searchBuf_));
        ImGui::PopStyleVar(2);

        ImGui::SetCursorScreenPos(ImVec2(rx0, hmin.y + 74.0f));
        if (UI::PillButton("+ Add Folder", false, ImVec2(118.0f, 32.0f)))
        {
            std::string folder = SelectFolderDialog("Select Nintendo DS ROM Folder");
            if (!folder.empty())
            {
                if (std::find(config_.romFolders.begin(), config_.romFolders.end(), folder) == config_.romFolders.end())
                {
                    config_.romFolders.push_back(folder);
                    config_.Save();
                }
                library_.ScanFolders(config_.romFolders, config_.packsDir);
                NotifyStatus("Scanned " + std::to_string(library_.Games().size()) + " games");
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(rx0 + 126.0f, hmin.y + 74.0f));
        if (UI::PillButton("Open .nds", false, ImVec2(112.0f, 32.0f)))
        {
            std::string rom = OpenFileDialog("Open Nintendo DS ROM",
                "Nintendo DS ROMs (*.nds;*.srl)|*.nds;*.srl|All Files (*.*)|*.*");
            if (!rom.empty() && emulator_.LoadROM(rom))
            {
                library_.AddSingleRom(rom, config_.packsDir);
                config_.Save();
                menuOpen_ = false;
                inGameQuickMenu_ = false;
                NotifyStatus("Playing " + emulator_.CurrentGameTitle());
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(rx0 + 246.0f, hmin.y + 74.0f));
        if (UI::PillButton("Refresh", false, ImVec2(94.0f, 32.0f)))
        {
            library_.ScanFolders(config_.romFolders, config_.packsDir);
            NotifyStatus("Refreshed library");
        }

        if (selGame)
        {
            bool isRunning = emulator_.IsLoaded() && (emulator_.CurrentRomPath() == selGame->romPath);
            ImGui::SetCursorScreenPos(ImVec2(rx0, hmin.y + 114.0f));
            if (UI::PillButton(isRunning ? "Resume Game" : "Play Game", true, ImVec2(rightCtrlW, 32.0f)))
            {
                if (isRunning)
                {
                    menuOpen_ = false;
                    inGameQuickMenu_ = false;
                }
                else if (emulator_.LoadROM(selGame->romPath))
                {
                    config_.Save();
                    menuOpen_ = false;
                    inGameQuickMenu_ = false;
                    NotifyStatus("Launched " + selGame->title);
                }
            }
        }

        ImGui::SetCursorScreenPos(ImVec2(hmin.x, hmax.y + 18.0f));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }

    // --- LOWER 2-COLUMN BENTO GRID (k_00.png!) ---
    const float bentoAvailW = ImGui::GetContentRegionAvail().x;
    const float colGap = 20.0f;
    const float rightW = std::clamp(bentoAvailW * 0.32f, 320.0f, 408.0f);
    const float leftW = std::max(300.0f, bentoAvailW - rightW - colGap);

    ImGui::BeginGroup();
    {
        // Section header
        {
            ImGui::PushFont(fHeading);
            ImGui::TextUnformatted("Your Library");
            ImGui::PopFont();
            ImGui::SameLine(0, 10);
            ImGui::PushFont(fSmall);
            ImGui::TextColored(pal.textSecondary, "(%zu titles)", games.size());
            ImGui::PopFont();
            ImGui::Spacing();
        }

        // Wide Continue card if a game is currently running
        if (emulator_.IsLoaded())
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float cw = std::min(leftW - 4.0f, 420.0f);
            const float ch = 92.0f;
            ImVec2 cmin = ImGui::GetCursorScreenPos();
            ImVec2 cmax(cmin.x + cw, cmin.y + ch);

            ImGui::InvisibleButton("##continueCard", ImVec2(cw, ch));
            bool clicked = ImGui::IsItemClicked();
            ImU32 fill = ImGui::ColorConvertFloat4ToU32(pal.cardBg);
            UI::DrawKojiShadowCard(dl, cmin, cmax, 20.0f, fill, pal.isDark, true);

            uint32_t runIcon = 0;
            for (const auto& g : games)
            {
                if (g.romPath == emulator_.CurrentRomPath() || g.gameCode == emulator_.CurrentGameCode())
                {
                    runIcon = g.iconTexId;
                    break;
                }
            }
            ImVec2 ip(cmin.x + 16.0f, cmin.y + 16.0f);
            if (runIcon)
            {
                dl->AddImageRounded(static_cast<ImTextureID>(static_cast<intptr_t>(runIcon)),
                                    ip, ImVec2(ip.x + 60.0f, ip.y + 60.0f),
                                    ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 255), 14.0f);
            }
            else
            {
                UI::DrawKojiIcon(dl, UI::KojiIcon::Games, ImVec2(ip.x + 30.0f, ip.y + 30.0f), 36.0f, true);
            }

            std::string activeRunTitle = ResolveActiveGameTitle(emulator_, library_);
            std::string runTitle = TruncateLabel(activeRunTitle, fBold, 16.5f, cw - 196.0f);
            dl->AddText(fBold, 16.5f, ImVec2(cmin.x + 90.0f, cmin.y + 22.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.textPrimary), runTitle.c_str());
            dl->AddText(fSmall, 13.5f, ImVec2(cmin.x + 90.0f, cmin.y + 48.0f),
                        IM_COL32(34, 197, 94, 255), "Continue  |  Click to resume");

            ImGui::SetCursorScreenPos(ImVec2(cmax.x - 98.0f, cmin.y + 30.0f));
            if (UI::PillButton("Resume", true, ImVec2(82.0f, 32.0f)) || clicked)
            {
                menuOpen_ = false;
                inGameQuickMenu_ = false;
            }
            ImGui::SetCursorScreenPos(ImVec2(cmin.x, cmax.y + 14.0f));
            ImGui::Dummy(ImVec2(0.0f, 0.0f));
        }

        // Responsive Koji rounded-square game tiles
        const float tileW = 176.0f;
        const float tileH = 190.0f;
        const float tileGap = 14.0f;
        const int cols = std::max(1, static_cast<int>((leftW + tileGap) / (tileW + tileGap)));

        ImVec2 gridOrigin = ImGui::GetCursorScreenPos();
        int shown = 0;
        for (size_t gi = 0; gi < games.size(); ++gi)
        {
            const auto& g = games[gi];
            if (!ContainsCaseInsensitive(g.title, searchBuf_) &&
                !ContainsCaseInsensitive(g.subTitle, searchBuf_) &&
                !ContainsCaseInsensitive(g.gameCode, searchBuf_))
                continue;

            int col = shown % cols;
            int row = shown / cols;
            ImVec2 tmin(gridOrigin.x + col * (tileW + tileGap),
                        gridOrigin.y + row * (tileH + tileGap));
            ImVec2 tmax(tmin.x + tileW, tmin.y + tileH);

            ImGui::SetCursorScreenPos(tmin);
            ImGui::PushID(static_cast<int>(gi));
            bool clicked = ImGui::InvisibleButton("##gameTile", ImVec2(tileW, tileH));
            bool hovered = ImGui::IsItemHovered();
            bool dblClicked = hovered && ImGui::IsMouseDoubleClicked(0);
            ImGui::PopID();

            bool selected = (static_cast<int>(gi) == selectedGameIdx_);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImU32 fill = ImGui::ColorConvertFloat4ToU32(hovered ? pal.cardBgHover : pal.cardBg);
            UI::DrawKojiShadowCard(dl, tmin, tmax, 20.0f, fill, pal.isDark, selected || hovered);

            // Soft icon well
            float artSize = g.hasCustomCover ? 92.0f : 74.0f;
            ImVec2 wellMin(tmin.x + 18.0f, tmin.y + 14.0f);
            ImVec2 wellMax(tmax.x - 18.0f, tmin.y + 114.0f);
            dl->AddRectFilled(wellMin, wellMax,
                              pal.isDark ? IM_COL32(28, 33, 48, 255) : IM_COL32(241, 244, 250, 255), 14.0f);

            if (g.iconTexId)
            {
                float ix = (wellMin.x + wellMax.x - artSize) * 0.5f;
                float iy = (wellMin.y + wellMax.y - artSize) * 0.5f;
                dl->AddImageRounded(static_cast<ImTextureID>(static_cast<intptr_t>(g.iconTexId)),
                                    ImVec2(ix, iy), ImVec2(ix + artSize, iy + artSize),
                                    ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 255), 12.0f);
            }
            else
            {
                UI::DrawKojiIcon(dl, UI::KojiIcon::Games,
                                 ImVec2((wellMin.x + wellMax.x) * 0.5f, (wellMin.y + wellMax.y) * 0.5f),
                                 40.0f, true);
            }

            std::string gt = TruncateLabel(FormatGameFullTitle(g.title, g.subTitle), fBold, 14.0f, tileW - 28.0f);
            dl->AddText(fBold, 14.0f, ImVec2(tmin.x + 14.0f, tmin.y + 124.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.textPrimary), gt.c_str());

            std::string meta = g.gameCode + (g.hasRemasterPack ? " | Pack" : "");
            dl->AddText(fSmall, 12.5f, ImVec2(tmin.x + 14.0f, tmin.y + 145.0f),
                        g.hasRemasterPack ? ImGui::ColorConvertFloat4ToU32(pal.accent)
                                          : ImGui::ColorConvertFloat4ToU32(pal.textSecondary),
                        meta.c_str());

            if (clicked) selectedGameIdx_ = static_cast<int>(gi);
            if (dblClicked)
            {
                if (emulator_.LoadROM(g.romPath))
                {
                    config_.Save();
                    menuOpen_ = false;
                    inGameQuickMenu_ = false;
                    NotifyStatus("Launched " + g.title);
                }
            }
            ++shown;
        }

        // "+ Open ROM" placeholder tile at the end of the grid
        {
            int col = shown % cols;
            int row = shown / cols;
            ImVec2 tmin(gridOrigin.x + col * (tileW + tileGap),
                        gridOrigin.y + row * (tileH + tileGap));
            ImVec2 tmax(tmin.x + tileW, tmin.y + tileH);

            ImGui::SetCursorScreenPos(tmin);
            bool addClicked = ImGui::InvisibleButton("##addRomTile", ImVec2(tileW, tileH));
            bool addHov = ImGui::IsItemHovered();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImU32 fill = pal.isDark ? IM_COL32(22, 26, 38, 170) : IM_COL32(246, 248, 252, 210);
            dl->AddRectFilled(tmin, tmax, fill, 20.0f);
            if (addHov)
                UI::DrawKojiGradientBorder(dl, tmin, tmax, 20.0f, 2.8f,
                                           static_cast<float>(ImGui::GetTime()), true);
            else
                dl->AddRect(tmin, tmax, ImGui::ColorConvertFloat4ToU32(pal.border), 20.0f, 0, 2.0f);

            ImVec2 cc((tmin.x + tmax.x) * 0.5f, tmin.y + 78.0f);
            dl->AddLine(ImVec2(cc.x - 16.0f, cc.y), ImVec2(cc.x + 16.0f, cc.y),
                        ImGui::ColorConvertFloat4ToU32(pal.accent), 3.2f);
            dl->AddLine(ImVec2(cc.x, cc.y - 16.0f), ImVec2(cc.x, cc.y + 16.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.accent), 3.2f);
            ImVec2 as = fBold->CalcTextSizeA(14.5f, tileW, 0.0f, "Open .nds ROM");
            dl->AddText(fBold, 14.5f, ImVec2((tmin.x + tmax.x - as.x) * 0.5f, tmin.y + 126.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.textSecondary), "Open .nds ROM");

            if (addClicked)
            {
                std::string rom = OpenFileDialog("Open Nintendo DS ROM",
                    "Nintendo DS ROMs (*.nds;*.srl)|*.nds;*.srl|All Files (*.*)|*.*");
                if (!rom.empty() && emulator_.LoadROM(rom))
                {
                    library_.AddSingleRom(rom, config_.packsDir);
                    config_.Save();
                    menuOpen_ = false;
                    inGameQuickMenu_ = false;
                    NotifyStatus("Playing " + emulator_.CurrentGameTitle());
                }
            }
            ++shown;
        }

        int totalRows = (shown + cols - 1) / cols;
        ImGui::SetCursorScreenPos(ImVec2(gridOrigin.x, gridOrigin.y + totalRows * (tileH + tileGap)));
        ImGui::Dummy(ImVec2(leftW, 4.0f));
    }
    ImGui::EndGroup();

    // --- RIGHT COLUMN: KOJI WIDGETS (k_00.png!) ---
    ImGui::SameLine(0, colGap);
    ImGui::BeginGroup();
    {
        ImGui::PushFont(fHeading);
        ImGui::TextUnformatted("Widgets");
        ImGui::PopFont();
        ImGui::Spacing();

        ImDrawList* dl = ImGui::GetWindowDrawList();

        // Widget 1: Activity & Performance Graph Card (broken pink/purple/cyan border!)
        {
            ImVec2 wmin = ImGui::GetCursorScreenPos();
            const float wh = 178.0f;
            ImVec2 wmax(wmin.x + rightW, wmin.y + wh);

            UI::DrawKojiShadowCard(dl, wmin, wmax, 22.0f, ImGui::ColorConvertFloat4ToU32(pal.cardBg), pal.isDark, false);
            UI::DrawKojiBrokenAccentBorder(dl, ImVec2(wmin.x + 6.0f, wmin.y + 6.0f),
                                           ImVec2(wmax.x - 6.0f, wmax.y - 6.0f), 17.0f, 3.0f);

            char bigStat[32];
            char subStat[64];
            if (emulator_.IsLoaded())
            {
                auto* r = emulator_.GetRenderer();
                std::snprintf(bigStat, sizeof(bigStat), "%.1f FPS",
                              emulator_.CurrentFps() > 0.1f ? emulator_.CurrentFps() : 60.0f);
                if (r && r->LastInterpActive())
                    std::snprintf(subStat, sizeof(subStat), "3D %u->60 FPS | %dx | %u polys",
                                  r->LastNative3DRateHz(), config_.graphics.internalScale, r->LastPolyCount());
                else
                    std::snprintf(subStat, sizeof(subStat), "%dx Res | %u polys",
                                  config_.graphics.internalScale, r ? r->LastPolyCount() : 0u);
            }
            else
            {
                std::snprintf(bigStat, sizeof(bigStat), "%zu Games", games.size());
                std::snprintf(subStat, sizeof(subStat), "melonDS 1.1 | OpenGL 4.3");
            }

            dl->AddText(fTitle, 25.0f, ImVec2(wmin.x + 22.0f, wmin.y + 20.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.textPrimary), bigStat);
            dl->AddText(fSmall, 13.0f, ImVec2(wmin.x + 22.0f, wmin.y + 52.0f),
                        ImGui::ColorConvertFloat4ToU32(pal.textSecondary), subStat);

            // Live sky-blue area curve graph (exact k_00.png style!)
            const float gx0 = wmin.x + 22.0f;
            const float gx1 = wmax.x - 22.0f;
            const float gy0 = wmin.y + 82.0f;
            const float gy1 = wmax.y - 20.0f;
            const float gw = gx1 - gx0;
            const float gh = gy1 - gy0;

            ImU32 gridCol = pal.isDark ? IM_COL32(42, 48, 66, 150) : IM_COL32(226, 232, 240, 200);
            dl->AddLine(ImVec2(gx0, gy0 + gh * 0.25f), ImVec2(gx1, gy0 + gh * 0.25f), gridCol, 1.0f);
            dl->AddLine(ImVec2(gx0, gy0 + gh * 0.65f), ImVec2(gx1, gy0 + gh * 0.65f), gridCol, 1.0f);
            dl->AddLine(ImVec2(gx0, gy1), ImVec2(gx1, gy1), gridCol, 1.0f);

            ImVec2 curvePts[48];
            for (int i = 0; i < 48; ++i)
            {
                int idx = (fpsHistoryHead_ + i) % 48;
                float norm = std::clamp(fpsHistory_[idx] / 66.0f, 0.08f, 0.96f);
                curvePts[i] = ImVec2(gx0 + (static_cast<float>(i) / 47.0f) * gw,
                                     gy1 - norm * gh);
            }
            for (int i = 0; i < 47; ++i)
            {
                ImVec2 quad[4] = {curvePts[i], curvePts[i + 1],
                                  ImVec2(curvePts[i + 1].x, gy1), ImVec2(curvePts[i].x, gy1)};
                dl->AddConvexPolyFilled(quad, 4, IM_COL32(56, 189, 248, pal.isDark ? 48 : 54));
            }
            dl->AddPolyline(curvePts, 48, IM_COL32(56, 189, 248, 255), 0, 2.6f);
            dl->AddCircleFilled(curvePts[47], 6.5f, IM_COL32(56, 189, 248, 90), 14);
            dl->AddCircleFilled(curvePts[47], 3.8f, IM_COL32(59, 130, 246, 255), 14);

            ImGui::Dummy(ImVec2(rightW, wh + 10.0f));
        }

        // Widget 2: Quick Remaster Toggles (2x2 Koji candy cards)
        {
            ImVec2 qpos = ImGui::GetCursorScreenPos();
            const float qw = (rightW - 12.0f) * 0.5f;
            const float qh = 64.0f;

            if (DrawKojiToggleTile("##homeWs", qpos, ImVec2(qw, qh),
                                   UI::KojiIcon::Display, "Widescreen", config_.display.widescreen3D, pal.isDark))
            {
                config_.display.widescreen3D = !config_.display.widescreen3D;
                config_.Save();
            }
            if (DrawKojiToggleTile("##home60", ImVec2(qpos.x + qw + 12.0f, qpos.y), ImVec2(qw, qh),
                                   UI::KojiIcon::Lighting, "60 FPS", config_.graphics.frameInterpolation60, pal.isDark))
            {
                config_.graphics.frameInterpolation60 = !config_.graphics.frameInterpolation60;
                config_.Save();
            }
            if (DrawKojiToggleTile("##homeShad", ImVec2(qpos.x, qpos.y + qh + 12.0f), ImVec2(qw, qh),
                                   UI::KojiIcon::Sun, "Shadows", config_.graphics.lighting.sunShadows, pal.isDark))
            {
                config_.graphics.lighting.sunShadows = !config_.graphics.lighting.sunShadows;
                config_.Save();
            }
            if (DrawKojiToggleTile("##homeDark", ImVec2(qpos.x + qw + 12.0f, qpos.y + qh + 12.0f), ImVec2(qw, qh),
                                   config_.darkTheme ? UI::KojiIcon::Moon : UI::KojiIcon::Sun,
                                   "OLED Dark", config_.darkTheme, pal.isDark))
            {
                config_.darkTheme = !config_.darkTheme;
                UI::ApplyTheme(config_.darkTheme);
                config_.Save();
            }
            ImGui::SetCursorScreenPos(ImVec2(qpos.x, qpos.y + qh * 2.0f + 26.0f));
            ImGui::Dummy(ImVec2(rightW, 2.0f));
        }

        // Widget 3: ROM Folders & Shortcuts card
        UI::BeginGlassCard("##FoldersShortcutsCard", ImVec2(rightW, 134.0f));
        ImGui::PushFont(fBold);
        ImGui::TextUnformatted("ROM Folders");
        ImGui::PopFont();
        if (config_.romFolders.empty())
        {
            ImGui::PushFont(fSmall);
            ImGui::TextColored(pal.textSecondary, "No folders added. Click '+ Add Folder' above.");
            ImGui::PopFont();
        }
        else
        {
            for (size_t fi = 0; fi < config_.romFolders.size(); ++fi)
            {
                ImGui::PushID(static_cast<int>(fi));
                std::string shortFolder = std::filesystem::u8path(config_.romFolders[fi]).filename().string();
                if (shortFolder.empty()) shortFolder = config_.romFolders[fi];
                if (UI::PillButton((shortFolder + "  x").c_str(), false, ImVec2(0, 24)))
                {
                    config_.romFolders.erase(config_.romFolders.begin() + static_cast<ptrdiff_t>(fi));
                    config_.Save();
                    library_.ScanFolders(config_.romFolders, config_.packsDir);
                    ImGui::PopID();
                    break;
                }
                if (fi + 1 < config_.romFolders.size()) ImGui::SameLine(0, 6);
                ImGui::PopID();
            }
        }
        ImGui::Spacing();
        ImGui::PushFont(fSmall);
        ImGui::TextColored(pal.textSecondary, "Tab: Quick Menu  |  F1: Lighting  |  F2: Free Cam");
        ImGui::TextColored(pal.textSecondary, "F3: Layout  |  F4: FPS  |  F5-F10: Quick States");
        ImGui::PopFont();
        UI::EndGlassCard();
    }
    ImGui::EndGroup();
}

// =============================================================================
// TAB 2: STATES (100% compatible with melonDS 1.1 .mln save states)
// =============================================================================
void AppUI::RenderTabStates()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded())
    {
        UI::BeginGlassCard("##StatesEmpty", ImVec2(0, 120));
        ImGui::TextColored(pal.textSecondary, "Load a game to manage melonDS-compatible .mln save states.");
        UI::EndGlassCard();
        return;
    }

    ImGui::TextColored(pal.accent, "Built on melonDS 1.1");
    ImGui::SameLine(0, 10);
    ImGui::TextColored(pal.textSecondary, "reDS and melonDS can load each other's .mln save states seamlessly.");
    ImGui::Spacing();

    float availW = ImGui::GetContentRegionAvail().x;
    float leftW = std::min(400.0f, availW * 0.40f);

    UI::BeginGlassCard("##QuickSlotsCol", ImVec2(leftW, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Quick slots");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    const auto& qslots = emulator_.QuickSlots();
    for (int i = 0; i < 7; ++i)
    {
        const auto& s = qslots[i];
        ImGui::PushID(i);
        ImVec2 start = ImGui::GetCursorPos();

        if (s.exists && s.thumbTexId)
        {
            ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(s.thumbTexId)), ImVec2(64, 44));
        }
        else
        {
            ImGui::PushStyleColor(ImGuiCol_Button, pal.rowBg);
            ImGui::PushStyleColor(ImGuiCol_Text, pal.textSecondary);
            ImGui::Button(s.exists ? "Saved" : "Empty", ImVec2(64, 44));
            ImGui::PopStyleColor(2);
        }

        ImGui::SameLine(0, 12);
        ImGui::BeginGroup();
        if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
        ImGui::TextUnformatted(s.name.c_str());
        if (UI::GetFonts().bold) ImGui::PopFont();
        if (UI::GetFonts().small) ImGui::PushFont(UI::GetFonts().small);
        if (i == 0)
            ImGui::TextColored(pal.textSecondary, "Saved on exit");
        else
            ImGui::TextColored(pal.textSecondary, "F%d load  |  Shift+F%d save", 4 + i, 4 + i);
        if (UI::GetFonts().small) ImGui::PopFont();
        ImGui::EndGroup();

        float totalBtnW = s.exists ? 126.0f : 60.0f;
        float rightEdge = ImGui::GetWindowContentRegionMax().x - totalBtnW;
        ImGui::SetCursorPos(ImVec2(std::max(start.x + 190.0f, rightEdge), start.y + 7));
        if (s.exists)
        {
            if (UI::PillButton("Load", true, ImVec2(60, 30)))
            {
                if (emulator_.LoadQuickSlot(i))
                {
                    menuOpen_ = false;
                    inGameQuickMenu_ = false;
                    NotifyStatus("Loaded " + s.name);
                }
            }
            ImGui::SameLine(0, 6);
        }
        if (UI::PillButton("Save", false, ImVec2(60, 30)))
        {
            if (emulator_.SaveQuickSlot(i))
                NotifyStatus("Saved " + s.name);
        }

        ImGui::SetCursorPos(ImVec2(start.x, start.y + 52));
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    UI::EndGlassCard();

    ImGui::SameLine(0, 18);

    UI::BeginGlassCard("##NamedStatesCol", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Saved states");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##StateName", "State name...", newStateName_, sizeof(newStateName_));
    ImGui::SameLine(0, 8);
    if (UI::PillButton("Save new state", true, ImVec2(138, 32)))
    {
        if (emulator_.SaveNamedState(newStateName_))
            NotifyStatus(std::string("Saved state: ") + newStateName_);
    }
    ImGui::SameLine(0, 12);
    if (UI::PillButton("Load melonDS .mln...", false, ImVec2(165, 32)))
    {
        std::string p = OpenFileDialog("Load melonDS Save State",
            "melonDS Save State (*.mln;*.ml1;*.ml2;*.ml3;*.ml4;*.ml5;*.ml6;*.ml7;*.ml8)|*.mln;*.ml1;*.ml2;*.ml3;*.ml4;*.ml5;*.ml6;*.ml7;*.ml8|All Files (*.*)|*.*");
        if (!p.empty() && emulator_.LoadStateFromFile(p))
        {
            menuOpen_ = false;
            inGameQuickMenu_ = false;
            NotifyStatus("Loaded external melonDS save state!");
        }
    }
    ImGui::SameLine(0, 8);
    if (UI::PillButton("Export .mln...", false, ImVec2(120, 32)))
    {
        std::string p = SaveFileDialog("Export melonDS Save State", "melonDS Save State (*.mln)|*.mln", "mln");
        if (!p.empty() && emulator_.SaveStateToFile(p))
            NotifyStatus("Exported melonDS-compatible .mln state!");
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    const auto& named = emulator_.NamedStates();
    if (named.empty())
    {
        ImGui::TextColored(pal.textSecondary, "No named save states yet. Save one above to create a visual bookmark.");
    }
    else
    {
        float gridW = ImGui::GetContentRegionAvail().x;
        float itemW = 210.0f;
        int cols = std::max(1, static_cast<int>((gridW + 12.0f) / (itemW + 12.0f)));
        for (size_t i = 0; i < named.size(); ++i)
        {
            const auto& st = named[i];
            if (i % cols != 0) ImGui::SameLine(0, 12);
            ImGui::PushID(static_cast<int>(i));
            UI::BeginGlassCard("##NamedCard", ImVec2(itemW, 185));
            if (st.thumbTexId)
                ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(st.thumbTexId)), ImVec2(itemW - 40, 102));
            else
                ImGui::Dummy(ImVec2(itemW - 40, 102));

            if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
            ImGui::TextUnformatted(st.name.c_str());
            if (UI::GetFonts().bold) ImGui::PopFont();

            if (UI::PillButton("Load", true, ImVec2(76, 26)))
            {
                if (emulator_.LoadStateFromFile(st.filePath))
                {
                    menuOpen_ = false;
                    inGameQuickMenu_ = false;
                    NotifyStatus("Loaded " + st.name);
                }
            }
            ImGui::SameLine(0, 8);
            if (UI::PillButton("Delete", false, ImVec2(76, 26)))
            {
                emulator_.DeleteSavedState(st);
                UI::EndGlassCard();
                ImGui::PopID();
                break;
            }
            UI::EndGlassCard();
            ImGui::PopID();
        }
    }
    UI::EndGlassCard();
}

// =============================================================================
// TAB 3: CLIPS (3D Replay Studio + Free Camera Keyframes + MP4 Export)
// =============================================================================
void AppUI::RenderTabClips()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded())
    {
        UI::BeginGlassCard("##ClipsEmpty", ImVec2(0, 120));
        ImGui::TextColored(pal.textSecondary, "Load a game to record and replay 3D clips with custom camera moves.");
        UI::EndGlassCard();
        return;
    }

    UI::BeginGlassCard("##ClipRecCard", ImVec2(0, 136));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Record new 3D replay clip");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::TextColored(pal.textSecondary, "Captures deterministic gameplay inputs so you can pause, move the 3D camera, add camera keyframes, and export HD MP4 replays.");
    ImGui::Spacing();

    ImGui::SetNextItemWidth(240);
    ImGui::InputTextWithHint("##ClipName", "Clip title...", newClipName_, sizeof(newClipName_));
    ImGui::SameLine(0, 10);

    if (!clips_.IsRecording())
    {
        if (UI::PillButton("Start Recording", true, ImVec2(148, 32)))
        {
            if (clips_.StartRecording(emulator_, config_.clipsDir, newClipName_))
            {
                menuOpen_ = false;
                inGameQuickMenu_ = false;
                NotifyStatus("Recording clip '" + std::string(newClipName_) + "'...");
            }
        }
    }
    else
    {
        if (UI::PillButton("Stop & Save Clip", true, ImVec2(160, 32)))
        {
            clips_.StopRecording(config_.clipsDir, emulator_.CurrentGameCode());
            NotifyStatus("Saved clip!");
        }
        ImGui::SameLine(0, 12);
        ImGui::TextColored(pal.danger, "Recording: %s", FormatClipTime(clips_.RecordedFrames()).c_str());
    }
    UI::EndGlassCard();

    ImGui::Spacing();

    UI::BeginGlassCard("##ClipListCard", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Recorded clips");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    const auto& list = clips_.Clips();
    if (list.empty())
    {
        ImGui::TextColored(pal.textSecondary, "No clips recorded for %s yet.", emulator_.CurrentGameTitle().c_str());
    }
    else
    {
        for (size_t i = 0; i < list.size(); ++i)
        {
            const auto& c = list[i];
            ImGui::PushID(static_cast<int>(i));
            if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
            ImGui::TextUnformatted(c.name.c_str());
            if (UI::GetFonts().bold) ImGui::PopFont();
            ImGui::SameLine(0, 14);
            ImGui::TextColored(pal.textSecondary, "%s  |  %u camera keys",
                               FormatClipTime(c.totalFrames).c_str(), c.keyframeCount);
            ImGui::SameLine(std::max(260.0f, ImGui::GetWindowContentRegionMax().x - 228.0f));
            if (UI::PillButton("Open in Studio", true, ImVec2(138, 28)))
            {
                if (clips_.StartPlayback(emulator_, c))
                {
                    menuOpen_ = false;
                    inGameQuickMenu_ = false;
                    if (auto* r = emulator_.GetRenderer())
                        r->FreeCamera().enabled = true;
                    NotifyStatus("Playing clip: " + c.name);
                }
            }
            ImGui::SameLine(0, 8);
            if (UI::PillButton("Delete", false, ImVec2(74, 28)))
            {
                clips_.DeleteClip(c, config_.clipsDir, emulator_.CurrentGameCode());
                NotifyStatus("Deleted clip: " + c.name);
                ImGui::PopID();
                break;
            }
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::PopID();
        }
    }
    UI::EndGlassCard();
}

// =============================================================================
// TAB 4: DISPLAY (Widescreen 16:9, Unified Dual-Screen, Floating Rounded PiP)
// =============================================================================
void AppUI::RenderTabDisplay()
{
    auto& d = config_.display;
    bool ch = false;

    float halfW = (ImGui::GetContentRegionAvail().x - 18.0f) * 0.5f;

    UI::BeginGlassCard("##DisplayLeft", ImVec2(halfW, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Screen Layout & Widescreen");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    const char* layouts[5] = {
        "Widescreen + Floating PiP",
        "Unified Dual-Screen",
        "Dual Side-by-Side",
        "Dual Stacked",
        "Hybrid Large + Sidebar"
    };
    int curLayout = static_cast<int>(d.layout);
    if (ImGui::Combo("Layout mode", &curLayout, layouts, 5))
    {
        d.layout = static_cast<ScreenLayoutMode>(curLayout);
        ch = true;
    }

    ImGui::Spacing();
    ch |= UI::SettingToggleRow("Widescreen 3D", "Expand 3D camera frustum cleanly without stretching 2D HUD", &d.widescreen3D);
    ch |= UI::SettingToggleRow("Widescreen frustum cull fix", "Expand DS BoxTest bounds so wide edges stay rendered", &d.expandBoxTest);
    ch |= UI::SettingToggleRow("Auto-match window aspect", "Fill window aspect ratio automatically", &d.autoWindowAspect);
    if (!d.autoWindowAspect)
    {
        ImGui::Spacing();
        ch |= UI::CleanSliderFloat("Target aspect ratio", &d.aspectRatio, 1.33f, 2.40f, "%.2f");
    }

    const char* mainOpts[3] = {"Auto (3D)", "Top", "Bottom"};
    ImGui::Spacing();
    ImGui::TextUnformatted("Primary 3D screen");
    ch |= UI::SegmentedControl("##Main3DScreen", &d.main3DScreen, mainOpts, 3);
    ch |= UI::SettingToggleRow("Swap main & sub screens", "Flip primary and secondary screens", &d.swapScreens);

    ImGui::Spacing();
    ch |= UI::CleanSliderFloat("Camera FOV scale", &d.cameraFovScale, 0.70f, 1.45f, "%.2f");
    ch |= UI::CleanSliderFloat("Camera zoom", &d.cameraZoom, 0.65f, 1.65f, "%.2f");
    UI::EndGlassCard();

    ImGui::SameLine(0, 18);

    UI::BeginGlassCard("##DisplayRight", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Floating Subscreen / Map Overlay (PiP)");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::TextColored(UI::Palette().textSecondary, "Tip: Hold Alt + Drag on the PiP overlay while playing to reposition it directly.");
    ImGui::Spacing();

    ch |= UI::SettingToggleRow("Show floating PiP subscreen", "Display secondary screen as rounded overlay card", &d.showPiP);
    if (d.showPiP)
    {
        ImGui::Spacing();
        ch |= UI::CleanSliderFloat("Horizontal position", &d.pipX, 0.0f, 1.0f, "%.2f");
        ch |= UI::CleanSliderFloat("Vertical position", &d.pipY, 0.0f, 1.0f, "%.2f");
        ch |= UI::CleanSliderFloat("PiP size (% width)", &d.pipWidth, 0.12f, 0.45f, "%.2f");
        ch |= UI::CleanSliderFloat("Opacity", &d.pipOpacity, 0.30f, 1.0f, "%.2f");
        ch |= UI::CleanSliderFloat("Corner radius (px)", &d.pipCornerRadius, 0.0f, 24.0f, "%.0f");

        ImGui::Spacing();
        ch |= UI::SettingToggleRow("Crop PiP region", "Show only a minimap or HUD area of the secondary screen", &d.pipCropEnabled);
        if (d.pipCropEnabled)
        {
            ImGui::Spacing();
            ch |= UI::CleanSliderFloat("Crop Left", &d.pipCropMinX, 0.0f, 0.85f, "%.2f");
            ch |= UI::CleanSliderFloat("Crop Right", &d.pipCropMaxX, 0.15f, 1.0f, "%.2f");
            ch |= UI::CleanSliderFloat("Crop Top", &d.pipCropMinY, 0.0f, 0.85f, "%.2f");
            ch |= UI::CleanSliderFloat("Crop Bottom", &d.pipCropMaxY, 0.15f, 1.0f, "%.2f");
        }
    }
    UI::EndGlassCard();

    if (ch) config_.Save();
}

// =============================================================================
// TAB 5: GRAPHICS, LIGHTING & KOJI APPEARANCE
// =============================================================================
void AppUI::RenderTabGraphics()
{
    auto& g = config_.graphics;
    auto& l = g.lighting;
    bool ch = false;

    float halfW = (ImGui::GetContentRegionAvail().x - 18.0f) * 0.5f;

    UI::BeginGlassCard("##GfxLighting", ImVec2(halfW, 0));
    if (UI::GetFonts().title) ImGui::PushFont(UI::GetFonts().title);
    ImGui::TextColored(UI::Palette().accent, "Lighting");
    if (UI::GetFonts().title) ImGui::PopFont();
    ImGui::Spacing();

    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Ambient occlusion");
    if (UI::GetFonts().bold) ImGui::PopFont();
    const char* aoLabels[3] = {"Off", "SSAO", "MXAO"};
    int aoVal = static_cast<int>(l.aoMode);
    if (UI::SegmentedControl("##GfxAO", &aoVal, aoLabels, 3))
    {
        l.aoMode = static_cast<AOMode>(aoVal);
        ch = true;
    }
    ch |= UI::CleanSliderFloat("Occlusion distance", &l.aoDistance, 0.2f, 3.0f, "%.1f");
    ch |= UI::CleanSliderFloat("Occlusion intensity", &l.aoIntensity, 0.1f, 1.6f, "%.2f");

    ImGui::Spacing();
    ch |= UI::SettingToggleRow("Smoothed models", "Smoother versions of game models (GPU PN-Triangles)", &l.smoothedModels);
    if (l.smoothedModels)
    {
        ImGui::Spacing();
        ch |= UI::CleanSliderInt("Mesh subdivision", &l.smoothSubdivision, 2, 16, "%dx");
        ch |= UI::CleanSliderFloat("Curvature strength", &l.smoothStrength, 0.1f, 1.0f, "%.2f");
    }

    ch |= UI::SettingToggleRow("Billboard models", "Replace flat pictures with 3D models", &l.billboardModels);
    if (l.billboardModels)
    {
        ImGui::Spacing();
        ch |= UI::CleanSliderFloat("3D billboard scale", &l.billboardScale, 0.6f, 1.6f, "%.2f");
    }

    ch |= UI::SettingToggleRow("Sun shadows", "Shadows cast by the sun (2048x2048 PCF)", &l.sunShadows);
    if (l.sunShadows)
    {
        ImGui::Spacing();
        ch |= UI::CleanSliderFloat("Sun azimuth", &l.sunAzimuth, -180.0f, 180.0f, "%.0f");
        ch |= UI::CleanSliderFloat("Sun elevation", &l.sunElevation, 10.0f, 85.0f, "%.0f");
        ch |= UI::CleanSliderFloat("Shadow intensity", &l.shadowIntensity, 0.1f, 0.85f, "%.2f");
    }

    ch |= UI::SettingToggleRow("Rim light", "Light along the edges of objects", &l.rimLight);
    if (l.rimLight)
    {
        ImGui::Spacing();
        ch |= UI::CleanSliderFloat("Rim intensity", &l.rimIntensity, 0.05f, 1.2f, "%.2f");
        ch |= UI::CleanSliderFloat("Rim sharpness", &l.rimPower, 1.2f, 6.0f, "%.1f");
    }
    UI::EndGlassCard();

    ImGui::SameLine(0, 18);

    UI::BeginGlassCard("##GfxQuality", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Renderer & Post-Processing");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    ch |= UI::SettingToggleRow("Enable reDS Remaster Renderer", "Turn off for raw native DS look comparison", &g.useEnhancedRenderer);
    ImGui::Spacing();
    ch |= UI::CleanSliderInt("Internal resolution scale", &g.internalScale, 1, 8, "%dx");

    ImGui::TextUnformatted("Texture upscaling filter");
    const char* filterNames[4] = {"Nearest", "Bilinear", "xBRZ Edge", "Lanczos"};
    int tf = static_cast<int>(g.texFilter);
    if (UI::SegmentedControl("##TexFilter", &tf, filterNames, 4))
    {
        g.texFilter = static_cast<TexFilterMode>(tf);
        ch = true;
    }

    if (UI::SettingToggleRow("Anisotropic filtering (8x)", "Crisp textures at oblique angles", &g.anisotropicFiltering))
    {
        assets_.ApplyAnisotropy(g.anisotropicFiltering);
        ch = true;
    }
    ch |= UI::SettingToggleRow("60 FPS 3D interpolation", "Smooth motion interpolation for 30fps DS games", &g.frameInterpolation60);
    ch |= UI::SettingToggleRow("VSync", "Eliminate screen tearing", &g.vsync);
    ch |= UI::SettingToggleRow("Performance overlay", "Show FPS, internal resolution, and 3D stats", &g.showFpsOverlay);

    ImGui::Spacing();
    ch |= UI::SettingToggleRow("Bloom", "Soft highlight glow", &l.bloomEnabled);
    if (l.bloomEnabled)
    {
        ImGui::Spacing();
        ch |= UI::CleanSliderFloat("Bloom intensity", &l.bloomIntensity, 0.0f, 0.6f, "%.2f");
    }

    ch |= UI::CleanSliderFloat("Saturation", &l.saturation, 0.5f, 1.6f, "%.2f");
    ch |= UI::CleanSliderFloat("Contrast", &l.contrast, 0.7f, 1.4f, "%.2f");
    ch |= UI::CleanSliderFloat("Brightness", &l.brightness, 0.7f, 1.3f, "%.2f");

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Koji Appearance");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    bool dark = config_.darkTheme;
    if (UI::SettingToggleRow("Koji OLED Dark Theme", "Switch between Koji Light and deep OLED Dark", &dark))
    {
        config_.darkTheme = dark;
        UI::ApplyTheme(dark);
        ch = true;
    }

    ImGui::Spacing();
    ImGui::TextUnformatted("Cursor Colour");
    const char* cursorLabels[4] = {"Koji", "3DS Blue", "Sunset", "Mint"};
    int curPal = config_.uiCursorColor;
    if (UI::SegmentedControl("##KojiCursorColor", &curPal, cursorLabels, 4))
    {
        config_.uiCursorColor = curPal;
        UI::SetCursorPalette(curPal);
        ch = true;
    }
    UI::EndGlassCard();

    if (ch) config_.Save();
}

// =============================================================================
// TAB 6: SOUND
// =============================================================================
void AppUI::RenderTabSound()
{
    auto& s = config_.sound;
    bool ch = false;

    UI::BeginGlassCard("##SoundCard", ImVec2(580, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Audio Engine (melonDS SPU 48kHz)");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    ch |= UI::CleanSliderFloat("Master volume", &s.masterVolume, 0.0f, 1.5f, "%.2f");
    ch |= UI::SettingToggleRow("Mute audio", "Silence emulator sound output", &s.muted);

    ImGui::Spacing();
    ImGui::TextUnformatted("SPU interpolation quality");
    const char* interps[5] = {"None", "Linear", "Cosine", "Cubic", "Gaussian"};
    if (UI::SegmentedControl("##SPUInterp", &s.interpolation, interps, 5))
    {
        emulator_.ApplyAudioSettings();
        ch = true;
    }

    ch |= UI::SettingToggleRow("Microphone blow noise", "Simulate blowing into the DS mic (for Zelda / Mario games)", &s.micNoise);
    UI::EndGlassCard();

    if (ch) config_.Save();
}

// =============================================================================
// TAB 7: CONTROLS
// =============================================================================
void AppUI::RenderTabControls()
{
    auto& c = config_.controls;
    bool ch = false;
    float halfW = (ImGui::GetContentRegionAvail().x - 18.0f) * 0.5f;

    UI::BeginGlassCard("##CtrlKeys", ImVec2(halfW, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Keyboard Mapping");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::TextColored(UI::Palette().textSecondary, "Click any button and press a key to rebind. Gamepads work automatically via SDL2.");
    ImGui::Spacing();

    for (int i = 0; i < 12; ++i)
    {
        ImGui::PushID(i);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%-14s", kButtonNames[i]);
        ImGui::SameLine(180);
        const char* curName = (rebindingKeyIdx_ == i)
            ? "Press any key..."
            : SDL_GetScancodeName(static_cast<SDL_Scancode>(c.keyBindings[i]));
        if (UI::PillButton(curName, rebindingKeyIdx_ == i, ImVec2(160, 28)))
            rebindingKeyIdx_ = i;
        ImGui::PopID();
    }
    UI::EndGlassCard();

    ImGui::SameLine(0, 18);

    UI::BeginGlassCard("##CtrlModern", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Modern Controller & Stylus Features");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    ch |= UI::SettingToggleRow("Left Analog -> D-Pad", "Use modern analog stick for 8-way DS movement", &c.analogToDpad);
    ch |= UI::SettingToggleRow("Right Analog -> Free Camera", "Orbit camera smoothly when Free Camera is active", &c.rightStickFreeCam);
    ch |= UI::SettingToggleRow("Right Analog -> Virtual Stylus", "Move DS touch cursor with right stick (R3 clicks)", &c.rightStickStylus);
    ImGui::Spacing();
    ch |= UI::CleanSliderFloat("Analog deadzone", &c.analogDeadzone, 0.05f, 0.50f, "%.2f");
    ch |= UI::CleanSliderFloat("Virtual stylus speed", &c.stylusSpeed, 4.0f, 24.0f, "%.0f");

    ImGui::Separator();
    ImGui::TextColored(UI::Palette().textSecondary,
                       "Touchscreen: Left-click directly on the DS bottom screen (or PiP).\n"
                       "Free Camera (F2): Hold Right Mouse to orbit, WASD + Q/E to fly, Wheel to zoom.");
    UI::EndGlassCard();

    if (ch) config_.Save();
}

// =============================================================================
// TAB 8: CHEATS (Action Replay Engine)
// =============================================================================
void AppUI::RenderTabCheats()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded())
    {
        UI::BeginGlassCard("##CheatsEmpty", ImVec2(0, 120));
        ImGui::TextColored(pal.textSecondary, "Load a game to manage Action Replay cheats (including 60 FPS & camera codes).");
        UI::EndGlassCard();
        return;
    }

    float halfW = (ImGui::GetContentRegionAvail().x - 18.0f) * 0.5f;

    UI::BeginGlassCard("##CheatsList", ImVec2(halfW, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::Text("Active Cheats (%s)", emulator_.CurrentGameCode().c_str());
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    auto& list = emulator_.Cheats();
    if (list.empty())
    {
        ImGui::TextColored(pal.textSecondary, "No Action Replay cheats added for this title yet.");
    }
    else
    {
        for (size_t i = 0; i < list.size(); ++i)
        {
            ImGui::PushID(static_cast<int>(i));
            if (UI::SettingToggleRow(list[i].name.c_str(), list[i].description.c_str(), &list[i].enabled))
            {
                emulator_.ApplyCheats();
                emulator_.SaveCheatsForCurrentGame();
            }
            if (UI::PillButton("Remove", false, ImVec2(80, 24)))
            {
                list.erase(list.begin() + static_cast<ptrdiff_t>(i));
                emulator_.ApplyCheats();
                emulator_.SaveCheatsForCurrentGame();
                ImGui::PopID();
                break;
            }
            ImGui::Separator();
            ImGui::PopID();
        }
    }
    UI::EndGlassCard();

    ImGui::SameLine(0, 18);

    UI::BeginGlassCard("##AddCheat", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Add Action Replay Code");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##CheatName", "Cheat name (e.g. 60 FPS Patch)", newCheatName_, sizeof(newCheatName_));
    ImGui::Spacing();
    ImGui::InputTextMultiline("##CheatCode", newCheatCode_, sizeof(newCheatCode_), ImVec2(-1, 180));
    ImGui::Spacing();
    if (UI::PillButton("+ Add & Enable Cheat", true, ImVec2(180, 32)))
    {
        std::string cname = newCheatName_;
        if (cname.empty())
            cname = "Cheat #" + std::to_string(emulator_.Cheats().size() + 1);
        if (emulator_.AddCheat(cname, newCheatCode_, true))
        {
            NotifyStatus("Added Action Replay cheat!");
            newCheatName_[0] = '\0';
            newCheatCode_[0] = '\0';
        }
        else
        {
            NotifyStatus("Invalid Action Replay hex format (expected pairs of 8 hex digits)");
        }
    }
    UI::EndGlassCard();
}

// =============================================================================
// TAB 9: PACKS (KOJI koPacks CARDS - k_05.png STYLE!)
// =============================================================================
void AppUI::RenderTabPacks()
{
    const auto& pal = UI::Palette();
    ImFont* fBold = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();
    ImFont* fSmall = UI::GetFonts().small ? UI::GetFonts().small : ImGui::GetFont();
    float halfW = (ImGui::GetContentRegionAvail().x - 18.0f) * 0.56f;

    UI::BeginGlassCard("##PacksList", ImVec2(halfW, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Installed Remaster Packs");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - 98.0f);
    if (UI::PillButton("Rescan", false, ImVec2(92, 28)))
        packs_.ScanPacks(config_.packsDir);

    ImGui::Spacing();
    UI::SettingToggleRow("Auto-load matching pack on launch", "Applies per-game widescreen, PiP, lighting & assets", &config_.autoLoadRemasterPack);
    ImGui::Spacing();

    for (size_t i = 0; i < packs_.Packs().size(); ++i)
    {
        const auto& p = packs_.Packs()[i];
        bool isActive = (packs_.ActivePackId() == p.id);
        ImGui::PushID(static_cast<int>(i));

        float cardW = ImGui::GetContentRegionAvail().x;
        float cardH = 92.0f;
        ImVec2 cmin = ImGui::GetCursorScreenPos();
        ImVec2 cmax(cmin.x + cardW, cmin.y + cardH);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        ImGui::InvisibleButton("##packRowHit", ImVec2(cardW, cardH));
        bool hovered = ImGui::IsItemHovered();

        ImU32 fill = ImGui::ColorConvertFloat4ToU32(hovered ? pal.rowBgHover : pal.rowBg);
        dl->AddRectFilled(cmin, cmax, fill, 16.0f);
        if (hovered || isActive)
            UI::DrawKojiGradientBorder(dl, cmin, cmax, 16.0f, isActive ? 2.6f : 2.2f,
                                       static_cast<float>(ImGui::GetTime()), hovered);

        UI::DrawKojiIcon(dl, UI::KojiIcon::Packs, ImVec2(cmin.x + 34.0f, cmin.y + cardH * 0.5f), 34.0f, true);

        std::string head = p.title + "  [" + p.id + "]";
        dl->AddText(fBold, 16.0f, ImVec2(cmin.x + 68.0f, cmin.y + 18.0f),
                    ImGui::ColorConvertFloat4ToU32(pal.textPrimary), head.c_str());

        std::string sub = "by " + p.author + "  |  v" + p.version + " - " + p.description;
        std::string subDisp = TruncateLabel(sub, fSmall, 13.0f, cardW - 220.0f);
        dl->AddText(fSmall, 13.0f, ImVec2(cmin.x + 68.0f, cmin.y + 44.0f),
                    ImGui::ColorConvertFloat4ToU32(pal.textSecondary), subDisp.c_str());

        if (isActive)
        {
            DrawKojiBadgePill(dl, ImVec2(cmin.x + 68.0f, cmin.y + 64.0f), "Applied",
                              IM_COL32(16, 185, 129, 40),
                              pal.isDark ? IM_COL32(52, 211, 153, 255) : IM_COL32(5, 150, 105, 255));
        }

        ImGui::SetCursorScreenPos(ImVec2(cmax.x - 134.0f, cmin.y + 30.0f));
        if (UI::PillButton(isActive ? "Re-apply" : "Apply Pack", !isActive, ImVec2(118.0f, 32.0f)))
        {
            packs_.ApplyPack(p, config_, assets_);
            config_.Save();
            NotifyStatus("Applied Remaster Pack: " + p.title);
        }

        ImGui::SetCursorScreenPos(ImVec2(cmin.x, cmax.y + 12.0f));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        ImGui::PopID();
    }
    UI::EndGlassCard();

    ImGui::SameLine(0, 18);

    UI::BeginGlassCard("##PackCreate", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Create / Save Pack from Current Settings");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    if (!emulator_.IsLoaded())
    {
        ImGui::TextColored(pal.textSecondary, "Load a game to save its Display, Lighting & Asset profile as a shareable Remaster Pack.");
    }
    else
    {
        if (lastPackGameCode_ != emulator_.CurrentGameCode() || packTitleBuf_[0] == '\0')
        {
            lastPackGameCode_ = emulator_.CurrentGameCode();
            std::snprintf(packTitleBuf_, sizeof(packTitleBuf_), "%s Remastered", emulator_.CurrentGameTitle().c_str());
        }

        ImGui::TextColored(pal.textSecondary, "Game ID: %s", emulator_.CurrentGameCode().c_str());
        ImGui::Spacing();
        ImGui::PushFont(fSmall);
        ImGui::TextColored(pal.textSecondary, "Pack Title");
        ImGui::PopFont();
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##PackTitle", packTitleBuf_, sizeof(packTitleBuf_));
        ImGui::Spacing();
        ImGui::PushFont(fSmall);
        ImGui::TextColored(pal.textSecondary, "Author");
        ImGui::PopFont();
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##PackAuthor", packAuthorBuf_, sizeof(packAuthorBuf_));
        ImGui::Spacing();
        ImGui::PushFont(fSmall);
        ImGui::TextColored(pal.textSecondary, "Description");
        ImGui::PopFont();
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##PackDesc", packDescBuf_, sizeof(packDescBuf_));
        ImGui::Spacing();
        if (UI::PillButton("Save Remaster Pack", true, ImVec2(180, 34)))
        {
            if (packs_.SavePackFromCurrentConfig(config_.packsDir,
                                                 emulator_.CurrentGameCode(),
                                                 packTitleBuf_, packAuthorBuf_, packDescBuf_, config_, &assets_))
            {
                NotifyStatus("Saved pack to packs/" + emulator_.CurrentGameCode() + "/pack.json");
            }
        }
    }
    UI::EndGlassCard();
}

// =============================================================================
// TAB 10: ASSETS (Live Texture & 3D Mesh Inspector / Dumper / HD Replacer)
// =============================================================================
void AppUI::RenderTabAssets()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded() || !emulator_.GetNDS())
    {
        UI::BeginGlassCard("##AssetsEmpty", ImVec2(0, 120));
        ImGui::TextColored(pal.textSecondary, "Load a 3D game to inspect live VRAM textures, dump assets, and hot-swap HD textures or 3D models (.obj/.glb).");
        UI::EndGlassCard();
        return;
    }

    if (UI::PillButton("Dump All Active Textures (PNG)", true, ImVec2(240, 32)))
    {
        std::string outDir = (std::filesystem::path(config_.dumpsDir) / emulator_.CurrentGameCode() / "textures").string();
        if (assets_.DumpAllActiveTextures(emulator_.GetNDS()->GPU, outDir))
            NotifyStatus("Dumped active textures to " + outDir);
        else
            NotifyStatus("No active 3D textures to dump yet");
    }

    ImGui::Spacing();
    float halfW = (ImGui::GetContentRegionAvail().x - 18.0f) * 0.58f;

    UI::BeginGlassCard("##AssetsTextures", ImVec2(halfW, 0));
    auto textures = assets_.GetActiveTextures();
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::Text("Live 3D Textures (%zu)", textures.size());
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    const char* bbNames[5] = {"Auto", "3D Bush", "3D Grass", "3D Tree", "Flat"};
    for (size_t i = 0; i < textures.size() && i < 120; ++i)
    {
        const auto& t = textures[i];
        std::string hex = AssetManager::HashToHex(t.hash);
        ImGui::PushID(static_cast<int>(i));

        if (t.glTexId)
            ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(t.glTexId)), ImVec2(48, 48));
        else
            ImGui::Dummy(ImVec2(48, 48));

        ImGui::SameLine(0, 12);
        ImGui::BeginGroup();
        ImGui::Text("%s  (%dx%d)%s", hex.c_str(), t.width, t.height, t.isReplaced ? "  [HD]" : "");
        if (UI::PillButton("Dump PNG", false, ImVec2(88, 24)))
        {
            std::string path = (std::filesystem::path(config_.dumpsDir) / emulator_.CurrentGameCode() / "textures" / (hex + ".png")).string();
            if (assets_.DumpTexturePNG(emulator_.GetNDS()->GPU, t.hash, path))
                NotifyStatus("Dumped " + hex + ".png");
        }
        ImGui::SameLine(0, 6);
        if (UI::PillButton("Replace HD...", true, ImVec2(106, 24)))
        {
            std::string img = OpenFileDialog("Select Replacement HD Texture", "Images (*.png;*.jpg)|*.png;*.jpg");
            if (!img.empty() && assets_.RegisterTextureOverride(t.hash, img))
                NotifyStatus("Replaced texture " + hex);
        }
        ImGui::SameLine(0, 8);
        ImGui::SetNextItemWidth(92);
        int curBB = static_cast<int>(t.billboardRule);
        if (ImGui::Combo("##bb", &curBB, bbNames, 5))
            assets_.SetBillboardRule(t.hash, static_cast<BillboardStyle>(curBB));
        ImGui::EndGroup();

        ImGui::Separator();
        ImGui::PopID();
    }
    UI::EndGlassCard();

    ImGui::SameLine(0, 18);

    UI::BeginGlassCard("##AssetsMeshes", ImVec2(0, 0));
    auto groups = assets_.GetActiveMeshGroups();
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::Text("Live 3D Mesh Groups (%zu)", groups.size());
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::TextColored(pal.textSecondary, "Export any DS 3D draw group to .obj or hot-swap with a custom .obj / .glb model.");
    ImGui::Spacing();

    const auto& curPolys = GeometryCapture::Instance().CurrentFrame().polygons;
    for (size_t i = 0; i < groups.size() && i < 80; ++i)
    {
        const auto& m = groups[i];
        std::string hex = AssetManager::HashToHex(m.meshHash);
        ImGui::PushID(static_cast<int>(i) + 10000);

        ImGui::Text("%s  (%u polys)%s", hex.c_str(), m.polyCount, m.isReplaced ? "  [3D Override]" : "");
        if (UI::PillButton("Dump .obj", false, ImVec2(88, 24)))
        {
            std::string path = (std::filesystem::path(config_.dumpsDir) / emulator_.CurrentGameCode() / "models" / (hex + ".obj")).string();
            if (assets_.DumpMeshGroupOBJ(m.meshHash, curPolys, path))
                NotifyStatus("Exported mesh to " + path);
        }
        ImGui::SameLine(0, 8);
        if (UI::PillButton("Replace .obj/.glb...", true, ImVec2(146, 24)))
        {
            std::string model = OpenFileDialog("Select Replacement 3D Model", "3D Models (*.glb;*.gltf;*.obj)|*.glb;*.gltf;*.obj");
            if (!model.empty() && assets_.RegisterModelOverride(m.meshHash, model))
                NotifyStatus("Replaced 3D mesh group " + hex);
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    UI::EndGlassCard();
}

} // namespace reDS
