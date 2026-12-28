#include "renderer/RemasterShaders.h"

#include <cstdio>
#include <vector>

namespace reDS
{

namespace
{
GLuint CompileStage(GLenum type, const char* src, const char* name, std::string& err)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        GLint len = 0;
        glGetShaderiv(s, GL_INFO_LOG_LENGTH, &len);
        std::string log(len > 0 ? len : 1, '\0');
        glGetShaderInfoLog(s, len, nullptr, log.data());
        err += std::string("[Shader ") + name + "]: " + log + "\n";
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint LinkProgram(const std::vector<GLuint>& stages, const char* name, std::string& err)
{
    GLuint p = glCreateProgram();
    for (GLuint s : stages) glAttachShader(p, s);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    for (GLuint s : stages) glDeleteShader(s);
    if (!ok)
    {
        GLint len = 0;
        glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
        std::string log(len > 0 ? len : 1, '\0');
        glGetProgramInfoLog(p, len, nullptr, log.data());
        err += std::string("[Link ") + name + "]: " + log + "\n";
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

// =============================================================================
// 1. Directional Sun Shadow Map Pass
// =============================================================================
const char* kShadowVS = R"(#version 430 core
layout(location = 0) in vec3 aViewPos;
layout(location = 1) in vec3 aViewNormal;
layout(location = 2) in vec2 aTexCoord;
layout(location = 3) in vec4 aColor;

uniform mat4 uLightVP;
uniform mat4 uModelView; // Identity for raw DS view-space verts, or instance transform for billboards/custom meshes

out vec2 vUV;

void main()
{
    vec4 wp = uModelView * vec4(aViewPos, 1.0);
    gl_Position = uLightVP * wp;
    vUV = aTexCoord;
}
)";

const char* kShadowFS = R"(#version 430 core
in vec2 vUV;
uniform sampler2D uTex;
uniform int uHasTex;
uniform int uTexReplaced;
uniform float uAlphaRef;
uniform vec2 uTexSize;
uniform int uWrapMode;

int TexcoordWrapShadow(int c, int maxc, int mode)
{
    if ((mode & 1) != 0)
    {
        if ((mode & 4) != 0 && (c & maxc) != 0)
            return (maxc - 1) - (c & (maxc - 1));
        else
            return (c & (maxc - 1));
    }
    else
        return clamp(c, 0, maxc - 1);
}

vec4 FetchDSTexelShadow(ivec2 coord)
{
    ivec2 sz = max(ivec2(uTexSize + 0.5), ivec2(1));
    int sx = TexcoordWrapShadow(coord.x, sz.x, uWrapMode);
    int sy = TexcoordWrapShadow(coord.y, sz.y, uWrapMode >> 1);
    return texelFetch(uTex, ivec2(sx, sy), 0);
}

vec2 ApplyDSWrapShadow(vec2 uv)
{
    bool repS = (uWrapMode & 1) != 0;
    bool repT = (uWrapMode & 2) != 0;
    bool flpS = (uWrapMode & 4) != 0;
    bool flpT = (uWrapMode & 8) != 0;
    vec2 halfPx = 0.5 / max(uTexSize, vec2(1.0));
    if (repS)
    {
        if (flpS) { float m = mod(uv.x, 2.0); uv.x = (m >= 1.0) ? (2.0 - m) : m; uv.x = clamp(uv.x, halfPx.x, 1.0 - halfPx.x); }
        else uv.x = fract(uv.x);
    }
    else uv.x = clamp(uv.x, halfPx.x, 1.0 - halfPx.x);
    if (repT)
    {
        if (flpT) { float m = mod(uv.y, 2.0); uv.y = (m >= 1.0) ? (2.0 - m) : m; uv.y = clamp(uv.y, halfPx.y, 1.0 - halfPx.y); }
        else uv.y = fract(uv.y);
    }
    else uv.y = clamp(uv.y, halfPx.y, 1.0 - halfPx.y);
    return uv;
}

void main()
{
    if (uHasTex != 0)
    {
        float a = (uTexReplaced != 0)
            ? textureLod(uTex, ApplyDSWrapShadow(vUV), 0.0).a
            : FetchDSTexelShadow(ivec2(floor(vUV * uTexSize))).a;
        if (a <= max(uAlphaRef, 0.05)) discard;
    }
}
)";

// =============================================================================
// 2. Main 3D G-Buffer Pass (Standard + PN-Triangles / Phong Tessellation!)
// =============================================================================
const char* kGBufferVS = R"(#version 430 core
layout(location = 0) in vec3 aViewPos;
layout(location = 1) in vec3 aViewNormal;
layout(location = 2) in vec2 aTexCoord;
layout(location = 3) in vec4 aColor;
layout(location = 4) in float aVertexAO;

uniform mat4 uModelView;
uniform mat4 uCameraDelta;
uniform mat4 uProj;

out vec3 vViewPos;
out vec3 vViewNormal;
out vec2 vUV;
out vec4 vColor;
out float vVertexAO;

void main()
{
    vec4 vp = uCameraDelta * (uModelView * vec4(aViewPos, 1.0));
    mat3 nMat = mat3(uCameraDelta) * mat3(uModelView);
    vViewPos = vp.xyz;
    vec3 n = nMat * aViewNormal;
    vViewNormal = (length(n) > 1e-5) ? normalize(n) : vec3(0.0, 0.0, 1.0);
    vUV = aTexCoord;
    vColor = aColor;
    vVertexAO = aVertexAO;
    gl_Position = uProj * vp;
}
)";

// Tessellation Vertex Shader (passes view-space vertices + smooth-pin flag encoded in normal length!)
const char* kGBufferTessVS = R"(#version 430 core
layout(location = 0) in vec3 aViewPos;
layout(location = 1) in vec3 aViewNormal;
layout(location = 2) in vec2 aTexCoord;
layout(location = 3) in vec4 aColor;
layout(location = 4) in float aVertexAO;

uniform mat4 uModelView;
uniform mat4 uCameraDelta;

out vec3 tcPos;
out vec3 tcNormal;
out vec2 tcUV;
out vec4 tcColor;
out float tcAO;

void main()
{
    vec4 vp = uCameraDelta * (uModelView * vec4(aViewPos, 1.0));
    mat3 nMat = mat3(uCameraDelta) * mat3(uModelView);
    float pinScale = (length(aViewNormal) < 0.6) ? 0.25 : 1.0;
    tcPos = vp.xyz;
    vec3 n = nMat * aViewNormal;
    tcNormal = ((length(n) > 1e-5) ? normalize(n) : vec3(0.0, 0.0, 1.0)) * pinScale;
    tcUV = aTexCoord;
    tcColor = aColor;
    tcAO = aVertexAO;
}
)";

// Phong Tessellation Control Shader (smooths jagged low-poly DS geometry up to 16x!)
const char* kGBufferTCS = R"(#version 430 core
layout(vertices = 3) out;

in vec3 tcPos[];
in vec3 tcNormal[];
in vec2 tcUV[];
in vec4 tcColor[];
in float tcAO[];

out vec3 tePos[];
out vec3 teNormal[];
out vec2 teUV[];
out vec4 teColor[];
out float teAO[];

uniform float uTessLevel;

void main()
{
    tePos[gl_InvocationID] = tcPos[gl_InvocationID];
    teNormal[gl_InvocationID] = tcNormal[gl_InvocationID];
    teUV[gl_InvocationID] = tcUV[gl_InvocationID];
    teColor[gl_InvocationID] = tcColor[gl_InvocationID];
    teAO[gl_InvocationID] = tcAO[gl_InvocationID];

    if (gl_InvocationID == 0)
    {
        // Edge-symmetric distance-adaptive tessellation: each outer edge level depends ONLY on its own
        // two endpoints so adjacent triangles ALWAYS agree on edge subdivision (zero T-junction cracks!).
        float d0 = length(0.5 * (tcPos[1] + tcPos[2]));
        float d1 = length(0.5 * (tcPos[2] + tcPos[0]));
        float d2 = length(0.5 * (tcPos[0] + tcPos[1]));
        float e0 = clamp(uTessLevel * clamp(4.5 / max(d0, 0.6), 0.35, 1.0), 1.0, uTessLevel);
        float e1 = clamp(uTessLevel * clamp(4.5 / max(d1, 0.6), 0.35, 1.0), 1.0, uTessLevel);
        float e2 = clamp(uTessLevel * clamp(4.5 / max(d2, 0.6), 0.35, 1.0), 1.0, uTessLevel);
        gl_TessLevelOuter[0] = e0;
        gl_TessLevelOuter[1] = e1;
        gl_TessLevelOuter[2] = e2;
        gl_TessLevelInner[0] = (e0 + e1 + e2) * (1.0 / 3.0);
    }
}
)";

// Phong Tessellation Evaluation Shader
const char* kGBufferTES = R"(#version 430 core
layout(triangles, fractional_even_spacing, ccw) in;

in vec3 tePos[];
in vec3 teNormal[];
in vec2 teUV[];
in vec4 teColor[];
in float teAO[];

out vec3 vViewPos;
out vec3 vViewNormal;
out vec2 vUV;
out vec4 vColor;
out float vVertexAO;

uniform mat4 uProj;
uniform float uSmoothStrength;
uniform float uMaxSmoothDisp;

vec3 ProjectOntoPlane(vec3 p, vec3 planePt, vec3 planeNormal)
{
    return p - dot(p - planePt, planeNormal) * planeNormal;
}

vec3 ClampDisp(vec3 d, float maxD)
{
    float l = length(d);
    return (l > maxD && l > 1e-6) ? (d * (maxD / l)) : d;
}

void main()
{
    float u = gl_TessCoord.x;
    float v = gl_TessCoord.y;
    float w = gl_TessCoord.z;

    vec3 pLinear = u * tePos[0] + v * tePos[1] + w * tePos[2];

    // Watertight Phong displacement: each vertex's tangent-plane contribution depends ONLY on
    // its own (pos, normal, pinFlag) — ZERO dependence on the opposite vertex of the triangle!
    // Pinned sharp-crease / open-boundary vertices (length < 0.6) contribute 0 displacement.
    float w0 = step(0.6, length(teNormal[0]));
    float w1 = step(0.6, length(teNormal[1]));
    float w2 = step(0.6, length(teNormal[2]));

    vec3 n0 = normalize(teNormal[0]);
    vec3 n1 = normalize(teNormal[1]);
    vec3 n2 = normalize(teNormal[2]);

    float maxDisp = max(uMaxSmoothDisp, 0.022);
    vec3 d0 = w0 * ClampDisp(ProjectOntoPlane(pLinear, tePos[0], n0) - pLinear, min(length(pLinear - tePos[0]) * 0.14, maxDisp));
    vec3 d1 = w1 * ClampDisp(ProjectOntoPlane(pLinear, tePos[1], n1) - pLinear, min(length(pLinear - tePos[1]) * 0.14, maxDisp));
    vec3 d2 = w2 * ClampDisp(ProjectOntoPlane(pLinear, tePos[2], n2) - pLinear, min(length(pLinear - tePos[2]) * 0.14, maxDisp));

    vec3 disp = u * d0 + v * d1 + w * d2;
    vec3 finalPos = pLinear + disp * uSmoothStrength;
    vec3 finalNorm = normalize(u * n0 + v * n1 + w * n2);

    vViewPos = finalPos;
    vViewNormal = finalNorm;
    vUV = u * teUV[0] + v * teUV[1] + w * teUV[2];
    vColor = u * teColor[0] + v * teColor[1] + w * teColor[2];
    vVertexAO = u * teAO[0] + v * teAO[1] + w * teAO[2];
    gl_Position = uProj * vec4(finalPos, 1.0);
}
)";

// G-Buffer Fragment Shader (supports DS tex wrap/flip, Nearest/Bilinear/xBRZ-edge/Lanczos filtering, MRT output)
const char* kGBufferFS = R"(#version 430 core
in vec3 vViewPos;
in vec3 vViewNormal;
in vec2 vUV;
in vec4 vColor;
in float vVertexAO;

layout(location = 0) out vec4 oAlbedo;
layout(location = 1) out vec4 oNormal;
layout(location = 2) out vec4 oViewPos;
layout(location = 3) out vec4 oMaterial;

uniform sampler2D uTex;
uniform int uHasTex;
uniform int uTexReplaced;
uniform int uTexFilter;      // 0=Nearest, 1=Bilinear, 2=xBRZ-Edge, 3=Lanczos
uniform vec2 uTexSize;
uniform int uWrapMode;       // bit0=repeatS, bit1=repeatT, bit2=flipS, bit3=flipT
uniform int uPolyMode;       // 0=Modulate, 1=Decal, 2=Toon/Highlight, 3=Shadow
uniform int uHighlightMode;  // (dispCnt >> 1) & 1
uniform vec3 uToonTable[32];
uniform int uAlphaTestEnable;
uniform float uAlphaRef;
uniform int uIsPerspective;
uniform int uFogEnable;
uniform int uUseWBuffer;
uniform float uWBufferRange;
uniform float uDepthBias;
uniform int uIsBillboard;

int TexcoordWrap(int c, int maxc, int mode)
{
    if ((mode & 1) != 0)
    {
        if ((mode & 4) != 0 && (c & maxc) != 0)
            return (maxc - 1) - (c & (maxc - 1));
        else
            return (c & (maxc - 1));
    }
    else
        return clamp(c, 0, maxc - 1);
}

vec4 FetchDSTexel(ivec2 coord)
{
    ivec2 sz = max(ivec2(uTexSize + 0.5), ivec2(1));
    int sx = TexcoordWrap(coord.x, sz.x, uWrapMode);
    int sy = TexcoordWrap(coord.y, sz.y, uWrapMode >> 1);
    return texelFetch(uTex, ivec2(sx, sy), 0);
}

vec2 ApplyDSWrapFloat(vec2 uv)
{
    bool repS = (uWrapMode & 1) != 0;
    bool repT = (uWrapMode & 2) != 0;
    bool flpS = (uWrapMode & 4) != 0;
    bool flpT = (uWrapMode & 8) != 0;
    vec2 halfPx = 0.5 / max(uTexSize, vec2(1.0));

    if (repS)
    {
        if (flpS) { float m = mod(uv.x, 2.0); uv.x = (m >= 1.0) ? (2.0 - m) : m; uv.x = clamp(uv.x, halfPx.x, 1.0 - halfPx.x); }
        else uv.x = fract(uv.x);
    }
    else uv.x = clamp(uv.x, halfPx.x, 1.0 - halfPx.x);

    if (repT)
    {
        if (flpT) { float m = mod(uv.y, 2.0); uv.y = (m >= 1.0) ? (2.0 - m) : m; uv.y = clamp(uv.y, halfPx.y, 1.0 - halfPx.y); }
        else uv.y = fract(uv.y);
    }
    else uv.y = clamp(uv.y, halfPx.y, 1.0 - halfPx.y);

    return uv;
}

vec4 AlphaSafeMix4(vec4 c00, vec4 c10, vec4 c01, vec4 c11, vec2 f)
{
    float aMin = min(min(c00.a, c10.a), min(c01.a, c11.a));
    float aMax = max(max(c00.a, c10.a), max(c01.a, c11.a));
    if (aMax - aMin > 0.35)
    {
        float w00 = (1.0 - f.x) * (1.0 - f.y);
        float w10 = f.x * (1.0 - f.y);
        float w01 = (1.0 - f.x) * f.y;
        float w11 = f.x * f.y;
        float aInterp = c00.a * w00 + c10.a * w10 + c01.a * w01 + c11.a * w11;
        vec3 rgb = (aInterp > 1e-4)
            ? (c00.rgb * c00.a * w00 + c10.rgb * c10.a * w10 + c01.rgb * c01.a * w01 + c11.rgb * c11.a * w11) / aInterp
            : c00.rgb;
        return vec4(rgb, smoothstep(0.42, 0.58, aInterp));
    }
    return mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);
}

// Fast edge-directed pixel-art upscaler using bit-exact integer DS texel wrapping (zero tile seams!)
vec4 SampleEdgeUpscale(vec2 uv)
{
    vec2 tc = uv * uTexSize - 0.5;
    ivec2 p = ivec2(floor(tc));
    vec2 f = fract(tc);

    vec4 c00 = FetchDSTexel(p);
    vec4 c10 = FetchDSTexel(p + ivec2(1, 0));
    vec4 c01 = FetchDSTexel(p + ivec2(0, 1));
    vec4 c11 = FetchDSTexel(p + ivec2(1, 1));

    // Alpha-safe cutout blending (prevents dark/bright fringe around transparent sprite borders!)
    float aMin = min(min(c00.a, c10.a), min(c01.a, c11.a));
    float aMax = max(max(c00.a, c10.a), max(c01.a, c11.a));
    if (aMax - aMin > 0.35)
    {
        return AlphaSafeMix4(c00, c10, c01, c11, f);
    }

    // Diagonal color difference guides crisp smoothstep interpolation along edges
    float dMain = length(c00.rgb - c11.rgb);
    float dAnti = length(c10.rgb - c01.rgb);
    vec2 sf = smoothstep(0.18, 0.82, f);
    if (abs(dMain - dAnti) > 0.12)
    {
        if (dMain < dAnti)
        {
            float t = clamp((f.x + f.y) * 0.5, 0.0, 1.0);
            vec4 diag = mix(c00, c11, smoothstep(0.1, 0.9, t));
            vec4 bi = mix(mix(c00, c10, sf.x), mix(c01, c11, sf.x), sf.y);
            return mix(bi, diag, 0.42);
        }
        else
        {
            float t = clamp((f.x + (1.0 - f.y)) * 0.5, 0.0, 1.0);
            vec4 diag = mix(c01, c10, smoothstep(0.1, 0.9, t));
            vec4 bi = mix(mix(c00, c10, sf.x), mix(c01, c11, sf.x), sf.y);
            return mix(bi, diag, 0.42);
        }
    }
    return mix(mix(c00, c10, sf.x), mix(c01, c11, sf.x), sf.y);
}

vec4 SampleTextureFiltered(vec2 uv)
{
    if (uTexReplaced != 0)
        return texture(uTex, ApplyDSWrapFloat(uv));

    if (uTexFilter == 0)
        return FetchDSTexel(ivec2(floor(uv * uTexSize)));

    vec2 ddx = dFdx(uv);
    vec2 ddy = dFdy(uv);
    float footprint = max(length(ddx * uTexSize), length(ddy * uTexSize));

    vec4 sharpCol;
    if (uTexFilter == 1)
    {
        vec2 tc = uv * uTexSize - 0.5;
        ivec2 p = ivec2(floor(tc));
        vec2 f = fract(tc);
        sharpCol = AlphaSafeMix4(
            FetchDSTexel(p),
            FetchDSTexel(p + ivec2(1, 0)),
            FetchDSTexel(p + ivec2(0, 1)),
            FetchDSTexel(p + ivec2(1, 1)),
            f
        );
    }
    else if (uTexFilter == 2)
    {
        sharpCol = SampleEdgeUpscale(uv);
    }
    else
    {
        vec2 tc = uv * uTexSize - 0.5;
        ivec2 p = ivec2(floor(tc));
        vec2 f = fract(tc);
        vec2 f2 = f * f;
        vec2 f3 = f2 * f;
        vec2 w1 = 1.0 - 2.5 * f2 + 1.5 * f3;
        vec2 w2 = 0.5 * f + 2.0 * f2 - 1.5 * f3;
        vec2 s = clamp(w2 / max(w1 + w2, vec2(1e-4)), 0.0, 1.0);
        sharpCol = AlphaSafeMix4(
            FetchDSTexel(p),
            FetchDSTexel(p + ivec2(1, 0)),
            FetchDSTexel(p + ivec2(0, 1)),
            FetchDSTexel(p + ivec2(1, 1)),
            s
        );
    }

    // Grazing-angle / distant mipmap anti-aliasing blend only for pure repeat textures
    // (avoids tile-edge seams on mirrored/clamped water, grass, and cliff textures).
    bool pureRepeat = ((uWrapMode & 15) == 3); // repeatS=1, repeatT=1, flipS=0, flipT=0
    if (pureRepeat && footprint > 1.65)
    {
        float mipBlend = smoothstep(1.65, 3.2, footprint);
        vec4 mipCol = textureGrad(uTex, uv, ddx, ddy);
        return mix(sharpCol, mipCol, mipBlend);
    }
    return sharpCol;
}

void main()
{
    vec4 texCol = vec4(1.0);
    if (uHasTex != 0)
    {
        texCol = SampleTextureFiltered(vUV);
        if (texCol.a < (0.5 / 31.0))
            discard;
    }

    vec4 vcol = vColor;
    if (uPolyMode == 2)
    {
        int tidx = clamp(int(vcol.r * 31.0 + 0.5), 0, 31);
        if (uHighlightMode == 0)
            vcol.rgb = uToonTable[tidx];
        else
            vcol.rgb = vec3(vcol.r);
    }

    vec4 col;
    if (uPolyMode == 1 && uHasTex != 0)
    {
        col.rgb = mix(vcol.rgb, texCol.rgb, texCol.a);
        col.a = vcol.a;
    }
    else
    {
        col.rgb = texCol.rgb * vcol.rgb;
        col.a = texCol.a * vcol.a;
    }

    if (uPolyMode == 2 && uHighlightMode != 0)
    {
        int tidx = clamp(int(vColor.r * 31.0 + 0.5), 0, 31);
        col.rgb = min(col.rgb + uToonTable[tidx], vec3(1.0));
    }

    float minAlpha = (uAlphaTestEnable != 0) ? ((uAlphaRef * 31.0 + 0.5) / 31.0) : (0.5 / 31.0);
    if (col.a < minAlpha)
        discard;

    vec3 n = normalize(vViewNormal);
    if (!gl_FrontFacing) n = -n;

    oAlbedo = col;
    oNormal = vec4(n, clamp(vVertexAO, 0.0, 1.0));
    oViewPos = vec4(vViewPos, uIsPerspective != 0 ? 1.0 : 0.0);
    oMaterial = vec4(
        uFogEnable != 0 ? 1.0 : 0.0,
        uIsBillboard != 0 ? 0.85 : 1.0,
        uIsPerspective != 0 ? 1.0 : 0.0,
        uPolyMode == 2 ? 1.0 : 0.0
    );

    if (uUseWBuffer != 0)
        gl_FragDepth = clamp((-vViewPos.z) / max(uWBufferRange, 1.0) - uDepthBias, 0.0, 0.99999);
    else
        gl_FragDepth = gl_FragCoord.z;
}
)";

// =============================================================================
// 2B. Forward Translucent 3D Pass (renders directly onto lit3DFBO_ AFTER deferred
// lighting so translucent water/shadows/effects NEVER corrupt G-Buffer or MXAO!)
// =============================================================================
const char* kTransForwardFS = R"(#version 430 core
in vec3 vViewPos;
in vec3 vViewNormal;
in vec2 vUV;
in vec4 vColor;
in float vVertexAO;

out vec4 oColor;

uniform sampler2D uTex;
uniform int uHasTex;
uniform int uTexReplaced;
uniform int uTexFilter;
uniform vec2 uTexSize;
uniform int uWrapMode;
uniform int uPolyMode;
uniform int uHighlightMode;
uniform vec3 uToonTable[32];
uniform int uAlphaTestEnable;
uniform float uAlphaRef;
uniform int uIsPerspective;
uniform int uFogEnable;
uniform int uUseWBuffer;
uniform float uWBufferRange;
uniform float uDepthBias;

uniform int uFogEnableGlobal;
uniform vec4 uFogColor;
uniform float uFogStart;
uniform float uFogEnd;

uniform float uSaturation;
uniform float uContrast;
uniform float uBrightness;

int TexcoordWrap(int c, int maxc, int mode)
{
    if ((mode & 1) != 0)
    {
        if ((mode & 4) != 0 && (c & maxc) != 0)
            return (maxc - 1) - (c & (maxc - 1));
        else
            return (c & (maxc - 1));
    }
    else
        return clamp(c, 0, maxc - 1);
}

vec4 FetchDSTexel(ivec2 coord)
{
    ivec2 sz = max(ivec2(uTexSize + 0.5), ivec2(1));
    int sx = TexcoordWrap(coord.x, sz.x, uWrapMode);
    int sy = TexcoordWrap(coord.y, sz.y, uWrapMode >> 1);
    return texelFetch(uTex, ivec2(sx, sy), 0);
}

vec2 ApplyDSWrapFloat(vec2 uv)
{
    bool repS = (uWrapMode & 1) != 0;
    bool repT = (uWrapMode & 2) != 0;
    bool flpS = (uWrapMode & 4) != 0;
    bool flpT = (uWrapMode & 8) != 0;
    vec2 halfPx = 0.5 / max(uTexSize, vec2(1.0));
    if (repS) { if (flpS) { float m = mod(uv.x, 2.0); uv.x = (m >= 1.0) ? (2.0 - m) : m; } else uv.x = fract(uv.x); }
    else uv.x = clamp(uv.x, halfPx.x, 1.0 - halfPx.x);
    if (repT) { if (flpT) { float m = mod(uv.y, 2.0); uv.y = (m >= 1.0) ? (2.0 - m) : m; } else uv.y = fract(uv.y); }
    else uv.y = clamp(uv.y, halfPx.y, 1.0 - halfPx.y);
    return uv;
}

vec4 SampleTransTex(vec2 uv)
{
    if (uTexReplaced != 0)
        return texture(uTex, ApplyDSWrapFloat(uv));
    if (uTexFilter == 0)
        return FetchDSTexel(ivec2(floor(uv * uTexSize)));

    vec2 tc = uv * uTexSize - 0.5;
    ivec2 p = ivec2(floor(tc));
    vec2 f = fract(tc);
    vec4 c00 = FetchDSTexel(p);
    vec4 c10 = FetchDSTexel(p + ivec2(1, 0));
    vec4 c01 = FetchDSTexel(p + ivec2(0, 1));
    vec4 c11 = FetchDSTexel(p + ivec2(1, 1));
    float w00 = (1.0 - f.x) * (1.0 - f.y);
    float w10 = f.x * (1.0 - f.y);
    float w01 = (1.0 - f.x) * f.y;
    float w11 = f.x * f.y;
    float aSum = c00.a * w00 + c10.a * w10 + c01.a * w01 + c11.a * w11;
    vec3 rgb = (aSum > 1e-4)
        ? (c00.rgb * c00.a * w00 + c10.rgb * c10.a * w10 + c01.rgb * c01.a * w01 + c11.rgb * c11.a * w11) / aSum
        : c00.rgb;
    return vec4(rgb, aSum);
}

void main()
{
    vec4 texCol = vec4(1.0);
    if (uHasTex != 0)
    {
        texCol = SampleTransTex(vUV);
        if (texCol.a < (0.5 / 31.0))
            discard;
    }

    vec4 vcol = vColor;
    if (uPolyMode == 2)
    {
        int tidx = clamp(int(vcol.r * 31.0 + 0.5), 0, 31);
        if (uHighlightMode == 0) vcol.rgb = uToonTable[tidx];
        else vcol.rgb = vec3(vcol.r);
    }

    vec4 col;
    if (uPolyMode == 1 && uHasTex != 0)
    {
        col.rgb = mix(vcol.rgb, texCol.rgb, texCol.a);
        col.a = vcol.a;
    }
    else
    {
        col.rgb = texCol.rgb * vcol.rgb;
        col.a = texCol.a * vcol.a;
    }

    if (uPolyMode == 2 && uHighlightMode != 0)
    {
        int tidx = clamp(int(vColor.r * 31.0 + 0.5), 0, 31);
        col.rgb = min(col.rgb + uToonTable[tidx], vec3(1.0));
    }

    float minAlpha = (uAlphaTestEnable != 0) ? ((uAlphaRef * 31.0 + 0.5) / 31.0) : (0.5 / 31.0);
    if (col.a < minAlpha)
        discard;

    vec3 rgb = col.rgb;
    if (uIsPerspective != 0 && uFogEnableGlobal != 0 && uFogEnable != 0)
    {
        float dist = abs(vViewPos.z);
        float fogF = clamp((dist - uFogStart) / max(uFogEnd - uFogStart, 0.01), 0.0, 1.0);
        rgb = mix(rgb, uFogColor.rgb, fogF * uFogColor.a);
    }

    // Match deferred pass color grading so translucent surfaces blend harmoniously
    float luma = dot(rgb, vec3(0.2126, 0.7152, 0.0722));
    rgb = mix(vec3(luma), rgb, uSaturation);
    rgb = (rgb - 0.5) * uContrast + 0.5;
    rgb *= uBrightness;
    rgb = rgb / (1.0 + max(rgb - 0.85, vec3(0.0)) * 0.35);

    oColor = vec4(clamp(rgb, 0.0, 1.0), col.a);

    if (uUseWBuffer != 0)
        gl_FragDepth = clamp((-vViewPos.z) / max(uWBufferRange, 1.0) - uDepthBias, 0.0, 0.99999);
    else
        gl_FragDepth = gl_FragCoord.z;
}
)";

// =============================================================================
// 3. Fullscreen Quad VS (shared by AO, Blur, Lighting, Composite, Display)
// =============================================================================
const char* kFullscreenVS = R"(#version 430 core
out vec2 vUV;
void main()
{
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0,
                    (gl_VertexID == 2) ? 3.0 : -1.0);
    vUV = pos * 0.5 + 0.5;
    gl_Position = vec4(pos, 0.0, 1.0);
}
)";

// =============================================================================
// 4. Ambient Occlusion Pass (SSAO + Multi-Scale MXAO!)
// =============================================================================
const char* kAOFS = R"(#version 430 core
in vec2 vUV;
out float oAO;

uniform sampler2D uNormalTex;
uniform sampler2D uViewPosTex;
uniform int uAOMode;       // 0=Off, 1=SSAO, 2=MXAO
uniform float uAODistance; // Directly matches "Occlusion distance" slider (default 1.2)
uniform float uAOIntensity;
uniform float uSkyCutoffZ;
uniform float uFocusZ;
uniform vec2 uScreenSize;

float InterleavedGradientNoise(vec2 p)
{
    vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
    return fract(magic.z * fract(dot(p, magic.xy)));
}

void main()
{
    if (uAOMode == 0)
    {
        oAO = 1.0;
        return;
    }

    vec4 vpData = texture(uViewPosTex, vUV);
    if (vpData.w < 0.5)
    {
        oAO = 1.0;
        return;
    }

    vec3 P = vpData.xyz;
    vec3 N = normalize(texture(uNormalTex, vUV).xyz);
    float depth = max(abs(P.z), 0.15);

    // Screen-space radius scales naturally with perspective depth and uAODistance
    float radiusWorld = max(0.28, uFocusZ * 0.024) * uAODistance;
    float radiusPx = clamp((radiusWorld / depth) * uScreenSize.y * 0.55, 4.0, 64.0);
    vec2 texelSize = 1.0 / uScreenSize;

    float noise = InterleavedGradientNoise(gl_FragCoord.xy);
    float baseAngle = noise * 6.2831853;

    int numSamples = (uAOMode == 2) ? 20 : 12;
    float occ = 0.0;
    float weightSum = 0.0;

    for (int i = 0; i < numSamples; ++i)
    {
        float fi = (float(i) + 0.5) / float(numSamples);
        float angle = baseAngle + fi * 6.2831853 * ((uAOMode == 2) ? 3.0 : 2.0);
        // MXAO uses multi-scale radial distribution (tight contact AO + wide bounce AO)
        float radFrac = (uAOMode == 2) ? (fi * fi * 0.85 + 0.15) : (fi * 0.9 + 0.1);
        vec2 offset = vec2(cos(angle), sin(angle)) * (radiusPx * radFrac) * texelSize;
        vec2 sampleUV = vUV + offset;
        if (sampleUV.x < 0.0 || sampleUV.x > 1.0 || sampleUV.y < 0.0 || sampleUV.y > 1.0)
            continue;

        vec4 sData = texture(uViewPosTex, sampleUV);
        if (sData.w < 0.5) continue;

        vec3 diff = sData.xyz - P;
        float dist = length(diff);
        if (dist < 1e-4) continue;

        vec3 dir = diff / dist;
        float ndotd = max(dot(N, dir) - 0.18, 0.0);

        float rangeFalloff = clamp(1.0 - (dist / (radiusWorld * 1.45)), 0.0, 1.0);
        rangeFalloff *= rangeFalloff;

        if (uAOMode == 2)
        {
            // MXAO horizon attenuation with distance weighting
            float atten = 1.0 / (1.0 + dist * dist * (1.2 / max(radiusWorld * radiusWorld, 0.04)));
            occ += ndotd * rangeFalloff * atten * 1.35;
        }
        else
        {
            occ += ndotd * rangeFalloff;
        }
        weightSum += 1.0;
    }

    float rawAO = (weightSum > 0.0) ? (occ / weightSum) : 0.0;
    float ao = clamp(1.0 - rawAO * uAOIntensity * ((uAOMode == 2) ? 1.75 : 1.45), 0.50, 1.0);
    // Smoothly fade AO out on distant skybox / horizon geometry (scale-invariant via uSkyCutoffZ)
    float skyFadeAO = smoothstep(uSkyCutoffZ * 0.90, uSkyCutoffZ * 1.25, depth);
    oAO = mix(ao, 1.0, skyFadeAO);
}
)";

// Bilateral Depth/Normal-Aware AO Blur
const char* kAOBlurFS = R"(#version 430 core
in vec2 vUV;
out float oAO;

uniform sampler2D uAOTex;
uniform sampler2D uViewPosTex;
uniform float uFocusZ;
uniform vec2 uTexelSize;

void main()
{
    float centerAO = texture(uAOTex, vUV).r;
    vec4 centerVP = texture(uViewPosTex, vUV);
    if (centerVP.w < 0.5)
    {
        oAO = 1.0;
        return;
    }

    float sum = centerAO * 0.25;
    float wSum = 0.25;
    float centerZ = centerVP.z;

    for (int y = -2; y <= 2; ++y)
    {
        for (int x = -2; x <= 2; ++x)
        {
            if (x == 0 && y == 0) continue;
            vec2 uv = vUV + vec2(float(x), float(y)) * uTexelSize;
            vec4 sVP = texture(uViewPosTex, uv);
            if (sVP.w < 0.5) continue;
            float invDepthScale = 1.0 / max(uFocusZ * 0.025, 0.28);
            float dz = abs(sVP.z - centerZ) * invDepthScale;
            float wDepth = exp(-dz * dz * 1.6);
            float wSpatial = exp(-float(x * x + y * y) * 0.18);
            float w = wDepth * wSpatial;
            sum += texture(uAOTex, uv).r * w;
            wSum += w;
        }
    }
    oAO = sum / max(wSum, 1e-4);
}
)";

// =============================================================================
// 5. Deferred Lighting + Sun Shadows + Rim Light + Fog + Bloom + Color Grade
// =============================================================================
const char* kLightingFS = R"(#version 430 core
in vec2 vUV;
out vec4 oColor;

uniform sampler2D uAlbedoTex;
uniform sampler2D uNormalTex;
uniform sampler2D uViewPosTex;
uniform sampler2D uMaterialTex;
uniform sampler2D uAOTex;
uniform sampler2DShadow uShadowMap;

uniform mat4 uLightVP;
uniform mat4 uInvCameraDelta;

uniform int uSunShadows;
uniform vec3 uSunDir;          // Normalized direction TOWARD sun in view space
uniform vec3 uWorldUp;         // Normalized world-up vector in view space
uniform float uShadowIntensity;
uniform float uShadowBias;
uniform float uShadowRadius;   // World-space orthographic shadow frustum half-extent
uniform vec3 uShadowCenter;    // Center of near/mid gameplay shadow volume in original view space
uniform float uSkyCutoffZ;     // Scale-invariant skybox depth cutoff

uniform int uRimLight;
uniform float uRimIntensity;
uniform float uRimPower;
uniform vec3 uRimColor;

uniform int uBloomEnabled;
uniform float uBloomIntensity;
uniform float uBloomThreshold;

uniform float uSaturation;
uniform float uContrast;
uniform float uBrightness;

uniform int uVertexAO;
uniform float uVertexAOIntensity;

uniform int uFogEnableGlobal;
uniform vec4 uFogColor;
uniform float uFogStart;
uniform float uFogEnd;

uniform vec2 uTexelSize;

const vec2 kPoisson9[9] = vec2[](
    vec2( 0.000,  0.000),
    vec2(-0.613,  0.351),
    vec2( 0.692,  0.220),
    vec2(-0.184, -0.785),
    vec2( 0.341, -0.620),
    vec2(-0.805, -0.252),
    vec2( 0.145,  0.842),
    vec2( 0.780, -0.350),
    vec2(-0.320,  0.710)
);

const vec2 kPoisson16[16] = vec2[](
    vec2(-0.94201624, -0.39906216),
    vec2( 0.94558609, -0.76890725),
    vec2(-0.09418410, -0.92938870),
    vec2( 0.34495938,  0.29387760),
    vec2(-0.91588581,  0.45771432),
    vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543,  0.27676845),
    vec2( 0.97484398,  0.75648379),
    vec2( 0.44323325, -0.97511554),
    vec2( 0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023),
    vec2( 0.79197514,  0.19090188),
    vec2(-0.24188840,  0.99706507),
    vec2(-0.81409955,  0.91437590),
    vec2( 0.19984126,  0.78641367),
    vec2( 0.14383161, -0.14100790)
);

float SampleSunShadow(vec3 origViewPos, vec3 N)
{
    // Exact texel-scaled normal offset prevents self-shadowing acne without detaching shadows!
    vec2 smSize = vec2(textureSize(uShadowMap, 0));
    vec2 smTexel = 1.0 / max(smSize, vec2(512.0));
    float texelWorld = (2.0 * uShadowRadius) / max(smSize.x, 512.0);
    float ndotl = clamp(dot(N, uSunDir), 0.0, 1.0);
    float normalOffset = clamp(texelWorld * (2.6 + 3.8 * (1.0 - ndotl)), texelWorld * 1.5, texelWorld * 8.0);
    vec4 lp = uLightVP * vec4(origViewPos + N * normalOffset, 1.0);
    vec3 proj = lp.xyz / max(lp.w, 1e-5);
    proj = proj * 0.5 + 0.5;
    if (proj.x <= 0.0 || proj.x >= 1.0 || proj.y <= 0.0 || proj.y >= 1.0 || proj.z >= 0.999)
        return 1.0;

    // Gentle edge fade only in the outermost 4% of the shadow frustum
    vec2 edgeDist = min(proj.xy, 1.0 - proj.xy);
    float edgeFade = smoothstep(0.0, 0.04, min(edgeDist.x, edgeDist.y));

    float bias = clamp(max(uShadowBias, 0.00075) * (1.35 - 0.70 * ndotl), 0.0005, 0.0028);

    // Deterministic 16-tap hardware 2x2 bilinear PCF kernel (zero stipple/crawling grain!)
    float lit = 0.0;
    for (int i = 0; i < 16; ++i)
    {
        vec2 off = kPoisson16[i] * smTexel * 1.45;
        lit += texture(uShadowMap, vec3(proj.xy + off, proj.z - bias));
    }
    return mix(1.0, lit * (1.0 / 16.0), edgeFade);
}

void main()
{
    vec4 albedo = texture(uAlbedoTex, vUV);
    if (albedo.a < 0.004)
    {
        oColor = vec4(0.0);
        return;
    }

    vec4 vpData = texture(uViewPosTex, vUV);
    vec4 matData = texture(uMaterialTex, vUV);
    vec3 col = albedo.rgb;

    if (vpData.w > 0.5)
    {
        vec3 P = vpData.xyz;
        vec4 normData = texture(uNormalTex, vUV);
        vec3 N = normalize(normData.xyz);
        float vAO = clamp(normData.a, 0.0, 1.0);
        vec3 V = normalize(-P);
        bool isToon = (matData.a > 0.5);
        bool isFoliage = (matData.g < 0.95);
        float groundFactor = smoothstep(0.50, 0.85, dot(N, uWorldUp));

        // 1. Ambient Occlusion (Screen-Space SSAO/MXAO + temporally rock-solid Per-Vertex AO)
        float rawAO = texture(uAOTex, vUV).r;
        float ssaoWeight = isToon ? 0.35 : (isFoliage ? 0.50 : mix(0.55, 1.0, groundFactor));
        float ao = mix(1.0, rawAO, ssaoWeight);
        if (uVertexAO != 0)
        {
            float vWeight = isToon ? 0.30 : (isFoliage ? 0.40 : mix(0.45, 0.85, groundFactor));
            float vMul = mix(1.0, vAO, clamp(uVertexAOIntensity, 0.0, 1.2) * vWeight);
            ao *= vMul;
        }
        col *= ao;

        // 2. Real-time Sun Shadows + Gentle Half-Lambert Directional Fill
        //    Scale-invariant distance falloff excludes distant skyboxes & clouds while keeping crisp shadows across all terrain!
        if (uSunShadows != 0)
        {
            vec3 origVP = (uInvCameraDelta * vec4(P, 1.0)).xyz;
            float skyFade = 1.0 - smoothstep(uSkyCutoffZ * 0.85, uSkyCutoffZ * 1.15, abs(origVP.z));
            float sunFace = smoothstep(0.12, 0.42, dot(N, uSunDir));
            float rawShadow = SampleSunShadow(origVP, N);
            // Reject jagged grazing self-shadowing on walls, cliffs, and character sides
            float shadowFactor = mix(1.0, mix(1.0, rawShadow, sunFace), skyFade);

            float albedoLuma = dot(albedo.rgb, vec3(0.2126, 0.7152, 0.0722));
            float darkRoomFade = mix(0.35, 1.0, smoothstep(0.08, 0.35, albedoLuma));

            float wrapNdotL = dot(N, uSunDir) * 0.5 + 0.5;
            float dirFill = isToon ? (0.92 + 0.08 * wrapNdotL)
                          : (isFoliage ? (0.88 + 0.12 * wrapNdotL) : mix(0.90 + 0.10 * wrapNdotL, 0.84 + 0.16 * wrapNdotL, groundFactor));
            float effShadowInt = isToon ? (uShadowIntensity * 0.15)
                               : (isFoliage ? (uShadowIntensity * 0.32) : uShadowIntensity * mix(0.24, 1.0, groundFactor));
            effShadowInt *= darkRoomFade;
            float sunMul = mix(1.0 - effShadowInt, 1.05, shadowFactor * dirFill);
            sunMul = mix(1.0, sunMul, skyFade);
            vec3 shadowTint = mix(vec3(0.92, 0.95, 1.03), vec3(1.03, 1.01, 0.98), shadowFactor);
            shadowTint = mix(vec3(1.0), shadowTint, skyFade * (isToon ? 0.35 : (isFoliage ? 0.55 : mix(0.45, 1.0, groundFactor))));
            col *= sunMul * shadowTint;
        }

        // 3. Fresnel Rim Light ("Light along the edges of objects")
        if (uRimLight != 0)
        {
            float fresnel = pow(1.0 - max(dot(N, V), 0.0), uRimPower);
            float hemi = clamp(dot(N, normalize(uSunDir + vec3(0.0, 0.6, 0.2))) * 0.5 + 0.5, 0.25, 1.0);
            col += uRimColor * fresnel * hemi * uRimIntensity * matData.g * ao;
        }

        // 4. Optional DS Hardware Fog
        if (uFogEnableGlobal != 0 && matData.r > 0.5)
        {
            float dist = abs(P.z);
            float fogF = clamp((dist - uFogStart) / max(uFogEnd - uFogStart, 0.01), 0.0, 1.0);
            col = mix(col, uFogColor.rgb, fogF * uFogColor.a);
        }
    }

    // 5. Soft Bloom (9-tap bright-pass gather)
    if (uBloomEnabled != 0 && uBloomIntensity > 0.001)
    {
        vec3 bloom = vec3(0.0);
        for (int i = 0; i < 9; ++i)
        {
            vec3 s = texture(uAlbedoTex, vUV + kPoisson9[i] * uTexelSize * 5.0).rgb;
            float lum = dot(s, vec3(0.2126, 0.7152, 0.0722));
            float k = smoothstep(uBloomThreshold, uBloomThreshold + 0.25, lum);
            bloom += s * k;
        }
        col += (bloom / 9.0) * uBloomIntensity;
    }

    // 6. Color Grading (Saturation / Contrast / Brightness + gentle highlight rolloff)
    float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
    col = mix(vec3(luma), col, uSaturation);
    col = (col - 0.5) * uContrast + 0.5;
    col *= uBrightness;
    // Soft Reinhard shoulder to keep bright highlights vibrant instead of harsh clipping
    col = col / (1.0 + max(col - 0.85, vec3(0.0)) * 0.35);

    oColor = vec4(clamp(col, 0.0, 1.0), albedo.a);
}
)";

// =============================================================================
// 6. DS 2D + Widescreen 3D Screen Compositor
// =============================================================================
const char* kDSCompositeFS = R"(#version 430 core
in vec2 vUV;
out vec4 oColor;

uniform usampler2D uScreenTex;  // (256*3+1) x 384 RGBA8UI from melonDS GPU2D_Soft
uniform sampler2D u3DTex;       // Full widescreen remastered 3D output!
uniform int uScreenSelect;      // 0 = Top screen (y 0..191), 1 = Bottom screen (y 192..383)
uniform int uIs3DScreen;        // 1 if this screen has Engine A (3D)
uniform int uWidescreen;        // 1 if output viewport is widescreen (e.g. 16:9)
uniform float uAspectScale;     // targetAspect / (4/3), e.g. 1.333 for 16:9
uniform int uHideHUD;           // 1 in Free Camera / Photo Mode when hiding 2D HUD
uniform int uHas3DGeometry;     // 1 when 3D scene has perspective polygons
uniform int uSmooth2D;          // 1 to apply smooth filtering on 2D pixels

vec3 DecodeDS6Bit(ivec4 p)
{
    ivec3 c = (p.rgb << 2) | (p.rgb >> 4);
    return vec3(c) / 255.0;
}

vec3 ApplyMasterBright(vec3 col, ivec4 mbright, int dispmode)
{
    if (dispmode == 0) return vec3(0.0);
    int bmode = mbright.g >> 6;
    int evy = min(mbright.r & 0x1F, 16);
    float f = float(evy) / 16.0;
    if (bmode == 1) return mix(col, vec3(1.0), f);
    if (bmode == 2) return mix(col, vec3(0.0), f);
    return col;
}

bool IsFullWidthDarkScanline(int y, int yMin, int yMax, out ivec4 outColor)
{
    outColor = ivec4(0);
    if (y < yMin || y > yMax) return false;
    ivec4 l1 = ivec4(texelFetch(uScreenTex, ivec2(2, y), 0));
    ivec4 l3 = ivec4(texelFetch(uScreenTex, ivec2(2 + 512, y), 0));
    ivec4 r1 = ivec4(texelFetch(uScreenTex, ivec2(253, y), 0));
    ivec4 r3 = ivec4(texelFetch(uScreenTex, ivec2(253 + 512, y), 0));
    if ((l3.a & 0xF) > 4 && (r3.a & 0xF) > 4 &&
        l1.rgb == r1.rgb && (l1.r + l1.g + l1.b) <= 24)
    {
        outColor = l1;
        return true;
    }
    return false;
}

void main()
{
    // Top screen lives at y = [0..191], bottom screen lives at y = [192..383]
    // OpenGL vUV.y=0 is bottom of quad, DS y=0 is top of screen!
    float dsY = (1.0 - vUV.y) * 192.0;
    int yOffset = (uScreenSelect == 0) ? 0 : 192;
    int yMin = yOffset;
    int yMax = yOffset + 191;
    int sampleY = clamp(int(dsY), 0, 191) + yOffset;

    ivec4 mbright = ivec4(texelFetch(uScreenTex, ivec2(256 * 3, sampleY), 0));
    int dispmode = mbright.b & 0x3;
    // DS hardware BG0HOFS horizontal 3D scroll/shake offset
    float hofs3D = float(mbright.a - ((mbright.b & 0x80) * 2)) / 256.0;

    // Determine 2D coordinate mapping (centered 4:3 inside widescreen 16:9 so 2D HUD never stretches!)
    float dsX = vUV.x * 256.0;
    bool in2DBounds = true;
    if (uWidescreen != 0 && uIs3DScreen != 0 && uHas3DGeometry != 0 && uAspectScale > 1.01)
    {
        float centeredX = (vUV.x - 0.5) * uAspectScale + 0.5;
        if (centeredX < 0.0 || centeredX >= 1.0)
            in2DBounds = false;
        dsX = clamp(centeredX, 0.0, 0.9999) * 256.0;
    }

    vec2 uv3D = vUV;
    if (uWidescreen == 0 && uIs3DScreen != 0 && uHas3DGeometry != 0 && uAspectScale > 1.01)
    {
        uv3D.x = (vUV.x - 0.5) / uAspectScale + 0.5;
    }
    uv3D.x += hofs3D / max(uAspectScale, 1.0);
    vec4 col3D = (uIs3DScreen != 0) ? texture(u3DTex, uv3D) : vec4(0.0);

    // Pure 3D view when Free Camera "Hide HUD" is enabled
    if (uIs3DScreen != 0 && uHideHUD != 0 && uHas3DGeometry != 0)
    {
        vec3 c = ApplyMasterBright(col3D.rgb, mbright, dispmode);
        oColor = vec4(c, 1.0);
        return;
    }

    // Outside centered 4:3 HUD zone on widescreen 3D screen: show pure extended widescreen 3D!
    if (!in2DBounds)
    {
        // 1. Full-width opaque dark 2D bar (letterbox / iris wipe -> adjacent line matches)
        //    OR alternating scanline dimmer (Pause / Save menu -> line +/-2 matches).
        //    Requiring vertical pattern confirmation prevents 1px dark borders of 4:3 UI bars
        //    (e.g. bottom Menu bar or Map frame) from shooting stray black lines across 16:9 wings!
        ivec4 curDark;
        if (IsFullWidthDarkScanline(sampleY, yMin, yMax, curDark))
        {
            ivec4 tmp;
            bool solidBar = IsFullWidthDarkScanline(sampleY - 1, yMin, yMax, tmp) ||
                            IsFullWidthDarkScanline(sampleY + 1, yMin, yMax, tmp);
            bool altScanline = (IsFullWidthDarkScanline(sampleY - 2, yMin, yMax, tmp) && tmp.rgb == curDark.rgb) ||
                               (IsFullWidthDarkScanline(sampleY + 2, yMin, yMax, tmp) && tmp.rgb == curDark.rgb);
            if (solidBar || altScanline)
            {
                oColor = vec4(ApplyMasterBright(DecodeDS6Bit(curDark), mbright, dispmode), 1.0);
                return;
            }
        }

        // 2. Full-width 2D alpha blend or fade-to-white/black effect over 3D (compmode 1, 2, 3)
        ivec4 l1 = ivec4(texelFetch(uScreenTex, ivec2(2, sampleY), 0));
        ivec4 l3 = ivec4(texelFetch(uScreenTex, ivec2(2 + 512, sampleY), 0));
        ivec4 r1 = ivec4(texelFetch(uScreenTex, ivec2(253, sampleY), 0));
        ivec4 r3 = ivec4(texelFetch(uScreenTex, ivec2(253 + 512, sampleY), 0));
        int lComp = l3.a & 0xF;
        int rComp = r3.a & 0xF;

        vec3 finalRgb = col3D.rgb;
        if (lComp == rComp && lComp >= 1 && lComp <= 3 && l3.gb == r3.gb)
        {
            if (lComp == 1 && l1.rgb == r1.rgb)
            {
                float eva = float(l3.g) / 16.0;
                float evb = float(l3.b) / 16.0;
                finalRgb = clamp(DecodeDS6Bit(l1) * eva + finalRgb * evb, 0.0, 1.0);
            }
            else if (lComp == 2)
            {
                float evy = float(l3.g) / 16.0;
                finalRgb = mix(finalRgb, vec3(1.0), evy);
            }
            else if (lComp == 3)
            {
                float evy = float(l3.g) / 16.0;
                finalRgb = mix(finalRgb, vec3(0.0), evy);
            }
        }
        oColor = vec4(ApplyMasterBright(finalRgb, mbright, dispmode), 1.0);
        return;
    }

    int ix = clamp(int(dsX), 0, 255);
    ivec4 val1 = ivec4(texelFetch(uScreenTex, ivec2(ix, sampleY), 0));
    ivec4 val2 = ivec4(texelFetch(uScreenTex, ivec2(ix + 256, sampleY), 0));
    ivec4 val3 = ivec4(texelFetch(uScreenTex, ivec2(ix + 512, sampleY), 0));

    // In widescreen 3D mode, strip 1px vertical black 2D frame borders at x=0..1 and x=254..255
    // ONLY when the pixel itself is opaque 2D black (compmode > 4) AND the immediate interior
    // neighbor (x=2 or x=253) is un-faded 3D (compmode 0 or 4) — NEVER punch slits into letterbox
    // bars or pause-menu black scanline dimmers!
    if (uWidescreen != 0 && uIs3DScreen != 0 && uHas3DGeometry != 0 && uAspectScale > 1.01)
    {
        int pxComp = val3.a & 0xF;
        if ((ix <= 1 || ix >= 254) && pxComp > 4 && (val1.r + val1.g + val1.b) <= 6 && col3D.a > 0.01)
        {
            int adjX = (ix <= 1) ? 2 : 253;
            ivec4 adj3 = ivec4(texelFetch(uScreenTex, ivec2(adjX + 512, sampleY), 0));
            int adjComp = adj3.a & 0xF;
            if (adjComp == 0 || adjComp == 4)
            {
                oColor = vec4(ApplyMasterBright(col3D.rgb, mbright, dispmode), 1.0);
                return;
            }
        }
    }

    if (dispmode != 1 || uIs3DScreen == 0)
    {
        // Non-3D screen or VRAM/FIFO mode
        vec3 c2d = DecodeDS6Bit(val1);
        if (uSmooth2D != 0 && dispmode == 1)
        {
            vec2 f = fract(vec2(dsX, dsY));
            int ix1 = min(ix + 1, 255);
            int iy1 = min(clamp(int(dsY), 0, 191) + 1, 191) + yOffset;
            vec3 c10 = DecodeDS6Bit(ivec4(texelFetch(uScreenTex, ivec2(ix1, sampleY), 0)));
            vec3 c01 = DecodeDS6Bit(ivec4(texelFetch(uScreenTex, ivec2(ix, iy1), 0)));
            vec3 c11 = DecodeDS6Bit(ivec4(texelFetch(uScreenTex, ivec2(ix1, iy1), 0)));
            vec2 sf = smoothstep(0.25, 0.75, f);
            c2d = mix(mix(c2d, c10, sf.x), mix(c01, c11, sf.x), sf.y);
        }
        oColor = vec4(ApplyMasterBright(c2d, mbright, dispmode), 1.0);
        return;
    }

    int compmode = val3.a & 0xF;
    vec3 cVal1 = DecodeDS6Bit(val1);
    vec3 cVal2 = DecodeDS6Bit(val2);
    vec3 result = cVal1;

    if (compmode == 4)
    {
        // 3D on top with alpha blending over 2D backdrop
        if (col3D.a > 0.01)
            result = mix(cVal1, col3D.rgb, col3D.a);
        else
            result = cVal2;
    }
    else if (compmode == 1)
    {
        // 2D blended on top of 3D
        if (col3D.a > 0.01)
        {
            float eva = float(val3.g) / 16.0;
            float evb = float(val3.b) / 16.0;
            result = clamp(cVal1 * eva + col3D.rgb * evb, 0.0, 1.0);
        }
        else
            result = cVal2;
    }
    else if (compmode <= 3)
    {
        // 3D on top, normal / fade up / fade down
        if (col3D.a > 0.01)
        {
            float evy = float(val3.g) / 16.0;
            result = col3D.rgb;
            if (compmode == 2) result = mix(result, vec3(1.0), evy);
            else if (compmode == 3) result = mix(result, vec3(0.0), evy);
        }
        else
            result = cVal2;
    }
    else
    {
        // Foreground 2D HUD / UI element above 3D!
        result = cVal1;
    }

    oColor = vec4(ApplyMasterBright(result, mbright, dispmode), 1.0);
}
)";

// =============================================================================
// 7. Rounded Card / Subscreen PiP Blit Shader (with crisp rounded corners & drop border)
// =============================================================================
const char* kDisplayBlitFS = R"(#version 430 core
in vec2 vUV;
out vec4 oColor;

uniform sampler2D uTex;
uniform vec4 uUVRect;       // (u0, v0, u1, v1) crop region
uniform vec2 uSizePx;       // Card size in pixels
uniform float uRadiusPx;    // Corner radius in pixels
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

    float edgeAlpha = 1.0 - smoothstep(-0.75, 0.75, d);
    vec2 suv = mix(uUVRect.xy, uUVRect.zw, vUV);
    vec4 col = texture(uTex, suv);

    if (uBorderWidth > 0.0)
    {
        float bMask = smoothstep(-uBorderWidth - 0.75, -uBorderWidth + 0.5, d);
        col.rgb = mix(col.rgb, uBorderColor.rgb, bMask * uBorderColor.a);
    }

    oColor = vec4(col.rgb, col.a * edgeAlpha * uOpacity);
}
)";

} // namespace

bool RemasterShaderSet::CompileAll(std::string& outError)
{
    DestroyAll();
    outError.clear();

    // 1. Shadow
    {
        GLuint vs = CompileStage(GL_VERTEX_SHADER, kShadowVS, "ShadowVS", outError);
        GLuint fs = CompileStage(GL_FRAGMENT_SHADER, kShadowFS, "ShadowFS", outError);
        if (!vs || !fs) return false;
        shadowProg = LinkProgram({vs, fs}, "ShadowProg", outError);
        if (!shadowProg) return false;
    }

    // 2. G-Buffer (Standard)
    {
        GLuint vs = CompileStage(GL_VERTEX_SHADER, kGBufferVS, "GBufferVS", outError);
        GLuint fs = CompileStage(GL_FRAGMENT_SHADER, kGBufferFS, "GBufferFS", outError);
        if (!vs || !fs) return false;
        gbufferProg = LinkProgram({vs, fs}, "GBufferProg", outError);
        if (!gbufferProg) return false;
    }

    // 3. G-Buffer (Tessellated Smoothed Models)
    {
        GLuint vs = CompileStage(GL_VERTEX_SHADER, kGBufferTessVS, "GBufferTessVS", outError);
        GLuint tcs = CompileStage(GL_TESS_CONTROL_SHADER, kGBufferTCS, "GBufferTCS", outError);
        GLuint tes = CompileStage(GL_TESS_EVALUATION_SHADER, kGBufferTES, "GBufferTES", outError);
        GLuint fs = CompileStage(GL_FRAGMENT_SHADER, kGBufferFS, "GBufferTessFS", outError);
        if (!vs || !tcs || !tes || !fs) return false;
        gbufferTessProg = LinkProgram({vs, tcs, tes, fs}, "GBufferTessProg", outError);
        if (!gbufferTessProg) return false;
    }

    // 3B. Forward Translucent Pass (post-lighting, depth-tested against G-Buffer)
    {
        GLuint vs = CompileStage(GL_VERTEX_SHADER, kGBufferVS, "TransForwardVS", outError);
        GLuint fs = CompileStage(GL_FRAGMENT_SHADER, kTransForwardFS, "TransForwardFS", outError);
        if (!vs || !fs) return false;
        transForwardProg = LinkProgram({vs, fs}, "TransForwardProg", outError);
        if (!transForwardProg) return false;
    }

    // 4. AO (SSAO / MXAO)
    {
        GLuint vs = CompileStage(GL_VERTEX_SHADER, kFullscreenVS, "AOVS", outError);
        GLuint fs = CompileStage(GL_FRAGMENT_SHADER, kAOFS, "AOFS", outError);
        if (!vs || !fs) return false;
        aoProg = LinkProgram({vs, fs}, "AOProg", outError);
        if (!aoProg) return false;
    }

    // 5. AO Bilateral Blur
    {
        GLuint vs = CompileStage(GL_VERTEX_SHADER, kFullscreenVS, "AOBlurVS", outError);
        GLuint fs = CompileStage(GL_FRAGMENT_SHADER, kAOBlurFS, "AOBlurFS", outError);
        if (!vs || !fs) return false;
        aoBlurProg = LinkProgram({vs, fs}, "AOBlurProg", outError);
        if (!aoBlurProg) return false;
    }

    // 6. Lighting + Shadows + Rim + Bloom + Grade
    {
        GLuint vs = CompileStage(GL_VERTEX_SHADER, kFullscreenVS, "LightingVS", outError);
        GLuint fs = CompileStage(GL_FRAGMENT_SHADER, kLightingFS, "LightingFS", outError);
        if (!vs || !fs) return false;
        lightingProg = LinkProgram({vs, fs}, "LightingProg", outError);
        if (!lightingProg) return false;
    }

    // 7. DS 2D+3D Compositor
    {
        GLuint vs = CompileStage(GL_VERTEX_SHADER, kFullscreenVS, "DSCompVS", outError);
        GLuint fs = CompileStage(GL_FRAGMENT_SHADER, kDSCompositeFS, "DSCompFS", outError);
        if (!vs || !fs) return false;
        dsCompositeProg = LinkProgram({vs, fs}, "DSCompProg", outError);
        if (!dsCompositeProg) return false;
    }

    // 8. Display / PiP Blit
    {
        GLuint vs = CompileStage(GL_VERTEX_SHADER, kFullscreenVS, "BlitVS", outError);
        GLuint fs = CompileStage(GL_FRAGMENT_SHADER, kDisplayBlitFS, "BlitFS", outError);
        if (!vs || !fs) return false;
        displayBlitProg = LinkProgram({vs, fs}, "BlitProg", outError);
        if (!displayBlitProg) return false;
    }

    auto cacheGBuffer = [](GLuint prog, GBufferLocs& l, bool withTess) {
        l.uModelView = glGetUniformLocation(prog, "uModelView");
        l.uCameraDelta = glGetUniformLocation(prog, "uCameraDelta");
        l.uProj = glGetUniformLocation(prog, "uProj");
        l.uTex = glGetUniformLocation(prog, "uTex");
        l.uHasTex = glGetUniformLocation(prog, "uHasTex");
        l.uTexReplaced = glGetUniformLocation(prog, "uTexReplaced");
        l.uTexFilter = glGetUniformLocation(prog, "uTexFilter");
        l.uTexSize = glGetUniformLocation(prog, "uTexSize");
        l.uWrapMode = glGetUniformLocation(prog, "uWrapMode");
        l.uPolyMode = glGetUniformLocation(prog, "uPolyMode");
        l.uHighlightMode = glGetUniformLocation(prog, "uHighlightMode");
        l.uToonTable = glGetUniformLocation(prog, "uToonTable");
        l.uAlphaTestEnable = glGetUniformLocation(prog, "uAlphaTestEnable");
        l.uAlphaRef = glGetUniformLocation(prog, "uAlphaRef");
        l.uIsPerspective = glGetUniformLocation(prog, "uIsPerspective");
        l.uFogEnable = glGetUniformLocation(prog, "uFogEnable");
        l.uIsBillboard = glGetUniformLocation(prog, "uIsBillboard");
        l.uUseWBuffer = glGetUniformLocation(prog, "uUseWBuffer");
        l.uWBufferRange = glGetUniformLocation(prog, "uWBufferRange");
        l.uDepthBias = glGetUniformLocation(prog, "uDepthBias");
        if (withTess)
        {
            l.uTessLevel = glGetUniformLocation(prog, "uTessLevel");
            l.uSmoothStrength = glGetUniformLocation(prog, "uSmoothStrength");
            l.uMaxSmoothDisp = glGetUniformLocation(prog, "uMaxSmoothDisp");
        }
    };

    shadowLoc.uLightVP = glGetUniformLocation(shadowProg, "uLightVP");
    shadowLoc.uModelView = glGetUniformLocation(shadowProg, "uModelView");
    shadowLoc.uTex = glGetUniformLocation(shadowProg, "uTex");
    shadowLoc.uHasTex = glGetUniformLocation(shadowProg, "uHasTex");
    shadowLoc.uTexReplaced = glGetUniformLocation(shadowProg, "uTexReplaced");
    shadowLoc.uAlphaRef = glGetUniformLocation(shadowProg, "uAlphaRef");
    shadowLoc.uTexSize = glGetUniformLocation(shadowProg, "uTexSize");
    shadowLoc.uWrapMode = glGetUniformLocation(shadowProg, "uWrapMode");

    cacheGBuffer(gbufferProg, gbufferLoc, false);
    cacheGBuffer(gbufferTessProg, gbufferTessLoc, true);

    transLoc.uModelView = glGetUniformLocation(transForwardProg, "uModelView");
    transLoc.uCameraDelta = glGetUniformLocation(transForwardProg, "uCameraDelta");
    transLoc.uProj = glGetUniformLocation(transForwardProg, "uProj");
    transLoc.uTex = glGetUniformLocation(transForwardProg, "uTex");
    transLoc.uHasTex = glGetUniformLocation(transForwardProg, "uHasTex");
    transLoc.uTexReplaced = glGetUniformLocation(transForwardProg, "uTexReplaced");
    transLoc.uTexFilter = glGetUniformLocation(transForwardProg, "uTexFilter");
    transLoc.uTexSize = glGetUniformLocation(transForwardProg, "uTexSize");
    transLoc.uWrapMode = glGetUniformLocation(transForwardProg, "uWrapMode");
    transLoc.uPolyMode = glGetUniformLocation(transForwardProg, "uPolyMode");
    transLoc.uHighlightMode = glGetUniformLocation(transForwardProg, "uHighlightMode");
    transLoc.uToonTable = glGetUniformLocation(transForwardProg, "uToonTable");
    transLoc.uAlphaTestEnable = glGetUniformLocation(transForwardProg, "uAlphaTestEnable");
    transLoc.uAlphaRef = glGetUniformLocation(transForwardProg, "uAlphaRef");
    transLoc.uIsPerspective = glGetUniformLocation(transForwardProg, "uIsPerspective");
    transLoc.uFogEnable = glGetUniformLocation(transForwardProg, "uFogEnable");
    transLoc.uUseWBuffer = glGetUniformLocation(transForwardProg, "uUseWBuffer");
    transLoc.uWBufferRange = glGetUniformLocation(transForwardProg, "uWBufferRange");
    transLoc.uDepthBias = glGetUniformLocation(transForwardProg, "uDepthBias");
    transLoc.uFogEnableGlobal = glGetUniformLocation(transForwardProg, "uFogEnableGlobal");
    transLoc.uFogColor = glGetUniformLocation(transForwardProg, "uFogColor");
    transLoc.uFogStart = glGetUniformLocation(transForwardProg, "uFogStart");
    transLoc.uFogEnd = glGetUniformLocation(transForwardProg, "uFogEnd");
    transLoc.uSaturation = glGetUniformLocation(transForwardProg, "uSaturation");
    transLoc.uContrast = glGetUniformLocation(transForwardProg, "uContrast");
    transLoc.uBrightness = glGetUniformLocation(transForwardProg, "uBrightness");

    aoLoc.uNormalTex = glGetUniformLocation(aoProg, "uNormalTex");
    aoLoc.uViewPosTex = glGetUniformLocation(aoProg, "uViewPosTex");
    aoLoc.uAOMode = glGetUniformLocation(aoProg, "uAOMode");
    aoLoc.uAODistance = glGetUniformLocation(aoProg, "uAODistance");
    aoLoc.uAOIntensity = glGetUniformLocation(aoProg, "uAOIntensity");
    aoLoc.uSkyCutoffZ = glGetUniformLocation(aoProg, "uSkyCutoffZ");
    aoLoc.uFocusZ = glGetUniformLocation(aoProg, "uFocusZ");
    aoLoc.uScreenSize = glGetUniformLocation(aoProg, "uScreenSize");

    aoBlurLoc.uAOTex = glGetUniformLocation(aoBlurProg, "uAOTex");
    aoBlurLoc.uViewPosTex = glGetUniformLocation(aoBlurProg, "uViewPosTex");
    aoBlurLoc.uFocusZ = glGetUniformLocation(aoBlurProg, "uFocusZ");
    aoBlurLoc.uTexelSize = glGetUniformLocation(aoBlurProg, "uTexelSize");

    lightingLoc.uAlbedoTex = glGetUniformLocation(lightingProg, "uAlbedoTex");
    lightingLoc.uNormalTex = glGetUniformLocation(lightingProg, "uNormalTex");
    lightingLoc.uViewPosTex = glGetUniformLocation(lightingProg, "uViewPosTex");
    lightingLoc.uMaterialTex = glGetUniformLocation(lightingProg, "uMaterialTex");
    lightingLoc.uAOTex = glGetUniformLocation(lightingProg, "uAOTex");
    lightingLoc.uShadowMap = glGetUniformLocation(lightingProg, "uShadowMap");
    lightingLoc.uLightVP = glGetUniformLocation(lightingProg, "uLightVP");
    lightingLoc.uInvCameraDelta = glGetUniformLocation(lightingProg, "uInvCameraDelta");
    lightingLoc.uSunShadows = glGetUniformLocation(lightingProg, "uSunShadows");
    lightingLoc.uSunDir = glGetUniformLocation(lightingProg, "uSunDir");
    lightingLoc.uWorldUp = glGetUniformLocation(lightingProg, "uWorldUp");
    lightingLoc.uShadowIntensity = glGetUniformLocation(lightingProg, "uShadowIntensity");
    lightingLoc.uShadowBias = glGetUniformLocation(lightingProg, "uShadowBias");
    lightingLoc.uShadowRadius = glGetUniformLocation(lightingProg, "uShadowRadius");
    lightingLoc.uShadowCenter = glGetUniformLocation(lightingProg, "uShadowCenter");
    lightingLoc.uSkyCutoffZ = glGetUniformLocation(lightingProg, "uSkyCutoffZ");
    lightingLoc.uRimLight = glGetUniformLocation(lightingProg, "uRimLight");
    lightingLoc.uRimIntensity = glGetUniformLocation(lightingProg, "uRimIntensity");
    lightingLoc.uRimPower = glGetUniformLocation(lightingProg, "uRimPower");
    lightingLoc.uRimColor = glGetUniformLocation(lightingProg, "uRimColor");
    lightingLoc.uBloomEnabled = glGetUniformLocation(lightingProg, "uBloomEnabled");
    lightingLoc.uBloomIntensity = glGetUniformLocation(lightingProg, "uBloomIntensity");
    lightingLoc.uBloomThreshold = glGetUniformLocation(lightingProg, "uBloomThreshold");
    lightingLoc.uSaturation = glGetUniformLocation(lightingProg, "uSaturation");
    lightingLoc.uContrast = glGetUniformLocation(lightingProg, "uContrast");
    lightingLoc.uBrightness = glGetUniformLocation(lightingProg, "uBrightness");
    lightingLoc.uVertexAO = glGetUniformLocation(lightingProg, "uVertexAO");
    lightingLoc.uVertexAOIntensity = glGetUniformLocation(lightingProg, "uVertexAOIntensity");
    lightingLoc.uFogEnableGlobal = glGetUniformLocation(lightingProg, "uFogEnableGlobal");
    lightingLoc.uFogColor = glGetUniformLocation(lightingProg, "uFogColor");
    lightingLoc.uFogStart = glGetUniformLocation(lightingProg, "uFogStart");
    lightingLoc.uFogEnd = glGetUniformLocation(lightingProg, "uFogEnd");
    lightingLoc.uTexelSize = glGetUniformLocation(lightingProg, "uTexelSize");

    dsCompLoc.uScreenTex = glGetUniformLocation(dsCompositeProg, "uScreenTex");
    dsCompLoc.u3DTex = glGetUniformLocation(dsCompositeProg, "u3DTex");
    dsCompLoc.uAspectScale = glGetUniformLocation(dsCompositeProg, "uAspectScale");
    dsCompLoc.uHideHUD = glGetUniformLocation(dsCompositeProg, "uHideHUD");
    dsCompLoc.uHas3DGeometry = glGetUniformLocation(dsCompositeProg, "uHas3DGeometry");
    dsCompLoc.uSmooth2D = glGetUniformLocation(dsCompositeProg, "uSmooth2D");
    dsCompLoc.uScreenSelect = glGetUniformLocation(dsCompositeProg, "uScreenSelect");
    dsCompLoc.uIs3DScreen = glGetUniformLocation(dsCompositeProg, "uIs3DScreen");
    dsCompLoc.uWidescreen = glGetUniformLocation(dsCompositeProg, "uWidescreen");

    return true;
}

void RemasterShaderSet::DestroyAll()
{
    auto del = [](GLuint& p) { if (p) { glDeleteProgram(p); p = 0; } };
    del(shadowProg);
    del(gbufferProg);
    del(gbufferTessProg);
    del(transForwardProg);
    del(aoProg);
    del(aoBlurProg);
    del(lightingProg);
    del(dsCompositeProg);
    del(displayBlitProg);
    shadowLoc = {};
    gbufferLoc = {};
    gbufferTessLoc = {};
    transLoc = {};
    aoLoc = {};
    aoBlurLoc = {};
    lightingLoc = {};
    dsCompLoc = {};
}

} // namespace reDS
