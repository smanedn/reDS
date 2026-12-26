#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

namespace melonDS
{
class GPU;
}

namespace reDS
{

struct CapturedPolygon;

enum class BillboardStyle : int
{
    Auto = 0,
    Bush = 1,
    Grass = 2,
    Tree = 3,
    Disabled = 4
};

struct DecodedTextureInfo
{
    uint64_t hash = 0;
    uint32_t glTexId = 0;
    uint32_t foliageSolidTexId = 0; // Dilated opaque foliage texture for volumetric 3D bush domes (zero cutout holes!)
    uint32_t texParam = 0;
    uint32_t texPalette = 0;
    int width = 0;
    int height = 0;
    int format = 0;
    bool isReplaced = false;
    bool isFoliageCutout = false; // True only for alpha-cutout green foliage sprites (never opaque paintings/props!)
    bool isBlobShadowTex = false; // True for base-game planar dark translucent drop-shadow blobs
    std::string replacementPath;
    BillboardStyle billboardRule = BillboardStyle::Auto;
    uint64_t lastSeenFrame = 0;
    uint32_t useCount = 0;
};

struct MeshVertexGPU
{
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
    glm::vec4 color{1.0f};
    float vertexAO = 1.0f;
};

struct CustomMeshGPU
{
    uint32_t vao = 0;
    uint32_t vbo = 0;
    uint32_t vertexCount = 0;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    std::string sourcePath;
};

struct ActiveMeshGroupInfo
{
    uint64_t meshHash = 0;
    uint64_t textureHash = 0;
    uint32_t polyCount = 0;
    bool isReplaced = false;
    std::string replacementPath;
};

class AssetManager
{
public:
    AssetManager() = default;
    ~AssetManager();

    void Shutdown();
    void ClearFrameCatalog();
    void BeginFrame(uint64_t frameNumber);

    // Resolves DS VRAM texture -> XXHash64 + OpenGL 2D texture (with HD replacement if present!)
    uint32_t ResolveDSTexture(const melonDS::GPU& gpu,
                              uint32_t texParam,
                              uint32_t texPalette,
                              bool anisotropic,
                              uint64_t& outHash,
                              int& outW,
                              int& outH);

    // Register & query overrides
    void SetActiveGameCode(const std::string& gameCode, const std::string& dumpsDir);
    void ClearPackOverrides();
    bool RegisterTextureOverride(uint64_t hash, const std::string& imagePath);
    bool RegisterModelOverride(uint64_t meshHash, const std::string& modelPath);
    void SetBillboardRule(uint64_t texHash, BillboardStyle style);
    BillboardStyle GetBillboardRule(uint64_t texHash) const;
    const std::unordered_map<uint64_t, BillboardStyle>& GetBillboardRules() const { return billboardRules_; }
    bool IsTextureFoliageCutout(uint64_t texHash) const;
    bool IsTextureBlobShadow(uint64_t texHash) const;
    uint32_t GetFoliageSolidTexture(uint64_t texHash) const;
    size_t GetActiveOverrideCount() const;
    void ApplyAnisotropy(bool enabled);

    const CustomMeshGPU* GetModelOverride(uint64_t meshHash) const;

    // Dumping utilities (used by Assets tab!)
    bool DumpTexturePNG(const melonDS::GPU& gpu, uint64_t hash, const std::string& outPath);
    bool DumpAllActiveTextures(const melonDS::GPU& gpu, const std::string& outDir);
    bool DumpMeshGroupOBJ(uint64_t meshHash,
                          const std::vector<CapturedPolygon>& framePolys,
                          const std::string& outPath);

    void RecordMeshGroup(uint64_t meshHash, uint64_t texHash);

    // Inspection accessors for Assets UI tab
    std::vector<DecodedTextureInfo> GetActiveTextures() const;
    std::vector<ActiveMeshGroupInfo> GetActiveMeshGroups() const;

    static std::string HashToHex(uint64_t hash);
    static uint64_t HexToHash(const std::string& hex);

private:
    bool DecodeDSTextureRGBA(const melonDS::GPU& gpu,
                             uint32_t texParam,
                             uint32_t texPalette,
                             std::vector<uint8_t>& outRGBA,
                             int& outW,
                             int& outH) const;

    uint32_t UploadRGBA(const uint8_t* rgba, int w, int h, bool linear, bool anisotropic);
    bool LoadCustomMeshFile(const std::string& path, CustomMeshGPU& outMesh);
    void DestroyMesh(CustomMeshGPU& mesh);

    std::string activeGameCode_;
    std::string dumpsDir_ = "dumps";
    uint64_t currentFrame_ = 0;

    // Decoded DS texture cache keyed by XXHash64
    std::unordered_map<uint64_t, DecodedTextureInfo> texCache_;

    // Replacement paths registered by RemasterPack or Assets UI
    std::unordered_map<uint64_t, std::string> texOverridePaths_;
    std::unordered_map<uint64_t, BillboardStyle> billboardRules_;

    // Replacement 3D meshes keyed by meshGroupHash
    std::unordered_map<uint64_t, CustomMeshGPU> meshOverrides_;

    // Per-frame active mesh group stats
    std::unordered_map<uint64_t, ActiveMeshGroupInfo> frameMeshGroups_;
};

} // namespace reDS
