#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <SDL.h>
#include "core/Config.h"
#include "ARCodeFile.h"

namespace melonDS
{
class NDS;
}

namespace reDS
{

class RemasterRenderer3D;
class AssetManager;
class RemasterPackManager;
class ClipRecorder;

struct InputState
{
    // Bitmask matching DS KEYINPUT (1 = released, 0 = pressed)
    // Bits 0..9: A,B,Select,Start,Right,Left,Up,Down,R,L
    // Bits 10..11: X,Y
    uint32_t keyMask = 0x0FFF;
    bool touching = false;
    uint16_t touchX = 0;
    uint16_t touchY = 0;
    bool lidClosed = false;
};

struct SavedStateEntry
{
    std::string name;
    std::string filePath;
    std::string thumbPath;
    uint64_t timestamp = 0;
    uint32_t thumbTexId = 0;
    int thumbW = 0;
    int thumbH = 0;
    int quickSlot = -1; // 0 = Resume, 1..6 = Quick Slot 1..6, -1 = Named state
    bool exists = false;
};

struct CheatEntry
{
    std::string name;
    std::string description;
    std::string codeText; // Multi-line "XXXXXXXX YYYYYYYY"
    bool enabled = false;
};

class Emulator
{
public:
    Emulator(AppConfig& config,
             AssetManager& assets,
             RemasterPackManager& packs,
             ClipRecorder& clips);
    ~Emulator();

    bool InitializeAudio();
    void Shutdown();

    bool LoadROM(const std::string& romPath, bool allowAutoResume = true);
    bool LastLoadResumed() const { return lastLoadResumed_; }
    void UnloadROM();
    void Reset();

    // Emulation execution
    void SetPaused(bool paused) { paused_ = paused; }
    bool IsPaused() const { return paused_; }
    void RequestStepFrame() { stepFrames_++; }
    void SetFastForward(bool ff) { fastForward_ = ff; }
    bool IsFastForward() const { return fastForward_; }
    bool IsLoaded() const { return nds_ != nullptr; }

    void SetInput(const InputState& input);
    const InputState& CurrentInput() const { return currentInput_; }

    // Runs one DS frame (60Hz) — or skips if paused unless step requested
    bool StepEmulation(bool allowStep = true);

    // Save States — 100% binary compatible with melonDS 1.1 (.mln)
    bool SaveStateToFile(const std::string& mlnPath, const std::string& thumbPath = "");
    bool LoadStateFromFile(const std::string& mlnPath);
    bool SaveStateToMemory(std::vector<uint8_t>& outData);
    bool LoadStateFromMemory(const std::vector<uint8_t>& data);

    bool SaveQuickSlot(int slot); // 0=Resume, 1..6=Quick slots
    bool LoadQuickSlot(int slot);
    bool SaveNamedState(const std::string& name);
    bool DeleteSavedState(const SavedStateEntry& entry);
    void RefreshSavedStates();
    const std::array<SavedStateEntry, 7>& QuickSlots() const { return quickSlots_; }
    const std::vector<SavedStateEntry>& NamedStates() const { return namedStates_; }

    // Cheats
    void ApplyCheats();
    void LoadCheatsForCurrentGame();
    void SaveCheatsForCurrentGame();
    std::vector<CheatEntry>& Cheats() { return cheats_; }
    bool AddCheat(const std::string& name, const std::string& codeText, bool enabled = true);

    // Current game metadata
    const std::string& CurrentRomPath() const { return currentRomPath_; }
    const std::string& CurrentGameTitle() const { return currentGameTitle_; }
    const std::string& CurrentGameCode() const { return currentGameCode_; }
    const std::string& CurrentMakerCode() const { return currentMakerCode_; }
    uint8_t CurrentRomRevision() const { return currentRomRevision_; }
    uint8_t CurrentUnitCode() const { return currentUnitCode_; }
    uint64_t CurrentRomSize() const { return currentRomSize_; }

    // Battery save import (.sav / DeSmuME .dsv)
    bool ImportBatterySave(const std::string& savPath);

    // Renderer access
    RemasterRenderer3D* GetRenderer() const { return rendererPtr_; }
    melonDS::NDS* GetNDS() const { return nds_.get(); }
    bool Is3DOnTopScreen() const;

    // Audio & CPU JIT updates
    void ApplyAudioSettings();
    void ApplyJITSettings();
    bool IsJITActive() const;
    void SetSessionMuted(bool muted) { sessionMuted_ = muted; }
    bool IsSessionMuted() const { return sessionMuted_; }
    void SetAudioPaused(bool paused) { audioPaused_ = paused; }
    bool IsEffectivelyMuted() const { return config_.sound.muted || sessionMuted_; }
    void ClearAudioBuffer();

    // Stats
    float CurrentFps() const { return currentFps_; }
    uint64_t TotalFrames() const { return totalFrames_; }

    // Thumbnail capture helper (called by UI/Compositor to supply latest composited RGBA frame)
    void UpdateLastPreviewRGBA(const uint8_t* rgba, int w, int h);

private:
    void SaveBatteryToDisk(const uint8_t* data, uint32_t len);
    std::string GetSaveFilePath() const;
    std::string GetGameStatesDir() const;
    std::string GetQuickSlotPath(int slot) const;
    std::string GetQuickSlotThumbPath(int slot) const;
    std::string GetCheatsPath() const;
    void LoadThumbnailTexture(SavedStateEntry& entry);
    void FreeThumbnailTextures();

    static void SDLAudioCallback(void* userdata, uint8_t* stream, int len);
    void FillAudioStream(int16_t* out, int stereoSamples);
    void DrainSPUToRingBuffer();

    AppConfig& config_;
    AssetManager& assets_;
    RemasterPackManager& packs_;
    ClipRecorder& clips_;

    std::unique_ptr<melonDS::NDS> nds_;
    RemasterRenderer3D* rendererPtr_ = nullptr; // Owned by nds_->GPU.GPU3D

    std::string currentRomPath_;
    std::string currentGameTitle_;
    std::string currentGameCode_;
    std::string currentMakerCode_;
    uint8_t currentRomRevision_ = 0;
    uint8_t currentUnitCode_ = 0;
    uint64_t currentRomSize_ = 0;

    bool paused_ = false;
    bool fastForward_ = false;
    bool lastLoadResumed_ = false;
    int stepFrames_ = 0;
    InputState currentInput_{};

    // Audio ring buffer (interleaved stereo s16) with DRC & cold-start priming
    SDL_AudioDeviceID audioDevice_ = 0;
    double obtainedSampleRate_ = 48000.0;
    std::atomic<bool> sessionMuted_{false};
    std::atomic<bool> audioPaused_{false};
    std::mutex audioMutex_;
    std::vector<int16_t> audioRing_;
    size_t audioReadPos_ = 0;
    size_t audioWritePos_ = 0;
    size_t audioCount_ = 0;
    double audioFracPos_ = 0.0;
    double audioResampRate_ = 1.0;
    bool audioPrimed_ = false;
    int audioFadeInSamples_ = 0;
    float audioLastL_ = 0.0f;
    float audioLastR_ = 0.0f;

    // States & cheats
    std::array<SavedStateEntry, 7> quickSlots_{};
    std::vector<SavedStateEntry> namedStates_;
    std::vector<CheatEntry> cheats_;

    // Preview snapshot for savestate thumbnails
    std::vector<uint8_t> lastPreviewRGBA_;
    int lastPreviewW_ = 0;
    int lastPreviewH_ = 0;

    // Timing/FPS
    uint64_t totalFrames_ = 0;
    uint64_t fpsFrameCount_ = 0;
    uint64_t fpsLastTickMs_ = 0;
    float currentFps_ = 0.0f;
};

} // namespace reDS
