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
#include <cstdio>
#include <filesystem>

namespace reDS
{

namespace
{
constexpr float kTopBarHeight = 52.0f;
constexpr float kLightingDrawerWidth = 350.0f;
constexpr float kReplayBarHeight = 112.0f;

const char* kTabNames[10] = {
    "Games", "States", "Clips", "Display", "Graphics",
    "Sound", "Controls", "Cheats", "Packs", "Assets"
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
    if (!emulator_.IsLoaded())
        menuOpen_ = true;

    if (menuOpen_)
    {
        RenderTopNavBar(windowW);
        RenderControlCenter(windowW, windowH);
    }
    else
    {
        // Minimal floating HUD controls while playing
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

void AppUI::RenderTopNavBar(int windowW)
{
    const auto& pal = UI::Palette();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(static_cast<float>(windowW), kTopBarHeight));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 8));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.panelGlass);

    if (ImGui::Begin("##TopNavBar", nullptr, flags))
    {
        // Brand badge
        if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
        ImGui::TextColored(pal.accent, "reDS");
        if (UI::GetFonts().bold) ImGui::PopFont();
        ImGui::SameLine(0, 18);

        // Exact 10 Tabs from video (Games | States | Clips | Display | Graphics | Sound | Controls | Cheats | Packs | Assets)
        for (int i = 0; i < 10; ++i)
        {
            bool active = (static_cast<int>(activeTab_) == i);
            if (active)
            {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(pal.accent.x, pal.accent.y, pal.accent.z, 0.16f));
                ImGui::PushStyleColor(ImGuiCol_Text, pal.accent);
            }
            else
            {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_Text, pal.textSecondary);
            }
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.0f);
            if (ImGui::Button(kTabNames[i], ImVec2(0, 34)))
            {
                activeTab_ = static_cast<MainTab>(i);
                if (activeTab_ == MainTab::States) emulator_.RefreshSavedStates();
                if (activeTab_ == MainTab::Clips) clips_.ScanClips(config_.clipsDir, emulator_.CurrentGameCode());
                if (activeTab_ == MainTab::Packs) packs_.ScanPacks(config_.packsDir);
            }
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(2);
            if (i < 9) ImGui::SameLine(0, 4);
        }

        // Right-aligned quick action buttons
        float neededW = emulator_.IsLoaded() ? 450.0f : 254.0f;
        float rightX = static_cast<float>(windowW) - neededW - 16.0f;
        if (rightX > ImGui::GetCursorPosX() + 8.0f)
        {
            ImGui::SameLine();
            ImGui::SetCursorPosX(rightX);
            if (emulator_.IsLoaded())
            {
                bool effMuted = emulator_.IsEffectivelyMuted();
                if (UI::PillButton(effMuted ? "Muted" : "Sound", false, ImVec2(70, 34)))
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
                ImGui::SameLine(0, 6);
                if (UI::PillButton("Reset", false, ImVec2(64, 34)))
                {
                    emulator_.Reset();
                    menuOpen_ = false;
                    NotifyStatus("Reset " + emulator_.CurrentGameTitle());
                }
                ImGui::SameLine(0, 6);
                if (UI::PillButton("Lighting", false, ImVec2(82, 34)))
                {
                    menuOpen_ = false;
                    lightingDrawerOpen_ = true;
                }
                ImGui::SameLine(0, 6);
                if (UI::PillButton(config_.darkTheme ? "Light" : "Dark", false, ImVec2(64, 34)))
                {
                    config_.darkTheme = !config_.darkTheme;
                    UI::ApplyTheme(config_.darkTheme);
                    config_.Save();
                }
                ImGui::SameLine(0, 6);
                if (UI::PillButton("Resume", true, ImVec2(90, 34)))
                    menuOpen_ = false;
                ImGui::SameLine(0, 6);
                if (UI::PillButton("X", false, ImVec2(36, 34)))
                {
                    if (config_.saveResumeOnExit) emulator_.SaveQuickSlot(0);
                    clips_.StopPlayback();
                    emulator_.UnloadROM();
                    lightingDrawerOpen_ = false;
                    activeTab_ = MainTab::Games;
                    NotifyStatus("Closed game");
                }
            }
            else
            {
                if (UI::PillButton("Open .nds ROM...", true, ImVec2(160, 34)))
                {
                    std::string rom = OpenFileDialog("Open Nintendo DS ROM", "Nintendo DS ROMs (*.nds;*.srl)|*.nds;*.srl|All Files (*.*)|*.*");
                    if (!rom.empty())
                    {
                        if (emulator_.LoadROM(rom))
                        {
                            library_.AddSingleRom(rom, config_.packsDir);
                            config_.Save();
                            menuOpen_ = false;
                            NotifyStatus("Loaded " + emulator_.CurrentGameTitle());
                        }
                        else
                        {
                            NotifyStatus("Failed to load ROM");
                        }
                    }
                }
                ImGui::SameLine(0, 8);
                if (UI::PillButton(config_.darkTheme ? "Light" : "Dark", false, ImVec2(76, 34)))
                {
                    config_.darkTheme = !config_.darkTheme;
                    UI::ApplyTheme(config_.darkTheme);
                    config_.Save();
                }
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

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
    if (emulator_.IsLoaded()) bg.w = 0.90f; // Translucent glass over live game!
    ImGui::PushStyleColor(ImGuiCol_WindowBg, bg);

    if (ImGui::Begin("##ControlCenter", nullptr, flags))
    {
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
// LIVE LIGHTING DRAWER (exact match to 00:50-00:54 in the reDS video!)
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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20, 18));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.bgCanvas);

    if (ImGui::Begin("##LiveLightingDrawer", nullptr, flags))
    {
        // Header: centered blue "Lighting" + close/menu buttons
        if (UI::PillButton("Menu (Tab)", false, ImVec2(95, 28)))
            menuOpen_ = true;
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 56);
        if (UI::PillButton("Hide", false, ImVec2(64, 28)))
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
        {
            changed |= UI::CleanSliderFloat("Occlusion distance", &l.aoDistance, 0.2f, 3.0f, "%.1f");
        }

        ImGui::Separator();
        ImGui::Spacing();

        changed |= UI::SettingToggleRow("Smoothed models", "Smoother versions of game models", &l.smoothedModels);
        if (l.smoothedModels)
        {
            changed |= UI::CleanSliderInt("Subdivision level", &l.smoothSubdivision, 2, 16, "%dx");
        }

        changed |= UI::SettingToggleRow("Billboard models", "Replace flat pictures with 3D models", &l.billboardModels);
        changed |= UI::SettingToggleRow("Sun shadows", "Shadows cast by the sun", &l.sunShadows);
        if (l.sunShadows)
        {
            changed |= UI::CleanSliderFloat("Sun azimuth", &l.sunAzimuth, -180.0f, 180.0f, "%.0f");
            changed |= UI::CleanSliderFloat("Sun elevation", &l.sunElevation, 10.0f, 85.0f, "%.0f");
        }
        changed |= UI::SettingToggleRow("Rim light", "Light along the edges of objects", &l.rimLight);

        ImGui::Separator();
        ImGui::Spacing();
        changed |= UI::SettingToggleRow("Widescreen 3D", "True 16:9 expanded 3D frustum", &config_.display.widescreen3D);
        changed |= UI::SettingToggleRow("Remaster pipeline", "Toggle before / after comparison", &config_.graphics.useEnhancedRenderer);

        // Quick Free Camera toggle right here too!
        if (auto* r = emulator_.GetRenderer())
        {
            bool fc = r->FreeCamera().enabled;
            if (UI::SettingToggleRow("Free camera", "Orbit/fly with Mouse + WASD", &fc))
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
// REPLAY STUDIO BOTTOM BAR (exact match to 02:48-02:54 in the reDS video!)
// =============================================================================
void AppUI::RenderReplayStudioBar(int windowW, int windowH)
{
    const auto& pal = UI::Palette();
    ImGui::SetNextWindowPos(ImVec2(16, static_cast<float>(windowH) - kReplayBarHeight + 6));
    ImGui::SetNextWindowSize(ImVec2(static_cast<float>(windowW) - 32, kReplayBarHeight - 14));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 12));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.cardBg);

    if (ImGui::Begin("##ReplayStudioBar", nullptr, flags))
    {
        // Top row: status + clip name (left), time (right)
        if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
        ImGui::TextColored(pal.accent, "%s", clips_.IsExporting() ? "Exporting..." : (clips_.IsPlaybackPaused() ? "Paused" : "Playing"));
        if (UI::GetFonts().bold) ImGui::PopFont();
        ImGui::SameLine(0, 12);
        ImGui::TextUnformatted(clips_.ActiveClipName().c_str());

        std::string timeStr = FormatClipTime(clips_.CurrentPlaybackFrame()) + " / " +
                              FormatClipTime(clips_.TotalPlaybackFrames());
        float tw = ImGui::CalcTextSize(timeStr.c_str()).x;
        ImGui::SameLine(ImGui::GetWindowWidth() - tw - 24);
        ImGui::TextColored(pal.textSecondary, "%s", timeStr.c_str());

        // Scrubber timeline with keyframe markers
        uint32_t total = std::max<uint32_t>(1, clips_.TotalPlaybackFrames());
        int curFrame = static_cast<int>(clips_.CurrentPlaybackFrame());
        ImVec2 barStart = ImGui::GetCursorScreenPos();
        float barW = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(barW);
        if (ImGui::SliderInt("##ClipScrub", &curFrame, 0, static_cast<int>(total - 1), ""))
        {
            clips_.SeekToFrame(emulator_, static_cast<uint32_t>(curFrame));
        }

        // Draw camera keyframe diamond markers on timeline
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (const auto& kf : clips_.Keyframes())
        {
            float t = static_cast<float>(kf.frame) / static_cast<float>(total);
            float kx = barStart.x + t * barW;
            float ky = barStart.y + 11.0f;
            dl->AddQuadFilled(ImVec2(kx, ky - 5), ImVec2(kx + 5, ky), ImVec2(kx, ky + 5), ImVec2(kx - 5, ky),
                              ImGui::ColorConvertFloat4ToU32(pal.accent));
        }

        // Bottom controls row: Play/Pause | Step | Add Camera Key | Clear Keys | Export MP4 | Close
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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.cardBg);
    if (ImGui::Begin("##FpsBadge", nullptr, flags))
    {
        if (clips_.IsRecording())
        {
            ImGui::TextColored(pal.danger, "REC  %s", FormatClipTime(clips_.RecordedFrames()).c_str());
        }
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
    ImGui::PopStyleVar();
}

void AppUI::RenderToast(int windowW, int windowH)
{
    if (toastMsg_.empty() || ImGui::GetTime() > toastExpireTime_) return;
    const auto& pal = UI::Palette();
    ImVec2 ts = ImGui::CalcTextSize(toastMsg_.c_str());
    float w = ts.x + 36.0f;
    ImGui::SetNextWindowPos(ImVec2((windowW - w) * 0.5f, static_cast<float>(windowH) - 62.0f));
    ImGui::SetNextWindowSize(ImVec2(w, 38.0f));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 19.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal.accent);
    if (ImGui::Begin("##Toast", nullptr, flags))
    {
        ImGui::TextColored(ImVec4(1, 1, 1, 1), "%s", toastMsg_.c_str());
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// =============================================================================
// TAB 1: GAMES
// =============================================================================
void AppUI::RenderTabGames()
{
    const auto& pal = UI::Palette();

    // Top Action Row: Search + Add Folder + Open ROM + Rescan
    ImGui::SetNextItemWidth(320);
    ImGui::InputTextWithHint("##GameSearch", "Search games by title or Game ID...", searchBuf_, sizeof(searchBuf_));
    ImGui::SameLine(0, 12);

    if (UI::PillButton("+ Add Folder", false, ImVec2(126, 34)))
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
    if (UI::PillButton("Open .nds ROM", true, ImVec2(138, 34)))
    {
        std::string rom = OpenFileDialog("Open Nintendo DS ROM", "Nintendo DS ROMs (*.nds;*.srl)|*.nds;*.srl|All Files (*.*)|*.*");
        if (!rom.empty())
        {
            if (emulator_.LoadROM(rom))
            {
                library_.AddSingleRom(rom, config_.packsDir);
                config_.Save();
                menuOpen_ = false;
                NotifyStatus("Playing " + emulator_.CurrentGameTitle());
            }
        }
    }
    ImGui::SameLine(0, 8);
    if (UI::PillButton("Refresh", false, ImVec2(90, 34)))
    {
        library_.ScanFolders(config_.romFolders, config_.packsDir);
    }

    if (!config_.romFolders.empty())
    {
        if (UI::GetFonts().small) ImGui::PushFont(UI::GetFonts().small);
        ImGui::TextColored(pal.textSecondary, "Folders:");
        for (size_t fi = 0; fi < config_.romFolders.size(); ++fi)
        {
            ImGui::SameLine(0, 8);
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
            ImGui::PopID();
        }
        if (UI::GetFonts().small) ImGui::PopFont();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    const auto& games = library_.Games();
    if (games.empty())
    {
        UI::BeginGlassCard("##EmptyLib", ImVec2(0, 260));
        ImGui::Spacing();
        if (UI::GetFonts().title) ImGui::PushFont(UI::GetFonts().title);
        ImGui::TextColored(pal.accent, "Welcome to reDS");
        if (UI::GetFonts().title) ImGui::PopFont();
        ImGui::Spacing();
        ImGui::TextWrapped("A Remastered Nintendo DS Experience built on melonDS 1.1 with true 16:9 widescreen 3D, "
                           "MXAO ambient occlusion, real-time sun shadows, rim light, smoothed tessellated models, "
                           "3D billboard replacements, per-game remaster packs, and 3D replay camera keyframes.");
        ImGui::Spacing();
        ImGui::TextColored(pal.textSecondary, "Click 'Open .nds ROM', '+ Add Folder', or drag-and-drop any .nds file onto this window to start.");
        ImGui::Spacing();
        ImGui::TextColored(pal.textSecondary, "Shortcuts while playing: Tab = Menu | F1 = Live Lighting Drawer | F2 = Free Camera | F5-F10 = Quick Load | Shift+F5-F10 = Quick Save | . = Step Frame");
        UI::EndGlassCard();
        return;
    }

    // Responsive rounded card grid!
    float availW = ImGui::GetContentRegionAvail().x;
    float cardW = 210.0f;
    float cardH = 240.0f;
    int cols = std::max(1, static_cast<int>((availW + 14.0f) / (cardW + 14.0f)));

    int shown = 0;
    for (const auto& g : games)
    {
        if (!ContainsCaseInsensitive(g.title, searchBuf_) &&
            !ContainsCaseInsensitive(g.subTitle, searchBuf_) &&
            !ContainsCaseInsensitive(g.gameCode, searchBuf_))
            continue;

        if (shown % cols != 0) ImGui::SameLine(0, 14);
        ImGui::PushID(g.romPath.c_str());

        UI::BeginGlassCard("##GameCard", ImVec2(cardW, cardH));
        // Cover / Icon art centered
        float artSize = g.hasCustomCover ? 104.0f : 76.0f;
        ImGui::SetCursorPosX((cardW - artSize) * 0.5f);
        if (g.iconTexId)
        {
            ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(g.iconTexId)), ImVec2(artSize, artSize));
        }
        else
        {
            ImGui::Dummy(ImVec2(artSize, artSize));
        }

        ImGui::Spacing();
        if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
        ImGui::TextWrapped("%s", g.title.c_str());
        if (UI::GetFonts().bold) ImGui::PopFont();
        if (!g.subTitle.empty())
        {
            if (UI::GetFonts().small) ImGui::PushFont(UI::GetFonts().small);
            ImGui::TextColored(pal.textSecondary, "%s", g.subTitle.c_str());
            if (UI::GetFonts().small) ImGui::PopFont();
        }

        if (UI::GetFonts().small) ImGui::PushFont(UI::GetFonts().small);
        ImGui::TextColored(pal.textSecondary, "%s | %s", g.gameCode.c_str(), g.region.c_str());
        if (g.hasRemasterPack)
        {
            ImGui::SameLine();
            ImGui::TextColored(pal.accent, "[Pack]");
        }
        if (UI::GetFonts().small) ImGui::PopFont();

        ImGui::SetCursorPosY(cardH - 42);
        if (UI::PillButton("Play", true, ImVec2(-1, 30)))
        {
            if (emulator_.LoadROM(g.romPath))
            {
                config_.Save();
                menuOpen_ = false;
                NotifyStatus("Launched " + g.title);
            }
        }
        UI::EndGlassCard();
        ImGui::PopID();
        ++shown;
    }
}

// =============================================================================
// TAB 2: STATES (100% compatible with melonDS 1.1 .mln save states! Match 02:56!)
// =============================================================================
void AppUI::RenderTabStates()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded())
    {
        ImGui::TextColored(pal.textSecondary, "Load a game to manage melonDS-compatible save states.");
        return;
    }

    ImGui::TextColored(pal.accent, "Built on melonDS 1.1");
    ImGui::SameLine(0, 10);
    ImGui::TextColored(pal.textSecondary, "reDS and melonDS can load each other's .mln save states seamlessly.");
    ImGui::Spacing();

    float availW = ImGui::GetContentRegionAvail().x;
    float leftW = std::min(380.0f, availW * 0.40f);

    // LEFT COLUMN: Quick Slots (Resume + Slot 1..6)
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

        // Thumbnail box (64x44)
        if (s.exists && s.thumbTexId)
        {
            ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(s.thumbTexId)), ImVec2(64, 44));
        }
        else
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.12f, 0.14f, 0.18f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.65f, 0.70f, 0.78f, 1.0f));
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
            ImGui::TextColored(pal.textSecondary, "F%d to load  |  Shift+F%d to save", 4 + i, 4 + i);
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
    UI::EndGlassCard();

    ImGui::SameLine(0, 18);

    // RIGHT COLUMN: Named Saved States Gallery + melonDS .mln Import/Export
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
        std::string p = OpenFileDialog("Load melonDS Save State", "melonDS Save State (*.mln;*.ml1;*.ml2;*.ml3;*.ml4;*.ml5;*.ml6;*.ml7;*.ml8)|*.mln;*.ml1;*.ml2;*.ml3;*.ml4;*.ml5;*.ml6;*.ml7;*.ml8|All Files (*.*)|*.*");
        if (!p.empty() && emulator_.LoadStateFromFile(p))
        {
            menuOpen_ = false;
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
                ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(st.thumbTexId)), ImVec2(itemW - 32, 102));
            else
                ImGui::Dummy(ImVec2(itemW - 32, 102));

            if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
            ImGui::TextUnformatted(st.name.c_str());
            if (UI::GetFonts().bold) ImGui::PopFont();

            if (UI::PillButton("Load", true, ImVec2(80, 26)))
            {
                if (emulator_.LoadStateFromFile(st.filePath))
                {
                    menuOpen_ = false;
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
// TAB 3: CLIPS (3D Replay Studio + Free Camera Keyframes + MP4 Export!)
// =============================================================================
void AppUI::RenderTabClips()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded())
    {
        ImGui::TextColored(pal.textSecondary, "Load a game to record and replay 3D clips with custom camera moves.");
        return;
    }

    UI::BeginGlassCard("##ClipRecCard", ImVec2(0, 128));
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
        ch |= UI::CleanSliderFloat("Target aspect ratio", &d.aspectRatio, 1.33f, 2.40f, "%.2f");

    const char* mainOpts[3] = {"Auto (3D)", "Top", "Bottom"};
    ImGui::TextUnformatted("Primary 3D screen");
    ch |= UI::SegmentedControl("##Main3DScreen", &d.main3DScreen, mainOpts, 3);
    ch |= UI::SettingToggleRow("Swap main & sub screens", "Flip primary and secondary screens", &d.swapScreens);

    ImGui::Separator();
    ImGui::Spacing();
    ch |= UI::CleanSliderFloat("Camera FOV scale", &d.cameraFovScale, 0.70f, 1.45f, "%.2f");
    ch |= UI::CleanSliderFloat("Camera zoom", &d.cameraZoom, 0.65f, 1.65f, "%.2f");
    UI::EndGlassCard();

    ImGui::SameLine(0, 18);

    UI::BeginGlassCard("##DisplayRight", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Floating Subscreen / Map Overlay (PiP)");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::TextColored(UI::Palette().textSecondary, "Tip: Hold Alt + Drag on the PiP overlay while playing to reposition it directly!");
    ImGui::Spacing();

    ch |= UI::SettingToggleRow("Show floating PiP subscreen", "Display secondary screen as rounded overlay card", &d.showPiP);
    if (d.showPiP)
    {
        ch |= UI::CleanSliderFloat("Horizontal position", &d.pipX, 0.0f, 1.0f, "%.2f");
        ch |= UI::CleanSliderFloat("Vertical position", &d.pipY, 0.0f, 1.0f, "%.2f");
        ch |= UI::CleanSliderFloat("PiP size (% width)", &d.pipWidth, 0.12f, 0.45f, "%.2f");
        ch |= UI::CleanSliderFloat("Opacity", &d.pipOpacity, 0.30f, 1.0f, "%.2f");
        ch |= UI::CleanSliderFloat("Corner radius (px)", &d.pipCornerRadius, 0.0f, 24.0f, "%.0f");

        ImGui::Separator();
        ch |= UI::SettingToggleRow("Crop PiP region", "Show only a minimap or HUD area of the secondary screen", &d.pipCropEnabled);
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
// TAB 5: GRAPHICS & LIGHTING
// =============================================================================
void AppUI::RenderTabGraphics()
{
    auto& g = config_.graphics;
    auto& l = g.lighting;
    bool ch = false;

    float halfW = (ImGui::GetContentRegionAvail().x - 18.0f) * 0.5f;

    // LEFT: Lighting (identical controls to live drawer & video 00:50-00:54!)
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

    ImGui::Separator();
    ch |= UI::SettingToggleRow("Smoothed models", "Smoother versions of game models (GPU PN-Triangles)", &l.smoothedModels);
    if (l.smoothedModels)
    {
        ch |= UI::CleanSliderInt("Mesh subdivision", &l.smoothSubdivision, 2, 16, "%dx");
        ch |= UI::CleanSliderFloat("Curvature strength", &l.smoothStrength, 0.1f, 1.0f, "%.2f");
    }

    ch |= UI::SettingToggleRow("Billboard models", "Replace flat pictures with 3D models", &l.billboardModels);
    if (l.billboardModels)
        ch |= UI::CleanSliderFloat("3D billboard scale", &l.billboardScale, 0.6f, 1.6f, "%.2f");

    ch |= UI::SettingToggleRow("Sun shadows", "Shadows cast by the sun (2048x2048 PCF)", &l.sunShadows);
    if (l.sunShadows)
    {
        ch |= UI::CleanSliderFloat("Sun azimuth", &l.sunAzimuth, -180.0f, 180.0f, "%.0f");
        ch |= UI::CleanSliderFloat("Sun elevation", &l.sunElevation, 10.0f, 85.0f, "%.0f");
        ch |= UI::CleanSliderFloat("Shadow intensity", &l.shadowIntensity, 0.1f, 0.85f, "%.2f");
    }

    ch |= UI::SettingToggleRow("Rim light", "Light along the edges of objects", &l.rimLight);
    if (l.rimLight)
    {
        ch |= UI::CleanSliderFloat("Rim intensity", &l.rimIntensity, 0.05f, 1.2f, "%.2f");
        ch |= UI::CleanSliderFloat("Rim sharpness", &l.rimPower, 1.2f, 6.0f, "%.1f");
    }
    UI::EndGlassCard();

    ImGui::SameLine(0, 18);

    // RIGHT: Resolution, Upscaling, 60fps Interpolation, Post-Processing
    UI::BeginGlassCard("##GfxQuality", ImVec2(0, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Renderer & Post-Processing");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    ch |= UI::SettingToggleRow("Enable reDS Remaster Renderer", "Turn off for raw native DS look comparison", &g.useEnhancedRenderer);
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

    ImGui::Separator();
    ch |= UI::SettingToggleRow("Bloom", "Soft highlight glow", &l.bloomEnabled);
    if (l.bloomEnabled)
        ch |= UI::CleanSliderFloat("Bloom intensity", &l.bloomIntensity, 0.0f, 0.6f, "%.2f");

    ch |= UI::CleanSliderFloat("Saturation", &l.saturation, 0.5f, 1.6f, "%.2f");
    ch |= UI::CleanSliderFloat("Contrast", &l.contrast, 0.7f, 1.4f, "%.2f");
    ch |= UI::CleanSliderFloat("Brightness", &l.brightness, 0.7f, 1.3f, "%.2f");

    ImGui::Separator();
    bool dark = config_.darkTheme;
    if (UI::SettingToggleRow("Dark Glass UI Theme", "Switch between Light Apple Glass and Dark Glass", &dark))
    {
        config_.darkTheme = dark;
        UI::ApplyTheme(dark);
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

    UI::BeginGlassCard("##SoundCard", ImVec2(560, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Audio Engine (melonDS SPU 48kHz)");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::Spacing();

    ch |= UI::CleanSliderFloat("Master volume", &s.masterVolume, 0.0f, 1.5f, "%.2f");
    ch |= UI::SettingToggleRow("Mute audio", "Silence emulator sound output", &s.muted);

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
        {
            rebindingKeyIdx_ = i;
        }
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
        ImGui::TextColored(pal.textSecondary, "Load a game to manage Action Replay cheats (including 60 FPS & camera codes).");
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
// TAB 9: PACKS (Per-Game Remaster Packs)
// =============================================================================
void AppUI::RenderTabPacks()
{
    const auto& pal = UI::Palette();
    float halfW = (ImGui::GetContentRegionAvail().x - 18.0f) * 0.55f;

    UI::BeginGlassCard("##PacksList", ImVec2(halfW, 0));
    if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
    ImGui::TextUnformatted("Installed Remaster Packs");
    if (UI::GetFonts().bold) ImGui::PopFont();
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 95);
    if (UI::PillButton("Rescan", false, ImVec2(90, 28)))
        packs_.ScanPacks(config_.packsDir);

    UI::SettingToggleRow("Auto-load matching pack on game launch", "Automatically applies per-game widescreen, PiP, lighting & assets", &config_.autoLoadRemasterPack);
    ImGui::Separator();
    ImGui::Spacing();

    for (size_t i = 0; i < packs_.Packs().size(); ++i)
    {
        const auto& p = packs_.Packs()[i];
        bool isActive = (packs_.ActivePackId() == p.id);
        ImGui::PushID(static_cast<int>(i));

        if (UI::GetFonts().bold) ImGui::PushFont(UI::GetFonts().bold);
        ImGui::Text("%s  [%s]", p.title.c_str(), p.id.c_str());
        if (UI::GetFonts().bold) ImGui::PopFont();
        if (isActive)
        {
            ImGui::SameLine(0, 8);
            ImGui::TextColored(pal.success, "ACTIVE");
        }
        if (UI::GetFonts().small) ImGui::PushFont(UI::GetFonts().small);
        ImGui::TextColored(pal.textSecondary, "by %s  |  v%s  -  %s", p.author.c_str(), p.version.c_str(), p.description.c_str());
        if (UI::GetFonts().small) ImGui::PopFont();

        if (UI::PillButton(isActive ? "Re-apply Pack" : "Apply Pack", !isActive, ImVec2(126, 28)))
        {
            packs_.ApplyPack(p, config_, assets_);
            config_.Save();
            NotifyStatus("Applied Remaster Pack: " + p.title);
        }
        ImGui::Separator();
        ImGui::Spacing();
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

        ImGui::Text("Game ID: %s", emulator_.CurrentGameCode().c_str());
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("Pack Title", packTitleBuf_, sizeof(packTitleBuf_));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("Author", packAuthorBuf_, sizeof(packAuthorBuf_));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("Description", packDescBuf_, sizeof(packDescBuf_));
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
// TAB 10: ASSETS (Live Texture & 3D Mesh Inspector / Dumper / HD Replacer!)
// =============================================================================
void AppUI::RenderTabAssets()
{
    const auto& pal = UI::Palette();
    if (!emulator_.IsLoaded() || !emulator_.GetNDS())
    {
        ImGui::TextColored(pal.textSecondary, "Load a 3D game to inspect live VRAM textures, dump assets, and hot-swap HD textures or 3D models (.obj/.glb).");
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

    // LEFT: Live Textures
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

    // RIGHT: Live 3D Mesh Groups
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
