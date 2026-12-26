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

    // Draws the complete reDS interface (Top bar, Control Center overlay OR live Lighting drawer, Replay bar!)
    void Render(int windowW, int windowH);

    // Computes where the game viewport should render (adjusts automatically when Live Lighting Drawer is open!)
    void GetGameViewportArea(int windowW, int windowH,
                             float& outX, float& outY, float& outW, float& outH) const;

    bool IsMenuOpen() const { return menuOpen_; }
    void SetMenuOpen(bool open) { menuOpen_ = open; }
    void SetActiveTab(MainTab tab) { activeTab_ = tab; }
    void ToggleMenu() { menuOpen_ = !menuOpen_; }

    bool IsLightingDrawerOpen() const { return lightingDrawerOpen_; }
    void SetLightingDrawerOpen(bool open) { lightingDrawerOpen_ = open; }
    void ToggleLightingDrawer() { lightingDrawerOpen_ = !lightingDrawerOpen_; }

    bool WantsKeyboardCapture() const;
    bool WantsMouseCapture() const;

    int RebindControlIndex() const { return rebindingKeyIdx_; }
    void FinishRebindKey(int scancode);

    void NotifyStatus(const std::string& msg);

private:
    void RenderTopNavBar(int windowW);
    void RenderControlCenter(int windowW, int windowH);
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

    AppConfig& config_;
    Emulator& emulator_;
    GameLibrary& library_;
    RemasterPackManager& packs_;
    AssetManager& assets_;
    ClipRecorder& clips_;
    DisplayCompositor& compositor_;

    MainTab activeTab_ = MainTab::Games;
    bool menuOpen_ = true;
    bool lightingDrawerOpen_ = false;
    int rebindingKeyIdx_ = -1;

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
