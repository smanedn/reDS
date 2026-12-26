#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace reDS
{

struct GameEntry
{
    std::string romPath;
    std::string title;        // Full display title (e.g. "The Legend of Zelda: Phantom Hourglass")
    std::string seriesPrefix; // Line 1 if multi-line banner (e.g. "The Legend of Zelda:")
    std::string mainTitle;    // Primary short title (e.g. "Phantom Hourglass")
    std::string subTitle;     // Secondary subtitle line
    std::string publisher;    // Banner line 3 or maker lookup (e.g. "Nintendo")
    std::string gameCode;     // 4-char code (e.g. "AZEE")
    std::string makerCode;    // 2-char maker code (e.g. "01")
    std::string region;       // "USA", "EUR", "JPN", etc.
    std::string platform = "DS"; // "DS" or "DSi"
    uint8_t romRevision = 0;
    uint64_t fileSize = 0;
    uint32_t sizeMB = 0;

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
