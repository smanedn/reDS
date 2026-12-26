#include "core/GameLibrary.h"

#include "NDS_Header.h"
#include "PlatformOGL.h"
#include <stb_image.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_set>

namespace reDS
{

namespace
{
std::string RegionFromCode(char code)
{
    switch (code)
    {
    case 'E': return "USA";
    case 'P': case 'V': case 'X': case 'Y': return "EUR";
    case 'J': return "JPN";
    case 'I': return "ITA";
    case 'F': return "FRA";
    case 'D': return "DEU";
    case 'S': return "SPA";
    case 'K': return "KOR";
    case 'C': return "CHN";
    default: return "WLD";
    }
}

std::string PublisherFromMakerCode(const std::string& maker)
{
    if (maker == "01") return "Nintendo";
    if (maker == "08") return "Capcom";
    if (maker == "A4") return "Konami";
    if (maker == "AF") return "Namco Bandai";
    if (maker == "41") return "Ubisoft";
    if (maker == "52") return "Activision";
    if (maker == "69") return "Electronic Arts";
    if (maker == "8P") return "Sega";
    if (maker == "GD") return "Square Enix";
    if (maker == "EB") return "Atlus";
    if (maker == "DA") return "Tomy";
    if (maker == "5D") return "Midway";
    if (maker == "78") return "THQ";
    if (maker == "4F") return "Eidos";
    if (maker == "20") return "Destination";
    if (maker == "E9") return "Natsume";
    if (maker == "99") return "Marvelous";
    if (maker == "00") return "Homebrew";
    return maker.empty() ? "Unknown" : ("Maker " + maker);
}

std::string Utf16ToAsciiClean(const char16_t* src, size_t maxLen)
{
    std::string out;
    for (size_t i = 0; i < maxLen; ++i)
    {
        char16_t c = src[i];
        if (c == 0) break;
        if (c == u'\n' || c == u'\r') out.push_back('\n');
        else if (c >= 32 && c < 127) out.push_back(static_cast<char>(c));
        else if (c == 0x00E9) out += "e"; // é
        else if (c == 0x2122) {} // TM
        else if (c == 0x00AE) {} // (R)
    }
    return out;
}

void DecodeNDSIcon(const uint8_t icon[512], const uint16_t pal[16], uint8_t outRGBA[32 * 32 * 4])
{
    // NDS icon is 4x4 grid of 8x8 tiles, 4bpp indexed color, index 0 = transparent
    for (int ty = 0; ty < 4; ++ty)
    {
        for (int tx = 0; tx < 4; ++tx)
        {
            int tileIdx = ty * 4 + tx;
            const uint8_t* tile = icon + tileIdx * 32;
            for (int py = 0; py < 8; ++py)
            {
                for (int px = 0; px < 8; ++px)
                {
                    uint8_t b = tile[py * 4 + (px >> 1)];
                    uint8_t idx = (px & 1) ? (b >> 4) : (b & 0xF);
                    int x = tx * 8 + px;
                    int y = ty * 8 + py;
                    uint8_t* dst = outRGBA + (y * 32 + x) * 4;
                    if (idx == 0)
                    {
                        dst[0] = dst[1] = dst[2] = dst[3] = 0;
                    }
                    else
                    {
                        uint16_t c = pal[idx];
                        dst[0] = static_cast<uint8_t>(((c >> 0) & 0x1F) * 255 / 31);
                        dst[1] = static_cast<uint8_t>(((c >> 5) & 0x1F) * 255 / 31);
                        dst[2] = static_cast<uint8_t>(((c >> 10) & 0x1F) * 255 / 31);
                        dst[3] = 255;
                    }
                }
            }
        }
    }
}
} // namespace

GameLibrary::~GameLibrary()
{
    Clear();
}

void GameLibrary::Clear()
{
    for (auto& g : games_)
    {
        if (g.iconTexId)
        {
            GLuint t = g.iconTexId;
            glDeleteTextures(1, &t);
            g.iconTexId = 0;
        }
    }
    games_.clear();
}

void GameLibrary::UploadIconTexture(GameEntry& entry, const uint8_t* rgba, int w, int h)
{
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, entry.hasCustomCover ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, entry.hasCustomCover ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindTexture(GL_TEXTURE_2D, 0);
    entry.iconTexId = tex;
    entry.iconW = w;
    entry.iconH = h;
}

bool GameLibrary::ParseRomEntry(const std::string& romPath, const std::string& packsDir, GameEntry& out)
{
    namespace fs = std::filesystem;
    std::ifstream f(fs::u8path(romPath), std::ios::binary);
    if (!f.is_open()) return false;

    melonDS::NDSHeader hdr{};
    f.read(reinterpret_cast<char*>(&hdr), sizeof(melonDS::NDSHeader));
    if (f.gcount() < 0x200) return false;

    out.romPath = romPath;
    out.gameCode.assign(hdr.GameCode, 4);
    for (char& c : out.gameCode)
    {
        if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
    }
    out.makerCode.assign(hdr.MakerCode, 2);
    for (char& c : out.makerCode)
    {
        if (!std::isalnum(static_cast<unsigned char>(c))) c = '0';
    }
    out.region = RegionFromCode(hdr.GameCode[3]);
    out.platform = (hdr.UnitCode & 0x02) ? "DSi" : "DS";
    out.romRevision = hdr.ROMVersion;
    out.publisher = PublisherFromMakerCode(out.makerCode);

    std::error_code ec;
    out.fileSize = fs::file_size(fs::u8path(romPath), ec);
    out.sizeMB = std::max<uint32_t>(1u, static_cast<uint32_t>((out.fileSize + 524288ULL) / (1024ULL * 1024ULL)));

    // Check if a remaster pack exists for this game code (exact or 3-char prefix)
    if (!packsDir.empty())
    {
        fs::path exactPack = fs::path(packsDir) / out.gameCode / "pack.json";
        fs::path prefixPack = fs::path(packsDir) / out.gameCode.substr(0, 3) / "pack.json";
        out.hasRemasterPack = fs::exists(exactPack, ec) || fs::exists(prefixPack, ec);
    }

    std::string fallbackTitle(hdr.GameTitle, strnlen(hdr.GameTitle, 12));
    if (fallbackTitle.empty()) fallbackTitle = fs::u8path(romPath).stem().string();
    out.title = fallbackTitle;
    out.mainTitle = fallbackTitle;

    // Try reading banner (English 3-line title + 32x32 icon)
    uint8_t iconRGBA[32 * 32 * 4]{};
    bool hasBannerIcon = false;
    if (hdr.BannerOffset >= 0x200)
    {
        f.seekg(hdr.BannerOffset, std::ios::beg);
        melonDS::NDSBanner banner{};
        f.read(reinterpret_cast<char*>(&banner), 0x840);
        if (f.gcount() >= 0x840)
        {
            std::string fullTitle = Utf16ToAsciiClean(banner.EnglishTitle, 128);
            if (!fullTitle.empty())
            {
                std::vector<std::string> lines;
                size_t pos = 0;
                while (pos < fullTitle.size())
                {
                    size_t nl = fullTitle.find('\n', pos);
                    std::string seg = (nl == std::string::npos) ? fullTitle.substr(pos) : fullTitle.substr(pos, nl - pos);
                    while (!seg.empty() && (seg.back() == ' ' || seg.back() == '\t')) seg.pop_back();
                    if (!seg.empty()) lines.push_back(seg);
                    if (nl == std::string::npos) break;
                    pos = nl + 1;
                }

                if (lines.size() >= 3)
                {
                    out.seriesPrefix = lines[0];
                    out.mainTitle = lines[1];
                    out.subTitle = lines[1];
                    out.publisher = lines[2];
                    if (!out.seriesPrefix.empty() && out.seriesPrefix.back() == ':')
                        out.title = out.seriesPrefix + " " + out.mainTitle;
                    else
                        out.title = out.seriesPrefix + " " + out.mainTitle;
                }
                else if (lines.size() == 2)
                {
                    out.seriesPrefix.clear();
                    out.mainTitle = lines[0];
                    out.title = lines[0];
                    // If line 1 ends with ':' then line 2 is subtitle, else line 2 is publisher
                    if (!lines[0].empty() && lines[0].back() == ':')
                    {
                        out.seriesPrefix = lines[0];
                        out.mainTitle = lines[1];
                        out.subTitle = lines[1];
                        out.title = lines[0] + " " + lines[1];
                    }
                    else
                    {
                        out.publisher = lines[1];
                    }
                }
                else if (lines.size() == 1)
                {
                    out.seriesPrefix.clear();
                    out.mainTitle = lines[0];
                    out.title = lines[0];
                }
            }
            DecodeNDSIcon(banner.Icon, banner.Palette, iconRGBA);
            hasBannerIcon = true;
        }
    }

    // Check for custom HD cover art in covers/<GAMECODE>.png or next to ROM
    std::vector<fs::path> coverCandidates = {
        fs::path("covers") / (out.gameCode + ".png"),
        fs::path("covers") / (out.gameCode + ".jpg"),
        fs::path(packsDir) / out.gameCode / "cover.png",
        fs::u8path(romPath).replace_extension(".png")
    };
    for (const auto& cp : coverCandidates)
    {
        if (fs::exists(cp, ec))
        {
            int cw = 0, ch = 0, cc = 0;
            unsigned char* pixels = stbi_load(cp.string().c_str(), &cw, &ch, &cc, 4);
            if (pixels)
            {
                out.hasCustomCover = true;
                UploadIconTexture(out, pixels, cw, ch);
                stbi_image_free(pixels);
                return true;
            }
        }
    }

    if (hasBannerIcon)
    {
        UploadIconTexture(out, iconRGBA, 32, 32);
    }
    return true;
}

void GameLibrary::ScanFolders(const std::vector<std::string>& folders, const std::string& packsDir)
{
    namespace fs = std::filesystem;
    Clear();

    std::unordered_set<std::string> seen;
    for (const auto& folder : folders)
    {
        std::error_code ec;
        fs::path root = fs::u8path(folder);
        if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) continue;

        for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); ++it)
        {
            if (ec) { ec.clear(); continue; }
            if (!it->is_regular_file(ec)) continue;
            std::string ext = it->path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (ext != ".nds" && ext != ".srl" && ext != ".dsi") continue;

            std::string fullPath = it->path().string();
            if (!seen.insert(fullPath).second) continue;

            GameEntry entry{};
            if (ParseRomEntry(fullPath, packsDir, entry))
                games_.push_back(std::move(entry));
        }
    }

    std::sort(games_.begin(), games_.end(),
              [](const GameEntry& a, const GameEntry& b) { return a.title < b.title; });
}

bool GameLibrary::AddSingleRom(const std::string& romPath, const std::string& packsDir)
{
    for (const auto& g : games_)
    {
        if (g.romPath == romPath) return true;
    }
    GameEntry entry{};
    if (!ParseRomEntry(romPath, packsDir, entry)) return false;
    games_.push_back(std::move(entry));
    return true;
}

} // namespace reDS
