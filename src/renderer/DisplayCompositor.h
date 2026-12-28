#pragma once

#include <cstdint>
#include <vector>
#include <glm/glm.hpp>

#include "PlatformOGL.h"
#include "core/Config.h"

namespace reDS
{

class RemasterRenderer3D;

struct ScreenRect
{
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    bool Contains(float px, float py) const
    {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }
};

class DisplayCompositor
{
public:
    bool Initialize();
    void Shutdown();

    // Renders the active game screens into the viewport area (x, y, w, h in top-down window pixels)
    void RenderViewport(const RemasterRenderer3D& renderer,
                        const AppConfig& config,
                        bool is3DOnTop,
                        int windowW,
                        int windowH,
                        float areaX,
                        float areaY,
                        float areaW,
                        float areaH);

    // Converts window mouse position (top-down pixels) to DS touchscreen coordinates (0..255, 0..191)
    bool MapMouseToTouch(float mouseX, float mouseY, const AppConfig& config,
                         uint16_t& outTouchX, uint16_t& outTouchY) const;

    // Interactive dragging of the floating PiP subscreen card
    bool HitTestPiP(float mouseX, float mouseY) const;
    const ScreenRect& MainRect() const { return mainRect_; }
    const ScreenRect& PiPRect() const { return pipRect_; }
    const ScreenRect& ViewportRect() const { return viewportRect_; }

    // Readback of the active game viewport RGBA (for savestate thumbnails & MP4 clip export)
    bool ReadViewportRGBA(int windowH, std::vector<uint8_t>& outRGBA, int& outW, int& outH) const;

private:
    void DrawCard(GLuint texId,
                  const ScreenRect& rect,
                  int windowH,
                  const glm::vec4& uvRect,
                  float radiusPx,
                  float opacity,
                  float borderWidth,
                  const glm::vec4& borderColor);

    GLuint blitProg_ = 0;
    GLuint emptyVAO_ = 0;
    GLint locTex_ = -1;
    GLint locUVRect_ = -1;
    GLint locSizePx_ = -1;
    GLint locRadiusPx_ = -1;
    GLint locOpacity_ = -1;
    GLint locBorderWidth_ = -1;
    GLint locBorderColor_ = -1;

    ScreenRect viewportRect_{};
    ScreenRect mainRect_{};
    ScreenRect subRect_{};
    ScreenRect pipRect_{};
    bool bottomIsMain_ = false;
    bool pipVisible_ = false;
    bool pipIsBottom_ = false;
    bool lastWidescreen3D_ = false;
    float lastAspectScale_ = 1.0f;
};

} // namespace reDS
