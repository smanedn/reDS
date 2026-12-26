#include "core/RemasterPack.h"

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace reDS
{

using json = nlohmann::json;

bool RemasterPackManager::LoadPackFile(const std::string& jsonPath, RemasterPack& out)
{
    namespace fs = std::filesystem;
    std::ifstream in(fs::u8path(jsonPath));
    if (!in.is_open()) return false;

    try
    {
        json j;
        in >> j;

        out = RemasterPack{};
        out.packDir = fs::u8path(jsonPath).parent_path().string();
        out.id = j.value("id", fs::u8path(jsonPath).parent_path().filename().string());
        out.title = j.value("title", out.id);
        out.author = j.value("author", "reDS Community");
        out.version = j.value("version", "1.0");
        out.description = j.value("description", "");
        out.enabled = j.value("enabled", true);

        if (j.contains("display"))
        {
            out.overrideDisplay = true;
            const auto& d = j["display"];
            out.display.layout = static_cast<ScreenLayoutMode>(d.value("layout", static_cast<int>(out.display.layout)));
            out.display.widescreen3D = d.value("widescreen3D", out.display.widescreen3D);
            out.display.expandBoxTest = d.value("expandBoxTest", out.display.expandBoxTest);
            out.display.main3DScreen = d.value("main3DScreen", out.display.main3DScreen);
            out.display.swapScreens = d.value("swapScreens", out.display.swapScreens);
            out.display.showPiP = d.value("showPiP", out.display.showPiP);
            out.display.pipX = d.value("pipX", out.display.pipX);
            out.display.pipY = d.value("pipY", out.display.pipY);
            out.display.pipWidth = d.value("pipWidth", out.display.pipWidth);
            out.display.pipOpacity = d.value("pipOpacity", out.display.pipOpacity);
            out.display.pipCornerRadius = d.value("pipCornerRadius", out.display.pipCornerRadius);
            out.display.pipCropEnabled = d.value("pipCropEnabled", out.display.pipCropEnabled);
            out.display.pipCropMinX = d.value("pipCropMinX", out.display.pipCropMinX);
            out.display.pipCropMinY = d.value("pipCropMinY", out.display.pipCropMinY);
            out.display.pipCropMaxX = d.value("pipCropMaxX", out.display.pipCropMaxX);
            out.display.pipCropMaxY = d.value("pipCropMaxY", out.display.pipCropMaxY);
            out.display.cameraFovScale = d.value("cameraFovScale", out.display.cameraFovScale);
            out.display.cameraZoom = d.value("cameraZoom", out.display.cameraZoom);
            out.display.joinScreensWidescreen = d.value("joinScreensWidescreen", out.display.joinScreensWidescreen);
            out.display.joinSeamGap = d.value("joinSeamGap", out.display.joinSeamGap);
            out.display.joinTopWeight = d.value("joinTopWeight", out.display.joinTopWeight);
            out.display.joinBlendSeam = d.value("joinBlendSeam", out.display.joinBlendSeam);
        }
        else
        {
            out.overrideDisplay = false;
        }

        if (j.contains("lighting"))
        {
            out.overrideLighting = true;
            const auto& l = j["lighting"];
            out.lighting.aoMode = static_cast<AOMode>(l.value("aoMode", static_cast<int>(out.lighting.aoMode)));
            out.lighting.aoDistance = l.value("aoDistance", out.lighting.aoDistance);
            out.lighting.aoIntensity = l.value("aoIntensity", out.lighting.aoIntensity);
            out.lighting.smoothedModels = l.value("smoothedModels", out.lighting.smoothedModels);
            out.lighting.smoothSubdivision = l.value("smoothSubdivision", out.lighting.smoothSubdivision);
            out.lighting.smoothStrength = l.value("smoothStrength", out.lighting.smoothStrength);
            out.lighting.billboardModels = l.value("billboardModels", out.lighting.billboardModels);
            out.lighting.billboardScale = l.value("billboardScale", out.lighting.billboardScale);
            out.lighting.sunShadows = l.value("sunShadows", out.lighting.sunShadows);
            out.lighting.sunAzimuth = l.value("sunAzimuth", out.lighting.sunAzimuth);
            out.lighting.sunElevation = l.value("sunElevation", out.lighting.sunElevation);
            out.lighting.shadowIntensity = l.value("shadowIntensity", out.lighting.shadowIntensity);
            out.lighting.shadowBias = l.value("shadowBias", out.lighting.shadowBias);
            out.lighting.rimLight = l.value("rimLight", out.lighting.rimLight);
            out.lighting.rimIntensity = l.value("rimIntensity", out.lighting.rimIntensity);
            out.lighting.rimPower = l.value("rimPower", out.lighting.rimPower);
            out.lighting.bloomEnabled = l.value("bloomEnabled", out.lighting.bloomEnabled);
            out.lighting.bloomIntensity = l.value("bloomIntensity", out.lighting.bloomIntensity);
            out.lighting.bloomThreshold = l.value("bloomThreshold", out.lighting.bloomThreshold);
            out.lighting.saturation = l.value("saturation", out.lighting.saturation);
            out.lighting.contrast = l.value("contrast", out.lighting.contrast);
            out.lighting.brightness = l.value("brightness", out.lighting.brightness);
            out.lighting.vertexAO = l.value("vertexAO", out.lighting.vertexAO);
            out.lighting.vertexAOIntensity = l.value("vertexAOIntensity", out.lighting.vertexAOIntensity);
            out.lighting.hideBakedShadows = l.value("hideBakedShadows", out.lighting.hideBakedShadows);
        }
        else
        {
            out.overrideLighting = false;
        }

        if (j.contains("textures") && j["textures"].is_object())
        {
            for (auto& [k, v] : j["textures"].items())
                out.textureOverrides[k] = v.get<std::string>();
        }
        if (j.contains("models") && j["models"].is_object())
        {
            for (auto& [k, v] : j["models"].items())
                out.modelOverrides[k] = v.get<std::string>();
        }
        if (j.contains("billboards") && j["billboards"].is_object())
        {
            for (auto& [k, v] : j["billboards"].items())
                out.billboardRules[k] = static_cast<BillboardStyle>(v.get<int>());
        }

        return true;
    }
    catch (...)
    {
        return false;
    }
}

void RemasterPackManager::ScanPacks(const std::string& packsDir)
{
    namespace fs = std::filesystem;
    packs_.clear();

    std::error_code ec;
    fs::path root = fs::u8path(packsDir);
    if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) return;

    for (const auto& entry : fs::directory_iterator(root, ec))
    {
        if (!entry.is_directory(ec)) continue;
        fs::path manifest = entry.path() / "pack.json";
        if (!fs::exists(manifest, ec)) continue;

        RemasterPack pack{};
        if (LoadPackFile(manifest.string(), pack))
            packs_.push_back(std::move(pack));
    }
}

bool RemasterPackManager::ApplyPack(const RemasterPack& pack, AppConfig& config, AssetManager& assets)
{
    namespace fs = std::filesystem;
    if (pack.overrideDisplay)
        config.display = pack.display;
    if (pack.overrideLighting)
        config.graphics.lighting = pack.lighting;

    assets.ClearPackOverrides();

    // Load explicit texture overrides
    for (const auto& [hex, rel] : pack.textureOverrides)
    {
        uint64_t h = AssetManager::HexToHash(hex);
        fs::path full = fs::u8path(pack.packDir) / fs::u8path(rel);
        assets.RegisterTextureOverride(h, full.string());
    }

    // Also auto-load any <HEXHASH>.png in packDir/textures/
    std::error_code ec;
    fs::path texDir = fs::u8path(pack.packDir) / "textures";
    if (fs::exists(texDir, ec) && fs::is_directory(texDir, ec))
    {
        for (const auto& f : fs::directory_iterator(texDir, ec))
        {
            if (!f.is_regular_file(ec)) continue;
            if (f.path().extension() == ".png" || f.path().extension() == ".jpg")
            {
                uint64_t h = AssetManager::HexToHash(f.path().stem().string());
                if (h != 0) assets.RegisterTextureOverride(h, f.path().string());
            }
        }
    }

    for (const auto& [hex, rel] : pack.modelOverrides)
    {
        uint64_t h = AssetManager::HexToHash(hex);
        fs::path full = fs::u8path(pack.packDir) / fs::u8path(rel);
        assets.RegisterModelOverride(h, full.string());
    }

    for (const auto& [hex, style] : pack.billboardRules)
    {
        uint64_t h = AssetManager::HexToHash(hex);
        if (h != 0) assets.SetBillboardRule(h, style);
    }

    activePackId_ = pack.id;
    return true;
}

bool RemasterPackManager::ActivatePackForGame(const std::string& gameCode, AppConfig& config, AssetManager& assets)
{
    activePackId_.clear();
    assets.ClearPackOverrides();
    if (gameCode.empty()) return false;

    // Exact 4-char match first
    for (const auto& p : packs_)
    {
        if (p.enabled && p.id == gameCode)
            return ApplyPack(p, config, assets);
    }
    // 3-char region-independent title prefix match (e.g. AZE matches AZEE, AZEP, AZEJ)
    if (gameCode.size() >= 3)
    {
        std::string prefix = gameCode.substr(0, 3);
        for (const auto& p : packs_)
        {
            if (p.enabled && (p.id == prefix || (p.id.size() >= 3 && p.id.substr(0, 3) == prefix)))
                return ApplyPack(p, config, assets);
        }
    }
    return false;
}

bool RemasterPackManager::SavePackFromCurrentConfig(const std::string& packsDir,
                                                    const std::string& gameCode,
                                                    const std::string& title,
                                                    const std::string& author,
                                                    const std::string& description,
                                                    const AppConfig& config,
                                                    const AssetManager* assets)
{
    namespace fs = std::filesystem;
    if (gameCode.empty()) return false;

    fs::path dir = fs::u8path(packsDir) / gameCode;
    std::error_code ec;
    fs::create_directories(dir / "textures", ec);
    fs::create_directories(dir / "models", ec);

    // Preserve any existing texture/model overrides if pack.json already exists
    json existingTextures = json::object();
    json existingModels = json::object();
    json existingBillboards = json::object();
    {
        std::ifstream oldIn(dir / "pack.json");
        if (oldIn.is_open())
        {
            try
            {
                json oldJ;
                oldIn >> oldJ;
                if (oldJ.contains("textures") && oldJ["textures"].is_object()) existingTextures = oldJ["textures"];
                if (oldJ.contains("models") && oldJ["models"].is_object()) existingModels = oldJ["models"];
                if (oldJ.contains("billboards") && oldJ["billboards"].is_object()) existingBillboards = oldJ["billboards"];
            }
            catch (...) {}
        }
    }
    if (assets)
    {
        for (const auto& [h, style] : assets->GetBillboardRules())
        {
            existingBillboards[AssetManager::HashToHex(h)] = static_cast<int>(style);
        }
    }

    const auto& d = config.display;
    const auto& l = config.graphics.lighting;

    json j = {
        {"id", gameCode},
        {"title", title},
        {"author", author},
        {"version", "1.0"},
        {"description", description},
        {"enabled", true},
        {"display", {
            {"layout", static_cast<int>(d.layout)},
            {"widescreen3D", d.widescreen3D},
            {"expandBoxTest", d.expandBoxTest},
            {"main3DScreen", d.main3DScreen},
            {"swapScreens", d.swapScreens},
            {"showPiP", d.showPiP},
            {"pipX", d.pipX},
            {"pipY", d.pipY},
            {"pipWidth", d.pipWidth},
            {"pipOpacity", d.pipOpacity},
            {"pipCornerRadius", d.pipCornerRadius},
            {"pipCropEnabled", d.pipCropEnabled},
            {"pipCropMinX", d.pipCropMinX},
            {"pipCropMinY", d.pipCropMinY},
            {"pipCropMaxX", d.pipCropMaxX},
            {"pipCropMaxY", d.pipCropMaxY},
            {"cameraFovScale", d.cameraFovScale},
            {"cameraZoom", d.cameraZoom},
            {"joinScreensWidescreen", d.joinScreensWidescreen},
            {"joinSeamGap", d.joinSeamGap},
            {"joinTopWeight", d.joinTopWeight},
            {"joinBlendSeam", d.joinBlendSeam}
        }},
        {"lighting", {
            {"aoMode", static_cast<int>(l.aoMode)},
            {"aoDistance", l.aoDistance},
            {"aoIntensity", l.aoIntensity},
            {"smoothedModels", l.smoothedModels},
            {"smoothSubdivision", l.smoothSubdivision},
            {"smoothStrength", l.smoothStrength},
            {"billboardModels", l.billboardModels},
            {"billboardScale", l.billboardScale},
            {"sunShadows", l.sunShadows},
            {"sunAzimuth", l.sunAzimuth},
            {"sunElevation", l.sunElevation},
            {"shadowIntensity", l.shadowIntensity},
            {"shadowBias", l.shadowBias},
            {"rimLight", l.rimLight},
            {"rimIntensity", l.rimIntensity},
            {"rimPower", l.rimPower},
            {"bloomEnabled", l.bloomEnabled},
            {"bloomIntensity", l.bloomIntensity},
            {"bloomThreshold", l.bloomThreshold},
            {"saturation", l.saturation},
            {"contrast", l.contrast},
            {"brightness", l.brightness},
            {"vertexAO", l.vertexAO},
            {"vertexAOIntensity", l.vertexAOIntensity},
            {"hideBakedShadows", l.hideBakedShadows}
        }},
        {"textures", existingTextures},
        {"models", existingModels},
        {"billboards", existingBillboards}
    };

    std::ofstream out(dir / "pack.json");
    if (!out.is_open()) return false;
    out << j.dump(2);
    out.close();

    ScanPacks(packsDir);
    return true;
}

} // namespace reDS
