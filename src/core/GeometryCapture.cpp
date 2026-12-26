#include "core/GeometryCapture.h"

#include <cmath>
#include <cstring>
#include <algorithm>
#include <glm/gtc/type_ptr.hpp>

namespace reDS
{

namespace
{
inline glm::mat4 FixedToMat4(const int32_t m[16])
{
    glm::mat4 out;
    constexpr float inv4096 = 1.0f / 4096.0f;
    // DS matrices are stored column-major (m[0..3] is col 0, m[12..15] is translation)
    for (int col = 0; col < 4; ++col)
    {
        for (int row = 0; row < 4; ++row)
        {
            out[col][row] = static_cast<float>(m[col * 4 + row]) * inv4096;
        }
    }
    return out;
}

inline uint64_t MixHash(uint64_t h, uint64_t k)
{
    h ^= k + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h;
}
} // namespace

GeometryCapture& GeometryCapture::Instance()
{
    static GeometryCapture inst;
    return inst;
}

void GeometryCapture::Reset()
{
    buildFrame_.Clear();
    renderFrame_.Clear();
    prevRenderFrame_.Clear();
    currentVertexHasNormal_ = false;
    isSubframe_ = false;
    framesSinceFlush_ = 0;
    lastFlushInterval_ = 1;
    flushCounter_ = 0;
}

void GeometryCapture::SetBoxTestWidescreenScale(float scaleX, bool bypassForFreeCam)
{
    boxTestScaleX_ = std::max(1.0f, scaleX);
    bypassBoxTest_ = bypassForFreeCam;
}

void GeometryCapture::OnVertexSubmitted(int slot,
                                        const int16_t curVertex[3],
                                        const int16_t normal[3],
                                        const uint8_t vertexColor[3],
                                        const int16_t texCoords[2],
                                        const int32_t posMatrix[16],
                                        const int32_t vecMatrix[16],
                                        const int32_t /*projMatrix*/[16],
                                        bool hasNormal)
{
    if (slot < 0 || slot >= 4)
        return;

    constexpr float inv4096 = 1.0f / 4096.0f;
    glm::vec4 local(
        static_cast<float>(curVertex[0]) * inv4096,
        static_cast<float>(curVertex[1]) * inv4096,
        static_cast<float>(curVertex[2]) * inv4096,
        1.0f
    );

    glm::mat4 posM = FixedToMat4(posMatrix);
    glm::vec4 view = posM * local;

    CapturedVertex& cv = tempVerts_[slot];
    cv.localPos = glm::vec3(local);
    cv.viewPos = glm::vec3(view);

    // Transform DS 1.9 fixed-point normal via VecMatrix
    if (hasNormal)
    {
        constexpr float inv512 = 1.0f / 512.0f;
        glm::vec3 nLocal(
            static_cast<float>(normal[0]) * inv512,
            static_cast<float>(normal[1]) * inv512,
            static_cast<float>(normal[2]) * inv512
        );
        glm::mat3 vecM(FixedToMat4(vecMatrix));
        glm::vec3 nView = vecM * nLocal;
        float len = glm::length(nView);
        cv.viewNormal = (len > 1e-5f) ? (nView / len) : glm::vec3(0.0f, 1.0f, 0.0f);
        cv.hasExplicitNormal = true;
    }
    else
    {
        cv.viewNormal = glm::vec3(0.0f, 1.0f, 0.0f);
        cv.hasExplicitNormal = false;
    }

    // DS 5-bit vertex colors (0..31)
    cv.color = glm::vec4(
        static_cast<float>(vertexColor[0]) / 31.0f,
        static_cast<float>(vertexColor[1]) / 31.0f,
        static_cast<float>(vertexColor[2]) / 31.0f,
        1.0f
    );

    // Raw DS texcoords are 12.4 fixed point (in texels)
    cv.texCoord = glm::vec2(
        static_cast<float>(texCoords[0]) / 16.0f,
        static_cast<float>(texCoords[1]) / 16.0f
    );
}

void GeometryCapture::OnStripRotateTri(bool oddParity)
{
    if (oddParity)
    {
        std::swap(tempVerts_[0], tempVerts_[1]);
    }
}

void GeometryCapture::OnStripAdvanceTri(bool oddParity)
{
    if (oddParity)
    {
        tempVerts_[1] = tempVerts_[2];
    }
    else
    {
        tempVerts_[0] = tempVerts_[1];
        tempVerts_[1] = tempVerts_[2];
    }
}

void GeometryCapture::OnStripRotateQuad()
{
    std::swap(tempVerts_[2], tempVerts_[3]);
}

void GeometryCapture::OnStripAdvanceQuad()
{
    tempVerts_[0] = tempVerts_[3];
    tempVerts_[1] = tempVerts_[2];
}

void GeometryCapture::OnPolygonSubmitted(int numVerts,
                                         uint32_t polyAttr,
                                         uint32_t texParam,
                                         uint32_t texPalette,
                                         const uint32_t viewport[6],
                                         const int32_t projMatrix[16],
                                         const int32_t posMatrix[16],
                                         bool facingView,
                                         bool wBuffer)
{
    if (numVerts < 3 || numVerts > 4)
        return;

    CapturedPolygon poly{};
    poly.numVerts = static_cast<uint32_t>(numVerts);
    for (int i = 0; i < numVerts; ++i)
        poly.verts[i] = tempVerts_[i];

    poly.projMatrix = FixedToMat4(projMatrix);
    poly.posMatrix = FixedToMat4(posMatrix);
    for (int i = 0; i < 6; ++i)
        poly.viewport[i] = viewport[i];

    poly.attr = polyAttr;
    poly.texParam = texParam;
    poly.texPalette = texPalette;
    poly.facingView = facingView;
    poly.wBuffer = wBuffer;
    poly.depthEqual = (polyAttr & (1u << 14)) != 0;
    poly.transDepthWrite = (polyAttr & (1u << 11)) != 0;
    poly.polyID = static_cast<uint8_t>((polyAttr >> 24) & 0x3Fu);

    uint32_t polyAlpha = (polyAttr >> 16) & 0x1Fu;
    poly.wireframe = (polyAlpha == 0);
    float alphaF = poly.wireframe ? 1.0f : (static_cast<float>(polyAlpha) / 31.0f);
    for (int i = 0; i < numVerts; ++i)
        poly.verts[i].color.a = alphaF;

    uint32_t texFmt = (texParam >> 26) & 0x7u;
    poly.translucent = (texFmt == 1 || texFmt == 6) || (polyAlpha > 0 && polyAlpha < 31);
    poly.isShadowMask = ((polyAttr & 0x3F000030u) == 0x00000030u);
    poly.isShadow = ((polyAttr & 0x30u) == 0x30u) && !poly.isShadowMask;

    // Perspective detection: in OpenGL/DS perspective projection, col 2 row 3 (index 11) is non-zero (typically -1)
    // and col 3 row 3 (index 15) is 0. Ortho projections have index 11 == 0 and index 15 != 0.
    float m23 = poly.projMatrix[2][3];
    float m33 = poly.projMatrix[3][3];
    poly.isPerspective = (std::fabs(m23) > 0.001f && std::fabs(m33) < 0.001f);

    // Compute geometric face normal in view space (always saved for crease-angle normal welding!)
    glm::vec3 e1 = poly.verts[1].viewPos - poly.verts[0].viewPos;
    glm::vec3 e2 = poly.verts[2].viewPos - poly.verts[0].viewPos;
    glm::vec3 faceN = glm::cross(e1, e2);
    float faceLen = glm::length(faceN);
    if (faceLen < 1e-6f && numVerts == 4)
    {
        // Degenerate first triangle on quad: fall back to second triangle so normal stays valid
        glm::vec3 e3 = poly.verts[3].viewPos - poly.verts[0].viewPos;
        faceN = glm::cross(e2, e3);
        faceLen = glm::length(faceN);
    }
    if (faceLen > 1e-6f)
    {
        faceN /= faceLen;
        if (!facingView)
            faceN = -faceN;
    }
    else
    {
        faceN = glm::vec3(0.0f, 0.0f, 1.0f);
    }
    poly.faceNormal = faceN;

    for (int i = 0; i < numVerts; ++i)
    {
        if (!poly.verts[i].hasExplicitNormal)
        {
            poly.verts[i].viewNormal = faceN;
        }
    }

    // Billboard detection candidate:
    // Only OPAQUE binary alpha-cutout textured perspective quads nearly parallel to the camera XY plane
    // (NEVER translucent particles/glows/mist/A3I5/A5I3 textures, and actual green foliage cutout
    // verification is performed against the decoded texture in AssetManager!).
    bool isCutoutTexFmt = (texFmt == 2 || texFmt == 3 || texFmt == 4 || texFmt == 5 || texFmt == 7);
    if (poly.isPerspective && numVerts == 4 && isCutoutTexFmt &&
        !poly.translucent && !poly.isShadowMask && !poly.isShadow && !poly.wireframe)
    {
        float absNz = std::fabs(faceN.z);
        if (absNz > 0.86f)
        {
            glm::vec3 minP = poly.verts[0].viewPos;
            glm::vec3 maxP = poly.verts[0].viewPos;
            for (int i = 1; i < 4; ++i)
            {
                minP = glm::min(minP, poly.verts[i].viewPos);
                maxP = glm::max(maxP, poly.verts[i].viewPos);
            }
            glm::vec3 center = 0.5f * (minP + maxP);
            glm::vec3 ext = maxP - minP;
            float w = ext.x;
            float h = ext.y;
            float depthSpan = ext.z;
            if (std::fabs(center.z) > 0.8f &&
                w > 0.12f && h > 0.12f && w < 6.0f && h < 6.0f && depthSpan < 0.35f)
            {
                float ratio = w / std::max(h, 0.001f);
                if (ratio > 0.40f && ratio < 2.5f)
                {
                    poly.isBillboardCandidate = true;
                }
            }
        }
    }

    // Lightweight mesh/material group hash
    uint64_t gh = 1469598103934665603ULL;
    gh = MixHash(gh, texParam);
    gh = MixHash(gh, texPalette);
    gh = MixHash(gh, (polyAttr >> 24) & 0x3Fu); // polygon ID
    poly.meshGroupHash = gh;

    if (poly.isPerspective && !buildFrame_.hasPerspectiveGeometry)
    {
        buildFrame_.hasPerspectiveGeometry = true;
        buildFrame_.mainProjMatrix = poly.projMatrix;
    }

    if (buildFrame_.polygons.size() < 16384)
        buildFrame_.polygons.push_back(poly);
}

void GeometryCapture::OnVBlankFlush(bool flushed,
                                    uint32_t dispCnt,
                                    uint32_t clearAttr1,
                                    uint32_t clearAttr2,
                                    uint32_t fogColor,
                                    uint32_t fogOffset,
                                    uint32_t fogShift,
                                    const uint8_t fogDensity[34],
                                    const uint16_t toonTable[32],
                                    const uint16_t edgeTable[8],
                                    uint8_t alphaRef)
{
    if (flushed)
    {
        // Track how many 60Hz VBlanks elapsed since the previous 3D flush (1=60fps 3D, 2=30fps 3D, 3=20fps 3D)
        if (flushCounter_ > 0)
            lastFlushInterval_ = std::clamp(framesSinceFlush_ + 1u, 1u, 4u);

        prevRenderFrame_ = renderFrame_;
        renderFrame_ = std::move(buildFrame_);
        buildFrame_.Clear();

        renderFrame_.dispCnt = dispCnt;
        renderFrame_.clearAttr1 = clearAttr1;
        renderFrame_.clearAttr2 = clearAttr2;
        renderFrame_.fogColor = fogColor;
        renderFrame_.fogOffset = fogOffset;
        renderFrame_.fogShift = fogShift;
        std::memcpy(renderFrame_.fogDensity, fogDensity, 34);
        std::memcpy(renderFrame_.toonTable, toonTable, sizeof(uint16_t) * 32);
        std::memcpy(renderFrame_.edgeTable, edgeTable, sizeof(uint16_t) * 8);
        renderFrame_.alphaRef = alphaRef;
        renderFrame_.frameIndex = ++flushCounter_;

        isSubframe_ = false;
        framesSinceFlush_ = 0;
    }
    else
    {
        // Same 3D geometry held across multiple 60Hz frames (e.g. 30fps DS games)
        renderFrame_.dispCnt = dispCnt;
        renderFrame_.clearAttr1 = clearAttr1;
        renderFrame_.clearAttr2 = clearAttr2;
        renderFrame_.fogColor = fogColor;
        renderFrame_.fogOffset = fogOffset;
        renderFrame_.fogShift = fogShift;
        std::memcpy(renderFrame_.fogDensity, fogDensity, 34);
        std::memcpy(renderFrame_.toonTable, toonTable, sizeof(uint16_t) * 32);
        std::memcpy(renderFrame_.edgeTable, edgeTable, sizeof(uint16_t) * 8);
        renderFrame_.alphaRef = alphaRef;

        isSubframe_ = true;
        ++framesSinceFlush_;
    }
}

} // namespace reDS

namespace melonDS::ReDSHook
{

void OnNormalCommand() noexcept
{
    reDS::GeometryCapture::Instance().MarkNormalSet();
}

void OnColorCommand() noexcept
{
    reDS::GeometryCapture::Instance().ClearNormalSet();
}

void OnVertexSubmitted(int slot,
                       const int16_t curVertex[3],
                       const int16_t normal[3],
                       const uint8_t vertexColor[3],
                       const int16_t texCoords[2],
                       const int32_t posMatrix[16],
                       const int32_t vecMatrix[16],
                       const int32_t projMatrix[16]) noexcept
{
    auto& gc = reDS::GeometryCapture::Instance();
    gc.OnVertexSubmitted(slot, curVertex, normal, vertexColor, texCoords,
                         posMatrix, vecMatrix, projMatrix, gc.CurrentVertexHasNormal());
}

void OnStripRotateTri(bool oddParity) noexcept
{
    reDS::GeometryCapture::Instance().OnStripRotateTri(oddParity);
}

void OnStripAdvanceTri(bool oddParity) noexcept
{
    reDS::GeometryCapture::Instance().OnStripAdvanceTri(oddParity);
}

void OnStripRotateQuad() noexcept
{
    reDS::GeometryCapture::Instance().OnStripRotateQuad();
}

void OnStripAdvanceQuad() noexcept
{
    reDS::GeometryCapture::Instance().OnStripAdvanceQuad();
}

void OnPolygonSubmitted(int numVerts,
                        uint32_t polyAttr,
                        uint32_t texParam,
                        uint32_t texPalette,
                        const uint32_t viewport[6],
                        const int32_t projMatrix[16],
                        const int32_t posMatrix[16],
                        bool facingView,
                        bool wBuffer) noexcept
{
    reDS::GeometryCapture::Instance().OnPolygonSubmitted(
        numVerts, polyAttr, texParam, texPalette, viewport, projMatrix, posMatrix, facingView, wBuffer);
}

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
                   uint8_t alphaRef) noexcept
{
    reDS::GeometryCapture::Instance().OnVBlankFlush(
        flushed, dispCnt, clearAttr1, clearAttr2, fogColor, fogOffset, fogShift,
        fogDensity, toonTable, edgeTable, alphaRef);
}

float GetBoxTestScaleX() noexcept
{
    return reDS::GeometryCapture::Instance().GetBoxTestScaleX();
}

bool ShouldBypassBoxTest() noexcept
{
    return reDS::GeometryCapture::Instance().ShouldBypassBoxTest();
}

} // namespace melonDS::ReDSHook
