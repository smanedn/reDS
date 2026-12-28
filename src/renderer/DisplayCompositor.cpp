#include "renderer/DisplayCompositor.h"
#include "renderer/RemasterRenderer3D.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/type_ptr.hpp>

namespace reDS
{

namespace
{
const char* kQuadVS = R"(#version 430 core
out vec2 vUV;
void main()
{
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0,
                    (gl_VertexID == 2) ? 3.0 : -1.0);
    vUV = pos * 0.5 + 0.5;
    gl_Position = vec4(pos, 0.0, 1.0);
}
)";

const char* kCardFS = R"(#version 430 core
in vec2 vUV;
out vec4 oColor;

uniform sampler2D uTex;
uniform vec4 uUVRect;
uniform vec2 uSizePx;
uniform float uRadiusPx;
uniform float uOpacity;
uniform float uBorderWidth;
uniform vec4 uBorderColor;

float RoundedBoxSDF(vec2 p, vec2 b, float r)
{
    vec2 q = abs(p) - b + vec2(r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main()
{
    vec2 px = vUV * uSizePx;
    float d = RoundedBoxSDF(px - uSizePx * 0.5, uSizePx * 0.5, uRadiusPx);
    if (d > 0.5) discard;
    float alpha = 1.0 - smoothstep(-0.75, 0.75, d);
    vec2 suv = mix(uUVRect.xy, uUVRect.zw, vUV);
    vec4 col = texture(uTex, suv);
    if (uBorderWidth > 0.0)
    {
        float bMask = smoothstep(-uBorderWidth - 0.75, -uBorderWidth + 0.5, d);
        col.rgb = mix(col.rgb, uBorderColor.rgb, bMask * uBorderColor.a);
    }
    oColor = vec4(col.rgb, col.a * alpha * uOpacity);
}
)";

GLuint CompileProgramSimple(const char* vsSrc, const char* fsSrc)
{
    auto compile = [](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) { glDeleteShader(s); return 0; }
        return s;
    };
    GLuint vs = compile(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return p;
}

ScreenRect FitAspect(float ax, float ay, float aw, float ah, float aspect)
{
    float cur = aw / std::max(ah, 1.0f);
    ScreenRect r{};
    if (cur > aspect)
    {
        r.h = ah;
        r.w = ah * aspect;
        r.x = ax + (aw - r.w) * 0.5f;
        r.y = ay;
    }
    else
    {
        r.w = aw;
        r.h = aw / aspect;
        r.x = ax;
        r.y = ay + (ah - r.h) * 0.5f;
    }
    return r;
}
} // namespace

bool DisplayCompositor::Initialize()
{
    blitProg_ = CompileProgramSimple(kQuadVS, kCardFS);
    glGenVertexArrays(1, &emptyVAO_);
    if (blitProg_)
    {
        locTex_ = glGetUniformLocation(blitProg_, "uTex");
        locUVRect_ = glGetUniformLocation(blitProg_, "uUVRect");
        locSizePx_ = glGetUniformLocation(blitProg_, "uSizePx");
        locRadiusPx_ = glGetUniformLocation(blitProg_, "uRadiusPx");
        locOpacity_ = glGetUniformLocation(blitProg_, "uOpacity");
        locBorderWidth_ = glGetUniformLocation(blitProg_, "uBorderWidth");
        locBorderColor_ = glGetUniformLocation(blitProg_, "uBorderColor");
    }
    return blitProg_ != 0;
}

void DisplayCompositor::Shutdown()
{
    if (blitProg_) { glDeleteProgram(blitProg_); blitProg_ = 0; }
    if (emptyVAO_) { glDeleteVertexArrays(1, &emptyVAO_); emptyVAO_ = 0; }
}

void DisplayCompositor::DrawCard(GLuint texId,
                                 const ScreenRect& rect,
                                 int windowH,
                                 const glm::vec4& uvRect,
                                 float radiusPx,
                                 float opacity,
                                 float borderWidth,
                                 const glm::vec4& borderColor)
{
    if (!texId || rect.w <= 1.0f || rect.h <= 1.0f) return;

    int glX = static_cast<int>(std::lround(rect.x));
    int glY = windowH - static_cast<int>(std::lround(rect.y + rect.h));
    int glW = static_cast<int>(std::lround(rect.w));
    int glH = static_cast<int>(std::lround(rect.h));

    glViewport(glX, glY, glW, glH);
    glUseProgram(blitProg_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texId);
    glUniform1i(locTex_, 0);
    glUniform4fv(locUVRect_, 1, glm::value_ptr(uvRect));
    glUniform2f(locSizePx_, rect.w, rect.h);
    glUniform1f(locRadiusPx_, radiusPx);
    glUniform1f(locOpacity_, opacity);
    glUniform1f(locBorderWidth_, borderWidth);
    glUniform4fv(locBorderColor_, 1, glm::value_ptr(borderColor));

    glBindVertexArray(emptyVAO_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

void DisplayCompositor::RenderViewport(const RemasterRenderer3D& renderer,
                                       const AppConfig& config,
                                       bool is3DOnTop,
                                       int /*windowW*/,
                                       int windowH,
                                       float areaX,
                                       float areaY,
                                       float areaW,
                                       float areaH)
{
    viewportRect_ = {areaX, areaY, areaW, areaH};
    mainRect_ = {};
    subRect_ = {};
    pipRect_ = {};
    pipVisible_ = false;

    const auto& disp = config.display;

    // Use exact screen selection synchronized with RemasterRenderer3D's latest composited frame
    bool mainIsTop = renderer.LastMainIsTop();
    (void)is3DOnTop;

    bottomIsMain_ = !mainIsTop;
    GLuint mainTex = mainIsTop ? renderer.GetTopScreenTexture() : renderer.GetBottomScreenTexture();
    GLuint subTex = mainIsTop ? renderer.GetBottomScreenTexture() : renderer.GetTopScreenTexture();
    pipIsBottom_ = mainIsTop;

    float mainAspect = disp.widescreen3D
        ? (disp.autoWindowAspect ? (areaW / std::max(areaH, 1.0f)) : disp.aspectRatio)
        : (4.0f / 3.0f);
    mainAspect = std::clamp(mainAspect, 1.0f, 3.0f);

    bool mainIsWidescreen3D = renderer.IsMainScreenWidescreen3D() &&
                              (disp.layout == ScreenLayoutMode::WidescreenSingleWithPiP ||
                               disp.layout == ScreenLayoutMode::DualSideBySide ||
                               disp.layout == ScreenLayoutMode::HybridLargeMain);
    lastWidescreen3D_ = mainIsWidescreen3D;
    lastAspectScale_ = mainIsWidescreen3D ? std::max(1.0f, mainAspect / (4.0f / 3.0f)) : 1.0f;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glm::vec4 fullUV(0.0f, 0.0f, 1.0f, 1.0f);
    glm::vec4 pipUV = disp.pipCropEnabled
        ? glm::vec4(disp.pipCropMinX, 1.0f - disp.pipCropMaxY, disp.pipCropMaxX, 1.0f - disp.pipCropMinY)
        : fullUV;

    switch (disp.layout)
    {
    case ScreenLayoutMode::WidescreenSingleWithPiP:
    {
        // Smart 2D Menu Mode: when there is no 3D perspective geometry (e.g. boot/file select/2D menus),
        // present clean unstretched 4:3 dual-screen side-by-side so touchscreen menus aren't distorted or hidden!
        if (!renderer.Has3DGeometry())
        {
            float gap = 14.0f;
            float halfW = (areaW - gap) * 0.5f;
            ScreenRect topR = FitAspect(areaX, areaY, halfW, areaH, 4.0f / 3.0f);
            ScreenRect botR = FitAspect(areaX + halfW + gap, areaY, halfW, areaH, 4.0f / 3.0f);
            mainRect_ = mainIsTop ? topR : botR;
            subRect_ = mainIsTop ? botR : topR;
            bottomIsMain_ = !mainIsTop;
            bool blankBoth = renderer.AreBothScreensBlank();
            float bTop = blankBoth ? 0.0f : 1.5f;
            float bBot = blankBoth ? 0.0f : 1.5f;
            DrawCard(renderer.GetTopScreenTexture(), topR, windowH, fullUV, blankBoth ? 0.0f : 10.0f, 1.0f, bTop, glm::vec4(1, 1, 1, 0.25f));
            DrawCard(renderer.GetBottomScreenTexture(), botR, windowH, fullUV, blankBoth ? 0.0f : 10.0f, 1.0f, bBot, glm::vec4(1, 1, 1, 0.35f));
            break;
        }

        // Smart Interactive 2D Main + 3D Sub Mode (e.g. Zelda PH Map Drawing Mode where Bottom=2D Map, Top=3D Link!):
        // Keep the interactive 2D touchscreen huge, unstretched 4:3 (1:1 exact stylus drawing!) and dock the
        // 3D subscreen cleanly beside it with ZERO overlap!
        if (!mainIsWidescreen3D && disp.widescreen3D)
        {
            bool showSub = disp.showPiP && !renderer.IsSubScreenBlank() &&
                           !(renderer.FreeCamera().enabled && renderer.FreeCamera().hideHUD);
            if (showSub)
            {
                float gap = 14.0f;
                float idealMainW = std::min(areaH * (4.0f / 3.0f), areaW * 0.74f);
                float sideW = std::clamp(areaW - idealMainW - gap, areaW * 0.20f, areaW * 0.34f);
                float mainW = std::max(1.0f, areaW - sideW - gap);
                mainRect_ = FitAspect(areaX, areaY, mainW, areaH, 4.0f / 3.0f);
                ScreenRect sideR = FitAspect(areaX + mainW + gap, areaY, sideW, areaH, 4.0f / 3.0f);
                // Center the [Main + gap + Side] composition cleanly inside the viewport
                float totalW = mainRect_.w + gap + sideR.w;
                float startX = areaX + (areaW - totalW) * 0.5f;
                mainRect_.x = startX;
                sideR.x = startX + mainRect_.w + gap;
                sideR.y = mainRect_.y + 12.0f;
                subRect_ = sideR;
                pipRect_ = sideR;
                pipVisible_ = true;

                DrawCard(mainTex, mainRect_, windowH, fullUV, 6.0f, 1.0f, 1.5f, glm::vec4(1, 1, 1, 0.25f));
                DrawCard(subTex, sideR, windowH, fullUV, disp.pipCornerRadius,
                         disp.pipOpacity, 2.0f, glm::vec4(0.95f, 0.96f, 0.99f, 0.85f));
            }
            else
            {
                mainRect_ = FitAspect(areaX, areaY, areaW, areaH, 4.0f / 3.0f);
                DrawCard(mainTex, mainRect_, windowH, fullUV, 0.0f, 1.0f, 0.0f, glm::vec4(0.0f));
            }
            break;
        }

        mainRect_ = FitAspect(areaX, areaY, areaW, areaH, mainAspect);
        DrawCard(mainTex, mainRect_, windowH, fullUV, 0.0f, 1.0f, 0.0f, glm::vec4(0.0f));

        if (disp.showPiP && !renderer.IsSubScreenBlank() &&
            !(renderer.FreeCamera().enabled && renderer.FreeCamera().hideHUD))
        {
            float cropW = std::max(0.1f, disp.pipCropMaxX - disp.pipCropMinX);
            float cropH = std::max(0.1f, disp.pipCropMaxY - disp.pipCropMinY);
            float pipAspect = (4.0f / 3.0f) * (disp.pipCropEnabled ? (cropW / cropH) : 1.0f);

            float pw = mainRect_.w * std::clamp(disp.pipWidth, 0.10f, 0.50f);
            float ph = pw / pipAspect;
            float effectivePipY = disp.pipY;
            // During in-game cutscenes with a top black letterbox bar, nudge top-corner PiP below the bar
            // so "Skip >>" is NEVER obscured by the minimap!
            if (renderer.HasTopLetterbox() && effectivePipY < 0.145f)
                effectivePipY = 0.145f;
            float px = mainRect_.x + disp.pipX * (mainRect_.w - pw);
            float py = mainRect_.y + effectivePipY * (mainRect_.h - ph);

            pipRect_ = {px, py, pw, ph};
            subRect_ = pipRect_;
            pipVisible_ = true;

            // Subtle crisp border just like the Phantom Hourglass map overlay in the reDS video!
            DrawCard(subTex, pipRect_, windowH, pipUV, disp.pipCornerRadius,
                     disp.pipOpacity, 2.5f, glm::vec4(0.95f, 0.96f, 0.99f, 0.85f));
        }
        break;
    }

    case ScreenLayoutMode::UnifiedDualScreen:
    {
        // Profile Scene Joiner: stitch Top + Bottom seamlessly into ONE panoramic widescreen 16:9 scene
        // with aspect-preserving vertical crops & hinge gap compensation (zero squashing!)
        float unifiedAspect = disp.widescreen3D ? mainAspect : (256.0f / 384.0f);
        ScreenRect box = FitAspect(areaX, areaY, areaW, areaH, unifiedAspect);
        float topWeight = disp.widescreen3D ? std::clamp(disp.joinTopWeight, 0.20f, 0.80f) : 0.50f;
        float topH = box.h * topWeight;
        float botH = box.h - topH;
        ScreenRect topR{box.x, box.y, box.w, topH};
        ScreenRect botR{box.x, box.y + topH, box.w, botH};
        mainRect_ = mainIsTop ? topR : botR;
        subRect_ = mainIsTop ? botR : topR;

        if (disp.widescreen3D)
        {
            float fullSingleH = box.w / mainAspect;
            float topCropFrac = std::clamp(topH / std::max(fullSingleH, 1.0f), 0.25f, 1.0f);
            float botCropFrac = std::clamp(botH / std::max(fullSingleH, 1.0f), 0.25f, 1.0f);
            float gap = std::clamp(disp.joinSeamGap, 0.0f, 0.25f);

            // GL v=0 is bottom, v=1 is top
            float topV0 = std::clamp(gap, 0.0f, 1.0f - topCropFrac);
            float topV1 = std::min(1.0f, topV0 + topCropFrac);
            float botV1 = std::clamp(1.0f - gap, botCropFrac, 1.0f);
            float botV0 = std::max(0.0f, botV1 - botCropFrac);

            glm::vec4 topUV(0.0f, topV0, 1.0f, topV1);
            glm::vec4 botUV(0.0f, botV0, 1.0f, botV1);
            DrawCard(renderer.GetTopScreenTexture(), topR, windowH, topUV, 0.0f, 1.0f, 0.0f, glm::vec4(0.0f));
            DrawCard(renderer.GetBottomScreenTexture(), botR, windowH, botUV, 0.0f, 1.0f, 0.0f, glm::vec4(0.0f));
            if (disp.joinBlendSeam)
            {
                // Subtle translucent feather across seam boundary
                ScreenRect seamR{box.x, box.y + topH - 6.0f, box.w, 12.0f};
                glm::vec4 seamUV(0.0f, std::max(0.0f, botV1 - 0.03f), 1.0f, botV1);
                DrawCard(renderer.GetBottomScreenTexture(), seamR, windowH, seamUV, 0.0f, 0.35f, 0.0f, glm::vec4(0.0f));
            }
        }
        else
        {
            DrawCard(renderer.GetTopScreenTexture(), topR, windowH, fullUV, 0.0f, 1.0f, 0.0f, glm::vec4(0.0f));
            DrawCard(renderer.GetBottomScreenTexture(), botR, windowH, fullUV, 0.0f, 1.0f, 0.0f, glm::vec4(0.0f));
        }
        break;
    }

    case ScreenLayoutMode::DualSideBySide:
    {
        float gap = 12.0f;
        float halfW = (areaW - gap) * 0.5f;
        ScreenRect leftR = FitAspect(areaX, areaY, halfW, areaH, disp.widescreen3D ? mainAspect : (4.0f / 3.0f));
        ScreenRect rightR = FitAspect(areaX + halfW + gap, areaY, halfW, areaH, 4.0f / 3.0f);
        mainRect_ = leftR;
        subRect_ = rightR;
        DrawCard(mainTex, leftR, windowH, fullUV, 8.0f, 1.0f, 1.5f, glm::vec4(1, 1, 1, 0.25f));
        DrawCard(subTex, rightR, windowH, fullUV, 8.0f, 1.0f, 1.5f, glm::vec4(1, 1, 1, 0.25f));
        break;
    }

    case ScreenLayoutMode::DualStacked:
    {
        float gap = 6.0f;
        float halfH = (areaH - gap) * 0.5f;
        ScreenRect topR = FitAspect(areaX, areaY, areaW, halfH, 4.0f / 3.0f);
        ScreenRect botR = FitAspect(areaX, areaY + halfH + gap, areaW, halfH, 4.0f / 3.0f);
        mainRect_ = mainIsTop ? topR : botR;
        subRect_ = mainIsTop ? botR : topR;
        DrawCard(renderer.GetTopScreenTexture(), topR, windowH, fullUV, 6.0f, 1.0f, 1.0f, glm::vec4(1, 1, 1, 0.2f));
        DrawCard(renderer.GetBottomScreenTexture(), botR, windowH, fullUV, 6.0f, 1.0f, 1.0f, glm::vec4(1, 1, 1, 0.2f));
        break;
    }

    case ScreenLayoutMode::HybridLargeMain:
    {
        float gap = 12.0f;
        float mainW = areaW * 0.72f;
        float sideW = areaW - mainW - gap;
        mainRect_ = FitAspect(areaX, areaY, mainW, areaH, mainAspect);
        subRect_ = FitAspect(areaX + mainW + gap, areaY, sideW, areaH, 4.0f / 3.0f);
        DrawCard(mainTex, mainRect_, windowH, fullUV, 10.0f, 1.0f, 1.5f, glm::vec4(1, 1, 1, 0.25f));
        DrawCard(subTex, subRect_, windowH, pipUV, 10.0f, 1.0f, 1.5f, glm::vec4(1, 1, 1, 0.35f));
        break;
    }
    }

    glDisable(GL_BLEND);
}

bool DisplayCompositor::HitTestPiP(float mouseX, float mouseY) const
{
    return pipVisible_ && pipRect_.Contains(mouseX, mouseY);
}

bool DisplayCompositor::MapMouseToTouch(float mouseX, float mouseY, const AppConfig& config,
                                        uint16_t& outTouchX, uint16_t& outTouchY) const
{
    const ScreenRect* touchRect = bottomIsMain_ ? &mainRect_ : &subRect_;
    if (touchRect->w <= 1.0f || touchRect->h <= 1.0f || !touchRect->Contains(mouseX, mouseY))
        return false;

    float nx = (mouseX - touchRect->x) / touchRect->w;
    float ny = (mouseY - touchRect->y) / touchRect->h;

    if (bottomIsMain_ && lastWidescreen3D_ && lastAspectScale_ > 1.01f)
    {
        // Exact inverse of DSCompositeFS centered 4:3 HUD mapping inside 16:9 widescreen 3D!
        // Clicking any 2D HUD button (Menu, items, dialogue) hits the exact DS pixel; wings clamp cleanly to 0/255.
        nx = std::clamp((nx - 0.5f) * lastAspectScale_ + 0.5f, 0.0f, 1.0f);
    }
    else if (!bottomIsMain_ && config.display.layout == ScreenLayoutMode::UnifiedDualScreen && config.display.widescreen3D)
    {
        float mainAspect = config.display.autoWindowAspect
            ? (viewportRect_.w / std::max(viewportRect_.h, 1.0f))
            : config.display.aspectRatio;
        float fullSingleH = touchRect->w / std::max(mainAspect, 1.0f);
        float botCropFrac = std::clamp(touchRect->h / std::max(fullSingleH, 1.0f), 0.25f, 1.0f);
        float gap = std::clamp(config.display.joinSeamGap, 0.0f, 0.25f);
        ny = std::clamp(gap + ny * botCropFrac, 0.0f, 1.0f);
    }
    else if (!bottomIsMain_ && config.display.pipCropEnabled &&
             (config.display.layout == ScreenLayoutMode::WidescreenSingleWithPiP ||
              config.display.layout == ScreenLayoutMode::HybridLargeMain))
    {
        nx = config.display.pipCropMinX + nx * (config.display.pipCropMaxX - config.display.pipCropMinX);
        ny = config.display.pipCropMinY + ny * (config.display.pipCropMaxY - config.display.pipCropMinY);
    }

    outTouchX = static_cast<uint16_t>(std::clamp(nx * 255.0f, 0.0f, 255.0f));
    outTouchY = static_cast<uint16_t>(std::clamp(ny * 191.0f, 0.0f, 191.0f));
    return true;
}

bool DisplayCompositor::ReadViewportRGBA(int windowH, std::vector<uint8_t>& outRGBA, int& outW, int& outH) const
{
    int x = static_cast<int>(std::lround(mainRect_.x));
    int y = windowH - static_cast<int>(std::lround(mainRect_.y + mainRect_.h));
    int w = static_cast<int>(std::lround(mainRect_.w));
    int h = static_cast<int>(std::lround(mainRect_.h));
    if (w <= 4 || h <= 4) return false;

    outW = w;
    outH = h;
    outRGBA.resize(static_cast<size_t>(w) * h * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(x, std::max(0, y), w, h, GL_RGBA, GL_UNSIGNED_BYTE, outRGBA.data());
    return true;
}

} // namespace reDS
