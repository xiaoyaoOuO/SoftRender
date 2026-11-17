#include "Objects/Model.h"

#include <cstdint>
#include <glm/gtc/matrix_transform.hpp>
#include <utility>

Model::Model() = default;

Model::Model(const std::string& objPath)
{
    Load(objPath);
}

Model::~Model() = default;

bool Model::Load(const std::string& objPath, std::string* error)
{
    ObjMesh newMesh;
    if (!ObjLoader::Load(objPath, newMesh, error))
    {
        loaded = false;
        return false;
    }

    mesh = std::move(newMesh);
    loaded = true;
    return true;
}

std::vector<std::array<Vertex, 3>> Model::getVertices() const
{
    std::vector<std::array<Vertex, 3>> vertices;
    if (!loaded)
    {
        return vertices;
    }

    // 模型矩阵：平移 -> 旋转（X、Y、Z）-> 缩放。与 Triangle 保持一致，
    // 意味着旋转是绕物体自身的原点（模型空间原点）进行的。
    glm::mat4 modelMatrix = glm::mat4(1.0f);
    modelMatrix = glm::translate(modelMatrix, glm::vec3(position));
    modelMatrix = glm::rotate(modelMatrix, glm::radians(rotation.x), glm::vec3(1.0f, 0.0f, 0.0f));
    modelMatrix = glm::rotate(modelMatrix, glm::radians(rotation.y), glm::vec3(0.0f, 1.0f, 0.0f));
    modelMatrix = glm::rotate(modelMatrix, glm::radians(rotation.z), glm::vec3(0.0f, 0.0f, 1.0f));
    modelMatrix = glm::scale(modelMatrix, scale);

    // 法线矩阵：逆转置的 3x3 部分。整帧只需要算一次，
    // 不必让每个顶点都去求一次 mat4 的逆转置。
    const glm::mat3 normalMatrix = glm::mat3(glm::transpose(glm::inverse(modelMatrix)));

    vertices.reserve(mesh.triangles.size());
    for (const std::array<Vertex, 3>& triangle : mesh.triangles)
    {
        std::array<Vertex, 3> transformedTriangle;
        for (int i = 0; i < 3; ++i)
        {
            const Vertex& vertex = triangle[i];
            // 位置进世界空间；法线用逆转置变换（非均匀缩放时仍然垂直于表面），
            // 语义与 Vertex::operator* 完全一致，只是把法线矩阵提到了循环外。
            const glm::vec4 worldPosition = modelMatrix * vertex.getPosition();
            const glm::vec3 worldNormal = glm::normalize(normalMatrix * vertex.getNormal());
            transformedTriangle[i] = Vertex(worldPosition, worldNormal, vertex.getUv(), vertex.getColor());
        }
        vertices.push_back(transformedTriangle);
    }
    return vertices;
}

std::shared_ptr<const Material> Model::GetTriangleMaterial(std::size_t triangleIndex) const
{
    // getVertices() 按 mesh.triangles 的原顺序返回三角形
    if (!loaded || triangleIndex >= mesh.triangleMaterialIndices.size())
    {
        return nullptr;
    }

    const std::uint32_t materialIndex = mesh.triangleMaterialIndices[triangleIndex];
    if (materialIndex == kNoMaterial || materialIndex >= mesh.materials.size())
    {
        return nullptr;
    }
    return mesh.materials[materialIndex];
}
