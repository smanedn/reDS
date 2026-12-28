#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace reDS
{

enum class AOMode : int
{
    Off = 0,
    SSAO = 1,
    MXAO = 2
};

enum class ScreenLayoutMode : int
{
    WidescreenSingleWithPiP = 0, // Unified 16:9 3D main screen + optional floating rounded subscreen PiP
    UnifiedDualScreen = 1,       // Stitched unified top+bottom view
    DualSideBySide = 2,          // Classic side-by-side
    DualStacked = 3,             // Classic vertical stacked
    HybridLargeMain = 4          // Large main 16:9 + docked subscreen sidebar
};

enum class TexFilterMode : int
{
    Nearest = 0,
    Bilinear = 1,
    xBRZ = 2,
    Lanczos = 3
};

struct DisplaySettings
{
    ScreenLayoutMode layout = ScreenLayoutMode::WidescreenSingleWithPiP;
    bool widescreen3D = true;
    bool expandBoxTest = true;
    float aspectRatio = 16.0f / 9.0f; // 0 = auto match window aspect
    bool autoWindowAspect = true;
    int main3DScreen = 0; // 0 = Auto (whichever screen has 3D engine A), 1 = Force Top, 2 = Force Bottom
    bool swapScreens = false;

    // Floating PiP subscreen (matching Zelda Phantom Hourglass map corner in reDS video!)
    bool showPiP = true;
    float pipX = 0.73f;           // Normalized [0..1]
    float pipY = 0.04f;
    float pipWidth = 0.24f;
    float pipOpacity = 0.96f;
    float pipCornerRadius = 12.0f;
    bool pipCropEnabled = false;
    float pipCropMinX = 0.0f;
    float pipCropMinY = 0.0f;
    float pipCropMaxX = 1.0f;
    float pipCropMaxY = 1.0f;

    float cameraFovScale = 1.0f;
    float cameraZoom = 1.0f;

    // Profile Scene Joiner: stitch Top + Bottom into ONE panoramic widescreen 16:9 scene
    bool joinScreensWidescreen = false;
    float joinSeamGap = 0.04f;
    float joinTopWeight = 0.42f;
    bool joinBlendSeam = true;
};

struct LightingSettings
{
    AOMode aoMode = AOMode::MXAO;
    float aoDistance = 1.2f;
    float aoIntensity = 0.85f;

    bool smoothedModels = true;
    int smoothSubdivision = 4;    // 2..16x GPU tessellation level
    float smoothStrength = 0.65f; // PN-Triangle curvature strength

    bool billboardModels = true;
    float billboardScale = 1.0f;

    bool sunShadows = true;
    float sunAzimuth = 38.0f;     // Degrees
    float sunElevation = 52.0f;   // Degrees
    float shadowIntensity = 0.45f;
    float shadowBias = 0.0025f;

    bool rimLight = true;
    float rimIntensity = 0.40f;
    float rimPower = 3.2f;
    float rimColor[3] = {0.88f, 0.95f, 1.0f};

    bool bloomEnabled = true;
    float bloomIntensity = 0.18f;
    float bloomThreshold = 0.82f;
    float saturation = 1.08f;
    float contrast = 1.04f;
    float brightness = 1.0f;

    // Temporally stable per-vertex ambient occlusion & base-game blob shadow suppression
    bool vertexAO = true;
    float vertexAOIntensity = 0.65f;
    bool hideBakedShadows = true;
};

struct GraphicsSettings
{
    int internalScale = 4;        // 1..8x internal resolution
    TexFilterMode texFilter = TexFilterMode::xBRZ;
    bool anisotropicFiltering = true;
    bool frameInterpolation60 = true;
    bool objectTracking = true;
    bool vsync = true;
    bool showFpsOverlay = false;
    bool useEnhancedRenderer = true; // Toggle between reDS Remaster Renderer & raw DS preview
    LightingSettings lighting;
};

struct SoundSettings
{
    float masterVolume = 0.85f;
    bool muted = false;
    int interpolation = 2; // 0=None, 1=Linear, 2=Cosine, 3=Cubic, 4=Gaussian
    bool micNoise = false;
};

struct ControlSettings
{
    // SDL scancodes for DS buttons:
    // 0:A, 1:B, 2:Select, 3:Start, 4:Right, 5:Left, 6:Up, 7:Down, 8:R, 9:L, 10:X, 11:Y
    std::array<int, 12> keyBindings{};
    bool analogToDpad = true;
    bool rightStickFreeCam = true;
    bool rightStickStylus = false;
    float analogDeadzone = 0.22f;
    float stylusSpeed = 12.0f;
};

struct AppConfig
{
    std::vector<std::string> romFolders;
    std::string lastRomPath;
    std::string bios7Path;
    std::string bios9Path;
    std::string firmwarePath;
    std::string statesDir = "states";
    std::string packsDir = "packs";
    std::string clipsDir = "clips";
    std::string dumpsDir = "dumps";

    bool autoLoadRemasterPack = true;
    bool saveResumeOnExit = true;
    bool autoLoadResume = true;
    bool enableJIT = true;
    bool jitFastMemory = true;
    bool darkTheme = false; // Light Koji theme by default!
    int uiCursorColor = 0;  // 0=Koji Gradient, 1=3DS Blue, 2=Sunset, 3=Mint

    DisplaySettings display;
    GraphicsSettings graphics;
    SoundSettings sound;
    ControlSettings controls;

    AppConfig();
    bool Load(const std::string& path = "reds_config.json");
    bool Save(const std::string& path = "reds_config.json") const;
};

} // namespace reDS
