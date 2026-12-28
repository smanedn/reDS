#pragma once

#include <string>
#include "PlatformOGL.h"

namespace reDS
{

struct RemasterShaderSet
{
    struct ShadowLocs
    {
        GLint uLightVP = -1;
        GLint uModelView = -1;
        GLint uTex = -1;
        GLint uHasTex = -1;
        GLint uTexReplaced = -1;
        GLint uAlphaRef = -1;
        GLint uTexSize = -1;
        GLint uWrapMode = -1;
    };

    struct GBufferLocs
    {
        GLint uModelView = -1;
        GLint uCameraDelta = -1;
        GLint uProj = -1;
        GLint uTex = -1;
        GLint uHasTex = -1;
        GLint uTexReplaced = -1;
        GLint uTexFilter = -1;
        GLint uTexSize = -1;
        GLint uWrapMode = -1;
        GLint uPolyMode = -1;
        GLint uHighlightMode = -1;
        GLint uToonTable = -1;
        GLint uAlphaTestEnable = -1;
        GLint uAlphaRef = -1;
        GLint uIsPerspective = -1;
        GLint uFogEnable = -1;
        GLint uIsBillboard = -1;
        GLint uUseWBuffer = -1;
        GLint uWBufferRange = -1;
        GLint uDepthBias = -1;
        GLint uTessLevel = -1;
        GLint uSmoothStrength = -1;
        GLint uMaxSmoothDisp = -1;
    };

    struct TransLocs
    {
        GLint uModelView = -1;
        GLint uCameraDelta = -1;
        GLint uProj = -1;
        GLint uTex = -1;
        GLint uHasTex = -1;
        GLint uTexReplaced = -1;
        GLint uTexFilter = -1;
        GLint uTexSize = -1;
        GLint uWrapMode = -1;
        GLint uPolyMode = -1;
        GLint uHighlightMode = -1;
        GLint uToonTable = -1;
        GLint uAlphaTestEnable = -1;
        GLint uAlphaRef = -1;
        GLint uIsPerspective = -1;
        GLint uFogEnable = -1;
        GLint uUseWBuffer = -1;
        GLint uWBufferRange = -1;
        GLint uDepthBias = -1;
        GLint uFogEnableGlobal = -1;
        GLint uFogColor = -1;
        GLint uFogStart = -1;
        GLint uFogEnd = -1;
        GLint uSaturation = -1;
        GLint uContrast = -1;
        GLint uBrightness = -1;
    };

    struct AOLocs
    {
        GLint uNormalTex = -1;
        GLint uViewPosTex = -1;
        GLint uAOMode = -1;
        GLint uAODistance = -1;
        GLint uAOIntensity = -1;
        GLint uSkyCutoffZ = -1;
        GLint uFocusZ = -1;
        GLint uScreenSize = -1;
    };

    struct AOBlurLocs
    {
        GLint uAOTex = -1;
        GLint uViewPosTex = -1;
        GLint uFocusZ = -1;
        GLint uTexelSize = -1;
    };

    struct LightingLocs
    {
        GLint uAlbedoTex = -1;
        GLint uNormalTex = -1;
        GLint uViewPosTex = -1;
        GLint uMaterialTex = -1;
        GLint uAOTex = -1;
        GLint uShadowMap = -1;
        GLint uLightVP = -1;
        GLint uInvCameraDelta = -1;
        GLint uSunShadows = -1;
        GLint uSunDir = -1;
        GLint uWorldUp = -1;
        GLint uShadowIntensity = -1;
        GLint uShadowBias = -1;
        GLint uShadowRadius = -1;
        GLint uShadowCenter = -1;
        GLint uSkyCutoffZ = -1;
        GLint uRimLight = -1;
        GLint uRimIntensity = -1;
        GLint uRimPower = -1;
        GLint uRimColor = -1;
        GLint uBloomEnabled = -1;
        GLint uBloomIntensity = -1;
        GLint uBloomThreshold = -1;
        GLint uSaturation = -1;
        GLint uContrast = -1;
        GLint uBrightness = -1;
        GLint uVertexAO = -1;
        GLint uVertexAOIntensity = -1;
        GLint uFogEnableGlobal = -1;
        GLint uFogColor = -1;
        GLint uFogStart = -1;
        GLint uFogEnd = -1;
        GLint uTexelSize = -1;
    };

    struct DSCompLocs
    {
        GLint uScreenTex = -1;
        GLint u3DTex = -1;
        GLint uAspectScale = -1;
        GLint uHideHUD = -1;
        GLint uHas3DGeometry = -1;
        GLint uSmooth2D = -1;
        GLint uScreenSelect = -1;
        GLint uIs3DScreen = -1;
        GLint uWidescreen = -1;
    };

    GLuint shadowProg = 0;
    GLuint gbufferProg = 0;
    GLuint gbufferTessProg = 0;
    GLuint transForwardProg = 0;
    GLuint aoProg = 0;
    GLuint aoBlurProg = 0;
    GLuint lightingProg = 0;
    GLuint dsCompositeProg = 0;
    GLuint displayBlitProg = 0;

    ShadowLocs shadowLoc{};
    GBufferLocs gbufferLoc{};
    GBufferLocs gbufferTessLoc{};
    TransLocs transLoc{};
    AOLocs aoLoc{};
    AOBlurLocs aoBlurLoc{};
    LightingLocs lightingLoc{};
    DSCompLocs dsCompLoc{};

    bool CompileAll(std::string& outError);
    void DestroyAll();
};

} // namespace reDS
