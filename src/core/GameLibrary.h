#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace reDS
{

struct GameEntry
{
    std::string romPath;
    std::string title;
    std::string subTitle;
    std::string gameCode;
    std::string region;
    uint64_t fileSize = 0;

    uint32_t iconTexId = 0;  // Decoded 32x32 NDS banner icon (or custom HD cover!)
    int iconW = 0;
    int iconH = 0;
    bool hasCustomCover = false;
    bool hasRemasterPack = false;
};

class GameLibrary
{
public:
    GameLibrary() = default;
    ~GameLibrary();

    void ScanFolders(const std::vector<std::string>& folders, const std::string& packsDir);
    bool AddSingleRom(const std::string& romPath, const std::string& packsDir);
    void Clear();

    const std::vector<GameEntry>& Games() const { return games_; }

private:
    bool ParseRomEntry(const std::string& romPath, const std::string& packsDir, GameEntry& out);
    void UploadIconTexture(GameEntry& entry, const uint8_t* rgba, int w, int h);

    std::vector<GameEntry> games_;
};

} // namespace reDS
