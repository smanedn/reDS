#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "GPU3D.h"
#include "PlatformOGL.h"
#include "core/ClipRecorder.h"
#include "core/Config.h"
#include "renderer/ObjectTracker.h"
#include "renderer/ProceduralMeshes.h"
#include "renderer/RemasterShaders.h"

namespace reDS
{

class AssetManager;

class RemasterRenderer3D final : public melonDS::Renderer3D
{
public:
    static std::unique_ptr<RemasterRenderer3D> Create(AppConfig& config, AssetManager& assets);
    ~RemasterRenderer3D() override;

    // melonDS::Renderer3D interface
    void Reset(melonDS::GPU& gpu) override;
    void RenderFrame(melonDS::GPU& gpu) override;
    void Stop(const melonDS::GPU& gpu) override;
    melonDS::u32* GetLine(int line) override;
    void SetupAccelFrame() override;
    void PrepareCaptureFrame() override;
    void Blit(const melonDS::GPU& gpu) override;
    void BindOutputTexture(int buffer) override;

    // Re-render current frozen 3D frame live while paused (for Photo Mode / Lighting / Free Camera!)
    void ReRenderFrozenFrame(melonDS::GPU& gpu);

    // Output textures for DisplayCompositor
    GLuint GetTopScreenTexture() const { return topScreenTex_; }
    GLuint GetBottomScreenTexture() const { return bottomScreenTex_; }
    GLuint GetRaw3DTexture() const { return lit3DTex_; }
    int GetInternalWidth() const { return width3D_; }
    int GetInternalHeight() const { return height3D_; }
    bool Has3DGeometry() const { return lastActive3D_; }
    bool LastMainIsTop() const { return lastMainIsTop_; }
    bool IsMainScreenWidescreen3D() const { return lastMainIsWidescreen3D_; }
    bool IsSubScreenBlank() const { return subScreenBlank_; }
    bool HasTopLetterbox() const { return hasTopLetterbox_; }
    bool AreBothScreensBlank() const { return bothScreensBlank_; }

    // Free Camera control (used by Photo Mode & Clips Replay Studio)
    FreeCameraState& FreeCamera() { return freeCam_; }
    const FreeCameraState& FreeCamera() const { return freeCam_; }
    bool IsFreeCamActive() const { return freeCam_.enabled; }

    void SetViewportAspect(float aspect) { windowAspect_ = aspect; }
    float GetEffectiveAspect() const
    {
        if (!config_.display.widescreen3D) return 4.0f / 3.0f;
        float a = config_.display.autoWindowAspect ? windowAspect_ : config_.display.aspectRatio;
        return (a < 1.0f) ? 1.0f : (a > 3.5f ? 3.5f : a);
    }

    const std::string& LastShaderError() const { return shaderError_; }
    uint32_t LastPolyCount() const { return lastPolyCount_; }
    uint32_t LastBillboardCount() const { return lastBillboardCount_; }
    uint32_t LastNative3DRateHz() const { return lastNative3DRateHz_; }
    bool LastInterpActive() const { return lastInterpActive_; }
    int LastInterpMatchPercent() const { return lastInterpMatchPct_; }
    uint32_t LastTrackedObjectCount() const { return objectTracker_.TrackedObjectCount(); }
    uint32_t LastMatchedObjectCount() const { return objectTracker_.MatchedObjectCount(); }

private:
    RemasterRenderer3D(AppConfig& config, AssetManager& assets);
    bool InitializeGL();
    void DestroyGL();
    void EnsureTargets(int w, int h);

    struct DrawBatch
    {
        uint32_t firstVertex = 0;
        uint32_t vertexCount = 0;
        GLuint texId = 0;
        uint64_t texHash = 0;
        int texW = 1;
        int texH = 1;
        bool texReplaced = false;
        int wrapMode = 0;
        int polyMode = 0;
        bool translucent = false;
        bool isPerspective = true;
        bool fogEnable = false;
        bool wireframe = false;
        bool depthEqual = false;
        bool transDepthWrite = false;
        bool isDistant = false;
        bool castsShadow = true;
        bool wBuffer = false;
        uint8_t polyID = 0;
        glm::mat4 projMatrix{1.0f};
    };

    struct BillboardDraw
    {
        glm::mat4 modelView{1.0f};
        glm::mat4 projMatrix{1.0f};
        GLuint texId = 0;
        int texW = 1;
        int texH = 1;
        bool texReplaced = false;
        int wrapMode = 0;
        bool fogEnable = false;
        bool solidFoliage = false;
        BillboardStyle style = BillboardStyle::Bush;
    };

    struct CustomModelDraw
    {
        const CustomMeshGPU* mesh = nullptr;
        glm::mat4 modelView{1.0f};
        glm::mat4 projMatrix{1.0f};
        GLuint texId = 0;
        bool fogEnable = false;
    };

    void Execute3DPipeline(const melonDS::GPU& gpu, bool allowInterpolation);
    void Composite2DAnd3D(const melonDS::GPU& gpu, bool useFrontBuffer);
    glm::mat4 AdjustProjectionForWidescreen(const glm::mat4& origProj, bool isPerspective) const;
    glm::mat4 ComputeCameraDeltaMatrix() const;
    glm::vec3 ComputeSunDirection() const;

    AppConfig& config_;
    AssetManager& assets_;
    RemasterShaderSet shaders_{};
    ProceduralMeshes procMeshes_{};
    std::string shaderError_;

    FreeCameraState freeCam_{};
    float windowAspect_ = 16.0f / 9.0f;

    // Framebuffer sizes
    int width3D_ = 0;
    int height3D_ = 0;

    // Shadow Map (4096x4096 for crisp, stable wide 16:9 shadows)
    static constexpr int kShadowMapSize = 4096;
    GLuint shadowFBO_ = 0;
    GLuint shadowDepthTex_ = 0;

    // G-Buffer
    GLuint gbufferFBO_ = 0;
    GLuint gAlbedoTex_ = 0;
    GLuint gNormalTex_ = 0;
    GLuint gViewPosTex_ = 0;
    GLuint gMaterialTex_ = 0;
    GLuint gDepthTex_ = 0;

    // Ambient Occlusion + Bilateral Blur
    GLuint aoFBO_ = 0;
    GLuint aoTex_ = 0;
    GLuint aoBlurFBO_ = 0;
    GLuint aoBlurTex_ = 0;

    // Final Lit 3D Buffer
    GLuint lit3DFBO_ = 0;
    GLuint lit3DTex_ = 0;

    // DS 2D multi-layer input texture + final composited Top / Bottom screen textures
    GLuint screenInputTex_ = 0;
    GLuint topScreenFBO_ = 0;
    GLuint topScreenTex_ = 0;
    GLuint bottomScreenFBO_ = 0;
    GLuint bottomScreenTex_ = 0;
    int compTopW_ = 0, compTopH_ = 0;
    int compBotW_ = 0, compBotH_ = 0;

    // Dynamic geometry streaming VAO/VBO + empty fullscreen VAO
    GLuint dynVAO_ = 0;
    GLuint dynVBO_ = 0;
    size_t dynVBOCapacity_ = 0;
    GLuint emptyVAO_ = 0;

    // Reusable per-frame staging buffers
    std::vector<MeshVertexGPU> stagedVerts_;
    std::vector<DrawBatch> opaqueBatches_;
    std::vector<DrawBatch> transBatches_;
    std::vector<BillboardDraw> billboardDraws_;
    std::vector<CustomModelDraw> customModelDraws_;

    // Software fallback capture framebuffer for DS display capture / GetLine()
    std::array<melonDS::u32, 256 * 192> captureFB_{};
    GLuint captureDownscaleFBO_ = 0;
    GLuint captureDownscaleTex_ = 0;

    bool lastHad3DGeometry_ = false;
    bool lastActive3D_ = false;
    bool lastMainIsTop_ = true;
    bool lastMainIsWidescreen3D_ = false;
    bool subScreenBlank_ = false;
    bool hasTopLetterbox_ = false;
    bool bothScreensBlank_ = false;
    int subBlankStreak_ = 0;
    uint32_t recent3DTopMask_ = 0xFFFFFFFFu;
    uint32_t lastPolyCount_ = 0;
    uint32_t lastBillboardCount_ = 0;
    uint32_t lastNative3DRateHz_ = 60;
    bool lastInterpActive_ = false;
    int lastInterpMatchPct_ = 0;
    float smoothedShadowRadius_ = 0.0f;
    float smoothedShadowCenterY_ = 0.0f;
    bool hasSmoothedShadowCenterY_ = false;
    ObjectTracker objectTracker_{};
    glm::mat4 smoothedWorldToViewRot_{1.0f};
    bool hasSmoothedWorldRot_ = false;
    float smoothedFocusZ_ = 10.0f;
    uint64_t lastTrackedFrameIndex_ = 0;
    uint64_t renderTick_ = 0;
};

} // namespace reDS
