#pragma once
#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "glm/glm.hpp"
#include "Color/Color.h"
#include "Vertex/Vertex.h"

// .mtl 材质中当前渲染管线会用到的子集。
// 纹理（map_Kd）只记录路径：渲染器还没有纹理采样，顶点颜色用的是漫反射色 Kd。
struct ObjMaterial
{
    std::string name;
    glm::vec3 ambient{1.0f, 1.0f, 1.0f};  // Ka
    glm::vec3 diffuse{1.0f, 1.0f, 1.0f};  // Kd
    glm::vec3 specular{0.0f, 0.0f, 0.0f}; // Ks
    float shininess = 1.0f;               // Ns
    std::string diffuseTexture;           // map_Kd（当前未采样，仅保留信息）

    // 把 Kd 从 [0, 1] 映射成顶点颜色 [0, 255]（越界钳制）。
    Color ToVertexColor() const;
};

// 一次 OBJ 加载的结果。三角形顶点位于模型空间（还没有乘模型矩阵）。
struct ObjMesh
{
    std::string name;
    std::vector<std::array<Vertex, 3>> triangles;
    std::vector<ObjMaterial> materials; // 被 usemtl 真正引用到的材质（含为缺失材质合成的默认材质）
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
class ObjLoader
{
public:
    // 加载 path 指向的 .obj，并自动解析它 mtllib 引用的同目录 .mtl。
    // path 可以是绝对路径、相对当前工作目录的路径，或 "assets/..." 这类资产相对路径
    // （会依次在当前工作目录、已注册的搜索根以及它们的各层祖先目录里查找）。
    // 失败时返回 false，并把原因写进 error（error 可以为空）。
    static bool Load(const std::string& path, ObjMesh& outMesh, std::string* error = nullptr);

    // 把资产相对路径解析成磁盘上的真实路径；找不到时返回空字符串。
    static std::string ResolveAssetPath(const std::string& path);

    // 追加一个资产搜索根（例如可执行文件所在目录），供 ResolveAssetPath 使用。
    static void AddSearchRoot(const std::string& directory);
    static void ClearSearchRoots();
};
