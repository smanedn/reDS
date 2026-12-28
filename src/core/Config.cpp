#include "core/Config.h"

#include <algorithm>
#include <SDL.h>
#include <fstream>
#include <nlohmann/json.hpp>

namespace reDS
{

using json = nlohmann::json;

AppConfig::AppConfig()
{
    // Default ergonomic PC bindings:
    // A=X/L, B=Z/K, Select=RShift, Start=Return, Arrows=D-Pad, Q=L, E=R, S=X, A=Y
    controls.keyBindings = {
        SDL_SCANCODE_L,      // 0: A
        SDL_SCANCODE_K,      // 1: B
        SDL_SCANCODE_RSHIFT, // 2: Select
        SDL_SCANCODE_RETURN, // 3: Start
        SDL_SCANCODE_D,      // 4: Right
        SDL_SCANCODE_A,      // 5: Left
        SDL_SCANCODE_W,      // 6: Up
        SDL_SCANCODE_S,      // 7: Down
        SDL_SCANCODE_E,      // 8: R
        SDL_SCANCODE_Q,      // 9: L
        SDL_SCANCODE_I,      // 10: X
        SDL_SCANCODE_J       // 11: Y
    };
}

bool AppConfig::Load(const std::string& path)
{
    std::ifstream in(path);
    if (!in.is_open()) return false;

    try
    {
        json j;
        in >> j;

        if (j.contains("romFolders") && j["romFolders"].is_array())
            romFolders = j["romFolders"].get<std::vector<std::string>>();
        lastRomPath = j.value("lastRomPath", lastRomPath);
        bios7Path = j.value("bios7Path", bios7Path);
        bios9Path = j.value("bios9Path", bios9Path);
        firmwarePath = j.value("firmwarePath", firmwarePath);
        statesDir = j.value("statesDir", statesDir);
        packsDir = j.value("packsDir", packsDir);
        clipsDir = j.value("clipsDir", clipsDir);
        dumpsDir = j.value("dumpsDir", dumpsDir);
        autoLoadRemasterPack = j.value("autoLoadRemasterPack", autoLoadRemasterPack);
        saveResumeOnExit = j.value("saveResumeOnExit", saveResumeOnExit);
        autoLoadResume = j.value("autoLoadResume", autoLoadResume);
        enableJIT = j.value("enableJIT", enableJIT);
        jitFastMemory = j.value("jitFastMemory", jitFastMemory);
        darkTheme = j.value("darkTheme", darkTheme);
        uiCursorColor = std::clamp(j.value("uiCursorColor", uiCursorColor), 0, 3);

        if (j.contains("display"))
        {
            const auto& d = j["display"];
            display.layout = static_cast<ScreenLayoutMode>(d.value("layout", static_cast<int>(display.layout)));
            display.widescreen3D = d.value("widescreen3D", display.widescreen3D);
            display.expandBoxTest = d.value("expandBoxTest", display.expandBoxTest);
            display.aspectRatio = d.value("aspectRatio", display.aspectRatio);
            display.autoWindowAspect = d.value("autoWindowAspect", display.autoWindowAspect);
            display.main3DScreen = d.value("main3DScreen", display.main3DScreen);
            display.swapScreens = d.value("swapScreens", display.swapScreens);
            display.showPiP = d.value("showPiP", display.showPiP);
            display.pipX = d.value("pipX", display.pipX);
            display.pipY = d.value("pipY", display.pipY);
            display.pipWidth = d.value("pipWidth", display.pipWidth);
            display.pipOpacity = d.value("pipOpacity", display.pipOpacity);
            display.pipCornerRadius = d.value("pipCornerRadius", display.pipCornerRadius);
            display.pipCropEnabled = d.value("pipCropEnabled", display.pipCropEnabled);
            display.pipCropMinX = d.value("pipCropMinX", display.pipCropMinX);
            display.pipCropMinY = d.value("pipCropMinY", display.pipCropMinY);
            display.pipCropMaxX = d.value("pipCropMaxX", display.pipCropMaxX);
            display.pipCropMaxY = d.value("pipCropMaxY", display.pipCropMaxY);
            display.cameraFovScale = d.value("cameraFovScale", display.cameraFovScale);
            display.cameraZoom = d.value("cameraZoom", display.cameraZoom);
            display.joinScreensWidescreen = d.value("joinScreensWidescreen", display.joinScreensWidescreen);
            display.joinSeamGap = d.value("joinSeamGap", display.joinSeamGap);
            display.joinTopWeight = d.value("joinTopWeight", display.joinTopWeight);
            display.joinBlendSeam = d.value("joinBlendSeam", display.joinBlendSeam);
        }

        if (j.contains("graphics"))
        {
            const auto& g = j["graphics"];
            graphics.internalScale = g.value("internalScale", graphics.internalScale);
            graphics.texFilter = static_cast<TexFilterMode>(g.value("texFilter", static_cast<int>(graphics.texFilter)));
            graphics.anisotropicFiltering = g.value("anisotropicFiltering", graphics.anisotropicFiltering);
            graphics.frameInterpolation60 = g.value("frameInterpolation60", graphics.frameInterpolation60);
            graphics.objectTracking = g.value("objectTracking", graphics.objectTracking);
            graphics.vsync = g.value("vsync", graphics.vsync);
            graphics.showFpsOverlay = g.value("showFpsOverlay", graphics.showFpsOverlay);
            graphics.useEnhancedRenderer = g.value("useEnhancedRenderer", graphics.useEnhancedRenderer);

            if (g.contains("lighting"))
            {
                const auto& l = g["lighting"];
                graphics.lighting.aoMode = static_cast<AOMode>(l.value("aoMode", static_cast<int>(graphics.lighting.aoMode)));
                graphics.lighting.aoDistance = l.value("aoDistance", graphics.lighting.aoDistance);
                graphics.lighting.aoIntensity = l.value("aoIntensity", graphics.lighting.aoIntensity);
                graphics.lighting.smoothedModels = l.value("smoothedModels", graphics.lighting.smoothedModels);
                graphics.lighting.smoothSubdivision = l.value("smoothSubdivision", graphics.lighting.smoothSubdivision);
                graphics.lighting.smoothStrength = l.value("smoothStrength", graphics.lighting.smoothStrength);
                graphics.lighting.billboardModels = l.value("billboardModels", graphics.lighting.billboardModels);
                graphics.lighting.billboardScale = l.value("billboardScale", graphics.lighting.billboardScale);
                graphics.lighting.sunShadows = l.value("sunShadows", graphics.lighting.sunShadows);
                graphics.lighting.sunAzimuth = l.value("sunAzimuth", graphics.lighting.sunAzimuth);
                graphics.lighting.sunElevation = l.value("sunElevation", graphics.lighting.sunElevation);
                graphics.lighting.shadowIntensity = l.value("shadowIntensity", graphics.lighting.shadowIntensity);
                graphics.lighting.shadowBias = l.value("shadowBias", graphics.lighting.shadowBias);
                graphics.lighting.rimLight = l.value("rimLight", graphics.lighting.rimLight);
                graphics.lighting.rimIntensity = l.value("rimIntensity", graphics.lighting.rimIntensity);
                graphics.lighting.rimPower = l.value("rimPower", graphics.lighting.rimPower);
                graphics.lighting.bloomEnabled = l.value("bloomEnabled", graphics.lighting.bloomEnabled);
                graphics.lighting.bloomIntensity = l.value("bloomIntensity", graphics.lighting.bloomIntensity);
                graphics.lighting.bloomThreshold = l.value("bloomThreshold", graphics.lighting.bloomThreshold);
                graphics.lighting.saturation = l.value("saturation", graphics.lighting.saturation);
                graphics.lighting.contrast = l.value("contrast", graphics.lighting.contrast);
                graphics.lighting.brightness = l.value("brightness", graphics.lighting.brightness);
                graphics.lighting.vertexAO = l.value("vertexAO", graphics.lighting.vertexAO);
                graphics.lighting.vertexAOIntensity = l.value("vertexAOIntensity", graphics.lighting.vertexAOIntensity);
                graphics.lighting.hideBakedShadows = l.value("hideBakedShadows", graphics.lighting.hideBakedShadows);
            }
        }

        if (j.contains("sound"))
        {
            const auto& s = j["sound"];
            sound.masterVolume = s.value("masterVolume", sound.masterVolume);
            sound.muted = s.value("muted", sound.muted);
            sound.interpolation = s.value("interpolation", sound.interpolation);
            sound.micNoise = s.value("micNoise", sound.micNoise);
        }

        if (j.contains("controls"))
        {
            const auto& c = j["controls"];
            if (c.contains("keyBindings") && c["keyBindings"].is_array() && c["keyBindings"].size() == 12)
            {
                for (size_t i = 0; i < 12; ++i)
                    controls.keyBindings[i] = c["keyBindings"][i].get<int>();
            }
            controls.analogToDpad = c.value("analogToDpad", controls.analogToDpad);
            controls.rightStickFreeCam = c.value("rightStickFreeCam", controls.rightStickFreeCam);
            controls.rightStickStylus = c.value("rightStickStylus", controls.rightStickStylus);
            controls.analogDeadzone = c.value("analogDeadzone", controls.analogDeadzone);
            controls.stylusSpeed = c.value("stylusSpeed", controls.stylusSpeed);
        }

        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool AppConfig::Save(const std::string& path) const
{
    json j;
    j["romFolders"] = romFolders;
    j["lastRomPath"] = lastRomPath;
    j["bios7Path"] = bios7Path;
    j["bios9Path"] = bios9Path;
    j["firmwarePath"] = firmwarePath;
    j["statesDir"] = statesDir;
    j["packsDir"] = packsDir;
    j["clipsDir"] = clipsDir;
    j["dumpsDir"] = dumpsDir;
    j["autoLoadRemasterPack"] = autoLoadRemasterPack;
    j["saveResumeOnExit"] = saveResumeOnExit;
    j["autoLoadResume"] = autoLoadResume;
    j["enableJIT"] = enableJIT;
    j["jitFastMemory"] = jitFastMemory;
    j["darkTheme"] = darkTheme;
    j["uiCursorColor"] = uiCursorColor;

    j["display"] = {
        {"layout", static_cast<int>(display.layout)},
        {"widescreen3D", display.widescreen3D},
        {"expandBoxTest", display.expandBoxTest},
        {"aspectRatio", display.aspectRatio},
        {"autoWindowAspect", display.autoWindowAspect},
        {"main3DScreen", display.main3DScreen},
        {"swapScreens", display.swapScreens},
        {"showPiP", display.showPiP},
        {"pipX", display.pipX},
        {"pipY", display.pipY},
        {"pipWidth", display.pipWidth},
        {"pipOpacity", display.pipOpacity},
        {"pipCornerRadius", display.pipCornerRadius},
        {"pipCropEnabled", display.pipCropEnabled},
        {"pipCropMinX", display.pipCropMinX},
        {"pipCropMinY", display.pipCropMinY},
        {"pipCropMaxX", display.pipCropMaxX},
        {"pipCropMaxY", display.pipCropMaxY},
        {"cameraFovScale", display.cameraFovScale},
        {"cameraZoom", display.cameraZoom},
        {"joinScreensWidescreen", display.joinScreensWidescreen},
        {"joinSeamGap", display.joinSeamGap},
        {"joinTopWeight", display.joinTopWeight},
        {"joinBlendSeam", display.joinBlendSeam}
    };

    j["graphics"] = {
        {"internalScale", graphics.internalScale},
        {"texFilter", static_cast<int>(graphics.texFilter)},
        {"anisotropicFiltering", graphics.anisotropicFiltering},
        {"frameInterpolation60", graphics.frameInterpolation60},
        {"objectTracking", graphics.objectTracking},
        {"vsync", graphics.vsync},
        {"showFpsOverlay", graphics.showFpsOverlay},
        {"useEnhancedRenderer", graphics.useEnhancedRenderer},
        {"lighting", {
            {"aoMode", static_cast<int>(graphics.lighting.aoMode)},
            {"aoDistance", graphics.lighting.aoDistance},
            {"aoIntensity", graphics.lighting.aoIntensity},
            {"smoothedModels", graphics.lighting.smoothedModels},
            {"smoothSubdivision", graphics.lighting.smoothSubdivision},
            {"smoothStrength", graphics.lighting.smoothStrength},
            {"billboardModels", graphics.lighting.billboardModels},
            {"billboardScale", graphics.lighting.billboardScale},
            {"sunShadows", graphics.lighting.sunShadows},
            {"sunAzimuth", graphics.lighting.sunAzimuth},
            {"sunElevation", graphics.lighting.sunElevation},
            {"shadowIntensity", graphics.lighting.shadowIntensity},
            {"shadowBias", graphics.lighting.shadowBias},
            {"rimLight", graphics.lighting.rimLight},
            {"rimIntensity", graphics.lighting.rimIntensity},
            {"rimPower", graphics.lighting.rimPower},
            {"bloomEnabled", graphics.lighting.bloomEnabled},
            {"bloomIntensity", graphics.lighting.bloomIntensity},
            {"bloomThreshold", graphics.lighting.bloomThreshold},
            {"saturation", graphics.lighting.saturation},
            {"contrast", graphics.lighting.contrast},
            {"brightness", graphics.lighting.brightness},
            {"vertexAO", graphics.lighting.vertexAO},
            {"vertexAOIntensity", graphics.lighting.vertexAOIntensity},
            {"hideBakedShadows", graphics.lighting.hideBakedShadows}
        }}
    };

    j["sound"] = {
        {"masterVolume", sound.masterVolume},
        {"muted", sound.muted},
        {"interpolation", sound.interpolation},
        {"micNoise", sound.micNoise}
    };

    j["controls"] = {
        {"keyBindings", controls.keyBindings},
        {"analogToDpad", controls.analogToDpad},
        {"rightStickFreeCam", controls.rightStickFreeCam},
        {"rightStickStylus", controls.rightStickStylus},
        {"analogDeadzone", controls.analogDeadzone},
        {"stylusSpeed", controls.stylusSpeed}
    };

    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << j.dump(2);
    return true;
}

} // namespace reDS
