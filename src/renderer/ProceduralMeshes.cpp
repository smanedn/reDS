#include "renderer/ProceduralMeshes.h"

#include "PlatformOGL.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace reDS
{

namespace
{
constexpr float kPi = 3.14159265358979323846f;

void AddSubdividedDome(std::vector<MeshVertexGPU>& out,
                       const glm::vec3& center,
                       const glm::vec3& radius,
                       int rings,
                       int sectors,
                       float uvScale,
                       const glm::vec4& tint)
{
    for (int r = 0; r < rings; ++r)
    {
        float v0 = static_cast<float>(r) / rings;
        float v1 = static_cast<float>(r + 1) / rings;
        float phi0 = (v0 - 0.15f) * kPi * 0.92f;
        float phi1 = (v1 - 0.15f) * kPi * 0.92f;

        for (int s = 0; s < sectors; ++s)
        {
            float u0 = static_cast<float>(s) / sectors;
            float u1 = static_cast<float>(s + 1) / sectors;
            float th0 = u0 * 2.0f * kPi;
            float th1 = u1 * 2.0f * kPi;

            auto makeV = [&](float phi, float th, float u, float v) -> MeshVertexGPU {
                // Gentle organic leafy contour
                float wobble = 1.0f + 0.07f * std::sin(th * 5.0f + phi * 3.0f);
                glm::vec3 dir(
                    std::sin(phi) * std::cos(th),
                    std::cos(phi),
                    std::sin(phi) * std::sin(th)
                );
                MeshVertexGPU mv{};
                mv.pos = center + dir * radius * wobble;
                mv.normal = glm::normalize(dir);
                // Sample across the leafy foliage region of the solid dilated bush texture
                mv.uv = glm::vec2(0.5f + (u - 0.5f) * uvScale, 0.5f + (v - 0.5f) * uvScale);
                float aoVert = 0.78f + 0.20f * std::clamp(dir.y * 0.5f + 0.5f, 0.0f, 1.0f);
                mv.color = glm::vec4(tint.r * aoVert, tint.g * aoVert, tint.b * aoVert, 1.0f);
                return mv;
            };

            auto p00 = makeV(phi0, th0, u0, v0);
            auto p10 = makeV(phi0, th1, u1, v0);
            auto p01 = makeV(phi1, th0, u0, v1);
            auto p11 = makeV(phi1, th1, u1, v1);

            out.push_back(p00); out.push_back(p01); out.push_back(p11);
            out.push_back(p00); out.push_back(p11); out.push_back(p10);
        }
    }
}

void AddCrossedLeafCard(std::vector<MeshVertexGPU>& out,
                        float angleRad,
                        float width,
                        float height,
                        float tilt)
{
    float c = std::cos(angleRad);
    float s = std::sin(angleRad);
    glm::vec3 right(c, 0.0f, s);
    glm::vec3 fwd(-s, 0.0f, c);

    glm::vec3 bl = -right * (width * 0.5f) + glm::vec3(0.0f, -0.5f * height, 0.0f);
    glm::vec3 br =  right * (width * 0.5f) + glm::vec3(0.0f, -0.5f * height, 0.0f);
    glm::vec3 tl = -right * (width * 0.5f) + glm::vec3(0.0f,  0.5f * height, 0.0f) + fwd * tilt;
    glm::vec3 tr =  right * (width * 0.5f) + glm::vec3(0.0f,  0.5f * height, 0.0f) + fwd * tilt;

    glm::vec3 n = glm::normalize(glm::vec3(fwd.x, 0.45f, fwd.z));
    auto mk = [&](glm::vec3 p, glm::vec2 uv, glm::vec3 norm) -> MeshVertexGPU {
        MeshVertexGPU v{};
        v.pos = p;
        v.normal = norm;
        v.uv = uv;
        v.color = glm::vec4(1.0f);
        return v;
    };

    // Double sided
    out.push_back(mk(bl, {0.0f, 1.0f}, n));
    out.push_back(mk(br, {1.0f, 1.0f}, n));
    out.push_back(mk(tr, {1.0f, 0.0f}, n));
    out.push_back(mk(bl, {0.0f, 1.0f}, n));
    out.push_back(mk(tr, {1.0f, 0.0f}, n));
    out.push_back(mk(tl, {0.0f, 0.0f}, n));

    glm::vec3 nb = glm::normalize(glm::vec3(-fwd.x, 0.45f, -fwd.z));
    out.push_back(mk(br, {1.0f, 1.0f}, nb));
    out.push_back(mk(bl, {0.0f, 1.0f}, nb));
    out.push_back(mk(tl, {0.0f, 0.0f}, nb));
    out.push_back(mk(br, {1.0f, 1.0f}, nb));
    out.push_back(mk(tl, {0.0f, 0.0f}, nb));
    out.push_back(mk(tr, {1.0f, 0.0f}, nb));
}
} // namespace

ProceduralMeshes::~ProceduralMeshes()
{
    Shutdown();
}

CustomMeshGPU ProceduralMeshes::UploadMesh(const std::vector<MeshVertexGPU>& verts)
{
    CustomMeshGPU m{};
    if (verts.empty()) return m;

    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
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
    m.vertexCount = static_cast<uint32_t>(verts.size());
    return m;
}

void ProceduralMeshes::DestroyMesh(CustomMeshGPU& mesh)
{
    if (mesh.vbo) glDeleteBuffers(1, &mesh.vbo);
    if (mesh.vao) glDeleteVertexArrays(1, &mesh.vao);
    mesh = CustomMeshGPU{};
}

bool ProceduralMeshes::Initialize()
{
    // 1. 3D Bush / Foliage Cluster: lush multi-lobed volumetric leafy canopy (inspired by Zelda PH 3D bushes!)
    // Normalized to [-0.5, +0.5] unit cube so it scales directly to the replaced billboard's width/height!
    {
        std::vector<MeshVertexGPU> bush;
        AddSubdividedDome(bush, { 0.00f,  0.04f,  0.00f}, {0.36f, 0.34f, 0.36f}, 6, 10, 0.42f, {0.95f, 0.98f, 0.94f, 1.0f});
        AddSubdividedDome(bush, { 0.22f, -0.10f,  0.14f}, {0.26f, 0.24f, 0.26f}, 5,  8, 0.36f, {0.90f, 0.95f, 0.89f, 1.0f});
        AddSubdividedDome(bush, {-0.22f, -0.08f,  0.12f}, {0.26f, 0.24f, 0.26f}, 5,  8, 0.36f, {0.90f, 0.95f, 0.89f, 1.0f});
        AddSubdividedDome(bush, { 0.14f, -0.10f, -0.20f}, {0.25f, 0.23f, 0.25f}, 5,  8, 0.36f, {0.88f, 0.93f, 0.87f, 1.0f});
        AddSubdividedDome(bush, {-0.18f, -0.10f, -0.18f}, {0.25f, 0.23f, 0.25f}, 5,  8, 0.36f, {0.88f, 0.93f, 0.87f, 1.0f});
        AddSubdividedDome(bush, { 0.00f,  0.22f,  0.04f}, {0.24f, 0.20f, 0.24f}, 5,  8, 0.34f, {0.99f, 1.01f, 0.96f, 1.0f});
        bushMesh_ = UploadMesh(bush);
    }

    // 2. 3D Grass Tuft: 5 angled overlapping blades
    {
        std::vector<MeshVertexGPU> grass;
        for (int i = 0; i < 5; ++i)
        {
            float ang = static_cast<float>(i) * (kPi / 5.0f);
            AddCrossedLeafCard(grass, ang, 0.95f, 1.0f, 0.14f);
        }
        grassMesh_ = UploadMesh(grass);
    }

    // 3. 3D Tree / Tall Prop: 3 stacked canopy lobes + crossed silhouette cards
    {
        std::vector<MeshVertexGPU> tree;
        for (int i = 0; i < 3; ++i)
            AddCrossedLeafCard(tree, static_cast<float>(i) * (kPi / 3.0f), 0.95f, 1.0f, 0.04f);
        AddSubdividedDome(tree, {0.0f,  0.18f, 0.0f}, {0.38f, 0.30f, 0.38f}, 6, 10, 0.45f, {1.0f, 1.0f, 1.0f, 1.0f});
        AddSubdividedDome(tree, {0.18f, 0.04f, 0.14f}, {0.26f, 0.22f, 0.26f}, 4, 8, 0.35f, {0.94f, 0.96f, 0.94f, 1.0f});
        AddSubdividedDome(tree, {-0.18f, 0.02f, -0.12f}, {0.26f, 0.22f, 0.26f}, 4, 8, 0.35f, {0.94f, 0.96f, 0.94f, 1.0f});
        treeMesh_ = UploadMesh(tree);
    }

    return bushMesh_.vao != 0;
}

void ProceduralMeshes::Shutdown()
{
    DestroyMesh(bushMesh_);
    DestroyMesh(grassMesh_);
    DestroyMesh(treeMesh_);
}

} // namespace reDS
