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
#include <filesystem>

namespace reDS
{

namespace
{
constexpr float kLightingDrawerWidth = 356.0f;
constexpr float kReplayBarHeight = 112.0f;

const char* kTabNames[11] = {
    "Games", "States", "Clips", "Display", "Graphics",
    "Sound", "Controls", "Cheats", "Packs", "Assets", "System"
};

const char* kButtonNames[12] = {
    "A", "B", "Select", "Start", "D-Pad Right", "D-Pad Left",
    "D-Pad Up", "D-Pad Down", "R Shoulder", "L Shoulder", "X", "Y"
};

std::string FormatClipTime(uint32_t frames)
{
    double sec = static_cast<double>(frames) / 60.0;
    int mins = static_cast<int>(sec) / 60;
    double rem = sec - mins * 60.0;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d:%05.2f", mins, rem);
    return buf;
}

std::string TruncateText(const std::string& text, ImFont* font, float fontSize, float maxW)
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

void DrawChipPill(ImDrawList* dl, ImVec2 pos, const char* text, ImU32 bgCol, ImU32 txtCol, float h = 20.0f)
{
    ImFont* f = UI::GetFonts().small ? UI::GetFonts().small : ImGui::GetFont();
    float fs = 11.5f;
    ImVec2 ts = f->CalcTextSizeA(fs, 300.0f, 0.0f, text);
    float w = ts.x + 14.0f;
    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), bgCol, 6.0f);
    dl->AddText(f, fs, ImVec2(pos.x + 7.0f, pos.y + (h - ts.y) * 0.5f), txtCol, text);
}

float MeasureChipPill(const char* text)
{
    ImFont* f = UI::GetFonts().small ? UI::GetFonts().small : ImGui::GetFont();
    return f->CalcTextSizeA(11.5f, 300.0f, 0.0f, text).x + 14.0f;
}

bool DrawBottomActionButton(const char* label, ImVec2 pos, float h, bool enabled, bool darkMode)
{
    ImFont* f = UI::GetFonts().regular ? UI::GetFonts().regular : ImGui::GetFont();
    ImVec2 ts = f->CalcTextSizeA(13.5f, 400.0f, 0.0f, label);
    float w = ts.x + 28.0f;
    ImVec2 maxP(pos.x + w, pos.y + h);

    ImGui::SetCursorScreenPos(pos);
    ImGui::PushID(label);
    bool clicked = false;
    bool hovered = false;
    if (enabled)
    {
        clicked = ImGui::InvisibleButton("##bact", ImVec2(w, h));
        hovered = ImGui::IsItemHovered();
    }
    else
    {
        ImGui::Dummy(ImVec2(w, h));
    }
    ImGui::PopID();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 fill = darkMode
        ? (hovered ? IM_COL32(34, 41, 56, 255) : IM_COL32(23, 27, 36, 255))
        : (hovered ? IM_COL32(243, 244, 246, 255) : IM_COL32(255, 255, 255, 255));
    ImU32 border = darkMode ? IM_COL32(50, 60, 80, 255) : IM_COL32(209, 213, 219, 255);
    ImU32 txt = enabled
        ? (darkMode ? IM_COL32(241, 245, 249, 255) : IM_COL32(31, 41, 55, 255))
        : (darkMode ? IM_COL32(100, 116, 139, 180) : IM_COL32(156, 163, 175, 220));

    if (!darkMode)
        dl->AddRectFilled(ImVec2(pos.x, pos.y + 1.5f), ImVec2(maxP.x, maxP.y + 1.5f),
                          IM_COL32(15, 23, 42, 10), 7.0f);
    dl->AddRectFilled(pos, maxP, fill, 7.0f);
    dl->AddRect(pos, maxP, border, 7.0f, 0, 1.0f);
    dl->AddText(f, 13.5f, ImVec2(pos.x + (w - ts.x) * 0.5f, pos.y + (h - ts.y) * 0.5f), txt, label);
    return clicked;
}

float MeasureBottomActionButton(const char* label)
{
    ImFont* f = UI::GetFonts().regular ? UI::GetFonts().regular : ImGui::GetFont();
    return f->CalcTextSizeA(13.5f, 400.0f, 0.0f, label).x + 28.0f;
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
}

void AppUI::NotifyStatus(const std::string& msg)
{
    toastMsg_ = msg;
    toastExpireTime_ = ImGui::GetTime() + 3.2;
}

void AppUI::StopActiveGame()
{
    if (!emulator_.IsLoaded()) return;
    if (config_.saveResumeOnExit) emulator_.SaveQuickSlot(0);
    clips_.StopPlayback();
    emulator_.UnloadROM();
    lightingDrawerOpen_ = false;
    activeTab_ = MainTab::Games;
    menuOpen_ = true;
    NotifyStatus("Stopped game");
}

const GameEntry* AppUI::GetHeaderGameEntry() const
{
    const auto& games = library_.Games();
    if (emulator_.IsLoaded())
    {
        for (const auto& g : games)
        {
            if (g.romPath == emulator_.CurrentRomPath() || g.gameCode == emulator_.CurrentGameCode())
                return &g;
        }
    }
    if (!games.empty())
    {
        int idx = std::clamp(selectedGameIdx_, 0, static_cast<int>(games.size()) - 1);
        return &games[idx];
    }
    return nullptr;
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
    outY = 0.0f;
    outW = static_cast<float>(windowW);
    outH = static_cast<float>(windowH);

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
    return menuOpen_ || showRomInfoPopup_ || ImGui::GetIO().WantCaptureMouse;
}

void AppUI::Render(int windowW, int windowH)
{
    if (!emulator_.IsLoaded())
        menuOpen_ = true;

    if (menuOpen_)
    {
        RenderFloatingShell(windowW, windowH);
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

    if (showRomInfoPopup_)
        RenderRomInfoPopup();

    RenderToast(windowW, windowH);
}

// =============================================================================
// EXACT 3-TIER FLOATING reDS SHELL MATCHING REFERENCE SCREENSHOT!
//   Tier 1: White Header Card (icon, italic blue title, publisher, USA DS MB Rev, Game ID Maker, X)
//   Tier 2: Frosted Perforated Dotted Ribbon (game shows through circular holes!)
//   Tier 3: Main White Rounded Panel (11-tab strip + clean body + bottom action bar)
// =============================================================================
void AppUI::RenderFloatingShell(int windowW, int windowH)
{
    const auto& pal = UI::Palette();
    const float winW = static_cast<float>(windowW);
    const float winH = static_cast<float>(windowH);

    const float marginX = 18.0f;
    const float marginY = 14.0f;
    const float headerH = 66.0f;
    const float ribbonH = 22.0f;
    const float tabBarH = 48.0f;

    const ImVec2 hMin(marginX, marginY);
    const ImVec2 hMax(winW - marginX, marginY + headerH);
    const ImVec2 rMin(marginX, hMax.y);
    const ImVec2 rMax(winW - marginX, hMax.y + ribbonH);
    const ImVec2 pMin(marginX, rMax.y);
    const ImVec2 pMax(winW - marginX, winH - marginY);
    const float panelW = pMax.x - pMin.x;
    const float panelH = pMax.y - pMin.y;

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(winW, winH));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoBackground;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));

    if (ImGui::Begin("##reDSFloatingShell", nullptr, flags))
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* fTitleIt = UI::GetFonts().titleItalic ? UI::GetFonts().titleItalic : ImGui::GetFont();
        ImFont* fReg = UI::GetFonts().regular ? UI::GetFonts().regular : ImGui::GetFont();
        ImFont* fBold = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();
        ImFont* fSmall = UI::GetFonts().small ? UI::GetFonts().small : ImGui::GetFont();

        // Subtle dimmed backdrop behind floating cards (game shows softly through perforated ribbon!)
        if (emulator_.IsLoaded())
            dl->AddRectFilled(ImVec2(0, 0), ImVec2(winW, winH),
                              pal.isDark ? IM_COL32(6, 9, 15, 165) : IM_COL32(15, 23, 42, 62));
        else
            dl->AddRectFilled(ImVec2(0, 0), ImVec2(winW, winH),
                              ImGui::ColorConvertFloat4ToU32(pal.bgCanvas));

        const ImU32 cardFill = ImGui::ColorConvertFloat4ToU32(pal.cardBg);
        const ImU32 cardBorder = ImGui::ColorConvertFloat4ToU32(pal.border);
        const ImU32 accentCol = ImGui::ColorConvertFloat4ToU32(pal.accent);
        const ImU32 textMain = ImGui::ColorConvertFloat4ToU32(pal.textPrimary);
        const ImU32 textMuted = ImGui::ColorConvertFloat4ToU32(pal.textSecondary);

        // --- TIER 1: FLOATING TOP HEADER CARD ---
        UI::DrawSoftCardShadow(dl, hMin, hMax, 16.0f, pal.isDark, true);
        dl->AddRectFilled(hMin, hMax, cardFill, 16.0f);
        dl->AddRect(hMin, hMax, cardBorder, 16.0f, 0, 1.0f);

        const GameEntry* hdrGame = GetHeaderGameEntry();

        // Left game icon tile (46x46 rounded square with hairline border)
        ImVec2 icMin(hMin.x + 16.0f, hMin.y + 10.0f);
        ImVec2 icMax(icMin.x + 46.0f, icMin.y + 46.0f);
        dl->AddRectFilled(ImVec2(icMin.x, icMin.y + 1.5f), ImVec2(icMax.x, icMax.y + 1.5f),
                          IM_COL32(15, 23, 42, pal.isDark ? 90 : 16), 10.0f);
        dl->AddRectFilled(icMin, icMax, pal.isDark ? IM_COL32(28, 34, 48, 255) : IM_COL32(255, 255, 255, 255), 10.0f);
        dl->AddRect(icMin, icMax, cardBorder, 10.0f, 0, 1.0f);
        if (hdrGame && hdrGame->iconTexId)
        {
            dl->AddImageRounded(static_cast<ImTextureID>(static_cast<intptr_t>(hdrGame->iconTexId)),
                                ImVec2(icMin.x + 5.0f, icMin.y + 5.0f),
                                ImVec2(icMax.x - 5.0f, icMax.y - 5.0f),
                                ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 255), 6.0f);
        }
        else
        {
            UI::DrawTabLineIcon(dl, 0, ImVec2((icMin.x + icMax.x) * 0.5f, (icMin.y + icMax.y) * 0.5f),
                                24.0f, accentCol);
        }

        // Bold Italic Blue Title + Publisher underneath
        std::string hdrTitle = hdrGame ? hdrGame->title
                             : (emulator_.IsLoaded() ? emulator_.CurrentGameTitle() : "reDS");
        std::string hdrPub = hdrGame ? hdrGame->publisher : "Remastered Nintendo DS";
        float titleMaxW = std::max(220.0f, (hMax.x - hMin.x) - 410.0f);
        hdrTitle = TruncateText(hdrTitle, fTitleIt, 24.0f, titleMaxW);
        dl->AddText(fTitleIt, 24.0f, ImVec2(hMin.x + 76.0f, hMin.y + 11.0f), accentCol, hdrTitle.c_str());
        dl->AddText(fSmall, 12.5f, ImVec2(hMin.x + 76.0f, hMin.y + 40.0f), textMuted, hdrPub.c_str());

        // Right thin 'X' close button (resumes game if loaded)
        const float closeSz = 30.0f;
        ImVec2 closeMin(hMax.x - 16.0f - closeSz, hMin.y + (headerH - closeSz) * 0.5f);
        ImGui::SetCursorScreenPos(closeMin);
        bool closeClicked = ImGui::InvisibleButton("##headerClose", ImVec2(closeSz, closeSz));
        bool closeHov = ImGui::IsItemHovered();
        if (closeHov)
            dl->AddRectFilled(closeMin, ImVec2(closeMin.x + closeSz, closeMin.y + closeSz),
                              pal.isDark ? IM_COL32(45, 55, 72, 200) : IM_COL32(243, 244, 246, 255), 8.0f);
        ImVec2 xc(closeMin.x + closeSz * 0.5f, closeMin.y + closeSz * 0.5f);
        ImU32 xcol = pal.isDark ? IM_COL32(226, 232, 240, 255) : IM_COL32(55, 65, 81, 255);
        dl->AddLine(ImVec2(xc.x - 6.5f, xc.y - 6.5f), ImVec2(xc.x + 6.5f, xc.y + 6.5f), xcol, 1.5f);
        dl->AddLine(ImVec2(xc.x + 6.5f, xc.y - 6.5f), ImVec2(xc.x - 6.5f, xc.y + 6.5f), xcol, 1.5f);
        if (closeClicked && emulator_.IsLoaded())
            menuOpen_ = false;

        // Right-aligned 2-line metadata block left of 'X'
        char metaLine1[96]{};
        char metaLine2[96]{};
        if (hdrGame)
        {
            std::snprintf(metaLine1, sizeof(metaLine1), "%s   %s   %u MB   Rev %u",
                          hdrGame->region.c_str(), hdrGame->platform.c_str(),
                          hdrGame->sizeMB, static_cast<unsigned>(hdrGame->romRevision));
            std::snprintf(metaLine2, sizeof(metaLine2), "Game ID %s   Maker %s",
                          hdrGame->gameCode.c_str(), hdrGame->makerCode.c_str());
        }
        else if (emulator_.IsLoaded())
        {
            uint32_t mb = std::max<uint32_t>(1u, static_cast<uint32_t>((emulator_.CurrentRomSize() + 524288ULL) / (1024ULL * 1024ULL)));
            std::snprintf(metaLine1, sizeof(metaLine1), "%s   %u MB   Rev %u",
                          (emulator_.CurrentUnitCode() & 0x02) ? "DSi" : "DS", mb,
                          static_cast<unsigned>(emulator_.CurrentRomRevision()));
            std::snprintf(metaLine2, sizeof(metaLine2), "Game ID %s   Maker %s",
                          emulator_.CurrentGameCode().c_str(), emulator_.CurrentMakerCode().c_str());
        }
        else
        {
            std::snprintf(metaLine1, sizeof(metaLine1), "melonDS 1.1   OpenGL 4.3");
            std::snprintf(metaLine2, sizeof(metaLine2), "Widescreen 3D Remaster");
        }
        float metaRightX = closeMin.x - 16.0f;
        ImVec2 m1Sz = fSmall->CalcTextSizeA(12.5f, 400.0f, 0.0f, metaLine1);
        ImVec2 m2Sz = fSmall->CalcTextSizeA(11.5f, 400.0f, 0.0f, metaLine2);
        dl->AddText(fSmall, 12.5f, ImVec2(metaRightX - m1Sz.x, hMin.y + 17.0f),
                    pal.isDark ? IM_COL32(226, 232, 240, 255) : IM_COL32(55, 65, 81, 255), metaLine1);
        dl->AddText(fSmall, 11.5f, ImVec2(metaRightX - m2Sz.x, hMin.y + 37.0f),
                    pal.isDark ? IM_COL32(148, 163, 184, 255) : IM_COL32(156, 163, 175, 255), metaLine2);

        // --- TIER 2: PERFORATED DOTTED DIVIDER RIBBON ---
        UI::DrawPerforatedRibbon(dl, rMin, rMax, pal.isDark);

        // --- TIER 3: MAIN ROUNDED WHITE BODY PANEL ---
        UI::DrawSoftCardShadow(dl, pMin, pMax, 16.0f, pal.isDark, true);
        dl->AddRectFilled(pMin, pMax, cardFill, 16.0f);
        dl->AddRect(pMin, pMax, cardBorder, 16.0f, 0, 1.0f);

        // 11-Tab Strip across the top inside Main Panel
        dl->AddLine(ImVec2(pMin.x, pMin.y + tabBarH), ImVec2(pMax.x, pMin.y + tabBarH), cardBorder, 1.0f);

        float tabX = pMin.x + 12.0f;
        const float tabH = 34.0f;
        const float tabY = pMin.y + (tabBarH - tabH) * 0.5f;
        const float tabGap = 4.0f;
        float maxTabsEnd = pMax.x - 12.0f;

        for (int i = 0; i < 11; ++i)
        {
            bool active = (static_cast<int>(activeTab_) == i);
            ImFont* lf = active ? fBold : fReg;
            ImVec2 ts = lf->CalcTextSizeA(13.5f, 200.0f, 0.0f, kTabNames[i]);
            float tw = 24.0f + ts.x + 22.0f;
            if (tabX + tw > maxTabsEnd) tw = std::max(60.0f, maxTabsEnd - tabX);

            ImVec2 tmin(tabX, tabY);
            ImVec2 tmax(tabX + tw, tabY + tabH);
            ImGui::SetCursorScreenPos(tmin);
            ImGui::PushID(i);
            bool clicked = ImGui::InvisibleButton("##hudTab", ImVec2(tw, tabH));
            bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();

            if (active)
            {
                ImU32 actBg = pal.isDark ? IM_COL32(30, 58, 138, 65) : IM_COL32(239, 246, 255, 255);
                dl->AddRectFilled(tmin, tmax, actBg, 9.0f);
                dl->AddRect(tmin, tmax, accentCol, 9.0f, 0, 1.5f);
            }
            else if (hovered)
            {
                dl->AddRectFilled(tmin, tmax, ImGui::ColorConvertFloat4ToU32(pal.rowBg), 9.0f);
            }

            ImU32 icCol = active ? accentCol : textMuted;
            ImU32 txCol = active ? textMain : (hovered ? textMain : textMuted);
            UI::DrawTabLineIcon(dl, i, ImVec2(tmin.x + 17.0f, tmin.y + tabH * 0.5f), 15.0f, icCol);
            dl->AddText(lf, 13.5f, ImVec2(tmin.x + 30.0f, tmin.y + (tabH - ts.y) * 0.5f), txCol, kTabNames[i]);

            if (clicked)
            {
                activeTab_ = static_cast<MainTab>(i);
                if (activeTab_ == MainTab::States) emulator_.RefreshSavedStates();
                if (activeTab_ == MainTab::Clips) clips_.ScanClips(config_.clipsDir, emulator_.CurrentGameCode());
                if (activeTab_ == MainTab::Packs) packs_.ScanPacks(config_.packsDir);
            }
            tabX += tw + tabGap;
        }

        // Inner Body Child Window (clean padding & scrolling for non-Games tabs)
        const float bodyX = pMin.x + 18.0f;
        const float bodyY = pMin.y + tabBarH + 14.0f;
        const float bodyW = panelW - 36.0f;
        const float bodyH = panelH - tabBarH - 28.0f;

        ImGui::SetCursorScreenPos(ImVec2(bodyX, bodyY));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGuiWindowFlags childFlags = (activeTab_ == MainTab::Games)
            ? (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
            : ImGuiWindowFlags_None;

        if (ImGui::BeginChild("##reDSBodyArea", ImVec2(bodyW, bodyH), false, childFlags))
        {
            switch (activeTab_)
            {
            case MainTab::Games:    RenderTabGames(bodyW, bodyH); break;
            case MainTab::States:   RenderTabStates(); break;
            case MainTab::Clips:    RenderTabClips(); break;
            case MainTab::Display:  RenderTabDisplay(); break;
            case MainTab::Graphics: RenderTabGraphics(); break;
            case MainTab::Sound:    RenderTabSound(); break;
            case MainTab::Controls: RenderTabControls(); break;
            case MainTab::Cheats:   RenderTabCheats(); break;
            case MainTab::Packs:    RenderTabPacks(); break;
            case MainTab::Assets:   RenderTabAssets(); break;
            case MainTab::System:   RenderTabSystem(); break;
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// =============================================================================
// TAB 0: GAMES — EXACT MATCH TO REFERENCE SCREENSHOT!
// Centered white vertical game cards + Running / Play + 6 bottom action buttons
// =============================================================================
void AppUI::RenderTabGames(float bodyW, float bodyH)
{
    const auto& pal = UI::Palette();
    const auto& games = library_.Games();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* fBold = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();
    ImFont* fSmall = UI::GetFonts().small ? UI::GetFonts().small : ImGui::GetFont();
    ImFont* fReg = UI::GetFonts().regular ? UI::GetFonts().regular : ImGui::GetFont();

    ImVec2 origin = ImGui::GetCursorScreenPos();
    const float bottomBarH = 34.0f;
    const float cardsAreaH = std::max(280.0f, bodyH - bottomBarH - 18.0f);

    if (games.empty())
    {
        std::string msg = "No Nintendo DS ROMs loaded yet.";
        std::string sub = "Click 'Open ROM...' below, add a folder in System, or drag-and-drop a .nds file.";
        ImVec2 ms = fBold->CalcTextSizeA(18.0f, 600.0f, 0.0f, msg.c_str());
        ImVec2 ss = fReg->CalcTextSizeA(14.0f, 800.0f, 0.0f, sub.c_str());
        float cx = origin.x + bodyW * 0.5f;
        float cy = origin.y + cardsAreaH * 0.48f;
        dl->AddText(fBold, 18.0f, ImVec2(cx - ms.x * 0.5f, cy - 16.0f),
                    ImGui::ColorConvertFloat4ToU32(pal.textPrimary), msg.c_str());
        dl->AddText(fReg, 14.0f, ImVec2(cx - ss.x * 0.5f, cy + 12.0f),
                    ImGui::ColorConvertFloat4ToU32(pal.textSecondary), sub.c_str());
    }
    else
    {
        const float cardW = 222.0f;
        const float cardH = 292.0f;
        const float cardGap = 20.0f;
        int maxCols = std::max(1, static_cast<int>((bodyW + cardGap) / (cardW + cardGap)));
        int count = static_cast<int>(games.size());
        int cols = std::min(count, maxCols);
        int rows = (count + cols - 1) / cols;

        float totalGridH = rows * cardH + (rows - 1) * cardGap;
        float startY = origin.y + std::max(10.0f, (cardsAreaH - totalGridH) * 0.45f);

        for (int i = 0; i < count; ++i)
        {
            int r = i / cols;
            int c = i % cols;
            int itemsInRow = (r == rows - 1) ? (count - r * cols) : cols;
            float rowW = itemsInRow * cardW + (itemsInRow - 1) * cardGap;
            float startX = origin.x + (bodyW - rowW) * 0.5f;

            ImVec2 cmin(startX + c * (cardW + cardGap), startY + r * (cardH + cardGap));
            ImVec2 cmax(cmin.x + cardW, cmin.y + cardH);
            const auto& g = games[i];
            bool isRunning = emulator_.IsLoaded() &&
                             (emulator_.CurrentRomPath() == g.romPath || emulator_.CurrentGameCode() == g.gameCode);

            ImGui::SetCursorScreenPos(cmin);
            ImGui::PushID(i);
            ImGui::SetNextItemAllowOverlap();
            bool cardClicked = ImGui::InvisibleButton("##gameCardHit", ImVec2(cardW, cardH));
            bool cardHovered = ImGui::IsItemHovered();
            bool cardDblClicked = cardHovered && ImGui::IsMouseDoubleClicked(0);
            ImGui::PopID();

            // Card container with crisp border (1.6px solid blue for Running, hairline gray for others!)
            UI::DrawSoftCardShadow(dl, cmin, cmax, 12.0f, pal.isDark, isRunning);
            ImU32 cFill = ImGui::ColorConvertFloat4ToU32(cardHovered && !isRunning ? pal.cardBgHover : pal.cardBg);
            ImU32 cBorder = isRunning ? ImGui::ColorConvertFloat4ToU32(pal.accent)
                                      : ImGui::ColorConvertFloat4ToU32(pal.border);
            dl->AddRectFilled(cmin, cmax, cFill, 12.0f);
            dl->AddRect(cmin, cmax, cBorder, 12.0f, 0, isRunning ? 1.8f : 1.0f);

            const float centerX = (cmin.x + cmax.x) * 0.5f;

            // 1. Centered rounded white icon container (94x94)
            ImVec2 iMin(centerX - 47.0f, cmin.y + 24.0f);
            ImVec2 iMax(centerX + 47.0f, cmin.y + 118.0f);
            if (!pal.isDark)
                dl->AddRectFilled(ImVec2(iMin.x, iMin.y + 2.0f), ImVec2(iMax.x, iMax.y + 2.0f),
                                  IM_COL32(15, 23, 42, 12), 12.0f);
            dl->AddRectFilled(iMin, iMax, pal.isDark ? IM_COL32(28, 34, 48, 255) : IM_COL32(255, 255, 255, 255), 12.0f);
            dl->AddRect(iMin, iMax, ImGui::ColorConvertFloat4ToU32(pal.border), 12.0f, 0, 1.0f);

            if (g.iconTexId)
            {
                dl->AddImageRounded(static_cast<ImTextureID>(static_cast<intptr_t>(g.iconTexId)),
                                    ImVec2(iMin.x + 10.0f, iMin.y + 10.0f),
                                    ImVec2(iMax.x - 10.0f, iMax.y - 10.0f),
                                    ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 255), 8.0f);
            }
            else
            {
                UI::DrawTabLineIcon(dl, 0, ImVec2(centerX, (iMin.y + iMax.y) * 0.5f), 36.0f,
                                    ImGui::ColorConvertFloat4ToU32(pal.accent));
            }

            // 2. Small gray series prefix (e.g. "The Legend of Zelda:")
            if (!g.seriesPrefix.empty())
            {
                std::string pref = TruncateText(g.seriesPrefix, fSmall, 12.0f, cardW - 24.0f);
                ImVec2 ps = fSmall->CalcTextSizeA(12.0f, cardW, 0.0f, pref.c_str());
                dl->AddText(fSmall, 12.0f, ImVec2(centerX - ps.x * 0.5f, cmin.y + 134.0f),
                            ImGui::ColorConvertFloat4ToU32(pal.textSecondary), pref.c_str());
            }

            // 3. Bold dark main title (e.g. "Phantom Hourglass")
            std::string mainT = TruncateText(g.mainTitle, fBold, 16.0f, cardW - 22.0f);
            ImVec2 ms = fBold->CalcTextSizeA(16.0f, cardW, 0.0f, mainT.c_str());
            float titleY = g.seriesPrefix.empty() ? (cmin.y + 144.0f) : (cmin.y + 152.0f);
            dl->AddText(fBold, 16.0f, ImVec2(centerX - ms.x * 0.5f, titleY),
                        ImGui::ColorConvertFloat4ToU32(pal.textPrimary), mainT.c_str());

            // 4. Centered metadata chip pills: [USA]  [Rev N]  [64 MB]
            char szBuf[24];
            std::snprintf(szBuf, sizeof(szBuf), "%u MB", g.sizeMB);
            char revBuf[24]{};
            bool showRev = (g.romRevision > 0);
            if (showRev) std::snprintf(revBuf, sizeof(revBuf), "Rev %u", static_cast<unsigned>(g.romRevision));

            float chipGap = 6.0f;
            float wReg = MeasureChipPill(g.region.c_str());
            float wRev = showRev ? MeasureChipPill(revBuf) : 0.0f;
            float wSz = MeasureChipPill(szBuf);
            float totalChipW = wReg + (showRev ? (chipGap + wRev) : 0.0f) + chipGap + wSz;
            float cx = centerX - totalChipW * 0.5f;
            float cy = cmin.y + 183.0f;
            ImU32 chipBg = pal.isDark ? IM_COL32(36, 44, 60, 255) : IM_COL32(241, 245, 249, 255);
            ImU32 chipTx = pal.isDark ? IM_COL32(203, 213, 225, 255) : IM_COL32(71, 85, 105, 255);
            DrawChipPill(dl, ImVec2(cx, cy), g.region.c_str(), chipBg, chipTx);
            cx += wReg + chipGap;
            if (showRev)
            {
                DrawChipPill(dl, ImVec2(cx, cy), revBuf, chipBg, chipTx);
                cx += wRev + chipGap;
            }
            DrawChipPill(dl, ImVec2(cx, cy), szBuf, chipBg, chipTx);

            // 5. Small muted line: Nintendo · AZEE
            std::string pubCode = g.publisher + "   " + g.gameCode;
            ImVec2 pcs = fSmall->CalcTextSizeA(11.0f, cardW - 16.0f, 0.0f, pubCode.c_str());
            float pubX = centerX - pcs.x * 0.5f;
            dl->AddText(fSmall, 11.0f, ImVec2(pubX, cmin.y + 211.0f),
                        pal.isDark ? IM_COL32(120, 134, 158, 255) : IM_COL32(156, 163, 175, 255),
                        g.publisher.c_str());
            ImVec2 pubOnly = fSmall->CalcTextSizeA(11.0f, cardW, 0.0f, g.publisher.c_str());
            dl->AddCircleFilled(ImVec2(pubX + pubOnly.x + 6.5f, cmin.y + 218.0f), 1.4f,
                                pal.isDark ? IM_COL32(120, 134, 158, 255) : IM_COL32(156, 163, 175, 255));
            dl->AddText(fSmall, 11.0f, ImVec2(pubX + pubOnly.x + 13.0f, cmin.y + 211.0f),
                        pal.isDark ? IM_COL32(120, 134, 158, 255) : IM_COL32(156, 163, 175, 255),
                        g.gameCode.c_str());

            // 6. Bottom Running / Play button
            if (isRunning)
            {
                float bw = 88.0f, bh = 28.0f;
                ImVec2 bmin(centerX - bw * 0.5f, cmin.y + 241.0f);
                ImVec2 bmax(centerX + bw * 0.5f, bmin.y + bh);
                ImU32 rBg = pal.isDark ? IM_COL32(30, 58, 138, 110) : IM_COL32(239, 246, 255, 255);
                ImU32 rTx = pal.isDark ? IM_COL32(96, 165, 250, 255) : IM_COL32(37, 99, 235, 255);
                dl->AddRectFilled(bmin, bmax, rBg, 7.0f);
                ImVec2 rs = fBold->CalcTextSizeA(12.5f, 200.0f, 0.0f, "Running");
                dl->AddText(fBold, 12.5f, ImVec2(centerX - rs.x * 0.5f, bmin.y + (bh - rs.y) * 0.5f), rTx, "Running");

                if (cardClicked)
                {
                    selectedGameIdx_ = i;
                    menuOpen_ = false;
                }
            }
            else
            {
                float bw = 114.0f, bh = 31.0f;
                ImVec2 bmin(centerX - bw * 0.5f, cmin.y + 239.0f);
                ImVec2 bmax(centerX + bw * 0.5f, bmin.y + bh);
                ImGui::SetCursorScreenPos(bmin);
                ImGui::PushID(i + 10000);
                bool playClicked = ImGui::InvisibleButton("##playBtn", ImVec2(bw, bh));
                bool playHov = ImGui::IsItemHovered();
                ImGui::PopID();

                ImU32 pBg = ImGui::ColorConvertFloat4ToU32(playHov ? pal.accentHover : pal.accent);
                dl->AddRectFilled(bmin, bmax, pBg, 8.0f);

                // Crisp white play triangle + "Play"
                ImVec2 ps = fBold->CalcTextSizeA(13.0f, 100.0f, 0.0f, "Play");
                float contentW = 10.0f + 6.0f + ps.x;
                float tx0 = centerX - contentW * 0.5f;
                float midY = bmin.y + bh * 0.5f;
                ImVec2 tri[3] = {
                    ImVec2(tx0, midY - 4.5f),
                    ImVec2(tx0 + 8.0f, midY),
                    ImVec2(tx0, midY + 4.5f)
                };
                dl->AddTriangleFilled(tri[0], tri[1], tri[2], IM_COL32(255, 255, 255, 255));
                dl->AddText(fBold, 13.0f, ImVec2(tx0 + 14.0f, bmin.y + (bh - ps.y) * 0.5f),
                            IM_COL32(255, 255, 255, 255), "Play");

                if (playClicked || cardDblClicked)
                {
                    selectedGameIdx_ = i;
                    if (emulator_.LoadROM(g.romPath))
                    {
                        config_.Save();
                        menuOpen_ = false;
                        NotifyStatus((emulator_.LastLoadResumed() ? "Resumed " : "Launched ") + g.title);
                    }
                    else
                    {
                        NotifyStatus("Failed to load ROM");
                    }
                }
                else if (cardClicked)
                {
                    selectedGameIdx_ = i;
                }
            }
        }
    }

    // --- BOTTOM-LEFT 6-BUTTON ACTION BAR (EXACT SCREENSHOT MATCH!) ---
    char ovBuf[48];
    std::snprintf(ovBuf, sizeof(ovBuf), "Overrides (%zu)", assets_.GetActiveOverrideCount());
    const float by = origin.y + bodyH - bottomBarH - 2.0f;
    float bx = origin.x + 2.0f;
    const float bgap = 10.0f;

    if (DrawBottomActionButton("Open ROM...", ImVec2(bx, by), bottomBarH, true, pal.isDark))
    {
        std::string rom = OpenFileDialog("Open Nintendo DS ROM",
            "Nintendo DS ROMs (*.nds;*.srl)|*.nds;*.srl|All Files (*.*)|*.*");
        if (!rom.empty() && emulator_.LoadROM(rom))
        {
            library_.AddSingleRom(rom, config_.packsDir);
            config_.Save();
            menuOpen_ = false;
            NotifyStatus("Loaded " + emulator_.CurrentGameTitle());
        }
    }
    bx += MeasureBottomActionButton("Open ROM...") + bgap;

    bool hasRom = emulator_.IsLoaded();
    if (DrawBottomActionButton("Reset", ImVec2(bx, by), bottomBarH, hasRom, pal.isDark))
    {
        emulator_.Reset();
        menuOpen_ = false;
        NotifyStatus("Reset " + emulator_.CurrentGameTitle());
    }
    bx += MeasureBottomActionButton("Reset") + bgap;

    if (DrawBottomActionButton("Stop", ImVec2(bx, by), bottomBarH, hasRom, pal.isDark))
        StopActiveGame();
    bx += MeasureBottomActionButton("Stop") + bgap;

    if (DrawBottomActionButton("Import save...", ImVec2(bx, by), bottomBarH, hasRom, pal.isDark))
    {
        std::string sav = OpenFileDialog("Import Nintendo DS Save",
            "DS Save Files (*.sav;*.dsv)|*.sav;*.dsv|All Files (*.*)|*.*");
        if (!sav.empty())
        {
            if (emulator_.ImportBatterySave(sav))
                NotifyStatus("Imported battery save!");
            else
                NotifyStatus("Failed to import save file");
        }
    }
    bx += MeasureBottomActionButton("Import save...") + bgap;

    if (DrawBottomActionButton("ROM info", ImVec2(bx, by), bottomBarH, GetHeaderGameEntry() != nullptr, pal.isDark))
        showRomInfoPopup_ = true;
    bx += MeasureBottomActionButton("ROM info") + bgap;

    if (DrawBottomActionButton(ovBuf, ImVec2(bx, by), bottomBarH, true, pal.isDark))
        activeTab_ = MainTab::Assets;

    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

void AppUI::RenderRomInfoPopup()
{
    ImGui::OpenPopup("ROM Info");
    ImGui::SetNextWindowSize(ImVec2(480, 300), ImGuiCond_FirstUseEver);
    if (ImGui::BeginPopupModal("ROM Info", &showRomInfoPopup_, ImGuiWindowFlags_NoResize))
    {
        const GameEntry* g = GetHeaderGameEntry();
        if (g)
        {
            ImGui::TextColored(UI::Palette().accent, "%s", g->title.c_str());
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::Text("Game ID:   %s", g->gameCode.c_str());
            ImGui::Text("Publisher: %s (Maker %s)", g->publisher.c_str(), g->makerCode.c_str());
            ImGui::Text("Region:    %s", g->region.c_str());
            ImGui::Text("Platform:  %s", g->platform.c_str());
            ImGui::Text("Revision:  Rev %u", static_cast<unsigned>(g->romRevision));
            ImGui::Text("ROM Size:  %u MB (%llu bytes)", g->sizeMB, static_cast<unsigned long long>(g->fileSize));
            ImGui::Text("Pack:      %s", g->hasRemasterPack ? "Available" : "None");
            ImGui::Spacing();
            ImGui::TextWrapped("Path: %s", g->romPath.c_str());
        }
        ImGui::Spacing();
        if (UI::PillButton("Close", true, ImVec2(100, 30)))
        {
            showRomInfoPopup_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 14));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.bgCanvas);

    if (ImGui::Begin("##LiveLightingDrawer", nullptr, flags))
    {
        if (UI::PillButton("Menu (Tab)", false, ImVec2(98, 28)))
            menuOpen_ = true;
        ImGui::SameLine(ImGui::GetWindowWidth() - 78.0f);
        if (UI::PillButton("Hide", false, ImVec2(62, 28)))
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
        const char* aoLabels[3] = {"Off", "SSAO", "MXAO"};
        int aoVal = static_cast<int>(l.aoMode);
        if (UI::SegmentedControl("##AO", &aoVal, aoLabels, 3))
        {
            l.aoMode = static_cast<AOMode>(aoVal);
            changed = true;
        }
        if (l.aoMode != AOMode::Off)
            changed |= UI::CleanSliderFloat("Occlusion distance", &l.aoDistance, 0.2f, 3.0f, "%.1f");

        changed |= UI::SettingToggleRow("Vertex AO", "Temporally stable crease & corner AO", &l.vertexAO);
        if (l.vertexAO)
            changed |= UI::CleanSliderFloat("Vertex AO intensity", &l.vertexAOIntensity, 0.0f, 1.2f, "%.2f");

        changed |= UI::SettingToggleRow("Smoothed models", "Boundary-safe GPU tessellation", &l.smoothedModels);
        if (l.smoothedModels)
            changed |= UI::CleanSliderInt("Subdivision level", &l.smoothSubdivision, 2, 16, "%dx");

        changed |= UI::SettingToggleRow("Billboard models", "Replace flat sprites with 3D", &l.billboardModels);
        changed |= UI::SettingToggleRow("Sun shadows", "Real-time PCF sun shadows", &l.sunShadows);
        if (l.sunShadows)
        {
            changed |= UI::SettingToggleRow("Hide baked shadows", "Remove base-game blob shadows", &l.hideBakedShadows);
            changed |= UI::CleanSliderFloat("Sun azimuth", &l.sunAzimuth, -180.0f, 180.0f, "%.0f");
            changed |= UI::CleanSliderFloat("Sun elevation", &l.sunElevation, 10.0f, 85.0f, "%.0f");
        }
        changed |= UI::SettingToggleRow("Rim light", "Edge light on characters", &l.rimLight);
        changed |= UI::SettingToggleRow("Object tracking", "Track 3D objects across frames", &config_.graphics.objectTracking);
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
                if (UI::PillButton("Reset Camera", false, ImVec2(-1, 30)))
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

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f);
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
        ImGui::TextColored(pal.textPrimary, "%s", txt);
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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 7));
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
                std::snprintf(rateBuf, sizeof(rateBuf), "3D %u->60 (%d%%)", native3D, r->LastInterpMatchPercent());
            else
                std::snprintf(rateBuf, sizeof(rateBuf), "3D %u FPS", native3D);

            ImGui::Text("%.1f FPS | %s | %u obj | %ux%u | %u polys",
                        emulator_.CurrentFps(),
                        rateBuf,
                        r ? r->LastMatchedObjectCount() : 0u,
                        r ? r->GetInternalWidth() : 0,
                        r ? r->GetInternalHeight() : 0,
                        r ? r->LastPolyCount() : 0);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void AppUI::RenderToast(int windowW, int windowH)
{
    (void)windowH;
    if (toastMsg_.empty() || ImGui::GetTime() > toastExpireTime_) return;
    const auto& pal = UI::Palette();
    ImFont* fb = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();
    ImVec2 ts = fb->CalcTextSizeA(14.0f, 700.0f, 0.0f, toastMsg_.c_str());
    float w = ts.x + 36.0f;
    float h = 36.0f;
    float x = (static_cast<float>(windowW) - w) * 0.5f;
    float y = menuOpen_ ? 160.0f : 16.0f;

    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 8));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.accent);
    if (ImGui::Begin("##Toast", nullptr, flags))
        ImGui::TextColored(ImVec4(1, 1, 1, 1), "%s", toastMsg_.c_str());
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// =============================================================================
// TAB 1: STATES
// =============================================================================
void AppUI::RenderTabStates()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded())
    {
        ImGui::TextColored(pal.textSecondary, "Load a game to manage melonDS-compatible .mln save states.");
        return;
    }

    ImGui::TextColored(pal.accent, "Built on melonDS 1.1");
    ImGui::SameLine(0, 10);
    ImGui::TextColored(pal.textSecondary, "reDS and melonDS can load each other's .mln save states seamlessly.");
    ImGui::Spacing();

    float availW = ImGui::GetContentRegionAvail().x;
    float leftW = std::min(390.0f, availW * 0.40f);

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
            ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(s.thumbTexId)), ImVec2(64, 44));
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
        if (i == 0) ImGui::TextColored(pal.textSecondary, "Saved on exit");
        else ImGui::TextColored(pal.textSecondary, "F%d load  |  Shift+F%d save", 4 + i, 4 + i);
        if (UI::GetFonts().small) ImGui::PopFont();
        ImGui::EndGroup();

        float totalBtnW = s.exists ? 124.0f : 58.0f;
        float rightEdge = ImGui::GetWindowContentRegionMax().x - totalBtnW;
        ImGui::SetCursorPos(ImVec2(std::max(start.x + 190.0f, rightEdge), start.y + 8));
        if (s.exists)
        {
            if (UI::PillButton("Load", true, ImVec2(58, 28)))
            {
                if (emulator_.LoadQuickSlot(i))
                {
                    menuOpen_ = false;
                    NotifyStatus("Loaded " + s.name);
                }
            }
            ImGui::SameLine(0, 6);
        }
        if (UI::PillButton("Save", false, ImVec2(58, 28)))
        {
            if (emulator_.SaveQuickSlot(i))
                NotifyStatus("Saved " + s.name);
        }

        ImGui::SetCursorPos(ImVec2(start.x, start.y + 52));
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(0, 0));
    UI::EndGlassCard();

    ImGui::SameLine(0, 16);

    UI::BeginGlassCard("##NamedStatesCol", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Saved states");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##StateName", "State name...", newStateName_, sizeof(newStateName_));
    ImGui::SameLine(0, 8);
    if (UI::PillButton("Save new state", true, ImVec2(130, 30)))
    {
        if (emulator_.SaveNamedState(newStateName_))
            NotifyStatus(std::string("Saved state: ") + newStateName_);
    }
    ImGui::SameLine(0, 10);
    if (UI::PillButton("Load melonDS .mln...", false, ImVec2(158, 30)))
    {
        std::string p = OpenFileDialog("Load melonDS Save State",
            "melonDS Save State (*.mln;*.ml1;*.ml2;*.ml3;*.ml4;*.ml5;*.ml6;*.ml7;*.ml8)|*.mln;*.ml1;*.ml2;*.ml3;*.ml4;*.ml5;*.ml6;*.ml7;*.ml8|All Files (*.*)|*.*");
        if (!p.empty() && emulator_.LoadStateFromFile(p))
        {
            menuOpen_ = false;
            NotifyStatus("Loaded external melonDS save state!");
        }
    }
    ImGui::SameLine(0, 8);
    if (UI::PillButton("Export .mln...", false, ImVec2(114, 30)))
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
        float itemW = 200.0f;
        int cols = std::max(1, static_cast<int>((gridW + 12.0f) / (itemW + 12.0f)));
        for (size_t i = 0; i < named.size(); ++i)
        {
            const auto& st = named[i];
            if (i % cols != 0) ImGui::SameLine(0, 12);
            ImGui::PushID(static_cast<int>(i));
            UI::BeginGlassCard("##NamedCard", ImVec2(itemW, 180));
            if (st.thumbTexId)
                ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(st.thumbTexId)), ImVec2(itemW - 32, 100));
            else
                ImGui::Dummy(ImVec2(itemW - 32, 100));
            if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
            ImGui::TextUnformatted(st.name.c_str());
            if (UI::GetFonts().bold) ImGui::PopFont();
            if (UI::PillButton("Load", true, ImVec2(72, 26)))
            {
                if (emulator_.LoadStateFromFile(st.filePath))
                {
                    menuOpen_ = false;
                    NotifyStatus("Loaded " + st.name);
                }
            }
            ImGui::SameLine(0, 8);
            if (UI::PillButton("Delete", false, ImVec2(72, 26)))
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
// TAB 2: CLIPS
// =============================================================================
void AppUI::RenderTabClips()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded())
    {
        ImGui::TextColored(pal.textSecondary, "Load a game to record and replay 3D clips with custom camera moves.");
        return;
    }

    UI::BeginGlassCard("##ClipRecCard", ImVec2(0, 126));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Record new 3D replay clip");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::TextColored(pal.textSecondary, "Captures deterministic gameplay inputs so you can pause, move the 3D camera, add keyframes, and export HD MP4 replays.");
    ImGui::Spacing();
    ImGui::SetNextItemWidth(240);
    ImGui::InputTextWithHint("##ClipName", "Clip title...", newClipName_, sizeof(newClipName_));
    ImGui::SameLine(0, 10);
    if (!clips_.IsRecording())
    {
        if (UI::PillButton("Start Recording", true, ImVec2(142, 30)))
        {
            if (clips_.StartRecording(emulator_, config_.clipsDir, newClipName_))
            {
                menuOpen_ = false;
                NotifyStatus("Recording clip '" + std::string(newClipName_) + "'...");
            }
        }
    }
    else
    {
        if (UI::PillButton("Stop & Save Clip", true, ImVec2(150, 30)))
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
        ImGui::TextColored(pal.textSecondary, "No clips recorded for %s yet.", emulator_.CurrentGameTitle().c_str());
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
            ImGui::SameLine(std::max(260.0f, ImGui::GetWindowContentRegionMax().x - 220.0f));
            if (UI::PillButton("Open in Studio", true, ImVec2(132, 28)))
            {
                if (clips_.StartPlayback(emulator_, c))
                {
                    menuOpen_ = false;
                    if (auto* r = emulator_.GetRenderer()) r->FreeCamera().enabled = true;
                    NotifyStatus("Playing clip: " + c.name);
                }
            }
            ImGui::SameLine(0, 8);
            if (UI::PillButton("Delete", false, ImVec2(72, 28)))
            {
                clips_.DeleteClip(c, config_.clipsDir, emulator_.CurrentGameCode());
                NotifyStatus("Deleted clip: " + c.name);
                ImGui::PopID();
                break;
            }
            ImGui::Separator();
            ImGui::PopID();
        }
    }
    UI::EndGlassCard();
}

// =============================================================================
// TAB 3: DISPLAY (Widescreen + Profile Scene Joiner + Floating PiP)
// =============================================================================
void AppUI::RenderTabDisplay()
{
    auto& d = config_.display;
    bool ch = false;
    float halfW = (ImGui::GetContentRegionAvail().x - 16.0f) * 0.5f;

    UI::BeginGlassCard("##DisplayLeft", ImVec2(halfW, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Screen Layout & Widescreen");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    const char* layouts[5] = {
        "Widescreen + Floating PiP",
        "Unified Widescreen Scene Joiner",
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
    ch |= UI::SettingToggleRow("Widescreen 3D", "Expand 3D frustum without stretching 2D HUD", &d.widescreen3D);
    ch |= UI::SettingToggleRow("Widescreen BoxTest expansion", "Prevent cut/culled models at 16:9 edges", &d.expandBoxTest);
    ch |= UI::SettingToggleRow("Auto-match window aspect", "Fill window aspect ratio automatically", &d.autoWindowAspect);
    if (!d.autoWindowAspect)
        ch |= UI::CleanSliderFloat("Target aspect ratio", &d.aspectRatio, 1.33f, 2.40f, "%.2f");

    const char* mainOpts[3] = {"Auto (3D)", "Top", "Bottom"};
    ImGui::TextUnformatted("Primary 3D screen");
    ch |= UI::SegmentedControl("##Main3DScreen", &d.main3DScreen, mainOpts, 3);
    ch |= UI::SettingToggleRow("Swap main & sub screens", "Flip primary and secondary screens", &d.swapScreens);

    ImGui::Spacing();
    ch |= UI::CleanSliderFloat("Camera FOV scale", &d.cameraFovScale, 0.70f, 1.45f, "%.2f");
    ch |= UI::CleanSliderFloat("Camera zoom", &d.cameraZoom, 0.65f, 1.65f, "%.2f");
    UI::EndGlassCard();

    ImGui::SameLine(0, 16);

    UI::BeginGlassCard("##DisplayRight", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Scene Profile Joiner (One Widescreen Scene)");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();
    ch |= UI::SettingToggleRow("Join screens into one scene", "Stitch Top + Bottom seamlessly in widescreen", &d.joinScreensWidescreen);
    ch |= UI::CleanSliderFloat("Seam gap compensation", &d.joinSeamGap, 0.0f, 0.25f, "%.2f");
    ch |= UI::CleanSliderFloat("Top screen weight", &d.joinTopWeight, 0.20f, 0.80f, "%.2f");
    ch |= UI::SettingToggleRow("Blend join seam", "Soft gradient feather across the stitch line", &d.joinBlendSeam);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Floating Subscreen / Map Overlay (PiP)");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ch |= UI::SettingToggleRow("Show floating PiP subscreen", "Display secondary screen as rounded overlay", &d.showPiP);
    if (d.showPiP)
    {
        ch |= UI::CleanSliderFloat("Horizontal position", &d.pipX, 0.0f, 1.0f, "%.2f");
        ch |= UI::CleanSliderFloat("Vertical position", &d.pipY, 0.0f, 1.0f, "%.2f");
        ch |= UI::CleanSliderFloat("PiP size (% width)", &d.pipWidth, 0.12f, 0.45f, "%.2f");
        ch |= UI::CleanSliderFloat("Opacity", &d.pipOpacity, 0.30f, 1.0f, "%.2f");
        ch |= UI::CleanSliderFloat("Corner radius (px)", &d.pipCornerRadius, 0.0f, 24.0f, "%.0f");
        ch |= UI::SettingToggleRow("Crop PiP region", "Show only a minimap/HUD area of subscreen", &d.pipCropEnabled);
        if (d.pipCropEnabled)
        {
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
// TAB 4: GRAPHICS (Vertex AO, Baked Shadow Removal, Object Tracking, Texture Mapping)
// =============================================================================
void AppUI::RenderTabGraphics()
{
    auto& g = config_.graphics;
    auto& l = g.lighting;
    bool ch = false;
    float halfW = (ImGui::GetContentRegionAvail().x - 16.0f) * 0.5f;

    UI::BeginGlassCard("##GfxLighting", ImVec2(halfW, 0));
    if (UI::GetFonts().heading) ImGui::PushFont(UI::GetFonts().heading);
    ImGui::TextColored(UI::Palette().accent, "Lighting & Ambient Occlusion");
    if (UI::GetFonts().heading) ImGui::PopFont();
    ImGui::Spacing();

    ImGui::TextUnformatted("Screen-space AO");
    const char* aoLabels[3] = {"Off", "SSAO", "MXAO"};
    int aoVal = static_cast<int>(l.aoMode);
    if (UI::SegmentedControl("##GfxAO", &aoVal, aoLabels, 3))
    {
        l.aoMode = static_cast<AOMode>(aoVal);
        ch = true;
    }
    ch |= UI::CleanSliderFloat("Occlusion distance", &l.aoDistance, 0.2f, 3.0f, "%.1f");
    ch |= UI::CleanSliderFloat("Occlusion intensity", &l.aoIntensity, 0.1f, 1.6f, "%.2f");

    ch |= UI::SettingToggleRow("Vertex AO", "Temporally stable per-vertex crease & contact AO", &l.vertexAO);
    if (l.vertexAO)
        ch |= UI::CleanSliderFloat("Vertex AO intensity", &l.vertexAOIntensity, 0.0f, 1.2f, "%.2f");

    ch |= UI::SettingToggleRow("Smoothed models", "Boundary-aware GPU PN-Triangles smoothing", &l.smoothedModels);
    if (l.smoothedModels)
    {
        ch |= UI::CleanSliderInt("Mesh subdivision", &l.smoothSubdivision, 2, 16, "%dx");
        ch |= UI::CleanSliderFloat("Curvature strength", &l.smoothStrength, 0.1f, 1.0f, "%.2f");
    }

    ch |= UI::SettingToggleRow("Billboard models", "Replace flat foliage sprites with 3D models", &l.billboardModels);
    ch |= UI::SettingToggleRow("Sun shadows", "2048x2048 texel-snapped PCF sun shadows", &l.sunShadows);
    if (l.sunShadows)
    {
        ch |= UI::SettingToggleRow("Hide baked shadows", "Suppress base-game planar blob shadows (no doubles)", &l.hideBakedShadows);
        ch |= UI::CleanSliderFloat("Sun azimuth", &l.sunAzimuth, -180.0f, 180.0f, "%.0f");
        ch |= UI::CleanSliderFloat("Sun elevation", &l.sunElevation, 10.0f, 85.0f, "%.0f");
        ch |= UI::CleanSliderFloat("Shadow intensity", &l.shadowIntensity, 0.1f, 0.85f, "%.2f");
    }
    ch |= UI::SettingToggleRow("Rim light", "Fresnel edge light on characters & props", &l.rimLight);
    if (l.rimLight)
    {
        ch |= UI::CleanSliderFloat("Rim intensity", &l.rimIntensity, 0.05f, 1.2f, "%.2f");
        ch |= UI::CleanSliderFloat("Rim sharpness", &l.rimPower, 1.2f, 6.0f, "%.1f");
    }
    UI::EndGlassCard();

    ImGui::SameLine(0, 16);

    UI::BeginGlassCard("##GfxQuality", ImVec2(0, 0));
    if (UI::GetFonts().heading) ImGui::PushFont(UI::GetFonts().heading);
    ImGui::TextUnformatted("Stability, Interpolation & Textures");
    if (UI::GetFonts().heading) ImGui::PopFont();
    ImGui::Spacing();

    ch |= UI::SettingToggleRow("Enable reDS Remaster Renderer", "Turn off for raw native DS look comparison", &g.useEnhancedRenderer);
    ch |= UI::CleanSliderInt("Internal resolution scale", &g.internalScale, 1, 8, "%dx");

    ImGui::TextUnformatted("Texture mapping filter");
    const char* filterNames[4] = {"Nearest", "Bilinear", "xBRZ Edge", "Lanczos"};
    int tf = static_cast<int>(g.texFilter);
    if (UI::SegmentedControl("##TexFilter", &tf, filterNames, 4))
    {
        g.texFilter = static_cast<TexFilterMode>(tf);
        ch = true;
    }

    if (UI::SettingToggleRow("Anisotropic filtering + mipmaps", "Shimmer-free textures at grazing angles", &g.anisotropicFiltering))
    {
        assets_.ApplyAnisotropy(g.anisotropicFiltering);
        ch = true;
    }
    ch |= UI::SettingToggleRow("60 FPS frame interpolation", "Smooth monotonic 30->60 FPS motion", &g.frameInterpolation60);
    ch |= UI::SettingToggleRow("Object tracking", "Track 3D objects across frames for temporal stability", &g.objectTracking);
    ch |= UI::SettingToggleRow("VSync", "Eliminate screen tearing", &g.vsync);
    ch |= UI::SettingToggleRow("Performance overlay", "Show FPS, tracked objects, resolution & polys", &g.showFpsOverlay);

    ImGui::Spacing();
    ch |= UI::SettingToggleRow("Bloom", "Soft highlight glow", &l.bloomEnabled);
    if (l.bloomEnabled)
        ch |= UI::CleanSliderFloat("Bloom intensity", &l.bloomIntensity, 0.0f, 0.6f, "%.2f");
    ch |= UI::CleanSliderFloat("Saturation", &l.saturation, 0.5f, 1.6f, "%.2f");
    ch |= UI::CleanSliderFloat("Contrast", &l.contrast, 0.7f, 1.4f, "%.2f");
    ch |= UI::CleanSliderFloat("Brightness", &l.brightness, 0.7f, 1.3f, "%.2f");
    UI::EndGlassCard();

    if (ch) config_.Save();
}

// =============================================================================
// TAB 5: SOUND
// =============================================================================
void AppUI::RenderTabSound()
{
    auto& s = config_.sound;
    bool ch = false;

    UI::BeginGlassCard("##SoundCard", ImVec2(580, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Audio Engine (melonDS SPU + Dynamic Rate Control)");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::TextColored(UI::Palette().textSecondary, "DRC resampling + stereo priming prevent crackling and buffer underruns.");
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

    ch |= UI::SettingToggleRow("Microphone blow noise", "Simulate blowing into the DS mic", &s.micNoise);
    UI::EndGlassCard();

    if (ch) config_.Save();
}

// =============================================================================
// TAB 6: CONTROLS
// =============================================================================
void AppUI::RenderTabControls()
{
    auto& c = config_.controls;
    bool ch = false;
    float halfW = (ImGui::GetContentRegionAvail().x - 16.0f) * 0.5f;

    UI::BeginGlassCard("##CtrlKeys", ImVec2(halfW, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Keyboard Mapping");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::TextColored(UI::Palette().textSecondary, "Click any button and press a key to rebind. Gamepads work via SDL2.");
    ImGui::Spacing();

    for (int i = 0; i < 12; ++i)
    {
        ImGui::PushID(i);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%-14s", kButtonNames[i]);
        ImGui::SameLine(170);
        const char* curName = (rebindingKeyIdx_ == i)
            ? "Press any key..."
            : SDL_GetScancodeName(static_cast<SDL_Scancode>(c.keyBindings[i]));
        if (UI::PillButton(curName, rebindingKeyIdx_ == i, ImVec2(150, 28)))
            rebindingKeyIdx_ = i;
        ImGui::PopID();
    }
    UI::EndGlassCard();

    ImGui::SameLine(0, 16);

    UI::BeginGlassCard("##CtrlModern", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Modern Controller & Stylus Features");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    ch |= UI::SettingToggleRow("Left Analog -> D-Pad", "Use analog stick for 8-way DS movement", &c.analogToDpad);
    ch |= UI::SettingToggleRow("Right Analog -> Free Camera", "Orbit camera smoothly when Free Camera is active", &c.rightStickFreeCam);
    ch |= UI::SettingToggleRow("Right Analog -> Virtual Stylus", "Move DS touch cursor with right stick (R3 clicks)", &c.rightStickStylus);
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
// TAB 7: CHEATS
// =============================================================================
void AppUI::RenderTabCheats()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded())
    {
        ImGui::TextColored(pal.textSecondary, "Load a game to manage Action Replay cheats.");
        return;
    }

    float halfW = (ImGui::GetContentRegionAvail().x - 16.0f) * 0.5f;
    UI::BeginGlassCard("##CheatsList", ImVec2(halfW, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::Text("Active Cheats (%s)", emulator_.CurrentGameCode().c_str());
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    auto& list = emulator_.Cheats();
    if (list.empty())
        ImGui::TextColored(pal.textSecondary, "No Action Replay cheats added for this title yet.");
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

    ImGui::SameLine(0, 16);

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
    if (UI::PillButton("+ Add & Enable Cheat", true, ImVec2(170, 32)))
    {
        std::string cname = newCheatName_;
        if (cname.empty()) cname = "Cheat #" + std::to_string(emulator_.Cheats().size() + 1);
        if (emulator_.AddCheat(cname, newCheatCode_, true))
        {
            NotifyStatus("Added Action Replay cheat!");
            newCheatName_[0] = '\0';
            newCheatCode_[0] = '\0';
        }
        else
            NotifyStatus("Invalid Action Replay hex format");
    }
    UI::EndGlassCard();
}

// =============================================================================
// TAB 8: PACKS
// =============================================================================
void AppUI::RenderTabPacks()
{
    const auto& pal = UI::Palette();
    ImFont* fBold = UI::GetFonts().bold ? UI::GetFonts().bold : ImGui::GetFont();
    ImFont* fSmall = UI::GetFonts().small ? UI::GetFonts().small : ImGui::GetFont();
    float halfW = (ImGui::GetContentRegionAvail().x - 16.0f) * 0.56f;

    UI::BeginGlassCard("##PacksList", ImVec2(halfW, 0));
    ImGui::PushFont(fBold);
    ImGui::TextUnformatted("Installed Remaster Packs");
    ImGui::PopFont();
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - 96.0f);
    if (UI::PillButton("Rescan", false, ImVec2(88, 28)))
        packs_.ScanPacks(config_.packsDir);

    ImGui::Spacing();
    UI::SettingToggleRow("Auto-load matching pack on launch", "Applies per-game scene joiner, PiP, lighting & assets", &config_.autoLoadRemasterPack);
    ImGui::Spacing();

    for (size_t i = 0; i < packs_.Packs().size(); ++i)
    {
        const auto& p = packs_.Packs()[i];
        bool isActive = (packs_.ActivePackId() == p.id);
        ImGui::PushID(static_cast<int>(i));

        float cardW = ImGui::GetContentRegionAvail().x;
        float cardH = 82.0f;
        ImVec2 cmin = ImGui::GetCursorScreenPos();
        ImVec2 cmax(cmin.x + cardW, cmin.y + cardH);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        ImU32 fill = ImGui::ColorConvertFloat4ToU32(isActive ? pal.cardBgHover : pal.rowBg);
        dl->AddRectFilled(cmin, cmax, fill, 10.0f);
        dl->AddRect(cmin, cmax, ImGui::ColorConvertFloat4ToU32(isActive ? pal.accent : pal.border),
                    10.0f, 0, isActive ? 1.5f : 1.0f);

        std::string head = p.title + "  [" + p.id + "]";
        dl->AddText(fBold, 14.5f, ImVec2(cmin.x + 14.0f, cmin.y + 14.0f),
                    ImGui::ColorConvertFloat4ToU32(pal.textPrimary), head.c_str());

        std::string sub = "by " + p.author + " | v" + p.version + " - " + p.description;
        sub = TruncateText(sub, fSmall, 12.0f, cardW - 165.0f);
        dl->AddText(fSmall, 12.0f, ImVec2(cmin.x + 14.0f, cmin.y + 38.0f),
                    ImGui::ColorConvertFloat4ToU32(pal.textSecondary), sub.c_str());

        if (isActive)
            DrawChipPill(dl, ImVec2(cmin.x + 14.0f, cmin.y + 56.0f), "Applied",
                         IM_COL32(16, 185, 129, 36),
                         pal.isDark ? IM_COL32(52, 211, 153, 255) : IM_COL32(5, 150, 105, 255), 18.0f);

        ImGui::SetCursorScreenPos(ImVec2(cmax.x - 122.0f, cmin.y + 26.0f));
        if (UI::PillButton(isActive ? "Re-apply" : "Apply Pack", !isActive, ImVec2(108.0f, 30.0f)))
        {
            packs_.ApplyPack(p, config_, assets_);
            config_.Save();
            NotifyStatus("Applied Remaster Pack: " + p.title);
        }

        ImGui::SetCursorScreenPos(ImVec2(cmin.x, cmax.y + 10.0f));
        ImGui::Dummy(ImVec2(0, 0));
        ImGui::PopID();
    }
    UI::EndGlassCard();

    ImGui::SameLine(0, 16);

    UI::BeginGlassCard("##PackCreate", ImVec2(0, 0));
    ImGui::PushFont(fBold);
    ImGui::TextUnformatted("Create / Save Pack from Current Settings");
    ImGui::PopFont();
    ImGui::Spacing();
    if (!emulator_.IsLoaded())
        ImGui::TextColored(pal.textSecondary, "Load a game to save its Display, Scene Joiner & Lighting profile as a Remaster Pack.");
    else
    {
        if (lastPackGameCode_ != emulator_.CurrentGameCode() || packTitleBuf_[0] == '\0')
        {
            lastPackGameCode_ = emulator_.CurrentGameCode();
            std::snprintf(packTitleBuf_, sizeof(packTitleBuf_), "%s Remastered", emulator_.CurrentGameTitle().c_str());
        }
        ImGui::TextColored(pal.textSecondary, "Game ID: %s", emulator_.CurrentGameCode().c_str());
        ImGui::Spacing();
        ImGui::PushFont(fSmall); ImGui::TextColored(pal.textSecondary, "Pack Title"); ImGui::PopFont();
        ImGui::SetNextItemWidth(-1); ImGui::InputText("##PackTitle", packTitleBuf_, sizeof(packTitleBuf_));
        ImGui::Spacing();
        ImGui::PushFont(fSmall); ImGui::TextColored(pal.textSecondary, "Author"); ImGui::PopFont();
        ImGui::SetNextItemWidth(-1); ImGui::InputText("##PackAuthor", packAuthorBuf_, sizeof(packAuthorBuf_));
        ImGui::Spacing();
        ImGui::PushFont(fSmall); ImGui::TextColored(pal.textSecondary, "Description"); ImGui::PopFont();
        ImGui::SetNextItemWidth(-1); ImGui::InputText("##PackDesc", packDescBuf_, sizeof(packDescBuf_));
        ImGui::Spacing();
        if (UI::PillButton("Save Remaster Pack", true, ImVec2(170, 32)))
        {
            if (packs_.SavePackFromCurrentConfig(config_.packsDir, emulator_.CurrentGameCode(),
                                                 packTitleBuf_, packAuthorBuf_, packDescBuf_, config_, &assets_))
                NotifyStatus("Saved pack to packs/" + emulator_.CurrentGameCode() + "/pack.json");
        }
    }
    UI::EndGlassCard();
}

// =============================================================================
// TAB 9: ASSETS
// =============================================================================
void AppUI::RenderTabAssets()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded() || !emulator_.GetNDS())
    {
        ImGui::TextColored(pal.textSecondary, "Load a 3D game to inspect live VRAM textures, dump assets, and hot-swap HD textures or 3D models (.obj/.glb).");
        return;
    }

    if (UI::PillButton("Dump All Active Textures (PNG)", true, ImVec2(236, 30)))
    {
        std::string outDir = (std::filesystem::path(config_.dumpsDir) / emulator_.CurrentGameCode() / "textures").string();
        if (assets_.DumpAllActiveTextures(emulator_.GetNDS()->GPU, outDir))
            NotifyStatus("Dumped active textures to " + outDir);
        else
            NotifyStatus("No active 3D textures to dump yet");
    }
    ImGui::Spacing();
    float halfW = (ImGui::GetContentRegionAvail().x - 16.0f) * 0.58f;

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
        if (t.glTexId) ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(t.glTexId)), ImVec2(46, 46));
        else ImGui::Dummy(ImVec2(46, 46));
        ImGui::SameLine(0, 12);
        ImGui::BeginGroup();
        ImGui::Text("%s  (%dx%d)%s%s", hex.c_str(), t.width, t.height,
                    t.isReplaced ? "  [HD]" : "", t.isBlobShadowTex ? "  [Shadow]" : "");
        if (UI::PillButton("Dump PNG", false, ImVec2(84, 24)))
        {
            std::string path = (std::filesystem::path(config_.dumpsDir) / emulator_.CurrentGameCode() / "textures" / (hex + ".png")).string();
            if (assets_.DumpTexturePNG(emulator_.GetNDS()->GPU, t.hash, path))
                NotifyStatus("Dumped " + hex + ".png");
        }
        ImGui::SameLine(0, 6);
        if (UI::PillButton("Replace HD...", true, ImVec2(102, 24)))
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

    ImGui::SameLine(0, 16);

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
        if (UI::PillButton("Dump .obj", false, ImVec2(84, 24)))
        {
            std::string path = (std::filesystem::path(config_.dumpsDir) / emulator_.CurrentGameCode() / "models" / (hex + ".obj")).string();
            if (assets_.DumpMeshGroupOBJ(m.meshHash, curPolys, path))
                NotifyStatus("Exported mesh to " + path);
        }
        ImGui::SameLine(0, 8);
        if (UI::PillButton("Replace .obj/.glb...", true, ImVec2(140, 24)))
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

// =============================================================================
// TAB 10: SYSTEM (NEW 11th Tab matching reference screenshot!)
// =============================================================================
void AppUI::RenderTabSystem()
{
    const auto& pal = UI::Palette();
    bool ch = false;
    float halfW = (ImGui::GetContentRegionAvail().x - 16.0f) * 0.5f;

    UI::BeginGlassCard("##SysLeft", ImVec2(halfW, 0));
    if (UI::GetFonts().heading) ImGui::PushFont(UI::GetFonts().heading);
    ImGui::TextUnformatted("ROM Folders & Appearance");
    if (UI::GetFonts().heading) ImGui::PopFont();
    ImGui::Spacing();

    if (UI::PillButton("+ Add ROM Folder", true, ImVec2(150, 30)))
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
    ImGui::SameLine(0, 8);
    if (UI::PillButton("Rescan Library", false, ImVec2(126, 30)))
    {
        library_.ScanFolders(config_.romFolders, config_.packsDir);
        NotifyStatus("Rescanned library");
    }
    ImGui::Spacing();

    if (config_.romFolders.empty())
        ImGui::TextColored(pal.textSecondary, "No ROM folders configured.");
    else
    {
        for (size_t fi = 0; fi < config_.romFolders.size(); ++fi)
        {
            ImGui::PushID(static_cast<int>(fi));
            ImGui::TextWrapped("%s", config_.romFolders[fi].c_str());
            if (UI::PillButton("Remove", false, ImVec2(76, 24)))
            {
                config_.romFolders.erase(config_.romFolders.begin() + static_cast<ptrdiff_t>(fi));
                config_.Save();
                library_.ScanFolders(config_.romFolders, config_.packsDir);
                ImGui::PopID();
                break;
            }
            ImGui::Separator();
            ImGui::PopID();
        }
    }

    ImGui::Spacing();
    bool dark = config_.darkTheme;
    if (UI::SettingToggleRow("Dark Mode UI", "Switch between crisp Light and Dark interface", &dark))
    {
        config_.darkTheme = dark;
        UI::ApplyTheme(dark);
        ch = true;
    }
    ch |= UI::SettingToggleRow("Save Resume state on exit", "Automatically writes resume.mln on quit", &config_.saveResumeOnExit);
    ch |= UI::SettingToggleRow("Auto-load Resume on Play", "Automatically restores resume.mln when launching a game", &config_.autoLoadResume);
    ch |= UI::SettingToggleRow("Auto-load Remaster Pack", "Automatically applies packs/<ID>/pack.json", &config_.autoLoadRemasterPack);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("CPU Emulation (ARM JIT)");
    if (UI::GetFonts().bold) ImGui::PopFont();
#ifdef JIT_ENABLED
    if (UI::SettingToggleRow("ARM JIT Recompiler", "High-speed native ARM9/ARM7 dynamic recompiler", &config_.enableJIT))
    {
        emulator_.ApplyJITSettings();
        ch = true;
    }
    if (config_.enableJIT)
    {
        if (UI::SettingToggleRow("JIT Fast Memory", "Direct virtual memory mapping (faster; disable if debugging crashes)", &config_.jitFastMemory))
        {
            emulator_.ApplyJITSettings();
            ch = true;
        }
    }
    if (emulator_.IsLoaded())
    {
        ImGui::TextColored(emulator_.IsJITActive() ? ImVec4(0.18f, 0.62f, 0.32f, 1.0f) : pal.textSecondary,
                           "Status: %s", emulator_.IsJITActive() ? "Active (ARM JIT)" : "Active (Interpreter)");
    }
    else
    {
        ImGui::TextColored(pal.textSecondary, "Status: %s (applies on launch)",
                           config_.enableJIT ? "ARM JIT enabled" : "Interpreter mode");
    }
#else
    ImGui::TextColored(pal.textSecondary, "Status: Compiled without JIT (Interpreter only)");
#endif
    UI::EndGlassCard();

    ImGui::SameLine(0, 16);

    UI::BeginGlassCard("##SysRight", ImVec2(0, 0));
    if (UI::GetFonts().heading) ImGui::PushFont(UI::GetFonts().heading);
    ImGui::TextUnformatted("BIOS & Firmware (Optional)");
    if (UI::GetFonts().heading) ImGui::PopFont();
    ImGui::TextColored(pal.textSecondary, "reDS boots directly via FreeBIOS. Custom melonDS BIOS/firmware files are optional.");
    ImGui::Spacing();

    auto pathRow = [&](const char* label, std::string& path, const char* filter) {
        ImGui::PushID(label);
        ImGui::Text("%s: %s", label, path.empty() ? "(FreeBIOS / Built-in)" : path.c_str());
        if (UI::PillButton("Browse...", false, ImVec2(96, 26)))
        {
            std::string picked = OpenFileDialog(label, filter);
            if (!picked.empty()) { path = picked; ch = true; }
        }
        if (!path.empty())
        {
            ImGui::SameLine(0, 8);
            if (UI::PillButton("Clear", false, ImVec2(64, 26))) { path.clear(); ch = true; }
        }
        ImGui::Spacing();
        ImGui::PopID();
    };
    pathRow("ARM9 BIOS", config_.bios9Path, "BIOS (*.bin)|*.bin|All Files (*.*)|*.*");
    pathRow("ARM7 BIOS", config_.bios7Path, "BIOS (*.bin)|*.bin|All Files (*.*)|*.*");
    pathRow("Firmware", config_.firmwarePath, "Firmware (*.bin)|*.bin|All Files (*.*)|*.*");

    ImGui::Separator();
    ImGui::Spacing();
    if (UI::PillButton("Reset Settings to Default", false, ImVec2(210, 32)))
    {
        auto savedFolders = config_.romFolders;
        auto savedRom = config_.lastRomPath;
        config_ = AppConfig{};
        config_.romFolders = std::move(savedFolders);
        config_.lastRomPath = std::move(savedRom);
        UI::ApplyTheme(config_.darkTheme);
        config_.Save();
        NotifyStatus("Reset settings to defaults");
    }
    UI::EndGlassCard();

    if (ch) config_.Save();
}

} // namespace reDS
