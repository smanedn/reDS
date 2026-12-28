#include "renderer/RemasterRenderer3D.h"

#include "GPU.h"
#include "NDS.h"
#include "core/AssetManager.h"
#include "core/GeometryCapture.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace reDS
{

namespace
{
struct QuantizedPosKey
{
    int32_t x, y, z;
    bool operator==(const QuantizedPosKey& o) const
    {
        return x == o.x && y == o.y && z == o.z;
    }
};

struct QuantizedPosHash
{
    size_t operator()(const QuantizedPosKey& k) const noexcept
    {
        size_t h = static_cast<size_t>(k.x) * 73856093ULL;
        h ^= static_cast<size_t>(k.y) * 19349663ULL;
        h ^= static_cast<size_t>(k.z) * 83492791ULL;
        return h;
    }
};

inline QuantizedPosKey MakeWeldKey(const glm::vec3& p)
{
    // Weld strictly by 3D view-space position (NOT meshGroupHash/texture!) so adjacent character
    // parts with different textures (face/hair/eyes/left+right halves) ALWAYS share identical
    // watertight Phong normals with ZERO cracks! Scale 128 bridges DS fixed-point bone seams.
    constexpr float scale = 128.0f;
    return {
        static_cast<int32_t>(std::lround(p.x * scale)),
        static_cast<int32_t>(std::lround(p.y * scale)),
        static_cast<int32_t>(std::lround(p.z * scale))
    };
}

struct UndirectedEdgeKey
{
    QuantizedPosKey a, b;
    bool operator==(const UndirectedEdgeKey& o) const { return a == o.a && b == o.b; }
};

struct UndirectedEdgeHash
{
    size_t operator()(const UndirectedEdgeKey& e) const noexcept
    {
        QuantizedPosHash h;
        return h(e.a) ^ (h(e.b) * 0x9e3779b97f4a7c15ULL + 0x9e3779b9ULL);
    }
};

inline UndirectedEdgeKey MakeEdgeKey(const QuantizedPosKey& p0, const QuantizedPosKey& p1)
{
    auto lt = [](const QuantizedPosKey& u, const QuantizedPosKey& v) {
        if (u.x != v.x) return u.x < v.x;
        if (u.y != v.y) return u.y < v.y;
        return u.z < v.z;
    };
    return lt(p0, p1) ? UndirectedEdgeKey{p0, p1} : UndirectedEdgeKey{p1, p0};
}

void SaveGLStateAndResetFor3D()
{
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
}
} // namespace

std::unique_ptr<RemasterRenderer3D> RemasterRenderer3D::Create(AppConfig& config, AssetManager& assets)
{
    auto ptr = std::unique_ptr<RemasterRenderer3D>(new RemasterRenderer3D(config, assets));
    if (!ptr->InitializeGL())
        return nullptr;
    return ptr;
}

RemasterRenderer3D::RemasterRenderer3D(AppConfig& config, AssetManager& assets)
    : melonDS::Renderer3D(true), config_(config), assets_(assets)
{
}

RemasterRenderer3D::~RemasterRenderer3D()
{
    DestroyGL();
}

bool RemasterRenderer3D::InitializeGL()
{
    if (!shaders_.CompileAll(shaderError_))
    {
        fprintf(stderr, "[reDS] Shader compile failed:\n%s\n", shaderError_.c_str());
        return false;
    }

    procMeshes_.Initialize();

    glGenVertexArrays(1, &emptyVAO_);

    // Dynamic vertex buffer for DS 3D geometry streaming
    glGenVertexArrays(1, &dynVAO_);
    glGenBuffers(1, &dynVBO_);
    glBindVertexArray(dynVAO_);
    glBindBuffer(GL_ARRAY_BUFFER, dynVBO_);
    dynVBOCapacity_ = 32768;
    glBufferData(GL_ARRAY_BUFFER, dynVBOCapacity_ * sizeof(MeshVertexGPU), nullptr, GL_STREAM_DRAW);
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

    // Shadow Map FBO (2048x2048 with hardware 2x2 bilinear PCF comparison!)
    glGenFramebuffers(1, &shadowFBO_);
    glGenTextures(1, &shadowDepthTex_);
    glBindTexture(GL_TEXTURE_2D, shadowDepthTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kShadowMapSize, kShadowMapSize, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    float border[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFBO_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowDepthTex_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // DS 2D Screen Input Texture ((256*3+1) x 384 RGBA8UI)
    glGenTextures(1, &screenInputTex_);
    glBindTexture(GL_TEXTURE_2D, screenInputTex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8UI, 256 * 3 + 1, 192 * 2, 0,
                 GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, nullptr);

    // Downscale capture FBO (256x192) for DS hardware capture / GetLine()
    glGenFramebuffers(1, &captureDownscaleFBO_);
    glGenTextures(1, &captureDownscaleTex_);
    glBindTexture(GL_TEXTURE_2D, captureDownscaleTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 192, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, captureDownscaleFBO_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, captureDownscaleTex_, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Allocate initial internal render targets
    EnsureTargets(1024, 576);
    return true;
}

void RemasterRenderer3D::DestroyGL()
{
    auto delFBO = [](GLuint& id) { if (id) { glDeleteFramebuffers(1, &id); id = 0; } };
    auto delTex = [](GLuint& id) { if (id) { glDeleteTextures(1, &id); id = 0; } };

    delFBO(shadowFBO_); delTex(shadowDepthTex_);
    delFBO(gbufferFBO_); delTex(gAlbedoTex_); delTex(gNormalTex_);
    delTex(gViewPosTex_); delTex(gMaterialTex_); delTex(gDepthTex_);
    delFBO(aoFBO_); delTex(aoTex_);
    delFBO(aoBlurFBO_); delTex(aoBlurTex_);
    delFBO(lit3DFBO_); delTex(lit3DTex_);
    delFBO(topScreenFBO_); delTex(topScreenTex_);
    delFBO(bottomScreenFBO_); delTex(bottomScreenTex_);
    delFBO(captureDownscaleFBO_); delTex(captureDownscaleTex_);
    delTex(screenInputTex_);

    if (dynVBO_) { glDeleteBuffers(1, &dynVBO_); dynVBO_ = 0; }
    if (dynVAO_) { glDeleteVertexArrays(1, &dynVAO_); dynVAO_ = 0; }
    if (emptyVAO_) { glDeleteVertexArrays(1, &emptyVAO_); emptyVAO_ = 0; }

    procMeshes_.Shutdown();
    shaders_.DestroyAll();
}

void RemasterRenderer3D::EnsureTargets(int w, int h)
{
    w = std::clamp(w, 256, 3840);
    h = std::clamp(h, 192, 2160);
    if (w == width3D_ && h == height3D_)
        return;

    width3D_ = w;
    height3D_ = h;

    auto mkTex = [](GLuint& id, GLenum internalFmt, GLenum fmt, GLenum type, int tw, int th, GLenum filter) {
        if (!id) glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, tw, th, 0, fmt, type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };

    // 1. G-Buffer
    if (!gbufferFBO_) glGenFramebuffers(1, &gbufferFBO_);
    mkTex(gAlbedoTex_, GL_RGBA16F, GL_RGBA, GL_FLOAT, w, h, GL_LINEAR);
    mkTex(gNormalTex_, GL_RGBA16F, GL_RGBA, GL_FLOAT, w, h, GL_NEAREST);
    mkTex(gViewPosTex_, GL_RGBA32F, GL_RGBA, GL_FLOAT, w, h, GL_NEAREST);
    mkTex(gMaterialTex_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, w, h, GL_NEAREST);
    mkTex(gDepthTex_, GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, w, h, GL_NEAREST);

    glBindFramebuffer(GL_FRAMEBUFFER, gbufferFBO_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gAlbedoTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, gNormalTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, gViewPosTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT3, GL_TEXTURE_2D, gMaterialTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, gDepthTex_, 0);
    GLenum drawBufs[4] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2, GL_COLOR_ATTACHMENT3};
    glDrawBuffers(4, drawBufs);

    // 2. AO + AO Blur
    if (!aoFBO_) glGenFramebuffers(1, &aoFBO_);
    mkTex(aoTex_, GL_R16F, GL_RED, GL_FLOAT, w, h, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, aoFBO_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, aoTex_, 0);
    GLenum aoBuf = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &aoBuf);

    if (!aoBlurFBO_) glGenFramebuffers(1, &aoBlurFBO_);
    mkTex(aoBlurTex_, GL_R16F, GL_RED, GL_FLOAT, w, h, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, aoBlurFBO_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, aoBlurTex_, 0);
    glDrawBuffers(1, &aoBuf);

    // 3. Final Lit 3D Buffer (shares gDepthTex_ so Pass 5 Forward Translucent depth-tests cleanly against opaque 3D!)
    if (!lit3DFBO_) glGenFramebuffers(1, &lit3DFBO_);
    mkTex(lit3DTex_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, w, h, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, lit3DFBO_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, lit3DTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, gDepthTex_, 0);
    glDrawBuffers(1, &aoBuf);

    // 4. Composited Top & Bottom Output Screens
    int scale = std::clamp(config_.graphics.internalScale, 1, 8);
    int subW = 256 * std::min(scale, 4);
    int subH = 192 * std::min(scale, 4);

    if (!topScreenFBO_) glGenFramebuffers(1, &topScreenFBO_);
    mkTex(topScreenTex_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, w, h, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, topScreenFBO_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, topScreenTex_, 0);
    glDrawBuffers(1, &aoBuf);
    compTopW_ = w;
    compTopH_ = h;

    if (!bottomScreenFBO_) glGenFramebuffers(1, &bottomScreenFBO_);
    mkTex(bottomScreenTex_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, std::max(w, subW), std::max(h, subH), GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, bottomScreenFBO_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bottomScreenTex_, 0);
    glDrawBuffers(1, &aoBuf);
    compBotW_ = std::max(w, subW);
    compBotH_ = std::max(h, subH);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void RemasterRenderer3D::Reset(melonDS::GPU& /*gpu*/)
{
    GeometryCapture::Instance().Reset();
    captureFB_.fill(0);
    lastHad3DGeometry_ = false;
    lastMainIsWidescreen3D_ = false;
    subScreenBlank_ = false;
    hasTopLetterbox_ = false;
    bothScreensBlank_ = false;
    subBlankStreak_ = 0;
    smoothedShadowRadius_ = 0.0f;
    objectTracker_.Reset();
    hasSmoothedWorldRot_ = false;
    smoothedFocusZ_ = 10.0f;
    lastTrackedFrameIndex_ = 0;
    lastNative3DRateHz_ = 60;
    lastInterpActive_ = false;
    lastInterpMatchPct_ = 0;
}

void RemasterRenderer3D::Stop(const melonDS::GPU& /*gpu*/)
{
}

void RemasterRenderer3D::SetupAccelFrame()
{
}

void RemasterRenderer3D::PrepareCaptureFrame()
{
    if (!lit3DFBO_ || !captureDownscaleFBO_) return;
    // Downscale centered 4:3 portion of 3D output into 256x192 RGBA for DS Display Capture (1:1 aspect match!)
    int srcW = width3D_;
    int srcH = height3D_;
    int cropW = std::min(srcW, static_cast<int>(std::lround(srcH * (4.0f / 3.0f))));
    int srcX0 = (srcW - cropW) / 2;
    int srcX1 = srcX0 + cropW;

    glBindFramebuffer(GL_READ_FRAMEBUFFER, lit3DFBO_);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, captureDownscaleFBO_);
    glBlitFramebuffer(srcX0, 0, srcX1, srcH, 0, 0, 256, 192, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, captureDownscaleFBO_);
    glReadPixels(0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, captureFB_.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Flip vertically to DS top-down scanline order and convert RGBA -> DS 6-bit RGB + 5-bit A
    for (int y = 0; y < 96; ++y)
    {
        for (int x = 0; x < 256; ++x)
        {
            std::swap(captureFB_[y * 256 + x], captureFB_[(191 - y) * 256 + x]);
        }
    }
    for (auto& px : captureFB_)
    {
        uint32_t r = (px & 0xFF) >> 2;
        uint32_t g = ((px >> 8) & 0xFF) >> 2;
        uint32_t b = ((px >> 16) & 0xFF) >> 2;
        uint32_t a = ((px >> 24) & 0xFF) >> 3;
        px = (a << 24) | (b << 16) | (g << 8) | r;
    }
}

melonDS::u32* RemasterRenderer3D::GetLine(int line)
{
    line = std::clamp(line, 0, 191);
    return &captureFB_[static_cast<size_t>(line) * 256];
}

void RemasterRenderer3D::BindOutputTexture(int /*buffer*/)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, topScreenTex_);
}

glm::mat4 RemasterRenderer3D::AdjustProjectionForWidescreen(const glm::mat4& origProj, bool isPerspective) const
{
    glm::mat4 p = origProj;
    if (!isPerspective) return p;

    float targetAspect = config_.display.widescreen3D
        ? (config_.display.autoWindowAspect ? windowAspect_ : config_.display.aspectRatio)
        : (4.0f / 3.0f);
    targetAspect = std::clamp(targetAspect, 1.0f, 3.5f);

    float aspectScale = targetAspect / (4.0f / 3.0f);
    float fovScale = std::clamp(config_.display.cameraFovScale * (freeCam_.enabled ? freeCam_.fovScale : 1.0f), 0.45f, 2.0f);

    // Divide horizontal scale by aspectRatio/(4/3) to expand horizontal FOV natively without distortion!
    p[0][0] /= (aspectScale * fovScale);
    p[1][1] /= fovScale;
    return p;
}

glm::mat4 RemasterRenderer3D::ComputeCameraDeltaMatrix() const
{
    glm::mat4 m(1.0f);

    // Optional gameplay camera zoom from Display tab
    float zoom = std::clamp(config_.display.cameraZoom, 0.5f, 2.5f);
    if (std::fabs(zoom - 1.0f) > 0.001f)
    {
        m = glm::translate(m, glm::vec3(0.0f, 0.0f, (zoom - 1.0f) * 3.0f));
    }

    if (!freeCam_.enabled)
        return m;

    // Orbit/fly around focal depth (-4 units in front of camera) so dragging orbits cleanly around Link/player!
    constexpr float kOrbitPivotZ = -4.0f;
    glm::mat4 pivotToOrigin = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -kOrbitPivotZ));
    glm::mat4 rot = glm::mat4(1.0f);
    rot = glm::rotate(rot, glm::radians(freeCam_.roll), glm::vec3(0.0f, 0.0f, 1.0f));
    rot = glm::rotate(rot, glm::radians(freeCam_.pitch), glm::vec3(1.0f, 0.0f, 0.0f));
    rot = glm::rotate(rot, glm::radians(freeCam_.yaw), glm::vec3(0.0f, 1.0f, 0.0f));
    glm::mat4 backToPivot = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, kOrbitPivotZ));
    glm::mat4 trans = glm::translate(glm::mat4(1.0f), -freeCam_.offset);

    return trans * backToPivot * rot * pivotToOrigin * m;
}

glm::vec3 RemasterRenderer3D::ComputeSunDirection() const
{
    float az = glm::radians(config_.graphics.lighting.sunAzimuth);
    float el = glm::radians(config_.graphics.lighting.sunElevation);
    float ce = std::cos(el);
    return glm::normalize(glm::vec3(std::sin(az) * ce, std::sin(el), std::cos(az) * ce));
}

void RemasterRenderer3D::RenderFrame(melonDS::GPU& gpu)
{
    ++renderTick_;
    Execute3DPipeline(gpu, true);
}

void RemasterRenderer3D::Blit(const melonDS::GPU& gpu)
{
    Composite2DAnd3D(gpu, false);
}

void RemasterRenderer3D::ReRenderFrozenFrame(melonDS::GPU& gpu)
{
    Execute3DPipeline(gpu, false);
    Composite2DAnd3D(gpu, true);
}

void RemasterRenderer3D::Execute3DPipeline(const melonDS::GPU& gpu, bool allowInterpolation)
{
    // Compute target internal resolution (respecting internalScale 1..8x and widescreen aspect)
    int scale = std::clamp(config_.graphics.internalScale, 1, 8);
    float targetAspect = config_.display.widescreen3D
        ? (config_.display.autoWindowAspect ? windowAspect_ : config_.display.aspectRatio)
        : (4.0f / 3.0f);
    targetAspect = std::clamp(targetAspect, 1.0f, 3.0f);

    int targetH = 192 * scale;
    int targetW = static_cast<int>(std::lround(targetH * targetAspect));
    targetW = (targetW + 3) & ~3;
    EnsureTargets(targetW, targetH);

    // Ensure VRAM texture/palette flat mirrors are coherent for AssetManager decoding
    auto& mutGpu = const_cast<melonDS::GPU&>(gpu);
    auto texDirty = mutGpu.VRAMDirty_Texture.DeriveState(mutGpu.VRAMMap_Texture, mutGpu);
    mutGpu.MakeVRAMFlat_TextureCoherent(texDirty);
    auto palDirty = mutGpu.VRAMDirty_TexPal.DeriveState(mutGpu.VRAMMap_TexPal, mutGpu);
    mutGpu.MakeVRAMFlat_TexPalCoherent(palDirty);

    assets_.BeginFrame(renderTick_);

    const auto& gc = GeometryCapture::Instance();
    const auto& frame = gc.CurrentFrame();
    const auto& prevFrame = gc.PreviousFrame();

    // True monotonic 30/20 FPS -> 60 FPS 3D interpolation:
    // - Native 60Hz 3D games (flushInterval == 1): interpAlpha = 1.0 (zero latency, no interpolation).
    // - 30Hz 3D games (flushInterval == 2, e.g. Zelda PH):
    //     VBlank 0 (flushed=true,  sub=0): alpha = 0.5  (midpoint prev -> cur)
    //     VBlank 1 (flushed=false, sub=1): alpha = 1.0  (exact cur)
    //   Produces strictly monotonic motion: 0.5 -> 1.0 -> 1.5 -> 2.0 -> 2.5 -> 3.0!
    // - Works EVEN WHEN dynamic particles/culling change frame.polygons.size() every frame!
    uint32_t flushInt = std::clamp(gc.LastFlushInterval(), 1u, 4u);
    lastNative3DRateHz_ = 60u / flushInt;
    float interpAlpha = 1.0f;
    bool doInterp = false;
    if (allowInterpolation && config_.graphics.frameInterpolation60 &&
        flushInt >= 2u && !frame.polygons.empty() && !prevFrame.polygons.empty())
    {
        uint32_t stepIdx = gc.FramesSinceLastFlush() + 1u;
        if (stepIdx < flushInt)
        {
            interpAlpha = static_cast<float>(stepIdx) / static_cast<float>(flushInt);
            doInterp = true;
        }
    }
    lastInterpActive_ = (config_.graphics.frameInterpolation60 && flushInt >= 2u && !frame.polygons.empty());

    stagedVerts_.clear();
    opaqueBatches_.clear();
    transBatches_.clear();
    billboardDraws_.clear();
    customModelDraws_.clear();

    lastHad3DGeometry_ = frame.hasPerspectiveGeometry;
    lastPolyCount_ = static_cast<uint32_t>(frame.polygons.size());
    lastBillboardCount_ = 0;

    // 1. Boundary-Aware Crease-Aware Vertex Welding + Temporally Stable Per-Vertex AO!
    struct NormalBucket
    {
        std::array<glm::vec3, 8> smoothNormals{};
        std::array<glm::vec3, 8> faceNormals{};
        uint8_t count = 0;
        glm::vec3 pos{0.0f};
        glm::vec3 unifiedNormal{0.0f, 1.0f, 0.0f};
        float concavitySum = 0.0f;
        uint32_t concavityCount = 0;
        float vertexAO = 1.0f;
        bool isSmooth = false;
        bool isBoundary = false;
        void Add(const glm::vec3& p, const glm::vec3& smoothN, const glm::vec3& faceN, const glm::vec3& triCentroid)
        {
            if (count == 0) pos = p;
            if (count < 8)
            {
                smoothNormals[count] = smoothN;
                faceNormals[count] = faceN;
                ++count;
            }
            glm::vec3 d = triCentroid - p;
            float len = glm::length(d);
            if (len > 1e-4f)
            {
                concavitySum += glm::dot(d / len, faceN);
                ++concavityCount;
            }
        }
        void Finalize()
        {
            if (count < 2)
            {
                isSmooth = false;
                unifiedNormal = (count == 1) ? smoothNormals[0] : glm::vec3(0.0f, 1.0f, 0.0f);
                vertexAO = 1.0f;
                return;
            }
            float minFaceDot = 1.0f;
            glm::vec3 sum(0.0f);
            for (uint8_t i = 0; i < count; ++i)
            {
                sum += smoothNormals[i];
                for (uint8_t j = i + 1; j < count; ++j)
                    minFaceDot = std::min(minFaceDot, glm::dot(faceNormals[i], faceNormals[j]));
            }
            float len = glm::length(sum);
            unifiedNormal = (len > 1e-5f) ? (sum / len) : smoothNormals[0];
            // Smooth ONLY closed interior vertices with gentle curvature (pin open boundary edges & sharp creases!)
            isSmooth = !isBoundary && (minFaceDot >= 0.45f) && (minFaceDot < 0.999f);

            // Purely topological analytical Vertex AO: flat/coplanar terrain/water/path vertices ALWAYS get 1.0.
            vertexAO = 1.0f;
            if (concavityCount >= 2 && minFaceDot < 0.92f)
            {
                float avgConc = concavitySum / static_cast<float>(concavityCount);
                if (avgConc > 0.14f)
                    vertexAO = std::clamp(1.0f - (avgConc - 0.14f) * 0.55f, 0.76f, 1.0f);
            }
        }
    };
    const auto& lightCfg = config_.graphics.lighting;
    std::unordered_map<QuantizedPosKey, NormalBucket, QuantizedPosHash> smoothNormalMap;
    bool computeWeld = config_.graphics.useEnhancedRenderer && (lightCfg.smoothedModels || lightCfg.vertexAO);
    if (computeWeld)
    {
        smoothNormalMap.reserve(frame.polygons.size() * 3);
        std::unordered_map<UndirectedEdgeKey, uint32_t, UndirectedEdgeHash> edgeCounts;
        edgeCounts.reserve(frame.polygons.size() * 4);

        for (const auto& poly : frame.polygons)
        {
            if (!poly.isPerspective || poly.translucent || poly.isShadowMask || poly.isShadow || poly.isBillboardCandidate)
                continue;
            glm::vec3 centroid(0.0f);
            for (uint32_t i = 0; i < poly.numVerts; ++i)
                centroid += poly.verts[i].viewPos;
            centroid /= std::max<uint32_t>(poly.numVerts, 1u);

            QuantizedPosKey keys[4]{};
            for (uint32_t i = 0; i < poly.numVerts; ++i)
            {
                keys[i] = MakeWeldKey(poly.verts[i].viewPos);
                const glm::vec3 smoothN = poly.verts[i].hasExplicitNormal ? poly.verts[i].viewNormal : poly.faceNormal;
                smoothNormalMap[keys[i]].Add(poly.verts[i].viewPos, smoothN, poly.faceNormal, centroid);
            }
            for (uint32_t i = 0; i < poly.numVerts; ++i)
            {
                uint32_t j = (i + 1) % poly.numVerts;
                edgeCounts[MakeEdgeKey(keys[i], keys[j])]++;
            }
        }
        // Mark open-boundary vertices (incident to any edge with count == 1) so thin seams never tear!
        for (const auto& [ek, cnt] : edgeCounts)
        {
            if (cnt == 1)
            {
                if (auto ia = smoothNormalMap.find(ek.a); ia != smoothNormalMap.end()) ia->second.isBoundary = true;
                if (auto ib = smoothNormalMap.find(ek.b); ib != smoothNormalMap.end()) ib->second.isBoundary = true;
            }
        }
        for (auto& [k, bucket] : smoothNormalMap)
            bucket.Finalize();
    }

    // Track 3D scene bounds in view space for tight shadow frustum fitting!
    // Exclude very distant skybox/horizon polygons (> 28 units) so skyboxes never inflate
    // shadowRadius or cast/receive shadows across the clouds!
    glm::vec3 sceneMin(1e6f), sceneMax(-1e6f);
    bool hasShadowBounds = false;
    glm::vec3 fallbackMin(1e6f), fallbackMax(-1e6f);
    bool hasFallbackBounds = false;

    // Track custom model replacement groups so each replaced mesh group renders once at its group centroid
    std::unordered_set<uint64_t> replacedGroupsEmitted;
    std::unordered_map<uint64_t, std::pair<glm::vec3, glm::vec3>> groupBounds;
    for (const auto& poly : frame.polygons)
    {
        if (assets_.GetModelOverride(poly.meshGroupHash))
        {
            auto it = groupBounds.find(poly.meshGroupHash);
            if (it == groupBounds.end())
                groupBounds[poly.meshGroupHash] = {poly.verts[0].viewPos, poly.verts[0].viewPos};
            auto& b = groupBounds[poly.meshGroupHash];
            for (uint32_t i = 0; i < poly.numVerts; ++i)
            {
                b.first = glm::min(b.first, poly.verts[i].viewPos);
                b.second = glm::max(b.second, poly.verts[i].viewPos);
            }
        }
    }

    // Extract the dominant world-to-view camera rotation from static opaque terrain geometry so
    // BOTH 3D replacement bushes AND world-space sun shadows stay locked to the real world!
    glm::mat4 worldToViewRot(1.0f);
    glm::vec3 worldAnchorView(0.0f);
    bool hasWorldAnchor = false;
    if (config_.graphics.useEnhancedRenderer && (lightCfg.billboardModels || lightCfg.sunShadows))
    {
        struct RotCandidate
        {
            glm::mat3 basis;
            glm::vec3 anchorTrans{0.0f};
            uint32_t count = 0;
        };
        std::unordered_map<uint64_t, RotCandidate> rotVotes;
        rotVotes.reserve(32);
        for (const auto& poly : frame.polygons)
        {
            if (!poly.isPerspective || poly.translucent || poly.isBillboardCandidate || poly.isShadowMask || poly.isShadow)
                continue;
            glm::vec3 c0 = glm::vec3(poly.posMatrix[0]);
            glm::vec3 c1 = glm::vec3(poly.posMatrix[1]);
            glm::vec3 c2 = glm::vec3(poly.posMatrix[2]);
            float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
            if (l0 < 1e-4f || l1 < 1e-4f || l2 < 1e-4f) continue;
            glm::vec3 rx = c0 / l0;
            glm::vec3 ry = c1 - glm::dot(c1, rx) * rx;
            float lry = glm::length(ry);
            if (lry < 1e-4f) continue;
            ry /= lry;
            if (ry.y < 0.25f) continue; // World +Y must point generally upward in view space
            glm::vec3 rz = glm::cross(rx, ry);
            if (glm::dot(rz, c2 / l2) < 0.5f) continue; // Ensure right-handed non-mirrored basis

            auto q = [](float v) -> uint64_t {
                return static_cast<uint64_t>(static_cast<int32_t>(std::lround(v * 32.0f)) & 0xFFFF);
            };
            uint64_t key = (q(rx.x)) | (q(rx.y) << 16) | (q(ry.y) << 32) | (q(ry.z) << 48);
            auto& entry = rotVotes[key];
            if (entry.count == 0)
            {
                entry.basis = glm::mat3(rx, ry, rz);
                entry.anchorTrans = glm::vec3(poly.posMatrix[3]);
            }
            entry.count++;
        }
        uint32_t bestCount = 0;
        const RotCandidate* chosenCand = nullptr;
        for (const auto& [k, cand] : rotVotes)
        {
            if (cand.count > bestCount)
            {
                bestCount = cand.count;
                chosenCand = &cand;
            }
        }
        // Sticky candidate selection prevents rotating props/NPCs from hijacking worldToViewRot
        if (hasSmoothedWorldRot_ && bestCount > 0)
        {
            glm::vec3 px = glm::vec3(smoothedWorldToViewRot_[0]);
            glm::vec3 py = glm::vec3(smoothedWorldToViewRot_[1]);
            uint32_t stickyThreshold = (bestCount * 35u) / 100u;
            uint32_t bestStickyCount = 0;
            const RotCandidate* stickyCand = nullptr;
            for (const auto& [k, cand] : rotVotes)
            {
                if (cand.count >= stickyThreshold &&
                    glm::dot(cand.basis[0], px) > 0.995f &&
                    glm::dot(cand.basis[1], py) > 0.995f)
                {
                    if (cand.count > bestStickyCount)
                    {
                        bestStickyCount = cand.count;
                        stickyCand = &cand;
                    }
                }
            }
            if (stickyCand)
                chosenCand = stickyCand;
        }
        // Temporal stability: gently smooth worldToViewRot on small camera jitter, snap on real camera cuts!
        if (chosenCand && bestCount > 0)
        {
            worldToViewRot = glm::mat4(chosenCand->basis);
            worldAnchorView = chosenCand->anchorTrans;
            hasWorldAnchor = true;
            if (hasSmoothedWorldRot_)
            {
                glm::vec3 cx = glm::vec3(worldToViewRot[0]);
                glm::vec3 cy = glm::vec3(worldToViewRot[1]);
                glm::vec3 px = glm::vec3(smoothedWorldToViewRot_[0]);
                glm::vec3 py = glm::vec3(smoothedWorldToViewRot_[1]);
                if (glm::dot(cx, px) > 0.997f && glm::dot(cy, py) > 0.997f)
                {
                    glm::vec3 sx = glm::normalize(glm::mix(px, cx, 0.25f));
                    glm::vec3 sy = glm::normalize(glm::mix(py, cy, 0.25f) - glm::dot(glm::mix(py, cy, 0.25f), sx) * sx);
                    glm::vec3 sz = glm::cross(sx, sy);
                    smoothedWorldToViewRot_ = glm::mat4(glm::mat3(sx, sy, sz));
                }
                else
                {
                    smoothedWorldToViewRot_ = worldToViewRot;
                }
            }
            else
            {
                smoothedWorldToViewRot_ = worldToViewRot;
                hasSmoothedWorldRot_ = true;
            }
            worldToViewRot = smoothedWorldToViewRot_;
        }
    }

    // Compute scale-invariant gameplay focal depth with temporal smoothing (snap on scene cuts!)
    float rawFocusZ = 10.0f;
    float maxSampleZ = 0.0f;
    {
        std::vector<float> zSamples;
        zSamples.reserve(frame.polygons.size());
        for (const auto& poly : frame.polygons)
        {
            if (!poly.isPerspective || poly.translucent || poly.isShadowMask || poly.isShadow)
                continue;
            float zc = 0.0f;
            for (uint32_t i = 0; i < poly.numVerts; ++i)
                zc += std::fabs(poly.verts[i].viewPos.z);
            zc /= std::max<uint32_t>(poly.numVerts, 1u);
            if (std::isfinite(zc) && zc > 0.05f && zc < 4000.0f)
            {
                zSamples.push_back(zc);
                maxSampleZ = std::max(maxSampleZ, zc);
            }
        }
        if (!zSamples.empty())
        {
            size_t nth = zSamples.size() * 35 / 100;
            std::nth_element(zSamples.begin(), zSamples.begin() + nth, zSamples.end());
            rawFocusZ = std::clamp(zSamples[nth], 1.5f, 2000.0f);
        }
    }
    if (std::fabs(rawFocusZ - smoothedFocusZ_) > smoothedFocusZ_ * 0.45f)
        smoothedFocusZ_ = rawFocusZ;
    else
        smoothedFocusZ_ = smoothedFocusZ_ * 0.88f + rawFocusZ * 0.12f;
    float focusZ = smoothedFocusZ_;
    float skyCutoffZ = std::max(focusZ * 2.4f, 18.0f);
    float wBufferRange = std::max({focusZ * 12.0f, maxSampleZ * 1.25f, 64.0f});
    glm::mat4 wsProj = AdjustProjectionForWidescreen(frame.mainProjMatrix, frame.hasPerspectiveGeometry);
    float wsHalfW = focusZ / std::max(std::fabs(wsProj[0][0]), 0.35f);
    float wsHalfH = focusZ / std::max(std::fabs(wsProj[1][1]), 0.35f);
    float posTol = std::clamp(focusZ * 0.006f, 0.05f, 1.2f);
    bool frameHasWBuffer = false;

    // Update Object Tracking Engine once per flushed 3D frame
    if (config_.graphics.objectTracking && frame.frameIndex != lastTrackedFrameIndex_)
    {
        objectTracker_.TrackFrame(frame, focusZ);
        lastTrackedFrameIndex_ = frame.frameIndex;
    }

    // Build vertex-coherent 60 FPS motion map over prevFrame.polygons (watertight across shared vertices!)
    struct VertMotion
    {
        glm::vec3 deltaSum{0.0f};
        uint32_t count = 0;
        glm::vec3 firstDelta{0.0f};
        bool conflicted = false;
    };
    auto makePolyMatchKey = [](const CapturedPolygon& p) -> uint64_t {
        uint64_t h = p.meshGroupHash;
        h ^= static_cast<uint64_t>(p.numVerts) * 0x9e3779b97f4a7c15ULL;
        for (uint32_t k = 0; k < p.numVerts && k < 3; ++k)
        {
            int32_t uq = static_cast<int32_t>(std::lround(p.verts[k].texCoord.x * 4.0f));
            int32_t vq = static_cast<int32_t>(std::lround(p.verts[k].texCoord.y * 4.0f));
            uint64_t packed = (static_cast<uint64_t>(static_cast<uint32_t>(uq)) << 32) |
                              static_cast<uint64_t>(static_cast<uint32_t>(vq));
            h ^= packed + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        }
        return h;
    };
    float maxInterpDisp = std::clamp(focusZ * 0.032f, 0.30f, 0.95f);
    std::unordered_map<uint64_t, std::vector<uint32_t>> prevPolyBuckets;
    std::unordered_map<uint64_t, std::vector<uint32_t>> prevBillboardBuckets;
    std::unordered_map<QuantizedPosKey, VertMotion, QuantizedPosHash> vertMotionMap;
    if (doInterp)
    {
        prevPolyBuckets.reserve(prevFrame.polygons.size());
        vertMotionMap.reserve(frame.polygons.size() * 3);
        for (uint32_t i = 0; i < static_cast<uint32_t>(prevFrame.polygons.size()); ++i)
        {
            const auto& pp = prevFrame.polygons[i];
            if (!pp.isPerspective || pp.isShadowMask || pp.isShadow) continue;
            if (pp.isBillboardCandidate)
            {
                uint64_t bk = (static_cast<uint64_t>(pp.texParam) << 32) | static_cast<uint64_t>(pp.texPalette);
                prevBillboardBuckets[bk].push_back(i);
            }
            prevPolyBuckets[makePolyMatchKey(pp)].push_back(i);
        }

        // Stage 1: strict polygon-to-polygon matching populating shared welded vertex deltas
        auto validatePrev = [&](const CapturedPolygon& poly, const CapturedPolygon& prevPoly, float& outMaxD) -> bool {
            if (prevPoly.numVerts != poly.numVerts ||
                prevPoly.meshGroupHash != poly.meshGroupHash ||
                prevPoly.texParam != poly.texParam ||
                prevPoly.texPalette != poly.texPalette ||
                prevPoly.attr != poly.attr ||
                prevPoly.isPerspective != poly.isPerspective)
                return false;
            if (glm::dot(poly.faceNormal, prevPoly.faceNormal) <= 0.85f)
                return false;

            glm::vec3 cDisp(0.0f);
            for (uint32_t k = 0; k < poly.numVerts; ++k)
                cDisp += (poly.verts[k].viewPos - prevPoly.verts[k].viewPos);
            cDisp /= std::max<uint32_t>(poly.numVerts, 1u);

            float md = 0.0f;
            for (uint32_t k = 0; k < poly.numVerts; ++k)
            {
                const auto& sv = poly.verts[k];
                const auto& pv = prevPoly.verts[k];
                if (glm::length(sv.texCoord - pv.texCoord) > 0.15f)
                    return false;
                glm::vec3 vd = sv.viewPos - pv.viewPos;
                float d = glm::length(vd);
                if (d > maxInterpDisp)
                    return false;
                if (glm::length(vd - cDisp) > maxInterpDisp * 0.30f + 0.04f)
                    return false;
                md = std::max(md, d);
                uint32_t kn = (k + 1) % poly.numVerts;
                float curEdge = glm::length(poly.verts[kn].viewPos - sv.viewPos);
                float prevEdge = glm::length(prevPoly.verts[kn].viewPos - pv.viewPos);
                if (curEdge > 1e-4f && prevEdge > 1e-4f)
                {
                    float ratio = curEdge / prevEdge;
                    if (ratio < 0.88f || ratio > 1.14f)
                        return false;
                }
            }
            outMaxD = md;
            return true;
        };

        for (size_t pi = 0; pi < frame.polygons.size(); ++pi)
        {
            const auto& poly = frame.polygons[pi];
            if (!poly.isPerspective || poly.isShadowMask || poly.isShadow || poly.isBillboardCandidate)
                continue;

            const CapturedPolygon* matchedPrevPoly = nullptr;
            float fastD = 0.0f;
            if (pi < prevFrame.polygons.size() && validatePrev(poly, prevFrame.polygons[pi], fastD))
            {
                matchedPrevPoly = &prevFrame.polygons[pi];
            }
            else
            {
                auto it = prevPolyBuckets.find(makePolyMatchKey(poly));
                if (it != prevPolyBuckets.end())
                {
                    float bestD = maxInterpDisp;
                    for (uint32_t prevIdx : it->second)
                    {
                        float candD = 0.0f;
                        if (validatePrev(poly, prevFrame.polygons[prevIdx], candD) && candD < bestD)
                        {
                            bestD = candD;
                            matchedPrevPoly = &prevFrame.polygons[prevIdx];
                        }
                    }
                }
            }

            if (matchedPrevPoly)
            {
                for (uint32_t k = 0; k < poly.numVerts; ++k)
                {
                    QuantizedPosKey key = MakeWeldKey(poly.verts[k].viewPos);
                    glm::vec3 d = poly.verts[k].viewPos - matchedPrevPoly->verts[k].viewPos;
                    auto& vm = vertMotionMap[key];
                    if (vm.count == 0)
                        vm.firstDelta = d;
                    else if (glm::length(d - vm.firstDelta) > posTol)
                        vm.conflicted = true;
                    vm.deltaSum += d;
                    ++vm.count;
                }
            }
        }

        // 2-pass neighbor propagation for small unmatched holes on moving meshes
        for (int pass = 0; pass < 2; ++pass)
        {
            std::unordered_map<QuantizedPosKey, VertMotion, QuantizedPosHash> propMap;
            for (const auto& poly : frame.polygons)
            {
                if (!poly.isPerspective || poly.isShadowMask || poly.isShadow || poly.isBillboardCandidate)
                    continue;
                uint32_t cleanCount = 0;
                uint32_t unmatchedCount = 0;
                glm::vec3 refDelta(0.0f);
                glm::vec3 avgSum(0.0f);
                bool agree = true;
                for (uint32_t k = 0; k < poly.numVerts; ++k)
                {
                    auto it = vertMotionMap.find(MakeWeldKey(poly.verts[k].viewPos));
                    if (it == vertMotionMap.end() || it->second.count == 0)
                    {
                        ++unmatchedCount;
                    }
                    else if (!it->second.conflicted)
                    {
                        glm::vec3 d = it->second.deltaSum / static_cast<float>(it->second.count);
                        if (cleanCount == 0)
                            refDelta = d;
                        else if (glm::length(d - refDelta) > posTol)
                            agree = false;
                        avgSum += d;
                        ++cleanCount;
                    }
                }
                if (agree && cleanCount > 0 && unmatchedCount > 0)
                {
                    glm::vec3 propDelta = avgSum / static_cast<float>(cleanCount);
                    for (uint32_t k = 0; k < poly.numVerts; ++k)
                    {
                        QuantizedPosKey key = MakeWeldKey(poly.verts[k].viewPos);
                        auto it = vertMotionMap.find(key);
                        if (it == vertMotionMap.end() || it->second.count == 0)
                        {
                            auto& pm = propMap[key];
                            if (pm.count == 0)
                                pm.firstDelta = propDelta;
                            else if (glm::length(propDelta - pm.firstDelta) > posTol)
                                pm.conflicted = true;
                            pm.deltaSum += propDelta;
                            ++pm.count;
                        }
                    }
                }
            }
            for (const auto& [k, pm] : propMap)
            {
                if (!pm.conflicted && pm.count > 0)
                    vertMotionMap[k] = pm;
            }
        }

        // Strict isolated Stage-2 ObjectTracker rigid fallback
        if (config_.graphics.objectTracking)
        {
            std::unordered_set<int32_t> objectsWithStage1;
            for (size_t pi = 0; pi < frame.polygons.size(); ++pi)
            {
                const auto& poly = frame.polygons[pi];
                if (!poly.isPerspective || poly.isShadowMask || poly.isShadow || poly.isBillboardCandidate)
                    continue;
                int32_t objIdx = -1;
                glm::vec3 objDelta(0.0f);
                bool exactPolyCount = false;
                if (!objectTracker_.GetPolyObjectInfo(pi, objIdx, objDelta, exactPolyCount))
                    continue;
                for (uint32_t k = 0; k < poly.numVerts; ++k)
                {
                    if (vertMotionMap.find(MakeWeldKey(poly.verts[k].viewPos)) != vertMotionMap.end())
                    {
                        objectsWithStage1.insert(objIdx);
                        break;
                    }
                }
            }

            std::unordered_map<QuantizedPosKey, VertMotion, QuantizedPosHash> stage2MotionMap;
            for (size_t pi = 0; pi < frame.polygons.size(); ++pi)
            {
                const auto& poly = frame.polygons[pi];
                if (!poly.isPerspective || poly.isShadowMask || poly.isShadow || poly.isBillboardCandidate)
                    continue;
                int32_t objIdx = -1;
                glm::vec3 objDelta(0.0f);
                bool exactPolyCount = false;
                if (!objectTracker_.GetPolyObjectInfo(pi, objIdx, objDelta, exactPolyCount))
                    continue;
                if (!exactPolyCount || glm::length(objDelta) >= maxInterpDisp)
                    continue;
                if (objectsWithStage1.find(objIdx) != objectsWithStage1.end())
                    continue;

                for (uint32_t k = 0; k < poly.numVerts; ++k)
                {
                    QuantizedPosKey key = MakeWeldKey(poly.verts[k].viewPos);
                    auto& sm = stage2MotionMap[key];
                    if (sm.count == 0)
                        sm.firstDelta = objDelta;
                    else if (glm::length(objDelta - sm.firstDelta) > posTol)
                        sm.conflicted = true;
                    sm.deltaSum += objDelta;
                    ++sm.count;
                }
            }

            for (const auto& [k, sm] : stage2MotionMap)
            {
                if (!sm.conflicted && sm.count > 0 && vertMotionMap.find(k) == vertMotionMap.end())
                    vertMotionMap[k] = sm;
            }
        }

        // Crack-proof conflict clearing (2 passes): every polygon either interpolates ALL vertices
        // coherently via the exact same welded vertex delta, or NONE of its vertices!
        for (int pass = 0; pass < 2; ++pass)
        {
            std::vector<QuantizedPosKey> toInvalidate;
            for (const auto& poly : frame.polygons)
            {
                if (!poly.isPerspective || poly.isShadowMask || poly.isShadow || poly.isBillboardCandidate)
                    continue;
                bool hasValid = false;
                bool hasMissingOrConflict = false;
                for (uint32_t k = 0; k < poly.numVerts; ++k)
                {
                    auto it = vertMotionMap.find(MakeWeldKey(poly.verts[k].viewPos));
                    if (it != vertMotionMap.end() && it->second.count > 0 && !it->second.conflicted)
                        hasValid = true;
                    else
                        hasMissingOrConflict = true;
                }
                if (hasValid && hasMissingOrConflict)
                {
                    for (uint32_t k = 0; k < poly.numVerts; ++k)
                        toInvalidate.push_back(MakeWeldKey(poly.verts[k].viewPos));
                }
            }
            for (const auto& key : toInvalidate)
            {
                auto it = vertMotionMap.find(key);
                if (it != vertMotionMap.end())
                    it->second.conflicted = true;
            }
        }
    }
    uint32_t interpCheckedCount = 0;
    uint32_t interpMatchedCount = 0;

    // 2. Build GPU vertex stream, billboard draws, and custom model overrides
    bool globalTexEnable = (frame.dispCnt & (1u << 0)) != 0;
    for (size_t pi = 0; pi < frame.polygons.size(); ++pi)
    {
        const auto& poly = frame.polygons[pi];
        if (poly.isShadowMask || poly.isShadow) continue; // Skip DS stencil shadow volumes when using real shadows

        uint64_t texHash = 0;
        int texW = 1, texH = 1;
        GLuint texId = 0;
        bool texReplaced = false;
        uint32_t texFmt = globalTexEnable ? ((poly.texParam >> 26) & 0x7u) : 0u;
        if (texFmt != 0)
        {
            texId = assets_.ResolveDSTexture(gpu, poly.texParam, poly.texPalette,
                                             config_.graphics.anisotropicFiltering,
                                             texHash, texW, texH);
            // Check if texture is HD replaced
            int dsW = 8 << ((poly.texParam >> 20) & 0x7u);
            int dsH = 8 << ((poly.texParam >> 23) & 0x7u);
            texReplaced = (texW != dsW || texH != dsH);
        }

        assets_.RecordMeshGroup(poly.meshGroupHash, texHash);

        // Suppress base-game baked planar blob shadows when reDS real-time PCF sun shadows are active
        // (eliminates distracting double shadows under Link, NPCs, trees, and bushes!).
        if (config_.graphics.useEnhancedRenderer && lightCfg.sunShadows && lightCfg.hideBakedShadows &&
            poly.isPerspective && poly.translucent)
        {
            glm::vec3 worldUp = glm::vec3(worldToViewRot[1]);
            float upDot = std::fabs(glm::dot(poly.faceNormal, worldUp));
            if (upDot > 0.72f)
            {
                glm::vec3 bMin = poly.verts[0].viewPos;
                glm::vec3 bMax = poly.verts[0].viewPos;
                for (uint32_t i = 1; i < poly.numVerts; ++i)
                {
                    bMin = glm::min(bMin, poly.verts[i].viewPos);
                    bMax = glm::max(bMax, poly.verts[i].viewPos);
                }
                glm::vec3 ext = bMax - bMin;
                float maxExt = std::max({ext.x, ext.y, ext.z});
                bool isBlobTex = (texFmt != 0) && (maxExt < focusZ * 0.70f) && assets_.IsTextureBlobShadow(texHash);
                bool isUntexDarkBlob = false;
                if (texFmt == 0 && upDot > 0.86f && maxExt < focusZ * 0.45f)
                {
                    float maxRgb = 0.0f;
                    float avgA = 0.0f;
                    for (uint32_t i = 0; i < poly.numVerts; ++i)
                    {
                        const auto& c = poly.verts[i].color;
                        maxRgb = std::max({maxRgb, c.r, c.g, c.b});
                        avgA += c.a;
                    }
                    avgA /= std::max<uint32_t>(poly.numVerts, 1u);
                    isUntexDarkBlob = (maxRgb <= 0.20f && avgA < 0.94f);
                }
                if (isBlobTex || isUntexDarkBlob)
                    continue;
            }
        }

        // Update shadow bounds for near/mid perspective geometry (exclude distant skybox domes!)
        bool polyIsDistant = false;
        if (poly.isPerspective)
        {
            float polyMinAbsZ = 1e6f;
            for (uint32_t i = 0; i < poly.numVerts; ++i)
            {
                const glm::vec3& p = poly.verts[i].viewPos;
                if (std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z))
                    polyMinAbsZ = std::min(polyMinAbsZ, std::fabs(p.z));
            }
            polyIsDistant = (polyMinAbsZ > skyCutoffZ);

            float boundLimitZ = std::min(skyCutoffZ, focusZ * 1.75f);
            float boundLimitX = std::max(wsHalfW * 1.65f, 16.0f);
            float boundLimitY = std::max(wsHalfH * 1.65f, 14.0f);
            float fallbackLimitZ = std::max(focusZ * 8.0f, 500.0f);
            for (uint32_t i = 0; i < poly.numVerts; ++i)
            {
                const glm::vec3& p = poly.verts[i].viewPos;
                if (std::isfinite(p.x) && std::fabs(p.z) < fallbackLimitZ)
                {
                    fallbackMin = glm::min(fallbackMin, p);
                    fallbackMax = glm::max(fallbackMax, p);
                    hasFallbackBounds = true;
                    if (!polyIsDistant && !poly.translucent &&
                        std::fabs(p.z) < boundLimitZ && std::fabs(p.x) < boundLimitX && std::fabs(p.y) < boundLimitY)
                    {
                        sceneMin = glm::min(sceneMin, p);
                        sceneMax = glm::max(sceneMax, p);
                        hasShadowBounds = true;
                    }
                }
            }
        }

        // Check Custom 3D Model Override (.obj/.glb)
        if (const CustomMeshGPU* customMesh = assets_.GetModelOverride(poly.meshGroupHash))
        {
            if (replacedGroupsEmitted.insert(poly.meshGroupHash).second)
            {
                auto& gb = groupBounds[poly.meshGroupHash];
                glm::vec3 center = 0.5f * (gb.first + gb.second);
                glm::vec3 targetSize = glm::max(gb.second - gb.first, glm::vec3(0.25f));
                glm::vec3 meshSize = glm::max(customMesh->boundsMax - customMesh->boundsMin, glm::vec3(0.01f));
                glm::vec3 meshCenter = 0.5f * (customMesh->boundsMin + customMesh->boundsMax);
                float uniformScale = std::min({targetSize.x / meshSize.x, targetSize.y / meshSize.y, targetSize.z / meshSize.z});

                glm::mat4 mv = glm::translate(glm::mat4(1.0f), center);
                mv = glm::scale(mv, glm::vec3(uniformScale));
                mv = glm::translate(mv, -meshCenter);

                CustomModelDraw cmd{};
                cmd.mesh = customMesh;
                cmd.modelView = mv;
                cmd.projMatrix = poly.projMatrix;
                cmd.texId = texId;
                cmd.fogEnable = (poly.attr & (1u << 15)) != 0;
                customModelDraws_.push_back(cmd);
            }
            continue;
        }

        // Check 3D Billboard Model Replacement!
        // Only auto-replace genuine alpha-cutout green foliage sprites (or explicit user/pack overrides),
        // NEVER opaque paintings, picture frames, signs, or doors!
        if (config_.graphics.useEnhancedRenderer && lightCfg.billboardModels && poly.isBillboardCandidate && texId != 0)
        {
            BillboardStyle rule = assets_.GetBillboardRule(texHash);
            bool allowBillboard = (rule == BillboardStyle::Bush || rule == BillboardStyle::Grass || rule == BillboardStyle::Tree) ||
                                  (rule == BillboardStyle::Auto && assets_.IsTextureFoliageCutout(texHash));
            if (allowBillboard)
            {
                glm::vec3 bMin = poly.verts[0].viewPos;
                glm::vec3 bMax = poly.verts[0].viewPos;
                for (uint32_t i = 1; i < poly.numVerts; ++i)
                {
                    bMin = glm::min(bMin, poly.verts[i].viewPos);
                    bMax = glm::max(bMax, poly.verts[i].viewPos);
                }
                glm::vec3 center = 0.5f * (bMin + bMax);
                glm::vec3 ext = bMax - bMin;
                float w = std::max(ext.x, 0.1f) * lightCfg.billboardScale;
                float h = std::max(ext.y, 0.1f) * lightCfg.billboardScale;
                float depthScale = w * 0.90f;

                // Smooth monotonic 60 FPS spatial interpolation for 3D bushes (works even when polygon count changes!)
                if (doInterp)
                {
                    uint64_t bk = (static_cast<uint64_t>(poly.texParam) << 32) | static_cast<uint64_t>(poly.texPalette);
                    auto bit = prevBillboardBuckets.find(bk);
                    if (bit != prevBillboardBuckets.end())
                    {
                        float bestD = maxInterpDisp;
                        glm::vec3 bestPrevCenter = center;
                        bool found = false;
                        for (uint32_t prevIdx : bit->second)
                        {
                            const auto& pp = prevFrame.polygons[prevIdx];
                            glm::vec3 pMin = pp.verts[0].viewPos;
                            glm::vec3 pMax = pp.verts[0].viewPos;
                            for (uint32_t i = 1; i < pp.numVerts; ++i)
                            {
                                pMin = glm::min(pMin, pp.verts[i].viewPos);
                                pMax = glm::max(pMax, pp.verts[i].viewPos);
                            }
                            glm::vec3 pc = 0.5f * (pMin + pMax);
                            float d = glm::length(center - pc);
                            if (d < bestD)
                            {
                                bestD = d;
                                bestPrevCenter = pc;
                                found = true;
                            }
                        }
                        if (found)
                            center = glm::mix(bestPrevCenter, center, interpAlpha);
                    }
                }

                BillboardStyle chosen = rule;
                if (chosen == BillboardStyle::Auto)
                {
                    if (h > w * 1.45f) chosen = BillboardStyle::Tree;
                    else if (h < w * 0.60f) chosen = BillboardStyle::Grass;
                    else chosen = BillboardStyle::Bush;
                }

                // Orient strictly upright in world space via worldToViewRot with ZERO view-space
                // spin angle (never hash view-space center.x/z, which spun bushes wildly as camera moved!).
                glm::vec3 worldUp = glm::vec3(worldToViewRot[1]);
                glm::vec3 plantCenter = center - worldUp * (h * 0.06f);
                glm::mat4 mv = glm::translate(glm::mat4(1.0f), plantCenter) * worldToViewRot;
                mv = glm::scale(mv, glm::vec3(w, h, depthScale));

                // Use the dilated solid foliage canopy texture for volumetric 3D bush domes so
                // transparent sprite border pixels NEVER punch jagged holes into the bush lobes!
                bool useSolidFoliage = false;
                GLuint drawTexId = texId;
                if (chosen == BillboardStyle::Bush && !texReplaced)
                {
                    GLuint solidId = assets_.GetFoliageSolidTexture(texHash);
                    if (solidId != 0)
                    {
                        drawTexId = solidId;
                        useSolidFoliage = true;
                    }
                }

                BillboardDraw bd{};
                bd.modelView = mv;
                bd.projMatrix = poly.projMatrix;
                bd.texId = drawTexId;
                bd.texW = texW;
                bd.texH = texH;
                bd.texReplaced = texReplaced;
                bd.wrapMode = static_cast<int>((poly.texParam >> 16) & 0xFu);
                bd.fogEnable = (poly.attr & (1u << 15)) != 0;
                bd.solidFoliage = useSolidFoliage;
                bd.style = chosen;
                billboardDraws_.push_back(bd);
                ++lastBillboardCount_;
                continue;
            }
        }

        // Convert DS polygon (tri or quad) to triangles
        int dsW = 8 << ((poly.texParam >> 20) & 0x7u);
        int dsH = 8 << ((poly.texParam >> 23) & 0x7u);
        float invW = (texFmt != 0 && dsW > 0) ? (1.0f / static_cast<float>(dsW)) : 1.0f;
        float invH = (texFmt != 0 && dsH > 0) ? (1.0f / static_cast<float>(dsH)) : 1.0f;

        if (doInterp && poly.isPerspective)
        {
            ++interpCheckedCount;
            bool allMatched = true;
            for (uint32_t k = 0; k < poly.numVerts; ++k)
            {
                auto it = vertMotionMap.find(MakeWeldKey(poly.verts[k].viewPos));
                if (it == vertMotionMap.end() || it->second.count == 0 || it->second.conflicted)
                {
                    allMatched = false;
                    break;
                }
            }
            if (allMatched)
                ++interpMatchedCount;
        }

        auto makeGPUVert = [&](uint32_t idx) -> MeshVertexGPU {
            const auto& sv = poly.verts[idx];
            MeshVertexGPU mv{};
            mv.pos = sv.viewPos;
            if (doInterp && poly.isPerspective)
            {
                auto it = vertMotionMap.find(MakeWeldKey(sv.viewPos));
                if (it != vertMotionMap.end() && it->second.count > 0 && !it->second.conflicted)
                {
                    glm::vec3 avgDelta = it->second.deltaSum / static_cast<float>(it->second.count);
                    mv.pos = sv.viewPos - avgDelta * (1.0f - interpAlpha);
                }
            }
            mv.normal = sv.viewNormal;
            mv.vertexAO = 1.0f;

            if (computeWeld && poly.isPerspective && !poly.translucent)
            {
                auto it = smoothNormalMap.find(MakeWeldKey(sv.viewPos));
                if (it != smoothNormalMap.end())
                {
                    if (lightCfg.vertexAO)
                        mv.vertexAO = it->second.vertexAO;
                    if (lightCfg.smoothedModels)
                    {
                        if (it->second.isSmooth)
                        {
                            // Unified watertight normal (length 1.0 -> smooth Phong displacement!)
                            mv.normal = it->second.unifiedNormal;
                        }
                        else
                        {
                            // Sharp crease / open boundary / flat vertex: pin tessellation (length 0.25)!
                            mv.normal = mv.normal * 0.25f;
                        }
                    }
                }
                else if (lightCfg.smoothedModels)
                {
                    mv.normal = mv.normal * 0.25f;
                }
            }

            mv.uv = glm::vec2(sv.texCoord.x * invW, sv.texCoord.y * invH);
            mv.color = sv.color;
            return mv;
        };

        // Filter out flat coplanar decals, ceiling undersides, and behind-camera occluders from shadow map
        bool castsShadow = true;
        if (poly.isPerspective && !poly.translucent)
        {
            const glm::vec3 worldUpCaster = glm::normalize(glm::vec3(worldToViewRot[1]));
            float maxVertZ = -1e6f;
            for (uint32_t i = 0; i < poly.numVerts; ++i)
                maxVertZ = std::max(maxVertZ, poly.verts[i].viewPos.z);
            if (poly.depthEqual ||
                glm::dot(poly.faceNormal, worldUpCaster) < -0.65f ||
                maxVertZ > -0.6f)
            {
                castsShadow = false;
            }
        }

        if (poly.isPerspective && !poly.translucent && poly.wBuffer)
            frameHasWBuffer = true;

        DrawBatch batch{};
        batch.firstVertex = static_cast<uint32_t>(stagedVerts_.size());
        batch.texId = texId;
        batch.texHash = texHash;
        batch.texW = texW;
        batch.texH = texH;
        batch.texReplaced = texReplaced;
        batch.wrapMode = static_cast<int>((poly.texParam >> 16) & 0xFu);
        batch.polyMode = static_cast<int>((poly.attr >> 4) & 0x3u);
        batch.translucent = poly.translucent;
        batch.isPerspective = poly.isPerspective;
        batch.fogEnable = (poly.attr & (1u << 15)) != 0;
        batch.wireframe = poly.wireframe;
        batch.depthEqual = poly.depthEqual;
        batch.transDepthWrite = poly.transDepthWrite;
        batch.isDistant = polyIsDistant;
        batch.castsShadow = castsShadow;
        batch.wBuffer = poly.wBuffer;
        batch.polyID = poly.polyID;
        batch.projMatrix = poly.projMatrix;

        if (poly.numVerts == 3)
        {
            stagedVerts_.push_back(makeGPUVert(0));
            stagedVerts_.push_back(makeGPUVert(1));
            stagedVerts_.push_back(makeGPUVert(2));
            batch.vertexCount = 3;
        }
        else if (poly.numVerts == 4)
        {
            auto v0 = makeGPUVert(0);
            auto v1 = makeGPUVert(1);
            auto v2 = makeGPUVert(2);
            auto v3 = makeGPUVert(3);
            // Restore DS-native quad triangulation to preserve intended shading on curved faces & limbs
            stagedVerts_.push_back(v0); stagedVerts_.push_back(v1); stagedVerts_.push_back(v2);
            stagedVerts_.push_back(v0); stagedVerts_.push_back(v2); stagedVerts_.push_back(v3);
            batch.vertexCount = 6;
        }
        else
        {
            continue;
        }

        // Merge with previous batch if material & projection match (drastically cuts draw calls!)
        auto& targetList = poly.translucent ? transBatches_ : opaqueBatches_;
        if (!targetList.empty())
        {
            auto& prev = targetList.back();
            if (prev.texId == batch.texId &&
                prev.wrapMode == batch.wrapMode &&
                prev.polyMode == batch.polyMode &&
                prev.isPerspective == batch.isPerspective &&
                prev.fogEnable == batch.fogEnable &&
                prev.wireframe == batch.wireframe &&
                prev.depthEqual == batch.depthEqual &&
                prev.transDepthWrite == batch.transDepthWrite &&
                prev.isDistant == batch.isDistant &&
                prev.castsShadow == batch.castsShadow &&
                prev.wBuffer == batch.wBuffer &&
                prev.polyID == batch.polyID &&
                prev.firstVertex + prev.vertexCount == batch.firstVertex &&
                std::memcmp(glm::value_ptr(prev.projMatrix), glm::value_ptr(batch.projMatrix), sizeof(glm::mat4)) == 0)
            {
                prev.vertexCount += batch.vertexCount;
                continue;
            }
        }
        targetList.push_back(batch);
    }

    if (doInterp && interpCheckedCount > 0)
        lastInterpMatchPct_ = static_cast<int>((interpMatchedCount * 100u) / interpCheckedCount);

    // Upload dynamic VBO
    if (!stagedVerts_.empty())
    {
        glBindBuffer(GL_ARRAY_BUFFER, dynVBO_);
        if (stagedVerts_.size() > dynVBOCapacity_)
        {
            dynVBOCapacity_ = stagedVerts_.size() * 2;
            glBufferData(GL_ARRAY_BUFFER, dynVBOCapacity_ * sizeof(MeshVertexGPU), nullptr, GL_STREAM_DRAW);
        }
        glBufferSubData(GL_ARRAY_BUFFER, 0, stagedVerts_.size() * sizeof(MeshVertexGPU), stagedVerts_.data());
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    SaveGLStateAndResetFor3D();

    // Compute world-space Sun Light View-Projection matrix with quantized radius + texel snapping
    // so shadows stay locked to the real sky and NEVER shimmer/crawl as the camera moves!
    if (!hasShadowBounds && hasFallbackBounds)
    {
        sceneMin = fallbackMin;
        sceneMax = fallbackMax;
        hasShadowBounds = true;
    }
    glm::vec3 worldSun = ComputeSunDirection();
    glm::vec3 sunDir = glm::normalize(glm::mat3(worldToViewRot) * worldSun);
    glm::mat4 lightVP(1.0f);
    glm::vec3 shadowCenter(0.0f);
    float shadowRadius = 10.0f;
    if (hasShadowBounds)
    {
        float rawCenterY = 0.5f * (sceneMin.y + sceneMax.y);
        if (!hasSmoothedShadowCenterY_ || std::fabs(rawCenterY - smoothedShadowCenterY_) > focusZ * 0.35f)
        {
            smoothedShadowCenterY_ = rawCenterY;
            hasSmoothedShadowCenterY_ = true;
        }
        else
        {
            smoothedShadowCenterY_ = smoothedShadowCenterY_ * 0.90f + rawCenterY * 0.10f;
        }
        shadowCenter = glm::vec3(0.0f, smoothedShadowCenterY_, -focusZ);

        float neededRad = std::clamp(std::hypot(wsHalfW, wsHalfH) * 1.45f, 4.0f, 2048.0f);
        float pot = 8.0f;
        while (pot < neededRad && pot < 2048.0f) pot *= 2.0f;
        if (smoothedShadowRadius_ < 4.0f ||
            neededRad > smoothedShadowRadius_ * 0.96f ||
            neededRad < smoothedShadowRadius_ * 0.38f)
        {
            smoothedShadowRadius_ = pot;
        }
        shadowRadius = std::clamp(smoothedShadowRadius_, 8.0f, 2048.0f);

        glm::vec3 up = (std::fabs(sunDir.y) > 0.95f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
        glm::mat4 lightView = glm::lookAt(shadowCenter + sunDir * shadowRadius * 2.0f, shadowCenter, up);
        glm::mat4 lightProj = glm::ortho(-shadowRadius, shadowRadius, -shadowRadius, shadowRadius, 0.1f, shadowRadius * 4.6f);
        lightVP = lightProj * lightView;

        // World-space texel-snap shadow projection matrix in light clip space (eliminates edge swimming/crawling!)
        glm::vec3 snapAnchor = hasWorldAnchor ? worldAnchorView : glm::vec3(0.0f);
        glm::vec4 shadowOrigin = lightVP * glm::vec4(snapAnchor, 1.0f);
        float halfSm = static_cast<float>(kShadowMapSize) * 0.5f;
        shadowOrigin *= halfSm;
        glm::vec4 roundedOrigin = glm::round(shadowOrigin);
        glm::vec4 roundOffset = (roundedOrigin - shadowOrigin) / halfSm;
        lightVP[3][0] += roundOffset.x;
        lightVP[3][1] += roundOffset.y;
    }

    // =========================================================================
    // PASS 1: Directional Sun Shadow Map
    // =========================================================================
    if (config_.graphics.useEnhancedRenderer && lightCfg.sunShadows && hasShadowBounds)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, shadowFBO_);
        glViewport(0, 0, kShadowMapSize, kShadowMapSize);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glEnable(GL_DEPTH_CLAMP);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.6f, 3.5f);
        glClear(GL_DEPTH_BUFFER_BIT);

        glUseProgram(shaders_.shadowProg);
        glUniformMatrix4fv(glGetUniformLocation(shaders_.shadowProg, "uLightVP"), 1, GL_FALSE, glm::value_ptr(lightVP));
        glUniform1i(glGetUniformLocation(shaders_.shadowProg, "uTex"), 0);
        glUniform1f(glGetUniformLocation(shaders_.shadowProg, "uAlphaRef"), static_cast<float>(frame.alphaRef) / 31.0f);

        GLint locMV = glGetUniformLocation(shaders_.shadowProg, "uModelView");
        GLint locHasTex = glGetUniformLocation(shaders_.shadowProg, "uHasTex");
        GLint locTexReplaced = glGetUniformLocation(shaders_.shadowProg, "uTexReplaced");
        GLint locTexSize = glGetUniformLocation(shaders_.shadowProg, "uTexSize");
        GLint locWrap = glGetUniformLocation(shaders_.shadowProg, "uWrapMode");
        glm::mat4 identity(1.0f);

        glBindVertexArray(dynVAO_);
        glUniformMatrix4fv(locMV, 1, GL_FALSE, glm::value_ptr(identity));
        for (const auto& b : opaqueBatches_)
        {
            if (!b.isPerspective || b.isDistant || !b.castsShadow) continue;
            glUniform1i(locHasTex, b.texId != 0 ? 1 : 0);
            glUniform1i(locTexReplaced, b.texReplaced ? 1 : 0);
            glUniform2f(locTexSize, static_cast<float>(b.texW), static_cast<float>(b.texH));
            glUniform1i(locWrap, b.wrapMode);
            if (b.texId) { glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, b.texId); }
            glDrawArrays(GL_TRIANGLES, b.firstVertex, b.vertexCount);
        }

        // Cast shadows from 3D Billboard Meshes too!
        for (const auto& bd : billboardDraws_)
        {
            const CustomMeshGPU& mesh = (bd.style == BillboardStyle::Tree) ? procMeshes_.GetTreeMesh()
                                      : (bd.style == BillboardStyle::Grass) ? procMeshes_.GetGrassMesh()
                                      : procMeshes_.GetBushMesh();
            if (!mesh.vao) continue;
            glUniformMatrix4fv(locMV, 1, GL_FALSE, glm::value_ptr(bd.modelView));
            glUniform1i(locHasTex, (!bd.solidFoliage && bd.texId != 0) ? 1 : 0);
            glUniform1i(locTexReplaced, bd.texReplaced ? 1 : 0);
            glUniform2f(locTexSize, static_cast<float>(bd.texW), static_cast<float>(bd.texH));
            glUniform1i(locWrap, 0);
            if (!bd.solidFoliage && bd.texId) { glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, bd.texId); }
            glBindVertexArray(mesh.vao);
            glDrawArrays(GL_TRIANGLES, 0, mesh.vertexCount);
        }

        // Custom replacement models cast shadows
        for (const auto& cmd : customModelDraws_)
        {
            glUniformMatrix4fv(locMV, 1, GL_FALSE, glm::value_ptr(cmd.modelView));
            glUniform1i(locHasTex, cmd.texId != 0 ? 1 : 0);
            glUniform1i(locTexReplaced, 1);
            glUniform2f(locTexSize, 1.0f, 1.0f);
            glUniform1i(locWrap, 0);
            if (cmd.texId) { glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, cmd.texId); }
            glBindVertexArray(cmd.mesh->vao);
            glDrawArrays(GL_TRIANGLES, 0, cmd.mesh->vertexCount);
        }
        glBindVertexArray(0);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDisable(GL_DEPTH_CLAMP);
    }

    // =========================================================================
    // PASS 2: G-Buffer Pass (with Optional GPU PN-Triangles Tessellation!)
    // =========================================================================
    glBindFramebuffer(GL_FRAMEBUFFER, gbufferFBO_);
    glViewport(0, 0, width3D_, height3D_);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_DEPTH_CLAMP);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);

    // DS Clear Color & Depth
    float clrR = static_cast<float>(frame.clearAttr1 & 0x1Fu) / 31.0f;
    float clrG = static_cast<float>((frame.clearAttr1 >> 5) & 0x1Fu) / 31.0f;
    float clrB = static_cast<float>((frame.clearAttr1 >> 10) & 0x1Fu) / 31.0f;
    float clrA = static_cast<float>((frame.clearAttr1 >> 16) & 0x1Fu) / 31.0f;

    float zero4[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float clearCol[4] = {clrR, clrG, clrB, clrA};
    float clearNorm[4] = {0.0f, 0.0f, 1.0f, 0.0f};
    glClearBufferfv(GL_COLOR, 0, clearCol);
    glClearBufferfv(GL_COLOR, 1, clearNorm);
    glClearBufferfv(GL_COLOR, 2, zero4);
    glClearBufferfv(GL_COLOR, 3, zero4);
    glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    glm::mat4 camDelta = ComputeCameraDeltaMatrix();
    glm::mat4 invCamDelta = glm::inverse(camDelta);
    glm::mat4 identity(1.0f);
    int alphaTestEnable = (frame.dispCnt & (1u << 2)) ? 1 : 0;
    float alphaRef = static_cast<float>(frame.alphaRef) / 31.0f;
    int highlightMode = (frame.dispCnt >> 1) & 1;

    // Decode 32-entry DS hardware Toon Table (BGR555 -> linear RGB)
    glm::vec3 toonColors[32];
    for (int ti = 0; ti < 32; ++ti)
    {
        uint16_t tc = frame.toonTable[ti];
        toonColors[ti] = glm::vec3(
            static_cast<float>(tc & 0x1Fu) / 31.0f,
            static_cast<float>((tc >> 5) & 0x1Fu) / 31.0f,
            static_cast<float>((tc >> 10) & 0x1Fu) / 31.0f
        );
    }

    auto drawOpaqueList = [&](const std::vector<DrawBatch>& list, bool allowTess) {
        if (list.empty()) return;
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);

        bool useTess = allowTess && config_.graphics.useEnhancedRenderer && lightCfg.smoothedModels && lightCfg.smoothSubdivision > 1;
        GLuint stdProg = shaders_.gbufferProg;
        GLuint tessProg = shaders_.gbufferTessProg;

        glBindVertexArray(dynVAO_);

        for (const auto& b : list)
        {
            bool batchTess = useTess && b.isPerspective && !b.wireframe && !b.depthEqual;
            GLuint prog = batchTess ? tessProg : stdProg;
            glUseProgram(prog);
            if (b.depthEqual)
            {
                glEnable(GL_POLYGON_OFFSET_FILL);
                glPolygonOffset(-1.5f, -4.0f);
                glDepthFunc(GL_LEQUAL);
            }
            else
            {
                glDisable(GL_POLYGON_OFFSET_FILL);
                glDepthFunc(GL_LESS);
            }

            glm::mat4 proj = AdjustProjectionForWidescreen(b.projMatrix, b.isPerspective);
            glm::mat4 cd = b.isPerspective ? camDelta : identity;

            glUniformMatrix4fv(glGetUniformLocation(prog, "uModelView"), 1, GL_FALSE, glm::value_ptr(identity));
            glUniformMatrix4fv(glGetUniformLocation(prog, "uCameraDelta"), 1, GL_FALSE, glm::value_ptr(cd));
            glUniformMatrix4fv(glGetUniformLocation(prog, "uProj"), 1, GL_FALSE, glm::value_ptr(proj));
            glUniform1i(glGetUniformLocation(prog, "uTex"), 0);
            glUniform1i(glGetUniformLocation(prog, "uHasTex"), b.texId != 0 ? 1 : 0);
            glUniform1i(glGetUniformLocation(prog, "uTexReplaced"), b.texReplaced ? 1 : 0);
            glUniform1i(glGetUniformLocation(prog, "uTexFilter"),
                        config_.graphics.useEnhancedRenderer ? static_cast<int>(config_.graphics.texFilter) : 0);
            glUniform2f(glGetUniformLocation(prog, "uTexSize"), static_cast<float>(b.texW), static_cast<float>(b.texH));
            glUniform1i(glGetUniformLocation(prog, "uWrapMode"), b.wrapMode);
            glUniform1i(glGetUniformLocation(prog, "uPolyMode"), b.polyMode);
            glUniform1i(glGetUniformLocation(prog, "uHighlightMode"), highlightMode);
            glUniform3fv(glGetUniformLocation(prog, "uToonTable"), 32, glm::value_ptr(toonColors[0]));
            glUniform1i(glGetUniformLocation(prog, "uAlphaTestEnable"), alphaTestEnable);
            glUniform1f(glGetUniformLocation(prog, "uAlphaRef"), alphaRef);
            glUniform1i(glGetUniformLocation(prog, "uIsPerspective"), b.isPerspective ? 1 : 0);
            glUniform1i(glGetUniformLocation(prog, "uFogEnable"), b.fogEnable ? 1 : 0);
            glUniform1i(glGetUniformLocation(prog, "uIsBillboard"), 0);
            glUniform1i(glGetUniformLocation(prog, "uUseWBuffer"), (b.isPerspective && b.wBuffer) ? 1 : 0);
            glUniform1f(glGetUniformLocation(prog, "uWBufferRange"), wBufferRange);
            glUniform1f(glGetUniformLocation(prog, "uDepthBias"), b.depthEqual ? 0.00018f : 0.0f);

            if (b.texId)
            {
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, b.texId);
            }

            if (b.wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

            if (batchTess)
            {
                glUniform1f(glGetUniformLocation(prog, "uTessLevel"), static_cast<float>(std::clamp(lightCfg.smoothSubdivision, 1, 16)));
                glUniform1f(glGetUniformLocation(prog, "uSmoothStrength"), lightCfg.smoothStrength);
                glUniform1f(glGetUniformLocation(prog, "uMaxSmoothDisp"), std::clamp(focusZ * 0.002f, 0.022f, 0.50f));
                glPatchParameteri(GL_PATCH_VERTICES, 3);
                glDrawArrays(GL_PATCHES, b.firstVertex, b.vertexCount);
            }
            else
            {
                glDrawArrays(GL_TRIANGLES, b.firstVertex, b.vertexCount);
            }

            if (b.wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        }
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDepthFunc(GL_LEQUAL);
    };

    // Draw opaque DS geometry into G-Buffer (NEVER draw translucent batches into G-Buffer!)
    drawOpaqueList(opaqueBatches_, true);

    // Draw 3D Billboard Replacement Meshes!
    if (!billboardDraws_.empty())
    {
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LEQUAL);
        GLuint prog = shaders_.gbufferProg;
        glUseProgram(prog);
        glUniform1i(glGetUniformLocation(prog, "uTex"), 0);
        glUniform1i(glGetUniformLocation(prog, "uPolyMode"), 0);
        glUniform1i(glGetUniformLocation(prog, "uAlphaTestEnable"), 1);
        glUniform1f(glGetUniformLocation(prog, "uAlphaRef"), std::max(alphaRef, 0.25f));
        glUniform1i(glGetUniformLocation(prog, "uIsPerspective"), 1);
        glUniform1i(glGetUniformLocation(prog, "uIsBillboard"), 1);
        glUniform1i(glGetUniformLocation(prog, "uUseWBuffer"), frameHasWBuffer ? 1 : 0);
        glUniform1f(glGetUniformLocation(prog, "uWBufferRange"), wBufferRange);
        glUniform1f(glGetUniformLocation(prog, "uDepthBias"), 0.0f);
        glUniform1i(glGetUniformLocation(prog, "uTexFilter"), static_cast<int>(config_.graphics.texFilter));
        glUniformMatrix4fv(glGetUniformLocation(prog, "uCameraDelta"), 1, GL_FALSE, glm::value_ptr(camDelta));

        for (const auto& bd : billboardDraws_)
        {
            const CustomMeshGPU& mesh = (bd.style == BillboardStyle::Tree) ? procMeshes_.GetTreeMesh()
                                      : (bd.style == BillboardStyle::Grass) ? procMeshes_.GetGrassMesh()
                                      : procMeshes_.GetBushMesh();
            if (!mesh.vao) continue;
            glm::mat4 proj = AdjustProjectionForWidescreen(bd.projMatrix, true);
            glUniformMatrix4fv(glGetUniformLocation(prog, "uModelView"), 1, GL_FALSE, glm::value_ptr(bd.modelView));
            glUniformMatrix4fv(glGetUniformLocation(prog, "uProj"), 1, GL_FALSE, glm::value_ptr(proj));
            glUniform1i(glGetUniformLocation(prog, "uHasTex"), bd.texId != 0 ? 1 : 0);
            glUniform1i(glGetUniformLocation(prog, "uTexReplaced"), bd.texReplaced ? 1 : 0);
            glUniform1i(glGetUniformLocation(prog, "uAlphaTestEnable"), bd.solidFoliage ? 0 : 1);
            glUniform2f(glGetUniformLocation(prog, "uTexSize"), static_cast<float>(bd.texW), static_cast<float>(bd.texH));
            glUniform1i(glGetUniformLocation(prog, "uWrapMode"), 0);
            glUniform1i(glGetUniformLocation(prog, "uFogEnable"), bd.fogEnable ? 1 : 0);
            if (bd.texId) { glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, bd.texId); }
            glBindVertexArray(mesh.vao);
            glDrawArrays(GL_TRIANGLES, 0, mesh.vertexCount);
        }
    }

    // Draw Custom 3D Replacement Models (.obj/.glb)
    if (!customModelDraws_.empty())
    {
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LEQUAL);
        GLuint prog = shaders_.gbufferProg;
        glUseProgram(prog);
        glUniform1i(glGetUniformLocation(prog, "uTex"), 0);
        glUniform1i(glGetUniformLocation(prog, "uPolyMode"), 0);
        glUniform1i(glGetUniformLocation(prog, "uAlphaTestEnable"), alphaTestEnable);
        glUniform1f(glGetUniformLocation(prog, "uAlphaRef"), alphaRef);
        glUniform1i(glGetUniformLocation(prog, "uIsPerspective"), 1);
        glUniform1i(glGetUniformLocation(prog, "uIsBillboard"), 0);
        glUniform1i(glGetUniformLocation(prog, "uUseWBuffer"), frameHasWBuffer ? 1 : 0);
        glUniform1f(glGetUniformLocation(prog, "uWBufferRange"), wBufferRange);
        glUniform1f(glGetUniformLocation(prog, "uDepthBias"), 0.0f);
        glUniform1i(glGetUniformLocation(prog, "uTexReplaced"), 1);
        glUniformMatrix4fv(glGetUniformLocation(prog, "uCameraDelta"), 1, GL_FALSE, glm::value_ptr(camDelta));

        for (const auto& cmd : customModelDraws_)
        {
            glm::mat4 proj = AdjustProjectionForWidescreen(cmd.projMatrix, true);
            glUniformMatrix4fv(glGetUniformLocation(prog, "uModelView"), 1, GL_FALSE, glm::value_ptr(cmd.modelView));
            glUniformMatrix4fv(glGetUniformLocation(prog, "uProj"), 1, GL_FALSE, glm::value_ptr(proj));
            glUniform1i(glGetUniformLocation(prog, "uHasTex"), cmd.texId != 0 ? 1 : 0);
            glUniform1i(glGetUniformLocation(prog, "uFogEnable"), cmd.fogEnable ? 1 : 0);
            if (cmd.texId) { glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, cmd.texId); }
            glBindVertexArray(cmd.mesh->vao);
            glDrawArrays(GL_TRIANGLES, 0, cmd.mesh->vertexCount);
        }
    }

    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_DEPTH_CLAMP);

    // =========================================================================
    // PASS 3: Ambient Occlusion (SSAO / MXAO) + Bilateral Edge-Preserving Blur
    // =========================================================================
    glBindVertexArray(emptyVAO_);

    int effectiveAO = config_.graphics.useEnhancedRenderer ? static_cast<int>(lightCfg.aoMode) : 0;
    glBindFramebuffer(GL_FRAMEBUFFER, aoFBO_);
    glViewport(0, 0, width3D_, height3D_);
    glUseProgram(shaders_.aoProg);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gNormalTex_);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, gViewPosTex_);
    glUniform1i(glGetUniformLocation(shaders_.aoProg, "uNormalTex"), 0);
    glUniform1i(glGetUniformLocation(shaders_.aoProg, "uViewPosTex"), 1);
    glUniform1i(glGetUniformLocation(shaders_.aoProg, "uAOMode"), effectiveAO);
    glUniform1f(glGetUniformLocation(shaders_.aoProg, "uAODistance"), lightCfg.aoDistance);
    glUniform1f(glGetUniformLocation(shaders_.aoProg, "uAOIntensity"), lightCfg.aoIntensity);
    glUniform1f(glGetUniformLocation(shaders_.aoProg, "uSkyCutoffZ"), skyCutoffZ);
    glUniform1f(glGetUniformLocation(shaders_.aoProg, "uFocusZ"), focusZ);
    glUniform2f(glGetUniformLocation(shaders_.aoProg, "uScreenSize"), static_cast<float>(width3D_), static_cast<float>(height3D_));
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindFramebuffer(GL_FRAMEBUFFER, aoBlurFBO_);
    glUseProgram(shaders_.aoBlurProg);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, aoTex_);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, gViewPosTex_);
    glUniform1i(glGetUniformLocation(shaders_.aoBlurProg, "uAOTex"), 0);
    glUniform1i(glGetUniformLocation(shaders_.aoBlurProg, "uViewPosTex"), 1);
    glUniform1f(glGetUniformLocation(shaders_.aoBlurProg, "uFocusZ"), focusZ);
    glUniform2f(glGetUniformLocation(shaders_.aoBlurProg, "uTexelSize"), 1.0f / width3D_, 1.0f / height3D_);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // =========================================================================
    // PASS 4: Final Deferred Lighting, Sun Shadows, Rim Light, Fog, Bloom & Grade
    // =========================================================================
    glBindFramebuffer(GL_FRAMEBUFFER, lit3DFBO_);
    glViewport(0, 0, width3D_, height3D_);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glUseProgram(shaders_.lightingProg);

    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gAlbedoTex_);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, gNormalTex_);
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, gViewPosTex_);
    glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, gMaterialTex_);
    glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, aoBlurTex_);
    glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D, shadowDepthTex_);

    GLuint lp = shaders_.lightingProg;
    glUniform1i(glGetUniformLocation(lp, "uAlbedoTex"), 0);
    glUniform1i(glGetUniformLocation(lp, "uNormalTex"), 1);
    glUniform1i(glGetUniformLocation(lp, "uViewPosTex"), 2);
    glUniform1i(glGetUniformLocation(lp, "uMaterialTex"), 3);
    glUniform1i(glGetUniformLocation(lp, "uAOTex"), 4);
    glUniform1i(glGetUniformLocation(lp, "uShadowMap"), 5);

    glUniformMatrix4fv(glGetUniformLocation(lp, "uLightVP"), 1, GL_FALSE, glm::value_ptr(lightVP));
    glUniformMatrix4fv(glGetUniformLocation(lp, "uInvCameraDelta"), 1, GL_FALSE, glm::value_ptr(invCamDelta));

    bool enhanced = config_.graphics.useEnhancedRenderer;
    glm::vec3 worldUp = glm::normalize(glm::vec3(worldToViewRot[1]));
    glUniform1i(glGetUniformLocation(lp, "uSunShadows"), (enhanced && lightCfg.sunShadows && hasShadowBounds) ? 1 : 0);
    glUniform3fv(glGetUniformLocation(lp, "uSunDir"), 1, glm::value_ptr(sunDir));
    glUniform3fv(glGetUniformLocation(lp, "uWorldUp"), 1, glm::value_ptr(worldUp));
    float closeT = std::clamp((focusZ - 2.5f) / 4.0f, 0.0f, 1.0f);
    float closeUpFade = (closeT * closeT * (3.0f - 2.0f * closeT)) * 0.45f + 0.55f;
    glUniform1f(glGetUniformLocation(lp, "uShadowIntensity"), lightCfg.shadowIntensity * closeUpFade);
    glUniform1f(glGetUniformLocation(lp, "uShadowBias"), lightCfg.shadowBias);
    glUniform1f(glGetUniformLocation(lp, "uShadowRadius"), shadowRadius);
    glUniform3fv(glGetUniformLocation(lp, "uShadowCenter"), 1, glm::value_ptr(shadowCenter));
    glUniform1f(glGetUniformLocation(lp, "uSkyCutoffZ"), skyCutoffZ);

    glUniform1i(glGetUniformLocation(lp, "uRimLight"), (enhanced && lightCfg.rimLight) ? 1 : 0);
    glUniform1f(glGetUniformLocation(lp, "uRimIntensity"), lightCfg.rimIntensity);
    glUniform1f(glGetUniformLocation(lp, "uRimPower"), lightCfg.rimPower);
    glUniform3fv(glGetUniformLocation(lp, "uRimColor"), 1, lightCfg.rimColor);

    glUniform1i(glGetUniformLocation(lp, "uBloomEnabled"), (enhanced && lightCfg.bloomEnabled) ? 1 : 0);
    glUniform1f(glGetUniformLocation(lp, "uBloomIntensity"), lightCfg.bloomIntensity);
    glUniform1f(glGetUniformLocation(lp, "uBloomThreshold"), lightCfg.bloomThreshold);

    glUniform1f(glGetUniformLocation(lp, "uSaturation"), enhanced ? lightCfg.saturation : 1.0f);
    glUniform1f(glGetUniformLocation(lp, "uContrast"), enhanced ? lightCfg.contrast : 1.0f);
    glUniform1f(glGetUniformLocation(lp, "uBrightness"), enhanced ? lightCfg.brightness : 1.0f);

    glUniform1i(glGetUniformLocation(lp, "uVertexAO"), (enhanced && lightCfg.vertexAO) ? 1 : 0);
    glUniform1f(glGetUniformLocation(lp, "uVertexAOIntensity"), lightCfg.vertexAOIntensity);

    bool fogOn = (frame.dispCnt & (1u << 7)) != 0;
    float fogR = static_cast<float>(frame.fogColor & 0x1Fu) / 31.0f;
    float fogG = static_cast<float>((frame.fogColor >> 5) & 0x1Fu) / 31.0f;
    float fogB = static_cast<float>((frame.fogColor >> 10) & 0x1Fu) / 31.0f;
    float fogA = static_cast<float>((frame.fogColor >> 16) & 0x1Fu) / 31.0f;
    glUniform1i(glGetUniformLocation(lp, "uFogEnableGlobal"), fogOn ? 1 : 0);
    glUniform4f(glGetUniformLocation(lp, "uFogColor"), fogR, fogG, fogB, fogA);
    glUniform1f(glGetUniformLocation(lp, "uFogStart"), 8.0f);
    glUniform1f(glGetUniformLocation(lp, "uFogEnd"), 42.0f);
    glUniform2f(glGetUniformLocation(lp, "uTexelSize"), 1.0f / width3D_, 1.0f / height3D_);

    glDrawArrays(GL_TRIANGLES, 0, 3);

    // =========================================================================
    // PASS 5: Forward Translucent Pass (on lit3DFBO_ using opaque gDepthTex_,
    // with DS polygon-ID stencil guard to prevent overlapping self-blend!)
    // =========================================================================
    if (!transBatches_.empty())
    {
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_DEPTH_CLAMP);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_STENCIL_TEST);
        glStencilMask(0xFF);
        glClearStencil(0x80); // Never equals valid 6-bit DS polyID [0..63]
        glClear(GL_STENCIL_BUFFER_BIT);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);

        GLuint tp = shaders_.transForwardProg;
        glUseProgram(tp);
        glBindVertexArray(dynVAO_);

        glUniformMatrix4fv(glGetUniformLocation(tp, "uModelView"), 1, GL_FALSE, glm::value_ptr(identity));
        glUniform1i(glGetUniformLocation(tp, "uTex"), 0);
        glUniform1i(glGetUniformLocation(tp, "uTexFilter"), enhanced ? static_cast<int>(config_.graphics.texFilter) : 0);
        glUniform1i(glGetUniformLocation(tp, "uHighlightMode"), highlightMode);
        glUniform3fv(glGetUniformLocation(tp, "uToonTable"), 32, glm::value_ptr(toonColors[0]));
        glUniform1i(glGetUniformLocation(tp, "uAlphaTestEnable"), alphaTestEnable);
        glUniform1f(glGetUniformLocation(tp, "uAlphaRef"), alphaRef);
        glUniform1i(glGetUniformLocation(tp, "uFogEnableGlobal"), fogOn ? 1 : 0);
        glUniform4f(glGetUniformLocation(tp, "uFogColor"), fogR, fogG, fogB, fogA);
        glUniform1f(glGetUniformLocation(tp, "uFogStart"), 8.0f);
        glUniform1f(glGetUniformLocation(tp, "uFogEnd"), 42.0f);
        glUniform1f(glGetUniformLocation(tp, "uSaturation"), enhanced ? lightCfg.saturation : 1.0f);
        glUniform1f(glGetUniformLocation(tp, "uContrast"), enhanced ? lightCfg.contrast : 1.0f);
        glUniform1f(glGetUniformLocation(tp, "uBrightness"), enhanced ? lightCfg.brightness : 1.0f);

        glEnable(GL_POLYGON_OFFSET_FILL);
        for (const auto& b : transBatches_)
        {
            // Push coplanar translucent decals & character drop shadows slightly in front of ground depth
            // (replaces DS W-buffer +/-0xFF tolerance and prevents horizontal Z-fighting stripes!)
            glDepthFunc(GL_LEQUAL);
            if (b.depthEqual)
                glPolygonOffset(-2.5f, -12.0f);
            else
                glPolygonOffset(-2.0f, -8.0f);
            glDepthMask(b.transDepthWrite ? GL_TRUE : GL_FALSE);
            glStencilFunc(GL_NOTEQUAL, static_cast<GLint>(b.polyID), 0xFF);

            glm::mat4 proj = AdjustProjectionForWidescreen(b.projMatrix, b.isPerspective);
            glm::mat4 cd = b.isPerspective ? camDelta : identity;
            glUniformMatrix4fv(glGetUniformLocation(tp, "uCameraDelta"), 1, GL_FALSE, glm::value_ptr(cd));
            glUniformMatrix4fv(glGetUniformLocation(tp, "uProj"), 1, GL_FALSE, glm::value_ptr(proj));
            glUniform1i(glGetUniformLocation(tp, "uHasTex"), b.texId != 0 ? 1 : 0);
            glUniform1i(glGetUniformLocation(tp, "uTexReplaced"), b.texReplaced ? 1 : 0);
            glUniform2f(glGetUniformLocation(tp, "uTexSize"), static_cast<float>(b.texW), static_cast<float>(b.texH));
            glUniform1i(glGetUniformLocation(tp, "uWrapMode"), b.wrapMode);
            glUniform1i(glGetUniformLocation(tp, "uPolyMode"), b.polyMode);
            glUniform1i(glGetUniformLocation(tp, "uIsPerspective"), b.isPerspective ? 1 : 0);
            glUniform1i(glGetUniformLocation(tp, "uFogEnable"), b.fogEnable ? 1 : 0);
            glUniform1i(glGetUniformLocation(tp, "uUseWBuffer"), (b.isPerspective && b.wBuffer) ? 1 : 0);
            glUniform1f(glGetUniformLocation(tp, "uWBufferRange"), wBufferRange);
            glUniform1f(glGetUniformLocation(tp, "uDepthBias"), b.depthEqual ? 0.00030f : 0.00022f);

            if (b.texId)
            {
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, b.texId);
            }
            if (b.wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
            glDrawArrays(GL_TRIANGLES, b.firstVertex, b.vertexCount);
            if (b.wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        }

        glDisable(GL_POLYGON_OFFSET_FILL);
        glDisable(GL_STENCIL_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_DEPTH_CLAMP);
        glDepthFunc(GL_LEQUAL);
    }

    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void RemasterRenderer3D::Composite2DAnd3D(const melonDS::GPU& gpu, bool useFrontBuffer)
{
    int bufIdx = useFrontBuffer ? gpu.FrontBuffer : (gpu.FrontBuffer ^ 1);
    if (!gpu.Framebuffer[bufIdx][0] || !gpu.Framebuffer[bufIdx][1])
        return;

    // Upload both DS 2D layer buffers into screenInputTex_
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, screenInputTex_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256 * 3 + 1, 192,
                    GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, gpu.Framebuffer[bufIdx][0].get());
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 192, 256 * 3 + 1, 192,
                    GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, gpu.Framebuffer[bufIdx][1].get());

    bool is3DTop = (gpu.NDS.PowerControl9 & (1u << 15)) != 0;
    bool bg0Enabled3D = ((gpu.GPU2D_A.DispCnt & (1u << 3)) != 0) &&
                        ((gpu.GPU2D_A.DispCnt & (1u << 8)) != 0) &&
                        ((gpu.NDS.PowerControl9 & (1u << 3)) != 0);
    bool active3D = bg0Enabled3D && lastHad3DGeometry_;
    lastActive3D_ = active3D;
    if (!useFrontBuffer)
        recent3DTopMask_ = (recent3DTopMask_ << 1) | (is3DTop ? 1u : 0u);

    // Dual-screen 3D detection (e.g. Zelda PH title screen alternates 3D between Top & Bottom every frame!)
    // Count bit transitions across the last 6 frames:
    // - True alternating dual-screen 3D (010101 / 101010 / 001100) has >= 2 transitions!
    // - A one-time screen swap (e.g. opening/closing Zelda PH Interactive Map: 000111 / 111000)
    //   has only 1 transition -> NEVER freeze a screen mid-swap!
    uint32_t last6 = recent3DTopMask_ & 0x3Fu;
    uint32_t transBits = (last6 ^ (last6 >> 1)) & 0x1Fu;
    int transitions = 0;
    while (transBits) { transitions += static_cast<int>(transBits & 1u); transBits >>= 1; }
    bool isDual3D = (transitions >= 2 && active3D);
    bool autoMainIsTop = isDual3D ? true : is3DTop;

    bool mainIsTop = autoMainIsTop;
    if (config_.display.main3DScreen == 1) mainIsTop = true;
    else if (config_.display.main3DScreen == 2) mainIsTop = false;
    if (config_.display.swapScreens) mainIsTop = !mainIsTop;
    lastMainIsTop_ = mainIsTop;

    bool mainHas3D = active3D && (isDual3D || (mainIsTop == is3DTop));
    lastMainIsWidescreen3D_ = config_.display.widescreen3D && mainHas3D;

    auto screenHasVisibleContent = [&](int scrIdx) -> bool {
        const melonDS::u32* fb = gpu.Framebuffer[bufIdx][scrIdx].get();
        constexpr int stride = 256 * 3 + 1;
        for (int y = 4; y < 192; y += 4)
        {
            const melonDS::u32* row = fb + y * stride;
            uint32_t mb = row[256 * 3];
            uint32_t dispMode = (mb >> 16) & 0x3u;
            uint32_t bmode = (mb >> 14) & 0x3u;
            uint32_t evy = std::min<uint32_t>(mb & 0x1Fu, 16u);
            if (dispMode == 0 || (bmode == 2 && evy >= 16u))
                continue;
            if (bmode == 1 && evy >= 1u)
                return true;
            for (int x = 4; x < 256; x += 4)
            {
                uint32_t px = row[x];
                if ((px & 0x3Fu) > 1u || ((px >> 8) & 0x3Fu) > 1u || ((px >> 16) & 0x3Fu) > 1u)
                    return true;
            }
        }
        return false;
    };

    // Detect completely blank/black secondary screen (e.g. cutscenes where top screen is turned off
    // or solid black) so DisplayCompositor auto-hides the empty PiP card instead of covering "Skip >>"!
    {
        int subScr = mainIsTop ? 1 : 0;
        bool subIs3D = active3D && (isDual3D || (subScr == (is3DTop ? 0 : 1)));
        bool subHasContent = subIs3D || screenHasVisibleContent(subScr);
        if (subHasContent)
        {
            subBlankStreak_ = 0;
            subScreenBlank_ = false;
        }
        else if (useFrontBuffer)
        {
            subScreenBlank_ = true;
        }
        else
        {
            if (++subBlankStreak_ >= 3)
                subScreenBlank_ = true;
        }
        bothScreensBlank_ = !active3D && !subHasContent && !screenHasVisibleContent(mainIsTop ? 0 : 1);
    }

    // Detect cinematic solid black top letterbox bar on main 3D screen (e.g. Oshus cutscene / earthquake)
    // so DisplayCompositor nudges the top-right PiP below the letterbox bar and NEVER hides "Skip >>"!
    {
        bool topBar = false;
        if (mainHas3D)
        {
            int mainScr = mainIsTop ? 0 : 1;
            const melonDS::u32* fb = gpu.Framebuffer[bufIdx][mainScr].get();
            constexpr int stride = 256 * 3 + 1;
            bool allTopBlack = true;
            // Check 4 consecutive lines (y=2..5) so alternating Pause scanlines NEVER falsely match!
            for (int y = 2; y <= 5 && allTopBlack; ++y)
            {
                const melonDS::u32* row = fb + y * stride;
                uint32_t mb = row[256 * 3];
                if (((mb >> 16) & 0x3u) != 1u) { allTopBlack = false; break; }
                for (int x : {2, 32, 64, 96, 128})
                {
                    uint32_t v1 = row[x];
                    uint32_t v3 = row[512 + x];
                    uint32_t comp = (v3 >> 24) & 0xFu;
                    uint32_t rgbSum = (v1 & 0x3Fu) + ((v1 >> 8) & 0x3Fu) + ((v1 >> 16) & 0x3Fu);
                    if (comp <= 4u || rgbSum > 12u)
                    {
                        allTopBlack = false;
                        break;
                    }
                }
            }
            if (allTopBlack)
            {
                // Verify y=40 is active 3D (excludes full-screen black fades & iris transitions!)
                const melonDS::u32* midRow = fb + 40 * stride;
                uint32_t cL = (midRow[512 + 64] >> 24) & 0xFu;
                uint32_t cR = (midRow[512 + 128] >> 24) & 0xFu;
                topBar = (cL <= 4u || cR <= 4u);
            }
        }
        hasTopLetterbox_ = topBar;
    }

    float targetAspect = config_.display.widescreen3D
        ? (config_.display.autoWindowAspect ? windowAspect_ : config_.display.aspectRatio)
        : (4.0f / 3.0f);
    float aspectScale = std::max(1.0f, targetAspect / (4.0f / 3.0f));

    SaveGLStateAndResetFor3D();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    GLuint cp = shaders_.dsCompositeProg;
    glUseProgram(cp);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, screenInputTex_);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, lit3DTex_);
    glUniform1i(glGetUniformLocation(cp, "uScreenTex"), 0);
    glUniform1i(glGetUniformLocation(cp, "u3DTex"), 1);
    glUniform1f(glGetUniformLocation(cp, "uAspectScale"), aspectScale);
    glUniform1i(glGetUniformLocation(cp, "uHideHUD"), (freeCam_.enabled && freeCam_.hideHUD) ? 1 : 0);
    glUniform1i(glGetUniformLocation(cp, "uHas3DGeometry"), active3D ? 1 : 0);
    glUniform1i(glGetUniformLocation(cp, "uSmooth2D"), config_.graphics.texFilter != TexFilterMode::Nearest ? 1 : 0);

    glBindVertexArray(emptyVAO_);

    // In Dual-Screen 3D alternating mode:
    // ONLY update each screen on the frame when it owns the real 3D engine (30Hz HD per screen),
    // instead of overwriting it on odd frames with a stretched low-res 4:3 VRAM Display Capture!
    // This completely eliminates 30Hz wide<->narrow strobing and keeps BOTH screens crisp HD!
    bool updateTop = !isDual3D || is3DTop || useFrontBuffer;
    bool updateBot = !isDual3D || !is3DTop || useFrontBuffer;

    bool unifiedJoin = (config_.display.layout == ScreenLayoutMode::UnifiedDualScreen || config_.display.joinScreensWidescreen) &&
                       config_.display.widescreen3D;
    if (updateTop)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, topScreenFBO_);
        glViewport(0, 0, compTopW_, compTopH_);
        glUniform1i(glGetUniformLocation(cp, "uScreenSelect"), 0);
        glUniform1i(glGetUniformLocation(cp, "uIs3DScreen"), is3DTop ? 1 : 0);
        glUniform1i(glGetUniformLocation(cp, "uWidescreen"),
                    (config_.display.widescreen3D && is3DTop && (mainIsTop || unifiedJoin)) ? 1 : 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    if (updateBot)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, bottomScreenFBO_);
        glViewport(0, 0, compBotW_, compBotH_);
        glUniform1i(glGetUniformLocation(cp, "uScreenSelect"), 1);
        glUniform1i(glGetUniformLocation(cp, "uIs3DScreen"), is3DTop ? 0 : 1);
        glUniform1i(glGetUniformLocation(cp, "uWidescreen"),
                    (config_.display.widescreen3D && !is3DTop && (!mainIsTop || unifiedJoin)) ? 1 : 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

} // namespace reDS
