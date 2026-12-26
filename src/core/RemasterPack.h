#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "core/AssetManager.h"
#include "core/Config.h"

namespace reDS
{

struct RemasterPack
{
    std::string id;          // Game code or 3-char prefix (e.g. "AZE" or "AZEE")
    std::string title;       // Human-friendly game title
    std::string author;
    std::string version = "1.0";
    std::string description;
    std::string packDir;
    bool enabled = true;

    bool overrideDisplay = true;
    DisplaySettings display{};

    bool overrideLighting = true;
    LightingSettings lighting{};

    // Asset overrides (relative to packDir)
    std::unordered_map<std::string, std::string> textureOverrides; // HEXHASH -> rel path
    std::unordered_map<std::string, std::string> modelOverrides;   // HEXHASH -> rel path
    std::unordered_map<std::string, BillboardStyle> billboardRules;
};

class RemasterPackManager
{
public:
    void ScanPacks(const std::string& packsDir);
    bool ActivatePackForGame(const std::string& gameCode, AppConfig& config, AssetManager& assets);
    bool ApplyPack(const RemasterPack& pack, AppConfig& config, AssetManager& assets);
    bool SavePackFromCurrentConfig(const std::string& packsDir,
                                   const std::string& gameCode,
                                   const std::string& title,
                                   const std::string& author,
                                   const std::string& description,
                                   const AppConfig& config,
                                   const AssetManager* assets = nullptr);

    const std::vector<RemasterPack>& Packs() const { return packs_; }
    const std::string& ActivePackId() const { return activePackId_; }

private:
    bool LoadPackFile(const std::string& jsonPath, RemasterPack& out);

    std::vector<RemasterPack> packs_;
    std::string activePackId_;
};

} // namespace reDS
