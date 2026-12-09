#include "Objects/Model.h"
#include "Utility/PthreadPool.h"

#include <cstdint>
#include <utility>

Model::Model() = default;

Model::Model(const std::string& objPath)
{
    Load(objPath);
}

Model::~Model() = default;

bool Model::Load(const std::filesystem::path& objPath, std::string* error)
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
    GetWorldTriangles(vertices, nullptr);
    return vertices;
}

void Model::GetWorldTriangles(std::vector<std::array<Vertex, 3>>& vertices, PthreadPool* workers) const
{
    if (!loaded)
    {
        vertices.clear();
        return;
    }

    const glm::mat4 modelMatrix = GetModelMatrix();

    // 法线矩阵：逆转置的 3x3 部分。整帧只需要算一次，
    // 不必让每个顶点都去求一次 mat4 的逆转置。
    const glm::mat3 normalMatrix = glm::mat3(glm::transpose(glm::inverse(modelMatrix)));

    vertices.resize(mesh.triangles.size());
    const auto transform = [&](std::size_t begin, std::size_t end) {
        for (std::size_t triangleIndex = begin; triangleIndex < end; ++triangleIndex)
        {
            const auto& triangle = mesh.triangles[triangleIndex];
            auto& transformed = vertices[triangleIndex];
            for (int i = 0; i < 3; ++i)
            {
                const Vertex& vertex = triangle[i];
                const glm::vec4 worldPosition = modelMatrix * vertex.getPosition();
                const glm::vec3 worldNormal = glm::normalize(normalMatrix * vertex.getNormal());
                transformed[i] = Vertex(worldPosition, worldNormal, vertex.getUv(), vertex.getColor());
            }
        }
    };
    if (workers != nullptr)
    {
        workers->RunRanges(vertices.size(), 256, transform);
    }
    else
    {
        transform(0, vertices.size());
    }
}

const Material* Model::GetTriangleMaterial(std::size_t triangleIndex) const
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
    return mesh.materials[materialIndex].get();
}
