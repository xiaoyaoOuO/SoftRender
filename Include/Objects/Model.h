#pragma once
#include <array>
#include <string>
#include <vector>

#include "glm/glm.hpp"
#include "Objects/Object.h"
#include "Utility/ObjLoader.h"

// 从 .obj 加载的网格物体。
// getVertices() 把模型空间的三角形乘上模型矩阵（与 Triangle 相同的顺序：
// 平移 -> 绕 X/Y/Z 旋转 -> 缩放），并按 Object 的约定返回世界空间顶点。
class Model : public Object
{
public:
    Model();
    explicit Model(const std::string& objPath);
    virtual ~Model();

    // 加载模型。path 规则见 ObjLoader::Load：支持绝对路径、相对工作目录的路径
    // 以及 "assets/mary/mary.obj" 这类资产相对路径。
    bool Load(const std::filesystem::path& objPath, std::string* error = nullptr);
    bool IsLoaded() const { return loaded; }

    const ObjMesh& GetMesh() const { return mesh; }
    ObjMesh& GetMesh() { return mesh; }

    // 模型空间包围盒（未做模型变换），可用于取景/缩放。
    glm::vec3 GetLocalBoundsCenter() const { return mesh.GetBoundsCenter(); }
    glm::vec3 GetLocalBoundsSize() const { return mesh.GetBoundsSize(); }

    std::vector<std::array<Vertex, 3>> getVertices() const override;
    void GetWorldTriangles(std::vector<std::array<Vertex, 3>>& triangles, PthreadPool* workers) const override;

    // 面级材质：用 ObjMesh::triangleMaterialIndices 查材质表。
    const Material* GetTriangleMaterial(std::size_t triangleIndex) const override;

private:
    ObjMesh mesh;
    bool loaded = false;
};
