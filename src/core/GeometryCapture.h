#pragma once

#include <array>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>

namespace reDS
{

struct CapturedVertex
{
    glm::vec3 viewPos{0.0f};      // PosMatrix * localVertex (true 3D camera/view space!)
    glm::vec3 viewNormal{0.0f, 1.0f, 0.0f}; // VecMatrix * localNormal (or computed face normal)
    glm::vec3 localPos{0.0f};     // Original DS local position (useful for mesh hashing)
    glm::vec4 color{1.0f};        // RGBA [0..1]
    glm::vec2 texCoord{0.0f};     // Raw DS texcoords in texels (s16 / 16.0f)
    bool hasExplicitNormal = false;
};

struct CapturedPolygon
{
    std::array<CapturedVertex, 4> verts{};
    uint32_t numVerts = 0;        // 3 (tri) or 4 (quad)

    glm::mat4 projMatrix{1.0f};   // Original DS projection matrix
    glm::mat4 posMatrix{1.0f};    // Original DS model-view matrix
    uint32_t viewport[6]{0, 0, 255, 191, 256, 192};

    uint32_t attr = 0;            // POLYGON_ATTR
    uint32_t texParam = 0;        // TEXIMAGE_PARAM
    uint32_t texPalette = 0;      // PLTT_BASE

    uint64_t textureHash = 0;     // Populated during render from VRAM
    uint64_t meshGroupHash = 0;   // Draw-call/object signature for model replacement

    bool isPerspective = true;    // True 3D perspective vs ortho/2D HUD
    bool facingView = true;
    bool translucent = false;
    bool isShadowMask = false;
    bool isShadow = false;
    bool isBillboardCandidate = false;
    bool wBuffer = false;
    bool wireframe = false;
    bool depthEqual = false;      // POLYGON_ATTR bit 14: GL_EQUAL depth test (decals/faces)
    bool transDepthWrite = false; // POLYGON_ATTR bit 11: translucent writes depth
    uint8_t polyID = 0;           // POLYGON_ATTR bits 24..29
    glm::vec3 faceNormal{0.0f, 1.0f, 0.0f};
};

struct CapturedFrame3D
{
    std::vector<CapturedPolygon> polygons;
    uint32_t dispCnt = 0;
    uint32_t clearAttr1 = 0;
    uint32_t clearAttr2 = 0;
    uint32_t fogColor = 0;
    uint32_t fogOffset = 0;
    uint32_t fogShift = 0;
    uint8_t fogDensity[34]{};
    uint16_t toonTable[32]{};
    uint16_t edgeTable[8]{};
    uint8_t alphaRef = 0;
    uint64_t frameIndex = 0;
    bool hasPerspectiveGeometry = false;
    glm::mat4 mainProjMatrix{1.0f};

    void Clear()
    {
        polygons.clear();
        hasPerspectiveGeometry = false;
    }
};

class GeometryCapture
{
public:
    static GeometryCapture& Instance();

    void Reset();

    // Called from melonDS GPU3D hook during geometry engine execution
    void OnVertexSubmitted(int slot,
                           const int16_t curVertex[3],
                           const int16_t normal[3],
                           const uint8_t vertexColor[3],
                           const int16_t texCoords[2],
                           const int32_t posMatrix[16],
                           const int32_t vecMatrix[16],
                           const int32_t projMatrix[16],
                           bool hasNormal);

    void OnStripRotateTri(bool oddParity);
    void OnStripAdvanceTri(bool oddParity);
    void OnStripRotateQuad();
    void OnStripAdvanceQuad();

    void OnPolygonSubmitted(int numVerts,
                            uint32_t polyAttr,
                            uint32_t texParam,
                            uint32_t texPalette,
                            const uint32_t viewport[6],
                            const int32_t projMatrix[16],
                            const int32_t posMatrix[16],
                            bool facingView,
                            bool wBuffer);

    void OnVBlankFlush(bool flushed,
                       uint32_t dispCnt,
                       uint32_t clearAttr1,
                       uint32_t clearAttr2,
                       uint32_t fogColor,
                       uint32_t fogOffset,
                       uint32_t fogShift,
                       const uint8_t fogDensity[34],
                       const uint16_t toonTable[32],
                       const uint16_t edgeTable[8],
                       uint8_t alphaRef);

    // Controls how BoxTest handles widescreen / free camera frustum expansion
    void SetBoxTestWidescreenScale(float scaleX, bool bypassForFreeCam);
    float GetBoxTestScaleX() const { return boxTestScaleX_; }
    bool ShouldBypassBoxTest() const { return bypassBoxTest_; }

    const CapturedFrame3D& CurrentFrame() const { return renderFrame_; }
    const CapturedFrame3D& PreviousFrame() const { return prevRenderFrame_; }
    bool IsSubframe() const { return isSubframe_; }
    uint32_t FramesSinceLastFlush() const { return framesSinceFlush_; }
    uint32_t LastFlushInterval() const { return lastFlushInterval_; }

    void MarkNormalSet() { currentVertexHasNormal_ = true; }
    void ClearNormalSet() { currentVertexHasNormal_ = false; }
    bool CurrentVertexHasNormal() const { return currentVertexHasNormal_; }

private:
    GeometryCapture() = default;

    std::array<CapturedVertex, 4> tempVerts_{};
    CapturedFrame3D buildFrame_{};
    CapturedFrame3D renderFrame_{};
    CapturedFrame3D prevRenderFrame_{};

    bool currentVertexHasNormal_ = false;
    bool isSubframe_ = false;
    uint32_t framesSinceFlush_ = 0;
    uint32_t lastFlushInterval_ = 1;
    uint64_t flushCounter_ = 0;

    float boxTestScaleX_ = 1.0f;
    bool bypassBoxTest_ = false;
};

} // namespace reDS
