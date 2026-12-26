#include "core/AssetManager.h"
#include "core/GeometryCapture.h"

#include "GPU.h"
#include "PlatformOGL.h"
#include "xxhash.h"

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#define TINYGLTF_IMPLEMENTATION
#define TINYGLTF_NO_INCLUDE_JSON
#define TINYGLTF_NO_INCLUDE_STB_IMAGE
#define TINYGLTF_NO_INCLUDE_STB_IMAGE_WRITE
#define TINYGLTF_NO_EXTERNAL_IMAGE
#include <nlohmann/json.hpp>
#include <tiny_gltf.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace reDS
{

namespace
{
inline uint32_t Color555ToRGBA(uint16_t c, uint8_t alpha)
{
    uint32_t r = ((c >> 0) & 0x1Fu) * 255u / 31u;
    uint32_t g = ((c >> 5) & 0x1Fu) * 255u / 31u;
    uint32_t b = ((c >> 10) & 0x1Fu) * 255u / 31u;
    return (static_cast<uint32_t>(alpha) << 24) | (b << 16) | (g << 8) | r;
}

inline uint32_t BlendRGBA(uint32_t c0, uint32_t c1, int w0, int w1, int div)
{
    uint32_t r = (((c0 & 0xFF) * w0) + ((c1 & 0xFF) * w1)) / div;
    uint32_t g = ((((c0 >> 8) & 0xFF) * w0) + (((c1 >> 8) & 0xFF) * w1)) / div;
    uint32_t b = ((((c0 >> 16) & 0xFF) * w0) + (((c1 >> 16) & 0xFF) * w1)) / div;
    return 0xFF000000u | (b << 16) | (g << 8) | r;
}
} // namespace

AssetManager::~AssetManager()
{
    Shutdown();
}

void AssetManager::Shutdown()
{
    for (auto& [h, info] : texCache_)
    {
        if (info.glTexId)
        {
            GLuint t = info.glTexId;
            glDeleteTextures(1, &t);
        }
        if (info.foliageSolidTexId)
        {
            GLuint t = info.foliageSolidTexId;
            glDeleteTextures(1, &t);
        }
    }
    texCache_.clear();

    for (auto& [h, mesh] : meshOverrides_)
    {
        DestroyMesh(mesh);
    }
    meshOverrides_.clear();
    frameMeshGroups_.clear();
}

void AssetManager::ClearFrameCatalog()
{
    frameMeshGroups_.clear();
    for (auto& [h, info] : texCache_)
    {
        info.useCount = 0;
    }
}

void AssetManager::BeginFrame(uint64_t frameNumber)
{
    currentFrame_ = frameNumber;
    frameMeshGroups_.clear();
}

void AssetManager::SetActiveGameCode(const std::string& gameCode, const std::string& dumpsDir)
{
    activeGameCode_ = gameCode;
    dumpsDir_ = dumpsDir;
}

void AssetManager::ClearPackOverrides()
{
    for (auto& [h, info] : texCache_)
    {
        if (info.isReplaced && info.glTexId)
        {
            GLuint t = info.glTexId;
            glDeleteTextures(1, &t);
            info.glTexId = 0;
            info.isReplaced = false;
            info.replacementPath.clear();
        }
    }
    texOverridePaths_.clear();
    billboardRules_.clear();

    for (auto& [h, mesh] : meshOverrides_)
        DestroyMesh(mesh);
    meshOverrides_.clear();
}

std::string AssetManager::HashToHex(uint64_t hash)
{
    std::ostringstream oss;
    oss << std::hex << std::uppercase << std::setw(16) << std::setfill('0') << hash;
    return oss.str();
}

uint64_t AssetManager::HexToHash(const std::string& hex)
{
    try
    {
        return std::stoull(hex, nullptr, 16);
    }
    catch (...)
    {
        return 0;
    }
}

uint32_t AssetManager::UploadRGBA(const uint8_t* rgba, int w, int h, bool linear, bool anisotropic)
{
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (anisotropic)
    {
        // GL_TEXTURE_MAX_ANISOTROPY_EXT = 0x84FE
        glTexParameterf(GL_TEXTURE_2D, 0x84FE, 8.0f);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

bool AssetManager::DecodeDSTextureRGBA(const melonDS::GPU& gpu,
                                       uint32_t texParam,
                                       uint32_t texPalette,
                                       std::vector<uint8_t>& outRGBA,
                                       int& outW,
                                       int& outH) const
{
    uint32_t fmt = (texParam >> 26) & 0x7u;
    if (fmt == 0) return false;

    outW = 8 << ((texParam >> 20) & 0x7u);
    outH = 8 << ((texParam >> 23) & 0x7u);
    if (outW > 1024 || outH > 1024) return false;

    uint32_t vramAddr = (texParam & 0xFFFFu) << 3;
    bool color0Trans = ((texParam >> 29) & 1u) != 0;
    uint32_t palBase = (fmt == 2) ? ((texPalette & 0x1FFFu) << 3) : ((texPalette & 0x1FFFu) << 4);

    outRGBA.resize(static_cast<size_t>(outW) * outH * 4);
    auto* dst = reinterpret_cast<uint32_t*>(outRGBA.data());
    int numPixels = outW * outH;

    switch (fmt)
    {
    case 1: // A3I5 translucent (8-bit: 3-bit alpha, 5-bit pal index)
        for (int i = 0; i < numPixels; ++i)
        {
            uint8_t val = gpu.ReadVRAMFlat_Texture<uint8_t>(vramAddr + i);
            uint32_t idx = val & 0x1Fu;
            uint8_t a3 = val >> 5;
            uint8_t a8 = static_cast<uint8_t>((a3 * 255) / 7);
            uint16_t c = gpu.ReadVRAMFlat_TexPal<uint16_t>(palBase + idx * 2);
            dst[i] = Color555ToRGBA(c, a8);
        }
        break;

    case 2: // 4-color palette (2bpp)
        for (int i = 0; i < numPixels; ++i)
        {
            uint8_t b = gpu.ReadVRAMFlat_Texture<uint8_t>(vramAddr + (i >> 2));
            uint32_t idx = (b >> ((i & 3) * 2)) & 0x3u;
            if (idx == 0 && color0Trans)
                dst[i] = 0;
            else
            {
                uint16_t c = gpu.ReadVRAMFlat_TexPal<uint16_t>(palBase + idx * 2);
                dst[i] = Color555ToRGBA(c, 255);
            }
        }
        break;

    case 3: // 16-color palette (4bpp)
        for (int i = 0; i < numPixels; ++i)
        {
            uint8_t b = gpu.ReadVRAMFlat_Texture<uint8_t>(vramAddr + (i >> 1));
            uint32_t idx = (i & 1) ? (b >> 4) : (b & 0xFu);
            if (idx == 0 && color0Trans)
                dst[i] = 0;
            else
            {
                uint16_t c = gpu.ReadVRAMFlat_TexPal<uint16_t>(palBase + idx * 2);
                dst[i] = Color555ToRGBA(c, 255);
            }
        }
        break;

    case 4: // 256-color palette (8bpp)
        for (int i = 0; i < numPixels; ++i)
        {
            uint32_t idx = gpu.ReadVRAMFlat_Texture<uint8_t>(vramAddr + i);
            if (idx == 0 && color0Trans)
                dst[i] = 0;
            else
            {
                uint16_t c = gpu.ReadVRAMFlat_TexPal<uint16_t>(palBase + idx * 2);
                dst[i] = Color555ToRGBA(c, 255);
            }
        }
        break;

    case 5: // 4x4 texel compressed
    {
        int blocksX = outW / 4;
        int blocksY = outH / 4;
        for (int by = 0; by < blocksY; ++by)
        {
            for (int bx = 0; bx < blocksX; ++bx)
            {
                int blockIdx = by * blocksX + bx;
                uint32_t texAddr = (vramAddr + static_cast<uint32_t>(blockIdx) * 4u) & 0x7FFFFu;
                uint32_t texData = gpu.ReadVRAMFlat_Texture<uint32_t>(texAddr);

                uint32_t slot1Addr = (0x20000u + ((texAddr & 0x1FFFFu) >> 1) + (texAddr >= 0x40000u ? 0x10000u : 0u)) & 0x7FFFFu;
                uint16_t palInfo = gpu.ReadVRAMFlat_Texture<uint16_t>(slot1Addr);

                uint32_t palOff = (palBase + ((palInfo & 0x3FFFu) << 2)) & 0x1FFFFu;
                uint32_t mode = palInfo >> 14;

                uint32_t cols[4]{};
                cols[0] = Color555ToRGBA(gpu.ReadVRAMFlat_TexPal<uint16_t>(palOff + 0), 255);
                cols[1] = Color555ToRGBA(gpu.ReadVRAMFlat_TexPal<uint16_t>(palOff + 2), 255);
                if (mode == 0)
                {
                    cols[2] = Color555ToRGBA(gpu.ReadVRAMFlat_TexPal<uint16_t>(palOff + 4), 255);
                    cols[3] = 0;
                }
                else if (mode == 1)
                {
                    cols[2] = BlendRGBA(cols[0], cols[1], 1, 1, 2);
                    cols[3] = 0;
                }
                else if (mode == 2)
                {
                    cols[2] = Color555ToRGBA(gpu.ReadVRAMFlat_TexPal<uint16_t>(palOff + 4), 255);
                    cols[3] = Color555ToRGBA(gpu.ReadVRAMFlat_TexPal<uint16_t>(palOff + 6), 255);
                }
                else
                {
                    cols[2] = BlendRGBA(cols[0], cols[1], 5, 3, 8);
                    cols[3] = BlendRGBA(cols[0], cols[1], 3, 5, 8);
                }

                for (int py = 0; py < 4; ++py)
                {
                    uint8_t rowBits = static_cast<uint8_t>((texData >> (py * 8)) & 0xFFu);
                    for (int px = 0; px < 4; ++px)
                    {
                        uint32_t code = (rowBits >> (px * 2)) & 0x3u;
                        int x = bx * 4 + px;
                        int y = by * 4 + py;
                        dst[y * outW + x] = cols[code];
                    }
                }
            }
        }
        break;
    }

    case 6: // A5I3 translucent (8-bit: 5-bit alpha, 3-bit pal index)
        for (int i = 0; i < numPixels; ++i)
        {
            uint8_t val = gpu.ReadVRAMFlat_Texture<uint8_t>(vramAddr + i);
            uint32_t idx = val & 0x7u;
            uint8_t a5 = val >> 3;
            uint8_t a8 = static_cast<uint8_t>((a5 * 255) / 31);
            uint16_t c = gpu.ReadVRAMFlat_TexPal<uint16_t>(palBase + idx * 2);
            dst[i] = Color555ToRGBA(c, a8);
        }
        break;

    case 7: // Direct 16-bit ABGR1555
        for (int i = 0; i < numPixels; ++i)
        {
            uint16_t c = gpu.ReadVRAMFlat_Texture<uint16_t>(vramAddr + i * 2);
            dst[i] = (c & 0x8000u) ? Color555ToRGBA(c, 255) : 0;
        }
        break;

    default:
        return false;
    }

    return true;
}

uint32_t AssetManager::ResolveDSTexture(const melonDS::GPU& gpu,
                                        uint32_t texParam,
                                        uint32_t texPalette,
                                        bool anisotropic,
                                        uint64_t& outHash,
                                        int& outW,
                                        int& outH)
{
    uint32_t fmt = (texParam >> 26) & 0x7u;
    if (fmt == 0)
    {
        outHash = 0;
        outW = outH = 0;
        return 0;
    }

    // Compute fast content hash directly from VRAM texels + palette (XXH64)
    int w = 8 << ((texParam >> 20) & 0x7u);
    int h = 8 << ((texParam >> 23) & 0x7u);
    uint32_t vramAddr = (texParam & 0xFFFFu) << 3;
    uint32_t palBase = (fmt == 2) ? ((texPalette & 0x1FFFu) << 3) : ((texPalette & 0x1FFFu) << 4);

    size_t texBytes = 0;
    size_t palBytes = 0;
    switch (fmt)
    {
    case 1: case 4: case 6: texBytes = static_cast<size_t>(w) * h; palBytes = (fmt == 4) ? 512 : 64; break;
    case 2: texBytes = static_cast<size_t>(w) * h / 4; palBytes = 8; break;
    case 3: texBytes = static_cast<size_t>(w) * h / 2; palBytes = 32; break;
    case 5: texBytes = static_cast<size_t>(w) * h / 4; palBytes = 4096; break;
    case 7: texBytes = static_cast<size_t>(w) * h * 2; palBytes = 0; break;
    }

    uint32_t meta[5] = {
        fmt,
        static_cast<uint32_t>(w),
        static_cast<uint32_t>(h),
        (texParam >> 29) & 1u,
        (fmt == 5) ? palBase : 0u
    };
    uint64_t seed = XXH64(meta, sizeof(meta), 0x52454453ULL); // "REDS"

    uint32_t texOff = vramAddr & 0x7FFFFu;
    uint32_t clampedTex = std::min<uint32_t>(static_cast<uint32_t>(texBytes), 0x80000u - texOff);
    uint64_t hash = XXH64(gpu.VRAMFlat_Texture + texOff, clampedTex, seed);

    // For 4x4 compressed textures (fmt == 5), ALSO hash the Texture Slot 1 palette-index table!
    if (fmt == 5)
    {
        uint32_t slot1Off = (0x20000u + ((texOff & 0x1FFFFu) >> 1) + (texOff >= 0x40000u ? 0x10000u : 0u)) & 0x7FFFFu;
        uint32_t slot1Bytes = std::min<uint32_t>(static_cast<uint32_t>(texBytes / 2), 0x80000u - slot1Off);
        hash = XXH64(gpu.VRAMFlat_Texture + slot1Off, slot1Bytes, hash);
    }

    if (palBytes > 0)
    {
        uint32_t palOff = palBase & 0x1FFFFu;
        uint32_t clampedPal = std::min<uint32_t>(static_cast<uint32_t>(palBytes), 0x20000u - palOff);
        hash = XXH64(gpu.VRAMFlat_TexPal + palOff, clampedPal, hash);
    }

    outHash = hash;

    auto it = texCache_.find(hash);
    if (it != texCache_.end() && it->second.glTexId != 0)
    {
        it->second.lastSeenFrame = currentFrame_;
        it->second.useCount++;
        outW = it->second.width;
        outH = it->second.height;
        return it->second.glTexId;
    }

    DecodedTextureInfo info{};
    info.hash = hash;
    info.texParam = texParam;
    info.texPalette = texPalette;
    info.format = static_cast<int>(fmt);
    info.lastSeenFrame = currentFrame_;
    info.useCount = 1;
    if (auto br = billboardRules_.find(hash); br != billboardRules_.end())
        info.billboardRule = br->second;

    // Check if an HD replacement PNG exists for this hash!
    auto ovIt = texOverridePaths_.find(hash);
    if (ovIt != texOverridePaths_.end())
    {
        int rw = 0, rh = 0, rc = 0;
        unsigned char* pixels = stbi_load(ovIt->second.c_str(), &rw, &rh, &rc, 4);
        if (pixels)
        {
            info.glTexId = UploadRGBA(pixels, rw, rh, true, anisotropic);
            info.width = rw;
            info.height = rh;
            info.isReplaced = true;
            info.replacementPath = ovIt->second;
            stbi_image_free(pixels);

            texCache_[hash] = info;
            outW = rw;
            outH = rh;
            return info.glTexId;
        }
    }

    // Decode native DS VRAM texture
    std::vector<uint8_t> rgba;
    if (!DecodeDSTextureRGBA(gpu, texParam, texPalette, rgba, outW, outH))
        return 0;

    // Classify whether this sprite is a genuine opaque alpha-cutout green foliage billboard (bush/grass/tree)
    // so opaque paintings, signs, doors, AND translucent golden glow/mist particles are NEVER replaced!
    if (fmt == 2 || fmt == 3 || fmt == 4 || fmt == 5 || fmt == 7)
    {
        int totalPx = outW * outH;
        int transPx = 0;
        int semiPx = 0;
        int opaquePx = 0;
        int foliagePx = 0;
        for (int i = 0; i < totalPx; ++i)
        {
            uint8_t r = rgba[i * 4 + 0];
            uint8_t g = rgba[i * 4 + 1];
            uint8_t b = rgba[i * 4 + 2];
            uint8_t a = rgba[i * 4 + 3];
            if (a < 16)
            {
                ++transPx;
            }
            else if (a < 240)
            {
                ++semiPx;
            }
            else
            {
                ++opaquePx;
                // Strictly GREEN foliage (G clearly exceeds BOTH R and B — rejects yellow/gold/white/gray glow!)
                if (g >= 48 && static_cast<int>(g) > static_cast<int>(r) + 8 &&
                    static_cast<int>(g) > static_cast<int>(b) + 20)
                {
                    ++foliagePx;
                }
            }
        }
        bool topLeftTrans = (rgba[3] < 16);
        bool topRightTrans = (rgba[(outW - 1) * 4 + 3] < 16);
        float transFrac = (totalPx > 0) ? (static_cast<float>(transPx) / totalPx) : 0.0f;
        float semiFrac = (totalPx > 0) ? (static_cast<float>(semiPx) / totalPx) : 0.0f;
        float foliageFrac = (opaquePx > 0) ? (static_cast<float>(foliagePx) / opaquePx) : 0.0f;
        info.isFoliageCutout = (topLeftTrans && topRightTrans &&
                                semiFrac < 0.05f &&
                                transFrac >= 0.14f && transFrac <= 0.85f &&
                                foliageFrac >= 0.38f);
    }

    // Classify base-game baked planar drop-shadow blobs (supports BOTH full-circle ct=4 AND
    // quarter-circle mirrored symmetry ct=1 used by Zelda PH / Mario 64 DS!).
    if (outW > 0 && outH > 0)
    {
        int cornersTrans = 0;
        if (rgba[3] < 16) ++cornersTrans;
        if (rgba[(outW - 1) * 4 + 3] < 16) ++cornersTrans;
        if (rgba[((outH - 1) * outW) * 4 + 3] < 16) ++cornersTrans;
        if (rgba[((outH - 1) * outW + (outW - 1)) * 4 + 3] < 16) ++cornersTrans;

        if (cornersTrans >= 1 || fmt == 1 || fmt == 6)
        {
            int totalPx = outW * outH;
            int visPx = 0;
            int semiPx = 0;
            bool allDarkGray = true;
            for (int i = 0; i < totalPx; ++i)
            {
                uint8_t r = rgba[i * 4 + 0];
                uint8_t g = rgba[i * 4 + 1];
                uint8_t b = rgba[i * 4 + 2];
                uint8_t a = rgba[i * 4 + 3];
                if (a >= 16)
                {
                    ++visPx;
                    if (a < 240) ++semiPx;
                    uint8_t mx = std::max({r, g, b});
                    uint8_t mn = std::min({r, g, b});
                    if (mx > 72 || (mx - mn) > 18)
                    {
                        allDarkGray = false;
                        break;
                    }
                }
            }
            float visFrac = static_cast<float>(visPx) / static_cast<float>(totalPx);
            bool hasAlphaOrSmall = (semiPx > 0) || (fmt == 1 || fmt == 6) || (outW <= 64 && outH <= 64);
            info.isBlobShadowTex = allDarkGray && hasAlphaOrSmall && (visFrac >= 0.08f && visFrac <= 0.95f);
        }
    }

    info.glTexId = UploadRGBA(rgba.data(), outW, outH, false, anisotropic);
    info.width = outW;
    info.height = outH;

    // For genuine green foliage cutout sprites, build a solid dilated opaque copy so volumetric
    // 3D bush domes NEVER have transparent cutout holes or dark fringe edges eaten out of them!
    if (info.isFoliageCutout && outW > 0 && outH > 0)
    {
        std::vector<uint8_t> solid = rgba;
        uint64_t sumR = 0, sumG = 0, sumB = 0, cnt = 0;
        for (int i = 0; i < outW * outH; ++i)
        {
            if (solid[i * 4 + 3] >= 128)
            {
                sumR += solid[i * 4 + 0];
                sumG += solid[i * 4 + 1];
                sumB += solid[i * 4 + 2];
                ++cnt;
                solid[i * 4 + 3] = 255;
            }
            else
            {
                solid[i * 4 + 3] = 0;
            }
        }
        std::vector<uint8_t> next = solid;
        int maxPasses = std::min(std::max(outW, outH), 16);
        for (int pass = 0; pass < maxPasses; ++pass)
        {
            bool changed = false;
            for (int y = 0; y < outH; ++y)
            {
                for (int x = 0; x < outW; ++x)
                {
                    int idx = (y * outW + x) * 4;
                    if (solid[idx + 3] >= 128) continue;
                    int nr = 0, ng = 0, nb = 0, nc = 0;
                    const int dx[4] = {-1, 1, 0, 0};
                    const int dy[4] = {0, 0, -1, 1};
                    for (int k = 0; k < 4; ++k)
                    {
                        int nx = x + dx[k], ny = y + dy[k];
                        if (nx >= 0 && nx < outW && ny >= 0 && ny < outH)
                        {
                            int nidx = (ny * outW + nx) * 4;
                            if (solid[nidx + 3] >= 128)
                            {
                                nr += solid[nidx + 0];
                                ng += solid[nidx + 1];
                                nb += solid[nidx + 2];
                                ++nc;
                            }
                        }
                    }
                    if (nc > 0)
                    {
                        next[idx + 0] = static_cast<uint8_t>(nr / nc);
                        next[idx + 1] = static_cast<uint8_t>(ng / nc);
                        next[idx + 2] = static_cast<uint8_t>(nb / nc);
                        next[idx + 3] = 255;
                        changed = true;
                    }
                }
            }
            solid.swap(next);
            if (!changed) break;
        }
        uint8_t avgR = cnt ? static_cast<uint8_t>(sumR / cnt) : 48;
        uint8_t avgG = cnt ? static_cast<uint8_t>(sumG / cnt) : 140;
        uint8_t avgB = cnt ? static_cast<uint8_t>(sumB / cnt) : 32;
        for (int i = 0; i < outW * outH; ++i)
        {
            if (solid[i * 4 + 3] < 128)
            {
                solid[i * 4 + 0] = avgR;
                solid[i * 4 + 1] = avgG;
                solid[i * 4 + 2] = avgB;
                solid[i * 4 + 3] = 255;
            }
        }
        info.foliageSolidTexId = UploadRGBA(solid.data(), outW, outH, false, anisotropic);
    }

    texCache_[hash] = info;

    // Soft cap cache size to avoid unbounded VRAM growth
    if (texCache_.size() > 2048)
    {
        uint64_t oldestHash = 0;
        uint64_t oldestFrame = UINT64_MAX;
        for (const auto& [k, v] : texCache_)
        {
            if (!v.isReplaced && v.lastSeenFrame < oldestFrame)
            {
                oldestFrame = v.lastSeenFrame;
                oldestHash = k;
            }
        }
        if (oldestHash != 0 && oldestHash != hash)
        {
            GLuint t = texCache_[oldestHash].glTexId;
            if (t) glDeleteTextures(1, &t);
            GLuint ft = texCache_[oldestHash].foliageSolidTexId;
            if (ft) glDeleteTextures(1, &ft);
            texCache_.erase(oldestHash);
        }
    }

    return info.glTexId;
}

bool AssetManager::RegisterTextureOverride(uint64_t hash, const std::string& imagePath)
{
    if (hash == 0 || imagePath.empty()) return false;
    int rw = 0, rh = 0, rc = 0;
    unsigned char* pixels = stbi_load(imagePath.c_str(), &rw, &rh, &rc, 4);
    if (!pixels) return false;

    texOverridePaths_[hash] = imagePath;

    auto it = texCache_.find(hash);
    if (it != texCache_.end())
    {
        if (it->second.glTexId)
        {
            GLuint t = it->second.glTexId;
            glDeleteTextures(1, &t);
        }
        it->second.glTexId = UploadRGBA(pixels, rw, rh, true, true);
        it->second.width = rw;
        it->second.height = rh;
        it->second.isReplaced = true;
        it->second.replacementPath = imagePath;
    }
    stbi_image_free(pixels);
    return true;
}

bool AssetManager::LoadCustomMeshFile(const std::string& path, CustomMeshGPU& outMesh)
{
    namespace fs = std::filesystem;
    std::string ext = fs::u8path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    std::vector<MeshVertexGPU> verts;

    if (ext == ".obj")
    {
        std::ifstream in(fs::u8path(path));
        if (!in.is_open()) return false;

        std::vector<glm::vec3> positions;
        std::vector<glm::vec3> normals;
        std::vector<glm::vec2> uvs;
        std::string line;

        auto parseFaceCorner = [&](const std::string& tok) -> MeshVertexGPU {
            MeshVertexGPU mv{};
            mv.normal = glm::vec3(0.0f);
            int vi = 0, ti = 0, ni = 0;
            size_t s1 = tok.find('/');
            if (s1 == std::string::npos)
            {
                vi = std::stoi(tok);
            }
            else
            {
                vi = std::stoi(tok.substr(0, s1));
                size_t s2 = tok.find('/', s1 + 1);
                if (s2 == std::string::npos)
                {
                    if (s1 + 1 < tok.size()) ti = std::stoi(tok.substr(s1 + 1));
                }
                else
                {
                    if (s2 > s1 + 1) ti = std::stoi(tok.substr(s1 + 1, s2 - s1 - 1));
                    if (s2 + 1 < tok.size()) ni = std::stoi(tok.substr(s2 + 1));
                }
            }
            if (vi < 0) vi = static_cast<int>(positions.size()) + vi + 1;
            if (ti < 0) ti = static_cast<int>(uvs.size()) + ti + 1;
            if (ni < 0) ni = static_cast<int>(normals.size()) + ni + 1;

            if (vi > 0 && vi <= static_cast<int>(positions.size())) mv.pos = positions[vi - 1];
            if (ti > 0 && ti <= static_cast<int>(uvs.size())) mv.uv = {uvs[ti - 1].x, 1.0f - uvs[ti - 1].y};
            if (ni > 0 && ni <= static_cast<int>(normals.size())) mv.normal = normals[ni - 1];
            return mv;
        };

        while (std::getline(in, line))
        {
            if (line.size() < 2 || line[0] == '#') continue;
            std::istringstream iss(line);
            std::string tag;
            iss >> tag;
            if (tag == "v")
            {
                glm::vec3 p{};
                if (iss >> p.x >> p.y >> p.z) positions.push_back(p);
            }
            else if (tag == "vn")
            {
                glm::vec3 n{};
                if (iss >> n.x >> n.y >> n.z) normals.push_back(n);
            }
            else if (tag == "vt")
            {
                glm::vec2 uv{};
                if (iss >> uv.x >> uv.y) uvs.push_back(uv);
            }
            else if (tag == "f")
            {
                std::vector<MeshVertexGPU> polyVerts;
                std::string tok;
                while (iss >> tok)
                {
                    try { polyVerts.push_back(parseFaceCorner(tok)); } catch (...) {}
                }
                for (size_t k = 1; k + 1 < polyVerts.size(); ++k)
                {
                    verts.push_back(polyVerts[0]);
                    verts.push_back(polyVerts[k]);
                    verts.push_back(polyVerts[k + 1]);
                }
            }
        }
    }
    else if (ext == ".glb" || ext == ".gltf")
    {
        tinygltf::Model model;
        tinygltf::TinyGLTF loader;
        std::string err, warn;
        bool ok = (ext == ".glb")
            ? loader.LoadBinaryFromFile(&model, &err, &warn, path)
            : loader.LoadASCIIFromFile(&model, &err, &warn, path);
        if (!ok) return false;

        for (const auto& mesh : model.meshes)
        {
            for (const auto& prim : mesh.primitives)
            {
                auto posIt = prim.attributes.find("POSITION");
                if (posIt == prim.attributes.end()) continue;
                const auto& posAcc = model.accessors[posIt->second];
                const auto& posBv = model.bufferViews[posAcc.bufferView];
                const uint8_t* posRaw = model.buffers[posBv.buffer].data.data() + posBv.byteOffset + posAcc.byteOffset;
                size_t posStride = posBv.byteStride ? posBv.byteStride : (sizeof(float) * 3);

                const uint8_t* normRaw = nullptr;
                size_t normStride = sizeof(float) * 3;
                if (auto nIt = prim.attributes.find("NORMAL"); nIt != prim.attributes.end())
                {
                    const auto& nAcc = model.accessors[nIt->second];
                    const auto& nBv = model.bufferViews[nAcc.bufferView];
                    normRaw = model.buffers[nBv.buffer].data.data() + nBv.byteOffset + nAcc.byteOffset;
                    normStride = nBv.byteStride ? nBv.byteStride : (sizeof(float) * 3);
                }

                const uint8_t* uvRaw = nullptr;
                size_t uvStride = sizeof(float) * 2;
                if (auto uIt = prim.attributes.find("TEXCOORD_0"); uIt != prim.attributes.end())
                {
                    const auto& uAcc = model.accessors[uIt->second];
                    const auto& uBv = model.bufferViews[uAcc.bufferView];
                    uvRaw = model.buffers[uBv.buffer].data.data() + uBv.byteOffset + uAcc.byteOffset;
                    uvStride = uBv.byteStride ? uBv.byteStride : (sizeof(float) * 2);
                }

                auto pushIndex = [&](size_t i) {
                    MeshVertexGPU v{};
                    v.normal = glm::vec3(0.0f);
                    const float* p = reinterpret_cast<const float*>(posRaw + i * posStride);
                    v.pos = {p[0], p[1], p[2]};
                    if (normRaw)
                    {
                        const float* n = reinterpret_cast<const float*>(normRaw + i * normStride);
                        v.normal = {n[0], n[1], n[2]};
                    }
                    if (uvRaw)
                    {
                        const float* u = reinterpret_cast<const float*>(uvRaw + i * uvStride);
                        v.uv = {u[0], u[1]};
                    }
                    verts.push_back(v);
                };

                if (prim.indices >= 0)
                {
                    const auto& iAcc = model.accessors[prim.indices];
                    const auto& iBv = model.bufferViews[iAcc.bufferView];
                    const uint8_t* raw = model.buffers[iBv.buffer].data.data() + iBv.byteOffset + iAcc.byteOffset;
                    for (size_t k = 0; k < iAcc.count; ++k)
                    {
                        uint32_t idx = 0;
                        if (iAcc.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT)
                            idx = reinterpret_cast<const uint16_t*>(raw)[k];
                        else if (iAcc.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT)
                            idx = reinterpret_cast<const uint32_t*>(raw)[k];
                        else if (iAcc.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE)
                            idx = raw[k];
                        pushIndex(idx);
                    }
                }
                else
                {
                    for (size_t k = 0; k < posAcc.count; ++k)
                        pushIndex(k);
                }
            }
        }
    }
    else
    {
        return false;
    }

    if (verts.empty()) return false;

    // Recompute missing normals & bounds
    glm::vec3 bMin(1e9f), bMax(-1e9f);
    for (size_t i = 0; i + 2 < verts.size(); i += 3)
    {
        for (int k = 0; k < 3; ++k)
        {
            bMin = glm::min(bMin, verts[i + k].pos);
            bMax = glm::max(bMax, verts[i + k].pos);
        }
        if (glm::length(verts[i].normal) < 0.01f)
        {
            glm::vec3 c = glm::cross(verts[i + 1].pos - verts[i].pos,
                                     verts[i + 2].pos - verts[i].pos);
            float clen = glm::length(c);
            glm::vec3 n = (clen > 1e-6f) ? (c / clen) : glm::vec3(0.0f, 1.0f, 0.0f);
            verts[i].normal = verts[i + 1].normal = verts[i + 2].normal = n;
        }
    }

    glGenVertexArrays(1, &outMesh.vao);
    glGenBuffers(1, &outMesh.vbo);
    glBindVertexArray(outMesh.vao);
    glBindBuffer(GL_ARRAY_BUFFER, outMesh.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(MeshVertexGPU), verts.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertexGPU), (void*)offsetof(MeshVertexGPU, pos));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertexGPU), (void*)offsetof(MeshVertexGPU, normal));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(MeshVertexGPU), (void*)offsetof(MeshVertexGPU, uv));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(MeshVertexGPU), (void*)offsetof(MeshVertexGPU, color));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(MeshVertexGPU), (void*)offsetof(MeshVertexGPU, vertexAO));

    glBindVertexArray(0);
    outMesh.vertexCount = static_cast<uint32_t>(verts.size());
    outMesh.boundsMin = bMin;
    outMesh.boundsMax = bMax;
    outMesh.sourcePath = path;
    return true;
}

void AssetManager::DestroyMesh(CustomMeshGPU& mesh)
{
    if (mesh.vbo) glDeleteBuffers(1, &mesh.vbo);
    if (mesh.vao) glDeleteVertexArrays(1, &mesh.vao);
    mesh = CustomMeshGPU{};
}

bool AssetManager::RegisterModelOverride(uint64_t meshHash, const std::string& modelPath)
{
    if (meshHash == 0 || modelPath.empty()) return false;
    CustomMeshGPU mesh{};
    if (!LoadCustomMeshFile(modelPath, mesh)) return false;

    if (auto it = meshOverrides_.find(meshHash); it != meshOverrides_.end())
        DestroyMesh(it->second);
    meshOverrides_[meshHash] = mesh;
    return true;
}

const CustomMeshGPU* AssetManager::GetModelOverride(uint64_t meshHash) const
{
    auto it = meshOverrides_.find(meshHash);
    return (it != meshOverrides_.end()) ? &it->second : nullptr;
}

void AssetManager::SetBillboardRule(uint64_t texHash, BillboardStyle style)
{
    billboardRules_[texHash] = style;
    if (auto it = texCache_.find(texHash); it != texCache_.end())
        it->second.billboardRule = style;
}

BillboardStyle AssetManager::GetBillboardRule(uint64_t texHash) const
{
    auto it = billboardRules_.find(texHash);
    return (it != billboardRules_.end()) ? it->second : BillboardStyle::Auto;
}

bool AssetManager::IsTextureFoliageCutout(uint64_t texHash) const
{
    auto it = texCache_.find(texHash);
    return (it != texCache_.end()) ? it->second.isFoliageCutout : false;
}

bool AssetManager::IsTextureBlobShadow(uint64_t texHash) const
{
    auto it = texCache_.find(texHash);
    return (it != texCache_.end()) ? it->second.isBlobShadowTex : false;
}

uint32_t AssetManager::GetFoliageSolidTexture(uint64_t texHash) const
{
    auto it = texCache_.find(texHash);
    return (it != texCache_.end()) ? it->second.foliageSolidTexId : 0;
}

size_t AssetManager::GetActiveOverrideCount() const
{
    return texOverridePaths_.size() + meshOverrides_.size() + billboardRules_.size();
}

void AssetManager::ApplyAnisotropy(bool enabled)
{
    float aniso = enabled ? 8.0f : 1.0f;
    for (const auto& [h, info] : texCache_)
    {
        if (info.glTexId)
        {
            glBindTexture(GL_TEXTURE_2D, info.glTexId);
            glTexParameterf(GL_TEXTURE_2D, 0x84FE, aniso);
        }
        if (info.foliageSolidTexId)
        {
            glBindTexture(GL_TEXTURE_2D, info.foliageSolidTexId);
            glTexParameterf(GL_TEXTURE_2D, 0x84FE, aniso);
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

bool AssetManager::DumpTexturePNG(const melonDS::GPU& gpu, uint64_t hash, const std::string& outPath)
{
    auto it = texCache_.find(hash);
    if (it == texCache_.end()) return false;

    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    if (!DecodeDSTextureRGBA(gpu, it->second.texParam, it->second.texPalette, rgba, w, h))
        return false;

    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p = fs::u8path(outPath);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    return stbi_write_png(outPath.c_str(), w, h, 4, rgba.data(), w * 4) != 0;
}

bool AssetManager::DumpAllActiveTextures(const melonDS::GPU& gpu, const std::string& outDir)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(fs::u8path(outDir), ec);
    int dumped = 0;
    for (const auto& [h, info] : texCache_)
    {
        if (currentFrame_ - info.lastSeenFrame > 120) continue;
        std::string file = (fs::u8path(outDir) / (HashToHex(h) + ".png")).string();
        if (DumpTexturePNG(gpu, h, file)) ++dumped;
    }
    return dumped > 0;
}

bool AssetManager::DumpMeshGroupOBJ(uint64_t meshHash,
                                    const std::vector<CapturedPolygon>& framePolys,
                                    const std::string& outPath)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p = fs::u8path(outPath);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);

    std::ofstream out(p);
    if (!out.is_open()) return false;

    out << "# reDS Dumped 3D Mesh Group " << HashToHex(meshHash) << "\n";
    uint32_t vIdx = 1;
    int written = 0;
    for (const auto& poly : framePolys)
    {
        if (poly.meshGroupHash != meshHash) continue;
        int w = 8 << ((poly.texParam >> 20) & 0x7u);
        int h = 8 << ((poly.texParam >> 23) & 0x7u);
        for (uint32_t i = 0; i < poly.numVerts; ++i)
        {
            const auto& v = poly.verts[i];
            out << "v " << v.viewPos.x << " " << v.viewPos.y << " " << v.viewPos.z << "\n";
            out << "vn " << v.viewNormal.x << " " << v.viewNormal.y << " " << v.viewNormal.z << "\n";
            out << "vt " << (v.texCoord.x / std::max(w, 1)) << " " << (1.0f - v.texCoord.y / std::max(h, 1)) << "\n";
        }
        if (poly.numVerts == 3)
        {
            out << "f " << vIdx << "/" << vIdx << "/" << vIdx << " "
                << (vIdx + 1) << "/" << (vIdx + 1) << "/" << (vIdx + 1) << " "
                << (vIdx + 2) << "/" << (vIdx + 2) << "/" << (vIdx + 2) << "\n";
        }
        else if (poly.numVerts == 4)
        {
            out << "f " << vIdx << "/" << vIdx << "/" << vIdx << " "
                << (vIdx + 1) << "/" << (vIdx + 1) << "/" << (vIdx + 1) << " "
                << (vIdx + 2) << "/" << (vIdx + 2) << "/" << (vIdx + 2) << " "
                << (vIdx + 3) << "/" << (vIdx + 3) << "/" << (vIdx + 3) << "\n";
        }
        vIdx += poly.numVerts;
        ++written;
    }
    return written > 0;
}

void AssetManager::RecordMeshGroup(uint64_t meshHash, uint64_t texHash)
{
    auto& entry = frameMeshGroups_[meshHash];
    entry.meshHash = meshHash;
    entry.textureHash = texHash;
    entry.polyCount++;
    if (auto it = meshOverrides_.find(meshHash); it != meshOverrides_.end())
    {
        entry.isReplaced = true;
        entry.replacementPath = it->second.sourcePath;
    }
}

std::vector<DecodedTextureInfo> AssetManager::GetActiveTextures() const
{
    std::vector<DecodedTextureInfo> list;
    list.reserve(texCache_.size());
    for (const auto& [h, info] : texCache_)
    {
        if (currentFrame_ == 0 || (currentFrame_ - info.lastSeenFrame) <= 180)
            list.push_back(info);
    }
    std::sort(list.begin(), list.end(),
              [](const DecodedTextureInfo& a, const DecodedTextureInfo& b) {
                  if (a.isReplaced != b.isReplaced) return a.isReplaced > b.isReplaced;
                  return a.useCount > b.useCount;
              });
    return list;
}

std::vector<ActiveMeshGroupInfo> AssetManager::GetActiveMeshGroups() const
{
    std::vector<ActiveMeshGroupInfo> list;
    list.reserve(frameMeshGroups_.size());
    for (const auto& [h, info] : frameMeshGroups_)
        list.push_back(info);
    std::sort(list.begin(), list.end(),
              [](const ActiveMeshGroupInfo& a, const ActiveMeshGroupInfo& b) {
                  return a.polyCount > b.polyCount;
              });
    return list;
}

} // namespace reDS
