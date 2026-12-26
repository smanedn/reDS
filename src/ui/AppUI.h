#pragma once

#include <string>

#include "core/AssetManager.h"
#include "core/ClipRecorder.h"
#include "core/Config.h"
#include "core/Emulator.h"
#include "core/GameLibrary.h"
#include "core/RemasterPack.h"
#include "renderer/DisplayCompositor.h"

namespace reDS
{

enum class MainTab : int
{
    Games = 0,
    States = 1,
    Clips = 2,
    Display = 3,
    Graphics = 4,
    Sound = 5,
    Controls = 6,
    Cheats = 7,
    Packs = 8,
    Assets = 9
};

class AppUI
{
public:
    AppUI(AppConfig& config,
          Emulator& emulator,
          GameLibrary& library,
          RemasterPackManager& packs,
          AssetManager& assets,
          ClipRecorder& clips,
          DisplayCompositor& compositor);

    // Draws the complete Koji-styled reDS interface
    void Render(int windowW, int windowH);

    // Computes where the game viewport should render
    void GetGameViewportArea(int windowW, int windowH,
                             float& outX, float& outY, float& outW, float& outH) const;

    bool IsMenuOpen() const { return menuOpen_; }
    void SetMenuOpen(bool open)
    {
        menuOpen_ = open;
        if (!open) inGameQuickMenu_ = false;
    }
    void SetActiveTab(MainTab tab)
    {
        activeTab_ = tab;
        inGameQuickMenu_ = false;
    }
    void ToggleMenu()
    {
        if (!menuOpen_)
        {
            menuOpen_ = true;
            inGameQuickMenu_ = emulator_.IsLoaded();
        }
        else
        {
            menuOpen_ = false;
            inGameQuickMenu_ = false;
        }
    }

    bool IsInGameQuickMenu() const { return menuOpen_ && inGameQuickMenu_ && emulator_.IsLoaded(); }
    void SetInGameQuickMenu(bool quick) { inGameQuickMenu_ = quick; }

    bool IsLightingDrawerOpen() const { return lightingDrawerOpen_; }
    void SetLightingDrawerOpen(bool open) { lightingDrawerOpen_ = open; }
    void ToggleLightingDrawer() { lightingDrawerOpen_ = !lightingDrawerOpen_; }

    bool ConsumeScreenshotRequest()
    {
        bool r = screenshotRequested_;
        screenshotRequested_ = false;
        return r;
    }

    bool WantsKeyboardCapture() const;
    bool WantsMouseCapture() const;

    int RebindControlIndex() const { return rebindingKeyIdx_; }
    void FinishRebindKey(int scancode);

    void NotifyStatus(const std::string& msg);

private:
    void RenderTopNavBar(int windowW);
    void RenderControlCenter(int windowW, int windowH);
    void RenderInGameOverlay(int windowW, int windowH);
    void RenderLiveLightingDrawer(int windowW, int windowH);
    void RenderReplayStudioBar(int windowW, int windowH);
    void RenderPausedBanner(int windowW);
    void RenderFpsBadge();
    void RenderToast(int windowW, int windowH);

    // All 10 reDS Tabs
    void RenderTabGames();
    void RenderTabStates();
    void RenderTabClips();
    void RenderTabDisplay();
    void RenderTabGraphics();
    void RenderTabSound();
    void RenderTabControls();
    void RenderTabCheats();
    void RenderTabPacks();
    void RenderTabAssets();

    void ToggleSoundMute();
    void CloseActiveGame();

    AppConfig& config_;
    Emulator& emulator_;
    GameLibrary& library_;
    RemasterPackManager& packs_;
    AssetManager& assets_;
    ClipRecorder& clips_;
    DisplayCompositor& compositor_;

    MainTab activeTab_ = MainTab::Games;
    bool menuOpen_ = true;
    bool inGameQuickMenu_ = false;
    bool lightingDrawerOpen_ = false;
    bool screenshotRequested_ = false;
    int rebindingKeyIdx_ = -1;
    int selectedGameIdx_ = 0;

    // Rolling FPS history for Koji Activity & Performance widget
    float fpsHistory_[48]{};
    int fpsHistoryHead_ = 0;
    double lastFpsSampleTime_ = -1.0;

    // Input text buffers
    char searchBuf_[128]{};
    char newStateName_[128] = "Checkpoint";
    char newClipName_[128] = "Spin attack";
    char newCheatName_[128]{};
    char newCheatCode_[512]{};
    char packTitleBuf_[128]{};
    char packAuthorBuf_[128] = "reDS User";
    char packDescBuf_[256] = "Custom reDS Remaster Pack";
    std::string lastPackGameCode_;

    std::string toastMsg_;
    double toastExpireTime_ = 0.0;
};

} // namespace reDS
