#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace reDS
{

struct InputState;
class Emulator;

struct CameraKeyframe
{
    uint32_t frame = 0;
    glm::vec3 offset{0.0f};   // Camera offset in view/world space
    float yaw = 0.0f;         // Degrees
    float pitch = 0.0f;       // Degrees
    float roll = 0.0f;        // Degrees
    float fovScale = 1.0f;
};

struct ClipFrameInput
{
    uint32_t keyMask = 0x0FFF;
    uint16_t touchX = 0;
    uint16_t touchY = 0;
    uint8_t flags = 0; // bit 0: touching, bit 1: lidClosed
};

struct ClipInfo
{
    std::string name;
    std::string gameCode;
    std::string clipDir;
    uint32_t totalFrames = 0;
    uint32_t keyframeCount = 0;
};

struct FreeCameraState
{
    bool enabled = false;
    bool hideHUD = false;
    glm::vec3 offset{0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    float fovScale = 1.0f;

    void Reset()
    {
        offset = glm::vec3(0.0f);
        yaw = pitch = roll = 0.0f;
        fovScale = 1.0f;
    }
};

class ClipRecorder
{
public:
    ~ClipRecorder();

    void ScanClips(const std::string& clipsDir, const std::string& gameCode);
    bool DeleteClip(const ClipInfo& clip, const std::string& clipsDir, const std::string& gameCode);
    const std::vector<ClipInfo>& Clips() const { return clips_; }

    // Recording
    bool StartRecording(Emulator& emu, const std::string& clipsDir, const std::string& clipName);
    void RecordFrame(const InputState& input);
    bool StopRecording(const std::string& clipsDir, const std::string& gameCode);
    bool IsRecording() const { return recording_; }
    uint32_t RecordedFrames() const { return static_cast<uint32_t>(recordedFrames_.size()); }

    // Playback & Scrubber
    bool StartPlayback(Emulator& emu, const ClipInfo& clip);
    void StopPlayback();
    bool IsPlaying() const { return playing_; }
    bool IsPlaybackPaused() const { return playbackPaused_; }
    void SetPlaybackPaused(bool p) { playbackPaused_ = p; }
    bool ConsumePlaybackFrame(InputState& outInput);
    bool SeekToFrame(Emulator& emu, uint32_t targetFrame);

    uint32_t CurrentPlaybackFrame() const { return playbackFrame_; }
    uint32_t TotalPlaybackFrames() const { return static_cast<uint32_t>(playbackFrames_.size()); }
    const std::string& ActiveClipName() const { return activeClipName_; }

    // Camera Keyframes (Catmull-Rom smooth interpolation!)
    void AddCameraKeyframe(const FreeCameraState& cam);
    void RemoveCameraKeyframe(size_t index);
    void ClearCameraKeyframes();
    bool SaveKeyframesToActiveClip();
    const std::vector<CameraKeyframe>& Keyframes() const { return keyframes_; }
    bool EvaluateCameraAtFrame(uint32_t frame, FreeCameraState& outCam) const;

    // Export MP4 with camera moves via ffmpeg pipe!
    bool BeginVideoExport(Emulator& emu, const std::string& outMp4Path, int width, int height);
    void FeedExportFrameRGBA(const uint8_t* rgbaTopDown, int width, int height);
    void EndVideoExport();
    bool IsExporting() const { return exporting_; }
    float ExportProgress() const;

private:
    std::vector<ClipInfo> clips_;

    bool recording_ = false;
    std::string recordName_;
    std::string recordDir_;
    std::vector<uint8_t> recordInitState_;
    std::vector<ClipFrameInput> recordedFrames_;

    bool playing_ = false;
    bool playbackPaused_ = false;
    std::string activeClipName_;
    std::string activeClipDir_;
    std::vector<uint8_t> playbackInitState_;
    std::vector<ClipFrameInput> playbackFrames_;
    uint32_t playbackFrame_ = 0;

    std::vector<CameraKeyframe> keyframes_;

    // FFmpeg export state
    bool exporting_ = false;
    FILE* ffmpegPipe_ = nullptr;
    int exportW_ = 0;
    int exportH_ = 0;
};

} // namespace reDS
