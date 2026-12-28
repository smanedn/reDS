#include "core/Emulator.h"
#include "core/AssetManager.h"
#include "core/ClipRecorder.h"
#include "core/GeometryCapture.h"
#include "core/RemasterPack.h"
#include "renderer/RemasterRenderer3D.h"

#include "NDS.h"
#include "Args.h"
#include "NDSCart.h"
#include "Savestate.h"
#include "AREngine.h"
#include "SPU.h"
#include "PlatformOGL.h"

#include <stb_image.h>
#include <stb_image_write.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace reDS
{

using SaveWriteCallback = std::function<void(const uint8_t*, uint32_t, uint32_t, uint32_t)>;
using StopCallback = std::function<void(int)>;
using MicReadCallback = std::function<int(int16_t*, int)>;

void SetPlatformSaveCallback(SaveWriteCallback cb);
void SetPlatformStopCallback(StopCallback cb);
void SetPlatformMicCallback(MicReadCallback cb);

namespace
{
std::vector<uint8_t> ReadWholeFile(const std::string& path)
{
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
    if (!f.is_open()) return {};
    auto sz = f.tellg();
    if (sz <= 0) return {};
    f.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    f.read(reinterpret_cast<char*>(buf.data()), sz);
    return buf;
}

bool WriteWholeFile(const std::string& path, const void* data, size_t size)
{
    namespace fs = std::filesystem;
    fs::path p = fs::u8path(path);
    std::error_code ec;
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) return false;
    f.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    return f.good();
}

std::vector<uint32_t> ParseARCodeHex(const std::string& text)
{
    std::vector<uint32_t> words;
    std::istringstream iss(text);
    std::string tok;
    while (iss >> tok)
    {
        if (tok.size() >= 2 && tok[0] == '/' && tok[1] == '/')
        {
            std::string rest;
            std::getline(iss, rest);
            continue;
        }
        // Strip non-hex punctuation like '-' or ':'
        std::string clean;
        for (char c : tok)
        {
            if (std::isxdigit(static_cast<unsigned char>(c))) clean.push_back(c);
        }
        if (clean.size() == 8)
        {
            try
            {
                words.push_back(static_cast<uint32_t>(std::stoul(clean, nullptr, 16)));
            }
            catch (...) {}
        }
        else if (clean.size() == 16)
        {
            try
            {
                words.push_back(static_cast<uint32_t>(std::stoul(clean.substr(0, 8), nullptr, 16)));
                words.push_back(static_cast<uint32_t>(std::stoul(clean.substr(8, 8), nullptr, 16)));
            }
            catch (...) {}
        }
    }
    if (words.size() & 1) words.pop_back();
    return words;
}

std::string SanitizeFilename(const std::string& s)
{
    std::string out;
    for (char c : s)
    {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_')
            out.push_back(c);
        else
            out.push_back('_');
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.empty()) out = "State";
    return out;
}
} // namespace

Emulator::Emulator(AppConfig& config,
                   AssetManager& assets,
                   RemasterPackManager& packs,
                   ClipRecorder& clips)
    : config_(config), assets_(assets), packs_(packs), clips_(clips)
{
    // 48kHz stereo ring buffer (16384 stereo frames = ~341ms)
    audioRing_.resize(16384 * 2, 0);

    SetPlatformSaveCallback([this](const uint8_t* data, uint32_t len, uint32_t, uint32_t) {
        SaveBatteryToDisk(data, len);
    });

    SetPlatformStopCallback([this](int) {
        paused_ = true;
    });

    SetPlatformMicCallback([this](int16_t* data, int maxSamples) -> int {
        if (!config_.sound.micNoise || !data || maxSamples <= 0) return 0;
        static uint32_t rng = 0x12345678u;
        for (int i = 0; i < maxSamples; ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            data[i] = static_cast<int16_t>((rng >> 16) - 32768) / 4;
        }
        return maxSamples;
    });
}

Emulator::~Emulator()
{
    Shutdown();
}

bool Emulator::InitializeAudio()
{
    SDL_AudioSpec desired{};
    desired.freq = 48000;
    desired.format = AUDIO_S16SYS;
    desired.channels = 2;
    desired.samples = 512;
    desired.callback = &Emulator::SDLAudioCallback;
    desired.userdata = this;

    SDL_AudioSpec obtained{};
    audioDevice_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained, 0);
    if (audioDevice_ != 0)
    {
        obtainedSampleRate_ = (obtained.freq > 0) ? static_cast<double>(obtained.freq) : 48000.0;
        SDL_PauseAudioDevice(audioDevice_, 0);
        return true;
    }
    return false;
}

void Emulator::Shutdown()
{
    audioPaused_.store(true);
    sessionMuted_.store(true);
    if (nds_ && config_.saveResumeOnExit)
    {
        SaveQuickSlot(0);
    }
    if (audioDevice_ != 0)
    {
        SDL_PauseAudioDevice(audioDevice_, 1);
        SDL_CloseAudioDevice(audioDevice_);
        audioDevice_ = 0;
    }
    UnloadROM();
    FreeThumbnailTextures();

    SetPlatformSaveCallback(nullptr);
    SetPlatformStopCallback(nullptr);
    SetPlatformMicCallback(nullptr);
}

void Emulator::SDLAudioCallback(void* userdata, uint8_t* stream, int len)
{
    auto* self = static_cast<Emulator*>(userdata);
    int samples = len / (sizeof(int16_t) * 2);
    self->FillAudioStream(reinterpret_cast<int16_t*>(stream), samples);
}

void Emulator::FillAudioStream(int16_t* out, int stereoSamples)
{
    std::lock_guard<std::mutex> lock(audioMutex_);
    bool paused = audioPaused_.load();
    bool silence = config_.sound.muted || sessionMuted_.load() || paused;
    float vol = silence ? 0.0f : std::clamp(config_.sound.masterVolume, 0.0f, 1.5f);
    size_t ringSize = audioRing_.size();

    if (paused)
    {
        audioPrimed_ = false;
        audioFracPos_ = 0.0;
        audioResampRate_ = 1.0;
        for (int i = 0; i < stereoSamples; ++i)
        {
            audioLastL_ *= 0.96f;
            audioLastR_ *= 0.96f;
            out[i * 2 + 0] = 0;
            out[i * 2 + 1] = 0;
        }
        return;
    }

    size_t availStereo = audioCount_ / 2;
    if (!audioPrimed_)
    {
        // Cold-start priming: buffer ~33ms before starting playback to eliminate startup crackle
        if (availStereo >= 1600)
        {
            audioPrimed_ = true;
            audioFadeInSamples_ = 128;
        }
        else
        {
            for (int i = 0; i < stereoSamples; ++i)
            {
                audioLastL_ *= 0.992f;
                audioLastR_ *= 0.992f;
                int32_t sl = static_cast<int32_t>(audioLastL_ * vol);
                int32_t sr = static_cast<int32_t>(audioLastR_ * vol);
                out[i * 2 + 0] = static_cast<int16_t>(std::clamp(sl, -32768, 32767));
                out[i * 2 + 1] = static_cast<int16_t>(std::clamp(sr, -32768, 32767));
            }
            return;
        }
    }

    // Dynamic Rate Control (DRC): smoothly tracks target ~60ms watermark so 59.826Hz DS vs 60Hz host
    // NEVER causes ring buffer underruns or overruns (clicks/pops/crackling!)
    constexpr double kTargetStereo = 2880.0;
    double err = std::clamp((static_cast<double>(availStereo) - kTargetStereo) / kTargetStereo, -1.0, 1.0);
    double targetRate = 1.0 + 0.009 * err;
    audioResampRate_ = audioResampRate_ * 0.98 + targetRate * 0.02;

    for (int i = 0; i < stereoSamples; ++i)
    {
        float l = 0.0f, r = 0.0f;
        if (audioCount_ >= 4)
        {
            size_t nextPos = (audioReadPos_ + 2) % ringSize;
            float l0 = static_cast<float>(audioRing_[audioReadPos_ + 0]);
            float r0 = static_cast<float>(audioRing_[audioReadPos_ + 1]);
            float l1 = static_cast<float>(audioRing_[nextPos + 0]);
            float r1 = static_cast<float>(audioRing_[nextPos + 1]);
            float frac = static_cast<float>(audioFracPos_);
            l = l0 + (l1 - l0) * frac;
            r = r0 + (r1 - r0) * frac;

            if (audioFadeInSamples_ > 0)
            {
                float gain = static_cast<float>(128 - audioFadeInSamples_) / 128.0f;
                l *= gain;
                r *= gain;
                --audioFadeInSamples_;
            }

            audioLastL_ = l;
            audioLastR_ = r;

            audioFracPos_ += audioResampRate_;
            int step = static_cast<int>(audioFracPos_);
            if (step > 0)
            {
                int maxStep = static_cast<int>(audioCount_ / 2) - 1;
                if (step > maxStep) step = std::max(0, maxStep);
                audioFracPos_ -= static_cast<double>(step);
                audioReadPos_ = (audioReadPos_ + static_cast<size_t>(step) * 2) % ringSize;
                audioCount_ -= static_cast<size_t>(step) * 2;
            }
        }
        else
        {
            // Soft exponential decay on extreme underrun — zero harsh pop!
            audioLastL_ *= 0.992f;
            audioLastR_ *= 0.992f;
            l = audioLastL_;
            r = audioLastR_;
            audioPrimed_ = false;
        }

        int32_t sl = static_cast<int32_t>(l * vol);
        int32_t sr = static_cast<int32_t>(r * vol);
        out[i * 2 + 0] = static_cast<int16_t>(std::clamp(sl, -32768, 32767));
        out[i * 2 + 1] = static_cast<int16_t>(std::clamp(sr, -32768, 32767));
    }
}

void Emulator::ClearAudioBuffer()
{
    std::lock_guard<std::mutex> lock(audioMutex_);
    audioReadPos_ = 0;
    audioWritePos_ = 0;
    audioCount_ = 0;
    audioFracPos_ = 0.0;
    audioResampRate_ = 1.0;
    audioPrimed_ = false;
    audioFadeInSamples_ = 0;
    audioLastL_ = 0.0f;
    audioLastR_ = 0.0f;
}

void Emulator::DrainSPUToRingBuffer()
{
    if (!nds_) return;
    int16_t temp[4096];

    while (nds_->SPU.GetOutputSize() > 0)
    {
        int avail = nds_->SPU.GetOutputSize();
        int toRead = std::min(avail, 2048);
        int got = nds_->SPU.ReadOutput(temp, toRead);
        if (got <= 0) break;

        std::lock_guard<std::mutex> lock(audioMutex_);
        size_t ringSize = audioRing_.size();
        for (int i = 0; i < got; ++i)
        {
            if (audioCount_ + 2 > ringSize)
            {
                // Always drop a FULL stereo frame (2 samples) so L/R channels NEVER swap!
                audioReadPos_ = (audioReadPos_ + 2) % ringSize;
                audioCount_ -= 2;
            }
            audioRing_[audioWritePos_ + 0] = temp[i * 2 + 0];
            audioRing_[audioWritePos_ + 1] = temp[i * 2 + 1];
            audioWritePos_ = (audioWritePos_ + 2) % ringSize;
            audioCount_ += 2;
        }
    }
}

void Emulator::ApplyAudioSettings()
{
    if (!nds_) return;
    auto interp = static_cast<melonDS::AudioInterpolation>(
        std::clamp(config_.sound.interpolation, 0, 4));
    nds_->SPU.SetInterpolation(interp);
}

bool Emulator::IsJITActive() const
{
#ifdef JIT_ENABLED
    return nds_ && nds_->IsJITEnabled();
#else
    return false;
#endif
}

void Emulator::ApplyJITSettings()
{
#ifdef JIT_ENABLED
    if (!nds_) return;
    if (config_.enableJIT)
    {
        melonDS::JITArgs jitArgs{};
        jitArgs.MaxBlockSize = 32;
        jitArgs.LiteralOptimizations = true;
        jitArgs.BranchOptimizations = true;
        jitArgs.FastMemory = config_.jitFastMemory;
        nds_->SetJITArgs(jitArgs);
    }
    else
    {
        nds_->SetJITArgs(std::nullopt);
    }
#endif
}

bool Emulator::LoadROM(const std::string& romPath, bool allowAutoResume)
{
    lastLoadResumed_ = false;
    auto romData = ReadWholeFile(romPath);
    if (romData.size() < 0x200)
        return false;

    if (nds_ && config_.saveResumeOnExit)
        SaveQuickSlot(0);

    UnloadROM();

    // Load matching .sav battery save if it exists next to the ROM (melonDS convention!)
    melonDS::NDSCart::NDSCartArgs cartArgs{};
    std::filesystem::path savPath = std::filesystem::u8path(romPath);
    savPath.replace_extension(".sav");
    auto savBytes = ReadWholeFile(savPath.u8string().empty() ? savPath.string() : savPath.string());
    if (!savBytes.empty())
    {
        cartArgs.SRAM = std::make_unique<melonDS::u8[]>(savBytes.size());
        std::memcpy(cartArgs.SRAM.get(), savBytes.data(), savBytes.size());
        cartArgs.SRAMLength = static_cast<melonDS::u32>(savBytes.size());
    }

    auto romPtr = std::make_unique<melonDS::u8[]>(romData.size());
    std::memcpy(romPtr.get(), romData.data(), romData.size());

    auto cart = melonDS::NDSCart::ParseROM(std::move(romPtr),
                                           static_cast<melonDS::u32>(romData.size()),
                                           this,
                                           std::move(cartArgs));
    if (!cart)
        return false;

    // Extract title, 4-char game code, maker code, revision & size
    const auto& hdr = cart->GetHeader();
    currentGameCode_ = std::string(hdr.GameCode, 4);
    for (char& c : currentGameCode_)
    {
        if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
    }
    currentMakerCode_.assign(hdr.MakerCode, 2);
    for (char& c : currentMakerCode_)
    {
        if (!std::isalnum(static_cast<unsigned char>(c))) c = '0';
    }
    currentRomRevision_ = hdr.ROMVersion;
    currentUnitCode_ = hdr.UnitCode;
    currentRomSize_ = romData.size();
    currentGameTitle_.assign(hdr.GameTitle, strnlen(hdr.GameTitle, 12));
    if (currentGameTitle_.empty())
        currentGameTitle_ = std::filesystem::u8path(romPath).stem().string();
    currentRomPath_ = romPath;
    config_.lastRomPath = romPath;

    // Build NDSArgs (supports FreeBIOS direct boot AND optional external BIOS/firmware)
    melonDS::NDSArgs args{};
    args.OutputSampleRate = obtainedSampleRate_;
    args.Interpolation = static_cast<melonDS::AudioInterpolation>(std::clamp(config_.sound.interpolation, 0, 4));
#ifdef JIT_ENABLED
    if (config_.enableJIT)
    {
        melonDS::JITArgs jitArgs{};
        jitArgs.MaxBlockSize = 32;
        jitArgs.LiteralOptimizations = true;
        jitArgs.BranchOptimizations = true;
        jitArgs.FastMemory = config_.jitFastMemory;
        args.JIT = jitArgs;
    }
    else
    {
        args.JIT = std::nullopt;
    }
#endif

    if (!config_.bios9Path.empty())
    {
        auto b9 = ReadWholeFile(config_.bios9Path);
        if (b9.size() == melonDS::ARM9BIOSSize)
            std::memcpy(args.ARM9BIOS->data(), b9.data(), melonDS::ARM9BIOSSize);
    }
    if (!config_.bios7Path.empty())
    {
        auto b7 = ReadWholeFile(config_.bios7Path);
        if (b7.size() == melonDS::ARM7BIOSSize)
            std::memcpy(args.ARM7BIOS->data(), b7.data(), melonDS::ARM7BIOSSize);
    }
    if (!config_.firmwarePath.empty())
    {
        auto fw = ReadWholeFile(config_.firmwarePath);
        if (!fw.empty())
            args.Firmware = melonDS::Firmware(fw.data(), static_cast<melonDS::u32>(fw.size()));
    }

    // Create custom reDS OpenGL 4.3 Remaster Renderer!
    auto remasterRenderer = RemasterRenderer3D::Create(config_, assets_);
    if (!remasterRenderer)
        return false;
    rendererPtr_ = remasterRenderer.get();
    args.Renderer3D = std::move(remasterRenderer);

    GeometryCapture::Instance().Reset();
    assets_.ClearFrameCatalog();

    nds_ = std::make_unique<melonDS::NDS>(std::move(args), this);
    nds_->SetNDSCart(std::move(cart));
    nds_->Reset();
    nds_->SetupDirectBoot(romPath);
    nds_->Start();

    paused_ = false;
    stepFrames_ = 0;
    totalFrames_ = 0;
    fpsFrameCount_ = 0;
    fpsLastTickMs_ = SDL_GetTicks64();

    // Auto-load per-game Remaster Pack & cheats & saved states!
    if (config_.autoLoadRemasterPack)
    {
        packs_.ActivatePackForGame(currentGameCode_, config_, assets_);
    }
    LoadCheatsForCurrentGame();
    ApplyCheats();
    RefreshSavedStates();

    if (allowAutoResume && config_.autoLoadResume && quickSlots_[0].exists)
    {
        if (LoadQuickSlot(0))
            lastLoadResumed_ = true;
    }

    return true;
}

void Emulator::UnloadROM()
{
    if (nds_)
    {
        if (nds_->GetNDSSave() && nds_->GetNDSSaveLength() > 0)
            SaveBatteryToDisk(nds_->GetNDSSave(), nds_->GetNDSSaveLength());
        nds_->Stop();
        nds_.reset();
    }
    rendererPtr_ = nullptr;
    ClearAudioBuffer();
    GeometryCapture::Instance().Reset();
    currentRomPath_.clear();
    currentGameCode_.clear();
    currentGameTitle_.clear();
    currentMakerCode_.clear();
    currentRomRevision_ = 0;
    currentUnitCode_ = 0;
    currentRomSize_ = 0;
    cheats_.clear();
}

bool Emulator::ImportBatterySave(const std::string& savPath)
{
    if (savPath.empty() || currentRomPath_.empty()) return false;
    auto bytes = ReadWholeFile(savPath);
    if (bytes.empty()) return false;

    // Strip DeSmuME .dsv trailing footer if present
    static constexpr const char kDsvFooter[] = "|-DESMUME SAVE FILE-|";
    constexpr size_t kFooterMarkerLen = 21;
    if (bytes.size() > 122)
    {
        const uint8_t* tail = bytes.data() + bytes.size() - kFooterMarkerLen;
        if (std::memcmp(tail, kDsvFooter, kFooterMarkerLen) == 0 && bytes.size() > 122)
        {
            // Find start of DeSmuME footer (last occurrence of "|<--Snip above here")
            const char* snip = "|<--Snip above here";
            std::string_view sv(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            size_t pos = sv.rfind(snip);
            if (pos != std::string_view::npos && pos > 0)
                bytes.resize(pos);
        }
    }

    std::string dest = GetSaveFilePath();
    if (!WriteWholeFile(dest, bytes.data(), bytes.size())) return false;

    std::string reloadPath = currentRomPath_;
    return LoadROM(reloadPath, false);
}

void Emulator::Reset()
{
    if (!nds_) return;
    ClearAudioBuffer();
    GeometryCapture::Instance().Reset();
    nds_->Reset();
    nds_->SetupDirectBoot(currentRomPath_);
    nds_->Start();
    ApplyCheats();
}

void Emulator::SetInput(const InputState& input)
{
    currentInput_ = input;
}

bool Emulator::StepEmulation(bool allowStep)
{
    if (!nds_) return false;

    // Replay playback overrides input when playing a clip
    InputState effectiveInput = currentInput_;
    bool replayDriving = clips_.IsPlaying();

    if (replayDriving)
    {
        if (clips_.IsPlaybackPaused() && stepFrames_ <= 0)
        {
            // Still allow re-rendering the current frozen 3D frame with Free Camera / Lighting changes!
            if (rendererPtr_)
                rendererPtr_->ReRenderFrozenFrame(nds_->GPU);
            return false;
        }
        if (clips_.ConsumePlaybackFrame(effectiveInput))
        {
            if (stepFrames_ > 0) --stepFrames_;
        }
        else
        {
            return false;
        }
    }
    else
    {
        if (paused_ && stepFrames_ <= 0)
        {
            // Live preview of Lighting / Free Camera / Display tweaks while paused!
            if (rendererPtr_)
                rendererPtr_->ReRenderFrozenFrame(nds_->GPU);
            return false;
        }
        if (!allowStep) return false;
        if (stepFrames_ > 0) --stepFrames_;
    }

    // Apply input to melonDS core
    nds_->SetKeyMask(effectiveInput.keyMask);
    nds_->SetLidClosed(effectiveInput.lidClosed);
    if (effectiveInput.touching)
        nds_->TouchScreen(effectiveInput.touchX, effectiveInput.touchY);
    else
        nds_->ReleaseScreen();

    // Record input frame if ClipRecorder is actively recording
    if (clips_.IsRecording())
        clips_.RecordFrame(effectiveInput);

    // Configure BoxTest widescreen expansion / free camera bypass
    bool freeCamActive = rendererPtr_ && rendererPtr_->IsFreeCamActive();
    float effAspect = rendererPtr_ ? rendererPtr_->GetEffectiveAspect() : (4.0f / 3.0f);
    float aspect = config_.display.widescreen3D
        ? std::max(1.0f, effAspect / (4.0f / 3.0f))
        : 1.0f;
    GeometryCapture::Instance().SetBoxTestWidescreenScale(
        config_.display.expandBoxTest ? aspect : 1.0f,
        freeCamActive);

    // Run 1 (or 2 if fast-forwarding) emulated DS frames
    int runs = fastForward_ && !replayDriving ? 2 : 1;
    for (int i = 0; i < runs; ++i)
    {
        nds_->RunFrame();
        DrainSPUToRingBuffer();
        ++totalFrames_;
        ++fpsFrameCount_;
    }

    uint64_t now = SDL_GetTicks64();
    if (now - fpsLastTickMs_ >= 500)
    {
        currentFps_ = static_cast<float>(fpsFrameCount_) * 1000.0f / static_cast<float>(now - fpsLastTickMs_);
        fpsFrameCount_ = 0;
        fpsLastTickMs_ = now;
    }

    return true;
}

bool Emulator::Is3DOnTopScreen() const
{
    if (!nds_) return true;
    return (nds_->PowerControl9 & (1u << 15)) != 0;
}

void Emulator::SaveBatteryToDisk(const uint8_t* data, uint32_t len)
{
    if (!data || len == 0 || currentRomPath_.empty()) return;
    WriteWholeFile(GetSaveFilePath(), data, len);
}

std::string Emulator::GetSaveFilePath() const
{
    std::filesystem::path p = std::filesystem::u8path(currentRomPath_);
    p.replace_extension(".sav");
    return p.string();
}

std::string Emulator::GetGameStatesDir() const
{
    std::string code = currentGameCode_.empty() ? "UNKNOWN" : currentGameCode_;
    return (std::filesystem::path(config_.statesDir) / code).string();
}

std::string Emulator::GetQuickSlotPath(int slot) const
{
    // Exact melonDS compatible .mln / .ml1..ml6 extension!
    std::filesystem::path dir = GetGameStatesDir();
    if (slot == 0) return (dir / "resume.mln").string();
    return (dir / ("slot" + std::to_string(slot) + ".ml" + std::to_string(slot))).string();
}

std::string Emulator::GetQuickSlotThumbPath(int slot) const
{
    std::filesystem::path dir = GetGameStatesDir();
    if (slot == 0) return (dir / "resume.png").string();
    return (dir / ("slot" + std::to_string(slot) + ".png")).string();
}

std::string Emulator::GetCheatsPath() const
{
    std::string code = currentGameCode_.empty() ? "UNKNOWN" : currentGameCode_;
    return (std::filesystem::path(config_.statesDir) / code / "cheats.json").string();
}

bool Emulator::SaveStateToMemory(std::vector<uint8_t>& outData)
{
    if (!nds_) return false;
    melonDS::Savestate state;
    if (state.Error) return false;
    if (!nds_->DoSavestate(&state)) return false;
    state.Finish();
    if (state.Error) return false;

    outData.resize(state.Length());
    std::memcpy(outData.data(), state.Buffer(), state.Length());
    return true;
}

bool Emulator::LoadStateFromMemory(const std::vector<uint8_t>& data)
{
    if (!nds_ || data.empty()) return false;
    std::vector<uint8_t> mutableBuf = data;
    melonDS::Savestate state(mutableBuf.data(), static_cast<melonDS::u32>(mutableBuf.size()), false);
    if (state.Error) return false;
    GeometryCapture::Instance().Reset();
    ClearAudioBuffer();
    bool ok = nds_->DoSavestate(&state);
    if (ok)
    {
        ApplyCheats();
        ApplyAudioSettings();
        if (paused_) stepFrames_ = std::max(stepFrames_, 1);
    }
    return ok;
}

bool Emulator::SaveStateToFile(const std::string& mlnPath, const std::string& thumbPath)
{
    std::vector<uint8_t> buf;
    if (!SaveStateToMemory(buf)) return false;
    if (!WriteWholeFile(mlnPath, buf.data(), buf.size())) return false;

    if (!thumbPath.empty() && !lastPreviewRGBA_.empty() && lastPreviewW_ > 0 && lastPreviewH_ > 0)
    {
        std::filesystem::path tp = std::filesystem::u8path(thumbPath);
        std::error_code ec;
        if (tp.has_parent_path()) std::filesystem::create_directories(tp.parent_path(), ec);
        stbi_write_png(thumbPath.c_str(), lastPreviewW_, lastPreviewH_, 4,
                       lastPreviewRGBA_.data(), lastPreviewW_ * 4);
    }
    return true;
}

bool Emulator::LoadStateFromFile(const std::string& mlnPath)
{
    auto data = ReadWholeFile(mlnPath);
    if (data.empty()) return false;
    return LoadStateFromMemory(data);
}

bool Emulator::SaveQuickSlot(int slot)
{
    if (slot < 0 || slot > 6 || !nds_) return false;
    bool ok = SaveStateToFile(GetQuickSlotPath(slot), GetQuickSlotThumbPath(slot));
    if (ok) RefreshSavedStates();
    return ok;
}

bool Emulator::LoadQuickSlot(int slot)
{
    if (slot < 0 || slot > 6 || !nds_) return false;
    return LoadStateFromFile(GetQuickSlotPath(slot));
}

bool Emulator::SaveNamedState(const std::string& name)
{
    if (!nds_) return false;
    std::string safe = SanitizeFilename(name);
    std::filesystem::path dir = std::filesystem::path(GetGameStatesDir()) / "named";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    std::string mln = (dir / (safe + ".mln")).string();
    std::string png = (dir / (safe + ".png")).string();
    bool ok = SaveStateToFile(mln, png);
    if (ok) RefreshSavedStates();
    return ok;
}

bool Emulator::DeleteSavedState(const SavedStateEntry& entry)
{
    std::error_code ec;
    if (!entry.filePath.empty()) std::filesystem::remove(std::filesystem::u8path(entry.filePath), ec);
    if (!entry.thumbPath.empty()) std::filesystem::remove(std::filesystem::u8path(entry.thumbPath), ec);
    RefreshSavedStates();
    return true;
}

void Emulator::LoadThumbnailTexture(SavedStateEntry& entry)
{
    if (entry.thumbPath.empty() || !std::filesystem::exists(std::filesystem::u8path(entry.thumbPath)))
        return;

    int w = 0, h = 0, ch = 0;
    unsigned char* pixels = stbi_load(entry.thumbPath.c_str(), &w, &h, &ch, 4);
    if (!pixels) return;

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glBindTexture(GL_TEXTURE_2D, 0);
    stbi_image_free(pixels);

    entry.thumbTexId = tex;
    entry.thumbW = w;
    entry.thumbH = h;
}

void Emulator::FreeThumbnailTextures()
{
    for (auto& s : quickSlots_)
    {
        if (s.thumbTexId)
        {
            GLuint t = s.thumbTexId;
            glDeleteTextures(1, &t);
            s.thumbTexId = 0;
        }
    }
    for (auto& s : namedStates_)
    {
        if (s.thumbTexId)
        {
            GLuint t = s.thumbTexId;
            glDeleteTextures(1, &t);
            s.thumbTexId = 0;
        }
    }
}

void Emulator::RefreshSavedStates()
{
    namespace fs = std::filesystem;
    FreeThumbnailTextures();
    namedStates_.clear();

    for (int i = 0; i < 7; ++i)
    {
        auto& s = quickSlots_[i];
        s = SavedStateEntry{};
        s.quickSlot = i;
        s.name = (i == 0) ? "Resume" : ("Slot " + std::to_string(i));
        s.filePath = GetQuickSlotPath(i);
        s.thumbPath = GetQuickSlotThumbPath(i);
        std::error_code ec;
        s.exists = fs::exists(fs::u8path(s.filePath), ec);
        if (s.exists)
        {
            auto ftime = fs::last_write_time(fs::u8path(s.filePath), ec);
            s.timestamp = static_cast<uint64_t>(ftime.time_since_epoch().count());
            LoadThumbnailTexture(s);
        }
    }

    fs::path namedDir = fs::path(GetGameStatesDir()) / "named";
    std::error_code ec;
    if (fs::exists(namedDir, ec))
    {
        for (const auto& it : fs::directory_iterator(namedDir, ec))
        {
            if (!it.is_regular_file()) continue;
            auto ext = it.path().extension().string();
            if (ext != ".mln" && ext != ".ml1" && ext != ".ml2" && ext != ".ml3") continue;

            SavedStateEntry entry{};
            entry.name = it.path().stem().string();
            entry.filePath = it.path().string();
            fs::path png = it.path();
            png.replace_extension(".png");
            entry.thumbPath = png.string();
            entry.exists = true;
            entry.timestamp = static_cast<uint64_t>(it.last_write_time(ec).time_since_epoch().count());
            LoadThumbnailTexture(entry);
            namedStates_.push_back(entry);
        }
    }

    std::sort(namedStates_.begin(), namedStates_.end(),
              [](const SavedStateEntry& a, const SavedStateEntry& b) { return a.timestamp > b.timestamp; });
}

void Emulator::UpdateLastPreviewRGBA(const uint8_t* rgba, int w, int h)
{
    if (!rgba || w <= 0 || h <= 0) return;
    lastPreviewW_ = w;
    lastPreviewH_ = h;
    lastPreviewRGBA_.assign(rgba, rgba + static_cast<size_t>(w) * h * 4);
}

void Emulator::ApplyCheats()
{
    if (!nds_) return;
    nds_->AREngine.Cheats.clear();
    for (const auto& c : cheats_)
    {
        if (!c.enabled) continue;
        auto words = ParseARCodeHex(c.codeText);
        if (words.empty()) continue;
        melonDS::ARCode ar{};
        ar.Parent = nullptr;
        ar.Name = c.name;
        ar.Description = c.description;
        ar.Enabled = true;
        ar.Code = std::move(words);
        nds_->AREngine.Cheats.push_back(std::move(ar));
    }
}

bool Emulator::AddCheat(const std::string& name, const std::string& codeText, bool enabled)
{
    if (name.empty() || ParseARCodeHex(codeText).empty()) return false;
    CheatEntry entry{};
    entry.name = name;
    entry.codeText = codeText;
    entry.enabled = enabled;
    cheats_.push_back(std::move(entry));
    ApplyCheats();
    SaveCheatsForCurrentGame();
    return true;
}

void Emulator::LoadCheatsForCurrentGame()
{
    cheats_.clear();
    std::ifstream in(std::filesystem::u8path(GetCheatsPath()));
    if (!in.is_open()) return;
    try
    {
        nlohmann::json j;
        in >> j;
        if (j.is_array())
        {
            for (const auto& item : j)
            {
                CheatEntry c;
                c.name = item.value("name", "Cheat");
                c.description = item.value("description", "");
                c.codeText = item.value("code", "");
                c.enabled = item.value("enabled", false);
                cheats_.push_back(std::move(c));
            }
        }
    }
    catch (...) {}
}

void Emulator::SaveCheatsForCurrentGame()
{
    if (currentGameCode_.empty()) return;
    nlohmann::json j = nlohmann::json::array();
    for (const auto& c : cheats_)
    {
        j.push_back({
            {"name", c.name},
            {"description", c.description},
            {"code", c.codeText},
            {"enabled", c.enabled}
        });
    }
    std::string out = j.dump(2);
    WriteWholeFile(GetCheatsPath(), out.data(), out.size());
}

} // namespace reDS
