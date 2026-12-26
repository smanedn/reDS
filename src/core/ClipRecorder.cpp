#include "core/ClipRecorder.h"
#include "core/Emulator.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace reDS
{

using json = nlohmann::json;

namespace
{
float CatmullRom(float p0, float p1, float p2, float p3, float t)
{
    float t2 = t * t;
    float t3 = t2 * t;
    return 0.5f * ((2.0f * p1) +
                   (-p0 + p2) * t +
                   (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                   (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

glm::vec3 CatmullRomVec3(const glm::vec3& p0, const glm::vec3& p1,
                         const glm::vec3& p2, const glm::vec3& p3, float t)
{
    return glm::vec3(
        CatmullRom(p0.x, p1.x, p2.x, p3.x, t),
        CatmullRom(p0.y, p1.y, p2.y, p3.y, t),
        CatmullRom(p0.z, p1.z, p2.z, p3.z, t)
    );
}

std::string CleanClipName(const std::string& s)
{
    std::string out;
    for (char c : s)
    {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_')
            out.push_back(c);
        else
            out.push_back('_');
    }
    if (out.empty()) out = "Clip";
    return out;
}
} // namespace

ClipRecorder::~ClipRecorder()
{
    EndVideoExport();
}

void ClipRecorder::ScanClips(const std::string& clipsDir, const std::string& gameCode)
{
    namespace fs = std::filesystem;
    clips_.clear();
    if (gameCode.empty()) return;

    fs::path dir = fs::u8path(clipsDir) / gameCode;
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return;

    for (const auto& entry : fs::directory_iterator(dir, ec))
    {
        if (!entry.is_directory(ec)) continue;
        fs::path meta = entry.path() / "clip.json";
        if (!fs::exists(meta, ec)) continue;

        std::ifstream in(meta);
        if (!in.is_open()) continue;
        try
        {
            json j;
            in >> j;
            ClipInfo info{};
            info.name = j.value("name", entry.path().filename().string());
            info.gameCode = gameCode;
            info.clipDir = entry.path().string();
            info.totalFrames = j.value("totalFrames", 0u);
            if (j.contains("keyframes") && j["keyframes"].is_array())
                info.keyframeCount = static_cast<uint32_t>(j["keyframes"].size());
            clips_.push_back(std::move(info));
        }
        catch (...) {}
    }
}

bool ClipRecorder::StartRecording(Emulator& emu, const std::string& clipsDir, const std::string& clipName)
{
    if (!emu.IsLoaded() || recording_ || playing_) return false;

    recordInitState_.clear();
    if (!emu.SaveStateToMemory(recordInitState_)) return false;

    recordedFrames_.clear();
    namespace fs = std::filesystem;
    std::string baseName = CleanClipName(clipName);
    fs::path root = fs::u8path(clipsDir) / emu.CurrentGameCode();
    fs::path candidate = root / baseName;
    std::error_code ec;
    int suffix = 2;
    while (fs::exists(candidate, ec))
    {
        candidate = root / (baseName + "_" + std::to_string(suffix++));
    }
    recordName_ = candidate.filename().string();
    recordDir_ = candidate.string();
    recording_ = true;
    return true;
}

void ClipRecorder::RecordFrame(const InputState& input)
{
    if (!recording_) return;
    ClipFrameInput f{};
    f.keyMask = input.keyMask;
    f.touchX = input.touchX;
    f.touchY = input.touchY;
    f.flags = (input.touching ? 1u : 0u) | (input.lidClosed ? 2u : 0u);
    recordedFrames_.push_back(f);
}

bool ClipRecorder::StopRecording(const std::string& clipsDir, const std::string& gameCode)
{
    if (!recording_) return false;
    recording_ = false;

    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = fs::u8path(recordDir_);
    fs::create_directories(dir, ec);

    // Write melonDS compatible initial savestate
    {
        std::ofstream st(dir / "init.mln", std::ios::binary);
        if (!st.is_open()) return false;
        st.write(reinterpret_cast<const char*>(recordInitState_.data()),
                 static_cast<std::streamsize>(recordInitState_.size()));
    }

    // Write compact input stream
    {
        std::ofstream inp(dir / "inputs.bin", std::ios::binary);
        if (!inp.is_open()) return false;
        inp.write(reinterpret_cast<const char*>(recordedFrames_.data()),
                  static_cast<std::streamsize>(recordedFrames_.size() * sizeof(ClipFrameInput)));
    }

    // Write metadata + empty keyframes
    json j = {
        {"name", recordName_},
        {"gameCode", gameCode},
        {"totalFrames", static_cast<uint32_t>(recordedFrames_.size())},
        {"keyframes", json::array()}
    };
    {
        std::ofstream meta(dir / "clip.json");
        meta << j.dump(2);
    }

    ScanClips(clipsDir, gameCode);
    return true;
}

bool ClipRecorder::DeleteClip(const ClipInfo& clip, const std::string& clipsDir, const std::string& gameCode)
{
    if (clip.clipDir.empty()) return false;
    if (playing_ && activeClipDir_ == clip.clipDir)
        StopPlayback();
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::u8path(clip.clipDir), ec);
    ScanClips(clipsDir, gameCode);
    return !ec;
}

bool ClipRecorder::StartPlayback(Emulator& emu, const ClipInfo& clip)
{
    if (!emu.IsLoaded() || recording_) return false;
    StopPlayback();

    namespace fs = std::filesystem;
    fs::path dir = fs::u8path(clip.clipDir);

    // Load init savestate
    {
        std::ifstream st(dir / "init.mln", std::ios::binary | std::ios::ate);
        if (!st.is_open()) return false;
        auto sz = st.tellg();
        st.seekg(0);
        playbackInitState_.resize(static_cast<size_t>(sz));
        st.read(reinterpret_cast<char*>(playbackInitState_.data()), sz);
    }

    // Load inputs
    {
        std::ifstream inp(dir / "inputs.bin", std::ios::binary | std::ios::ate);
        if (!inp.is_open()) return false;
        auto sz = inp.tellg();
        inp.seekg(0);
        size_t count = static_cast<size_t>(sz) / sizeof(ClipFrameInput);
        playbackFrames_.resize(count);
        inp.read(reinterpret_cast<char*>(playbackFrames_.data()),
                 static_cast<std::streamsize>(count * sizeof(ClipFrameInput)));
    }

    // Load keyframes
    keyframes_.clear();
    {
        std::ifstream meta(dir / "clip.json");
        if (meta.is_open())
        {
            try
            {
                json j;
                meta >> j;
                if (j.contains("keyframes") && j["keyframes"].is_array())
                {
                    for (const auto& k : j["keyframes"])
                    {
                        CameraKeyframe kf{};
                        kf.frame = k.value("frame", 0u);
                        kf.offset.x = k.value("ox", 0.0f);
                        kf.offset.y = k.value("oy", 0.0f);
                        kf.offset.z = k.value("oz", 0.0f);
                        kf.yaw = k.value("yaw", 0.0f);
                        kf.pitch = k.value("pitch", 0.0f);
                        kf.roll = k.value("roll", 0.0f);
                        kf.fovScale = k.value("fovScale", 1.0f);
                        keyframes_.push_back(kf);
                    }
                }
            }
            catch (...) {}
        }
    }

    if (!emu.LoadStateFromMemory(playbackInitState_))
        return false;

    activeClipName_ = clip.name;
    activeClipDir_ = clip.clipDir;
    playbackFrame_ = 0;
    playbackPaused_ = false;
    playing_ = true;
    return true;
}

void ClipRecorder::StopPlayback()
{
    EndVideoExport();
    playing_ = false;
    playbackPaused_ = false;
    playbackFrame_ = 0;
    playbackFrames_.clear();
    playbackInitState_.clear();
    keyframes_.clear();
    activeClipName_.clear();
    activeClipDir_.clear();
}

bool ClipRecorder::ConsumePlaybackFrame(InputState& outInput)
{
    if (!playing_ || playbackFrames_.empty()) return false;
    if (playbackFrame_ >= playbackFrames_.size())
    {
        if (exporting_)
        {
            EndVideoExport();
        }
        playbackPaused_ = true;
        return false;
    }

    const auto& f = playbackFrames_[playbackFrame_++];
    outInput.keyMask = f.keyMask;
    outInput.touchX = f.touchX;
    outInput.touchY = f.touchY;
    outInput.touching = (f.flags & 1u) != 0;
    outInput.lidClosed = (f.flags & 2u) != 0;
    return true;
}

bool ClipRecorder::SeekToFrame(Emulator& emu, uint32_t targetFrame)
{
    if (!playing_ || !emu.IsLoaded() || playbackFrames_.empty()) return false;
    targetFrame = std::min<uint32_t>(targetFrame, static_cast<uint32_t>(playbackFrames_.size() - 1));

    if (!emu.LoadStateFromMemory(playbackInitState_)) return false;
    playbackFrame_ = 0;

    bool wasPaused = playbackPaused_;
    playbackPaused_ = false;

    // Fast-forward deterministically up to targetFrame
    while (playbackFrame_ < targetFrame)
    {
        emu.StepEmulation(true);
    }

    playbackPaused_ = wasPaused;
    emu.ClearAudioBuffer();
    return true;
}

void ClipRecorder::AddCameraKeyframe(const FreeCameraState& cam)
{
    if (!playing_) return;
    uint32_t f = playbackFrame_;

    CameraKeyframe kf{};
    kf.frame = f;
    kf.offset = cam.offset;
    kf.yaw = cam.yaw;
    kf.pitch = cam.pitch;
    kf.roll = cam.roll;
    kf.fovScale = cam.fovScale;

    // Replace existing key at same frame, otherwise insert sorted
    for (auto& existing : keyframes_)
    {
        if (existing.frame == f)
        {
            existing = kf;
            SaveKeyframesToActiveClip();
            return;
        }
    }
    keyframes_.push_back(kf);
    std::sort(keyframes_.begin(), keyframes_.end(),
              [](const CameraKeyframe& a, const CameraKeyframe& b) { return a.frame < b.frame; });
    SaveKeyframesToActiveClip();
}

void ClipRecorder::RemoveCameraKeyframe(size_t index)
{
    if (index < keyframes_.size())
    {
        keyframes_.erase(keyframes_.begin() + static_cast<ptrdiff_t>(index));
        SaveKeyframesToActiveClip();
    }
}

void ClipRecorder::ClearCameraKeyframes()
{
    keyframes_.clear();
    SaveKeyframesToActiveClip();
}

bool ClipRecorder::SaveKeyframesToActiveClip()
{
    if (activeClipDir_.empty()) return false;
    namespace fs = std::filesystem;
    fs::path metaPath = fs::u8path(activeClipDir_) / "clip.json";

    json j;
    {
        std::ifstream in(metaPath);
        if (in.is_open())
        {
            try { in >> j; } catch (...) {}
        }
    }
    json arr = json::array();
    for (const auto& k : keyframes_)
    {
        arr.push_back({
            {"frame", k.frame},
            {"ox", k.offset.x}, {"oy", k.offset.y}, {"oz", k.offset.z},
            {"yaw", k.yaw}, {"pitch", k.pitch}, {"roll", k.roll},
            {"fovScale", k.fovScale}
        });
    }
    j["keyframes"] = arr;

    std::ofstream out(metaPath);
    if (!out.is_open()) return false;
    out << j.dump(2);
    return true;
}

bool ClipRecorder::EvaluateCameraAtFrame(uint32_t frame, FreeCameraState& outCam) const
{
    if (keyframes_.empty()) return false;

    if (keyframes_.size() == 1 || frame <= keyframes_.front().frame)
    {
        const auto& k = keyframes_.front();
        outCam.offset = k.offset;
        outCam.yaw = k.yaw;
        outCam.pitch = k.pitch;
        outCam.roll = k.roll;
        outCam.fovScale = k.fovScale;
        return true;
    }
    if (frame >= keyframes_.back().frame)
    {
        const auto& k = keyframes_.back();
        outCam.offset = k.offset;
        outCam.yaw = k.yaw;
        outCam.pitch = k.pitch;
        outCam.roll = k.roll;
        outCam.fovScale = k.fovScale;
        return true;
    }

    // Find segment [i1, i2]
    size_t i1 = 0;
    for (size_t i = 0; i + 1 < keyframes_.size(); ++i)
    {
        if (frame >= keyframes_[i].frame && frame <= keyframes_[i + 1].frame)
        {
            i1 = i;
            break;
        }
    }
    size_t i2 = i1 + 1;
    size_t i0 = (i1 > 0) ? (i1 - 1) : i1;
    size_t i3 = (i2 + 1 < keyframes_.size()) ? (i2 + 1) : i2;

    const auto& k0 = keyframes_[i0];
    const auto& k1 = keyframes_[i1];
    const auto& k2 = keyframes_[i2];
    const auto& k3 = keyframes_[i3];

    float span = static_cast<float>(std::max<uint32_t>(1, k2.frame - k1.frame));
    float t = static_cast<float>(frame - k1.frame) / span;

    outCam.offset = CatmullRomVec3(k0.offset, k1.offset, k2.offset, k3.offset, t);
    outCam.yaw = CatmullRom(k0.yaw, k1.yaw, k2.yaw, k3.yaw, t);
    outCam.pitch = CatmullRom(k0.pitch, k1.pitch, k2.pitch, k3.pitch, t);
    outCam.roll = CatmullRom(k0.roll, k1.roll, k2.roll, k3.roll, t);
    outCam.fovScale = CatmullRom(k0.fovScale, k1.fovScale, k2.fovScale, k3.fovScale, t);
    return true;
}

bool ClipRecorder::BeginVideoExport(Emulator& emu, const std::string& outMp4Path, int width, int height)
{
    if (!playing_ || exporting_ || width <= 0 || height <= 0) return false;

    // Ensure even dimensions for H.264
    exportW_ = width & ~1;
    exportH_ = height & ~1;

    if (!emu.LoadStateFromMemory(playbackInitState_)) return false;
    playbackFrame_ = 0;
    playbackPaused_ = false;

    std::string cmd = "ffmpeg -y -f rawvideo -pix_fmt rgba -s " +
                      std::to_string(exportW_) + "x" + std::to_string(exportH_) +
                      " -r 60 -i - -vf vflip -c:v libx264 -preset fast -crf 18 -pix_fmt yuv420p \"" +
                      outMp4Path + "\"";

#ifdef _WIN32
    ffmpegPipe_ = _popen(cmd.c_str(), "wb");
#else
    ffmpegPipe_ = popen(cmd.c_str(), "w");
#endif
    if (!ffmpegPipe_) return false;
    exporting_ = true;
    return true;
}

void ClipRecorder::FeedExportFrameRGBA(const uint8_t* rgba, int width, int height)
{
    if (!exporting_ || !ffmpegPipe_ || !rgba) return;
    if (width == exportW_ && height == exportH_)
    {
        fwrite(rgba, 1, static_cast<size_t>(exportW_) * exportH_ * 4, ffmpegPipe_);
    }
    else
    {
        int copyW = std::min(width, exportW_);
        int copyH = std::min(height, exportH_);
        std::vector<uint8_t> row(static_cast<size_t>(exportW_) * 4, 0);
        for (int y = 0; y < exportH_; ++y)
        {
            if (y < copyH)
                std::memcpy(row.data(), rgba + static_cast<size_t>(y) * width * 4, static_cast<size_t>(copyW) * 4);
            else
                std::memset(row.data(), 0, row.size());
            fwrite(row.data(), 1, row.size(), ffmpegPipe_);
        }
    }
}

void ClipRecorder::EndVideoExport()
{
    if (ffmpegPipe_)
    {
#ifdef _WIN32
        _pclose(ffmpegPipe_);
#else
        pclose(ffmpegPipe_);
#endif
        ffmpegPipe_ = nullptr;
    }
    exporting_ = false;
}

float ClipRecorder::ExportProgress() const
{
    if (!exporting_ || playbackFrames_.empty()) return 0.0f;
    return static_cast<float>(playbackFrame_) / static_cast<float>(playbackFrames_.size());
}

} // namespace reDS
