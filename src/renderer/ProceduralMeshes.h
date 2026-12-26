#pragma once

#include <cstdint>
#include "core/AssetManager.h"

namespace reDS
{

class ProceduralMeshes
{
public:
    ProceduralMeshes() = default;
    ~ProceduralMeshes();

    bool Initialize();
    void Shutdown();

    const CustomMeshGPU& GetBushMesh() const { return bushMesh_; }
    const CustomMeshGPU& GetGrassMesh() const { return grassMesh_; }
    const CustomMeshGPU& GetTreeMesh() const { return treeMesh_; }

private:
    CustomMeshGPU UploadMesh(const std::vector<MeshVertexGPU>& verts);
    void DestroyMesh(CustomMeshGPU& mesh);

    CustomMeshGPU bushMesh_{};
    CustomMeshGPU grassMesh_{};
    CustomMeshGPU treeMesh_{};
};

} // namespace reDS
