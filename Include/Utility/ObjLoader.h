#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

#include "glm/glm.hpp"
#include "Color/Color.h"
#include "Material/Material.h"
#include "Vertex/Vertex.h"

// 贴图按“材质”绑定（不是按物体）：同一个模型的不同材质可以各自持有不同贴图。
using ObjMaterial = Material;

// triangleMaterialIndices 里的哨兵值：该三角形没有引用任何材质
inline constexpr std::uint32_t kNoMaterial = std::numeric_limits<std::uint32_t>::max();

// 一次 OBJ 加载的结果。三角形顶点位于模型空间（还没有乘模型矩阵）。
struct ObjMesh
{
    std::string name;
    std::vector<std::array<Vertex, 3>> triangles;
    std::vector<std::uint32_t> triangleMaterialIndices;// 与 triangles 等长：第 i 个三角形使用的材质下标（对应 materials）
    std::vector<std::shared_ptr<Material>> materials; // 被 usemtl 真正引用到的材质（含为缺失材质合成的默认材质）
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    std::size_t skippedFaceCount = 0; // 因索引越界/格式错误被跳过的面数（正常情况下是 0）

    std::size_t GetTriangleCount() const { return triangles.size(); }
    glm::vec3 GetBoundsCenter() const { return (boundsMin + boundsMax) * 0.5f; }
    glm::vec3 GetBoundsSize() const { return boundsMax - boundsMin; }
};

// OBJ 加载器。支持 .obj 的一个实用子集：
//   v / vt / vn、f（三角形或多边形，会扇形三角化，支持负索引）、
//   usemtl / mtllib（材质库）、o / g（对象名）、# 注释与 s（忽略）。
// 材质库的 Ka/Kd/Ks/Ns/map_Kd 会被读进 Material；解析完成后只对“被三角形引用
// 且声明了 map_Kd”的材质解码贴图（同一路径只解码一次），加载失败只 warning，
// 模型仍以顶点色渲染。
class ObjLoader
{
public:
    // 加载 path 指向的 .obj，并自动解析它 mtllib 引用的同目录 .mtl。
    // path 可以是绝对路径、相对当前工作目录的路径，或 "assets/..." 这类资产相对路径
    // （会依次在当前工作目录、已注册的搜索根以及它们的各层祖先目录里查找）。
    // 失败时返回 false，并把原因写进 error（error 可以为空）。
    static bool Load(const std::filesystem::path& path, ObjMesh& outMesh, std::string* error = nullptr);

    // 把资产相对路径解析成磁盘上的真实路径；找不到时返回空字符串。
    static std::filesystem::path ResolveAssetPath(const std::filesystem::path& path);
    static std::filesystem::path ResolveAssetDirectory(const std::filesystem::path& path);

    // 追加一个资产搜索根（例如可执行文件所在目录），供文件和目录查找使用。
    static void AddSearchRoot(const std::string& directory);
    static void ClearSearchRoots();
};
