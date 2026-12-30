#include "Utility/ObjLoader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "Texture/Texture.h"
#include "Utility/PathText.h"

namespace
{
namespace fs = std::filesystem;

// ResolveAssetPath 的搜索根（例如可执行文件所在目录）。
std::vector<fs::path>& SearchRoots()
{
    static std::vector<fs::path> roots;
    return roots;
}

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0)
    {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0)
    {
        text.remove_suffix(1);
    }
    return text;
}

bool StartsWith(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

// 判断一行是否以某个关键字开头：关键字后面必须是空白或者行尾。
// 这样 "v 1 2 3" 和 "v\t1\t2\t3" 都能识别，而 "vt ..." 不会被当成 "v ..."。
bool HasKeyword(std::string_view line, std::string_view keyword)
{
    if (!StartsWith(line, keyword))
    {
        return false;
    }
    return line.size() == keyword.size() ||
           std::isspace(static_cast<unsigned char>(line[keyword.size()])) != 0;
}

// 逐行遍历文本（同时兼容 \r\n，并跳过 UTF-8 BOM）。
template <typename Callback>
void ForEachLine(std::string_view text, Callback&& callback)
{
    if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF")
    {
        text.remove_prefix(3);
    }

    std::size_t begin = 0;
    while (begin <= text.size())
    {
        const std::size_t newline = text.find('\n', begin);
        const std::size_t end = (newline == std::string_view::npos) ? text.size() : newline;
        std::string_view line = text.substr(begin, end - begin);
        if (!line.empty() && line.back() == '\r')
        {
            line.remove_suffix(1);
        }
        callback(line);
        if (newline == std::string_view::npos)
        {
            break;
        }
        begin = newline + 1;
    }
}

// 以空白分隔回调每个 token。
template <typename Callback>
void ForEachToken(std::string_view text, Callback&& callback)
{
    std::size_t cursor = 0;
    while (cursor < text.size())
    {
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor])) != 0)
        {
            ++cursor;
        }
        if (cursor >= text.size())
        {
            break;
        }
        std::size_t end = cursor;
        while (end < text.size() && std::isspace(static_cast<unsigned char>(text[end])) == 0)
        {
            ++end;
        }
        callback(text.substr(cursor, end - cursor));
        cursor = end;
    }
}

// 从 text 的 cursor 处读一个 float。底层是连续的 std::string，strtof 遇到
// 非数字字符（空白、换行、'\0'）就会停下，因此不需要先把行截断成 '\0' 结尾。
bool ParseNextFloat(std::string_view text, std::size_t& cursor, float& value)
{
    while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor])) != 0)
    {
        ++cursor;
    }
    if (cursor >= text.size())
    {
        return false;
    }

    const char* const begin = text.data() + cursor;
    char* parseEnd = nullptr;
    const float parsed = std::strtof(begin, &parseEnd);
    if (parseEnd == begin)
    {
        return false;
    }
    value = parsed;
    cursor += static_cast<std::size_t>(parseEnd - begin);
    return true;
}

bool ParseVec3(std::string_view text, glm::vec3& value)
{
    std::size_t cursor = 0;
    return ParseNextFloat(text, cursor, value.x) &&
           ParseNextFloat(text, cursor, value.y) &&
           ParseNextFloat(text, cursor, value.z);
}

bool ParseFloat(std::string_view text, float& value)
{
    std::size_t cursor = 0;
    return ParseNextFloat(text, cursor, value);
}

bool ParseInt(std::string_view text, std::int32_t& value)
{
    text = Trim(text);
    if (text.empty())
    {
        return false;
    }

    const char* const begin = text.data();
    char* parseEnd = nullptr;
    const long parsed = std::strtol(begin, &parseEnd, 10);
    if (parseEnd == begin)
    {
        return false;
    }
    value = static_cast<std::int32_t>(parsed);
    return true;
}

// 一个 OBJ 顶点引用：v 或 v/vt 或 v//vn 或 v/vt/vn。缺失的分量记为 -1。
struct VertexReference
{
    std::int32_t position = -1;
    std::int32_t texcoord = -1;
    std::int32_t normal = -1;
};

bool ParseVertexReference(std::string_view token, VertexReference& reference)
{
    const std::size_t firstSlash = token.find('/');
    if (firstSlash == std::string_view::npos)
    {
        return ParseInt(token, reference.position);
    }
    if (!ParseInt(token.substr(0, firstSlash), reference.position))
    {
        return false;
    }

    const std::size_t secondSlash = token.find('/', firstSlash + 1);
    if (secondSlash == std::string_view::npos)
    {
        if (firstSlash + 1 < token.size())
        {
            return ParseInt(token.substr(firstSlash + 1), reference.texcoord);
        }
        return true;
    }

    if (secondSlash > firstSlash + 1)
    {
        if (!ParseInt(token.substr(firstSlash + 1, secondSlash - firstSlash - 1), reference.texcoord))
        {
            return false;
        }
    }
    if (secondSlash + 1 < token.size())
    {
        return ParseInt(token.substr(secondSlash + 1), reference.normal);
    }
    return true;
}

// OBJ 索引是 1-based，并且允许负数（相对当前列表末尾）表示“倒数第几个”。
bool ResolveIndex(std::int32_t index, std::size_t count, std::size_t& resolved)
{
    if (index > 0 && static_cast<std::size_t>(index) <= count)
    {
        resolved = static_cast<std::size_t>(index) - 1;
        return true;
    }
    if (index < 0)
    {
        const std::size_t distance = static_cast<std::size_t>(-static_cast<std::int64_t>(index));
        if (distance <= count)
        {
            resolved = count - distance;
            return true;
        }
    }
    return false;
}

// 读取 .mtl 材质库：newmtl / Ka / Kd / Ke / Pr / Pm / map_Kd / map_d / d / Tr，构造成 Material。
// 同名材质重复定义时以最后一次为准（Blender 导出的 mary.mtl 里就有两个同名 "材质"），
// 语义与修复前一致：后定义整体覆盖前一个定义。
void LoadMaterialLibrary(const fs::path& mtlPath,
                         std::unordered_map<std::string, std::size_t>& materialIndex,
                         std::vector<std::shared_ptr<Material>>& materials,
                         std::vector<fs::path>& materialLibraries)
{
    std::ifstream file(mtlPath, std::ios::binary);
    if (!file)
    {
        return; // 材质库缺失不是致命错误：几何体仍然可以加载，用默认白色材质兜底。
    }
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (text.empty())
    {
        return;
    }

    std::int64_t currentMaterial = -1;
    bool hasDissolve = false;
    ForEachLine(text, [&](std::string_view rawLine)
    {
        const std::string_view line = Trim(rawLine);
        if (line.empty() || line.front() == '#')
        {
            return;
        }

        if (HasKeyword(line, "newmtl"))
        {
            const std::string name(Trim(line.substr(6)));
            const auto existing = materialIndex.find(name);
            if (existing != materialIndex.end())
            {
                // 同名材质重复定义：整块重置，保持“后定义覆盖”的旧语义。
                materials[existing->second] = std::make_shared<Material>();
                materials[existing->second]->SetName(name);
                currentMaterial = static_cast<std::int64_t>(existing->second);
            }
            else
            {
                // emplace_back() 只会默认构造一个空的 shared_ptr，必须先 make_shared
                // 再调用成员函数，否则会解引用空指针崩溃。
                materials.push_back(std::make_shared<Material>());
                materials.back()->SetName(name);
                materialIndex.emplace(name, materials.size() - 1);
                currentMaterial = static_cast<std::int64_t>(materials.size() - 1);
                materialLibraries.emplace_back();
            }
            materialLibraries[currentMaterial] = mtlPath;
            hasDissolve = false;
            return;
        }

        if (currentMaterial < 0)
        {
            return;
        }
        Material* material = materials[static_cast<std::size_t>(currentMaterial)].get();

        if (HasKeyword(line, "Kd"))
        {
            glm::vec3 value(1.0f, 1.0f, 1.0f);
            if (ParseVec3(line.substr(2), value))
            {
                material->SetDiffuse(value);
            }
        }
        else if (HasKeyword(line, "Ke"))
        {
            glm::vec3 value(0.0f, 0.0f, 0.0f);
            if (ParseVec3(line.substr(2), value))
            {
                material->SetEmissive(value);
            }
        }
        else if (HasKeyword(line, "Ka"))
        {
            glm::vec3 value(1.0f, 1.0f, 1.0f);
            if (ParseVec3(line.substr(2), value))
            {
                material->SetAmbient(value);
            }
        }
        else if (HasKeyword(line, "Pr"))
        {
            // Pr 是 PBR 材质的粗糙度（0 = 镜面，1 = 完全粗糙）。
            float value = Material::DefaultRoughness;
            if (ParseFloat(line.substr(2), value))
            {
                material->SetRoughness(value);
            }
        }
        else if (HasKeyword(line, "Pm"))
        {
            // Pm 是 PBR 材质的金属度（0 = 非金属，1 = 纯金属）。
            float value = Material::DefaultMetallic;
            if (ParseFloat(line.substr(2), value))
            {
                material->SetMetallic(value);
            }
        }
        else if (HasKeyword(line, "map_Kd"))
        {
            // 这里只记录声明的路径（通常相对 .mtl/.obj 所在目录）；
            // 解析完成后由 ObjLoader::Load 统一解析、解码并按需去重。
            material->SetDiffuseTexturePath(std::string(Trim(line.substr(6))));
        }
        else if (HasKeyword(line, "map_d"))
        {
            const std::string_view path = line.substr(5);
            material->SetOpacityTexturePath(std::string(Trim(path.substr(0, path.find('#')))));
        }
        else if (HasKeyword(line, "d") || (!hasDissolve && HasKeyword(line, "Tr")))
        {
            const bool isDissolve = line.front() == 'd';
            const std::string_view values = line.substr(isDissolve ? 1 : 2);
            float value = 1.0f;
            std::size_t cursor = 0;
            if (ParseNextFloat(values, cursor, value) && std::isfinite(value))
            {
                const auto tail = Trim(values.substr(cursor));
                if (tail.empty() || tail.front() == '#')
                {
                    hasDissolve = isDissolve;
                    material->SetOpacity(isDissolve ? value : 1.0f - value);
                    material->SetAlphaMode(material->GetOpacity() < 1.0f ? AlphaMode::Blend : AlphaMode::Opaque);
                }
            }
        }
    });
}

// 把 path 解析成真实存在的文件或目录：绝对路径直接判断；相对路径依次尝试
// 当前工作目录、注册的搜索根目录，以及它们的各级祖先目录。
fs::path ResolveExistingPath(const fs::path& input, fs::file_type type = fs::file_type::regular)
{
    std::error_code errorCode;
    if (input.empty())
    {
        return {};
    }

    const auto probe = [&errorCode, type](const fs::path& candidate) -> fs::path
    {
        if (fs::status(candidate, errorCode).type() == type)
        {
            return candidate.lexically_normal();
        }
        return {};
    };

    if (input.is_absolute())
    {
        return probe(input);
    }

    std::vector<fs::path> roots;
    const fs::path workingDirectory = fs::current_path(errorCode);
    if (!errorCode && !workingDirectory.empty())
    {
        roots.push_back(workingDirectory);
    }
    for (const fs::path& root : SearchRoots())
    {
        roots.push_back(root);
    }

    for (const fs::path& root : roots)
    {
        for (fs::path directory = root; ; directory = directory.parent_path())
        {
            const fs::path candidate = probe(directory / input);
            if (!candidate.empty())
            {
                return candidate;
            }
            const fs::path parent = directory.parent_path();
            if (parent.empty() || parent == directory)
            {
                break; // 已经到达根目录。
            }
        }
    }
    return {};
}

// 解析材质声明的贴图路径：优先按 OBJ 约定“相对 .obj 所在目录”查找，
// 找不到再退回既有的资产搜索逻辑（当前工作目录 / 注册的搜索根 / 各级祖先目录）。
fs::path ResolveTexturePath(const fs::path& objPath, const std::string& declaredPath)
{
    std::error_code errorCode;
    const auto path = PathFromUtf8(declaredPath);
    const auto relativeToObject = objPath.parent_path() / path;
    if (fs::is_regular_file(relativeToObject, errorCode))
    {
        return relativeToObject.lexically_normal();
    }
    const auto resolved = ResolveExistingPath(path);
    if (!resolved.empty() || path.empty() || path.has_parent_path())
    {
        return resolved;
    }

    // Sponza 的 MTL 写作 SP_LUK.JPG，实际文件为 sp_luk.JPG。区分大小写的文件系统上，
    // 精确查找失败后只在模型同目录匹配文件名，多个同名候选不做猜测。
    fs::path match;
    const auto sameCaseFolded = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
    for (fs::directory_iterator it(objPath.parent_path(), errorCode), end; it != end; it.increment(errorCode))
    {
        const auto name = PathText(it->path().filename());
        if (std::equal(name.begin(), name.end(), declaredPath.begin(), declaredPath.end(), sameCaseFolded) &&
            it->is_regular_file(errorCode))
        {
            if (!match.empty())
            {
                return {};
            }
            match = it->path();
        }
    }
    return match;
}

} // 命名空间

bool ObjLoader::Load(const fs::path& path, ObjMesh& outMesh, std::string* error)
{
    const auto fail = [error](const std::string& message) -> bool
    {
        if (error != nullptr)
        {
            *error = message;
        }
        return false;
    };

    const fs::path objPath = ResolveExistingPath(path);
    if (objPath.empty())
    {
        return fail("找不到模型文件: " + PathText(path));
    }

    std::ifstream file(objPath, std::ios::binary);
    if (!file)
    {
        return fail("无法打开模型文件: " + PathText(objPath));
    }
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (text.empty())
    {
        return fail("模型文件是空的: " + PathText(objPath));
    }

    // 第一遍只收集 mtllib：材质库在 .obj 里出现的位置并不固定，
    // 先统一加载，后面遇到 usemtl 时才能立刻查到颜色。
    std::vector<std::string> materialLibraries;
    ForEachLine(text, [&](std::string_view rawLine)
    {
        const std::string_view line = Trim(rawLine);
        if (HasKeyword(line, "mtllib"))
        {
            const std::string_view library = Trim(line.substr(6));
            if (!library.empty())
            {
                materialLibraries.emplace_back(library);
            }
        }
    });

    std::vector<std::shared_ptr<Material>> materials;
    std::vector<fs::path> materialLibraryPaths;
    std::unordered_map<std::string, std::size_t> materialIndex;
    for (const std::string& library : materialLibraries)
    {
        // .mtl 的路径相对 .obj 所在目录。
        const fs::path libraryPath = objPath.parent_path() / PathFromUtf8(library);
        std::error_code libraryError;
        if (!fs::is_regular_file(libraryPath, libraryError))
        {
            // 材质库缺失不是致命错误：几何体仍然加载，材质退化为默认白色。
            std::cerr << "ObjLoader: warning: material library '" << library
                      << "' not found, materials fall back to default white\n";
        }
        LoadMaterialLibrary(libraryPath, materialIndex, materials, materialLibraryPaths);
    }

    std::vector<glm::vec4> positions;
    std::vector<glm::vec2> texcoords;
    std::vector<glm::vec3> normals;
    positions.reserve(8192);
    texcoords.reserve(8192);
    normals.reserve(8192);

    ObjMesh mesh;
    // 当前面引用的材质下标：没有 usemtl（或名称为空）时用 kNoMaterial 哨兵，
    // 顶点色白色兜底，外观与修复前一致。
    std::uint32_t currentMaterialIndex = kNoMaterial;
    // 当前材质颜色：没有贴图的材质仍然靠它当 albedo（旧管线行为不变）。
    Color currentColor = Color(255, 255, 255, 255);
    std::size_t skippedFaces = 0;

    // 把一个 obj 的 usemtl 名称解析成材质下标；缺失的材质会补一个默认白色材质，
    // 这样外观是确定的（而不是随机/未初始化），同时也记录进 mesh.materials。
    const auto resolveMaterialIndex = [&](const std::string& name) -> std::uint32_t
    {
        if (name.empty())
        {
            return kNoMaterial;
        }
        auto existing = materialIndex.find(name);
        if (existing == materialIndex.end())
        {
            materials.push_back(std::make_shared<Material>());
            materials.back()->SetName(name);
            materialIndex.emplace(name, materials.size() - 1);
            existing = materialIndex.find(name);
        }
        return static_cast<std::uint32_t>(existing->second);
    };

    ForEachLine(text, [&](std::string_view rawLine)
    {
        const std::string_view line = Trim(rawLine);
        if (line.empty() || line.front() == '#')
        {
            return;
        }

        if (HasKeyword(line, "v"))
        {
            glm::vec3 value(0.0f);
            if (ParseVec3(line.substr(1), value))
            {
                positions.emplace_back(value, 1.0f);
            }
            return;
        }
        if (HasKeyword(line, "vt"))
        {
            const std::string_view values = line.substr(2);
            std::size_t cursor = 0;
            glm::vec2 value(0.0f);
            if (ParseNextFloat(values, cursor, value.x) && ParseNextFloat(values, cursor, value.y))
            {
                // UV 方向只在这里翻转一次（OBJ/OpenGL 的 v 以图像底部为原点，
                // 这里统一成下游“v = 0 指向图像顶部行”的约定，采样器不再翻转）。
                value.y = 1.0f - value.y;
                texcoords.push_back(value);
            }
            return;
        }
        if (HasKeyword(line, "vn"))
        {
            glm::vec3 value(0.0f);
            if (ParseVec3(line.substr(2), value))
            {
                normals.push_back(value);
            }
            return;
        }
        if (HasKeyword(line, "f"))
        {
            std::vector<VertexReference> references;
            references.reserve(4);
            bool parseFailed = false;
            ForEachToken(line.substr(1), [&](std::string_view token)
            {
                if (parseFailed)
                {
                    return;
                }
                VertexReference reference;
                if (!ParseVertexReference(token, reference))
                {
                    parseFailed = true;
                    return;
                }
                references.push_back(reference);
            });
            if (parseFailed || references.size() < 3)
            {
                ++skippedFaces;
                return;
            }

            const std::size_t cornerCount = references.size();
            std::vector<std::size_t> positionIndices(cornerCount, 0);
            std::vector<std::size_t> texcoordIndices(cornerCount, 0);
            std::vector<std::size_t> normalIndices(cornerCount, 0);
            bool indexFailed = false;
            for (std::size_t corner = 0; corner < cornerCount; ++corner)
            {
                const VertexReference& reference = references[corner];
                if (!ResolveIndex(reference.position, positions.size(), positionIndices[corner]))
                {
                    indexFailed = true;
                    break;
                }
                if (reference.texcoord >= 0 && !ResolveIndex(reference.texcoord, texcoords.size(), texcoordIndices[corner]))
                {
                    indexFailed = true;
                    break;
                }
                if (reference.normal >= 0 && !ResolveIndex(reference.normal, normals.size(), normalIndices[corner]))
                {
                    indexFailed = true;
                    break;
                }
            }
            if (indexFailed)
            {
                ++skippedFaces;
                return;
            }

            // 面法线兜底：有些 OBJ 没有 vn，用三角形的位置算一个面法线，
            // 保证光照有可用的法线，而不是全零向量。
            glm::vec3 faceNormal(0.0f, 0.0f, 1.0f);
            {
                const glm::vec3 a(positions[positionIndices[0]]);
                const glm::vec3 b(positions[positionIndices[1]]);
                const glm::vec3 c(positions[positionIndices[2]]);
                const glm::vec3 cross = glm::cross(b - a, c - a);
                const float length = glm::length(cross);
                if (length > 1e-8f)
                {
                    faceNormal = cross / length;
                }
            }

            const auto makeVertex = [&](std::size_t corner) -> Vertex
            {
                const VertexReference& reference = references[corner];
                glm::vec3 normal = faceNormal;
                if (reference.normal >= 0 && normalIndices[corner] < normals.size())
                {
                    normal = normals[normalIndices[corner]];
                }
                glm::vec2 uv(0.0f);
                if (reference.texcoord >= 0 && texcoordIndices[corner] < texcoords.size())
                {
                    uv = texcoords[texcoordIndices[corner]];
                }
                return Vertex(positions[positionIndices[corner]], normal, uv, currentColor);
            };

            // 扇形三角化：三角形面只产生一个三角形，四边形面产生两个。
            // 每 push 一个三角形都要同步 push 一个材质下标，保证两者一一对应。
            for (std::size_t corner = 1; corner + 1 < cornerCount; ++corner)
            {
                mesh.triangles.push_back({ makeVertex(0), makeVertex(corner), makeVertex(corner + 1) });
                mesh.triangleMaterialIndices.push_back(currentMaterialIndex);
            }
            return;
        }
        if (HasKeyword(line, "usemtl"))
        {
            currentMaterialIndex = resolveMaterialIndex(std::string(Trim(line.substr(6))));
            currentColor = (currentMaterialIndex == kNoMaterial)
                               ? Color(255, 255, 255, 255)
                               : materials[currentMaterialIndex]->ToVertexColor();
            return;
        }
        if (HasKeyword(line, "o") && mesh.name.empty())
        {
            mesh.name = std::string(Trim(line.substr(1)));
            return;
        }
        if (HasKeyword(line, "g") && mesh.name.empty())
        {
            mesh.name = std::string(Trim(line.substr(1)));
            return;
        }
        // s / mtllib / 其它指令：忽略。
    });

    if (mesh.triangles.empty())
    {
        return fail("模型里没有解析到任何三角形: " + PathText(objPath));
    }

    // 一致性断言：扇形三角化每 push 一个三角形都必须同步 push 一个材质下标，
    // 否则“第 i 个三角形 -> 材质 -> 贴图”会整体错位（例如 202 贴片会被贴上身体贴图）。
    if (mesh.triangleMaterialIndices.size() != mesh.triangles.size())
    {
        return fail("内部错误：三角形数量(" + std::to_string(mesh.triangles.size()) +
                    ")与材质索引数量(" + std::to_string(mesh.triangleMaterialIndices.size()) + ")不一致");
    }

    if (mesh.name.empty())
    {
        mesh.name = PathText(objPath.stem());
    }

    mesh.materials = std::move(materials);

    // 只绑定被面引用的贴图。同一路径按颜色、线性遮罩用途分别去重。
    std::unordered_set<std::uint32_t> usedMaterialIndices;
    usedMaterialIndices.reserve(mesh.materials.size());
    for (const std::uint32_t usedIndex : mesh.triangleMaterialIndices)
    {
        if (usedIndex != kNoMaterial)
        {
            usedMaterialIndices.insert(usedIndex);
        }
    }

    std::unordered_map<fs::path, std::shared_ptr<Texture2D>> textureCache;
    std::unordered_map<fs::path, std::shared_ptr<Texture2D>> opacityCache;
    std::size_t texturedMaterialCount = 0;
    const auto loadTexture = [&](const std::string& declaredPath, std::uint32_t usedIndex,
                                 Texture2D::Usage usage) -> std::shared_ptr<Texture2D>
    {
        if (declaredPath.empty())
        {
            return nullptr;
        }
        const bool isOpacity = usage == Texture2D::Usage::Opacity;
        fs::path texturePath;
        if (isOpacity && usedIndex < materialLibraryPaths.size())
        {
            std::error_code pathError;
            const fs::path candidate = materialLibraryPaths[usedIndex].parent_path() / PathFromUtf8(declaredPath);
            if (fs::is_regular_file(candidate, pathError))
            {
                texturePath = candidate.lexically_normal();
            }
        }
        if (texturePath.empty())
        {
            texturePath = ResolveTexturePath(objPath, declaredPath);
        }
        if (texturePath.empty())
        {
            // 贴图缺失时保留材质参数与原始声明。
            std::cerr << "ObjLoader: warning: cannot resolve texture '" << declaredPath
                      << "' for material[" << usedIndex << "]\n";
            return nullptr;
        }

        auto& cache = isOpacity ? opacityCache : textureCache;
        auto [entry, inserted] = cache.try_emplace(texturePath);
        if (inserted)
        {
            auto texture = std::make_shared<Texture2D>();
            std::string textureError;
            if (texture->LoadFromFile(texturePath, &textureError, usage))
            {
                entry->second = std::move(texture);
            }
            else
            {
                std::cerr << "ObjLoader: warning: failed to load texture '" << PathText(texturePath)
                          << "' for material[" << usedIndex << "]: " << textureError << "\n";
            }
        }
        return entry->second;
    };
    for (const std::uint32_t usedIndex : usedMaterialIndices)
    {
        Material& material = *mesh.materials[usedIndex];
        material.SetDiffuseTexture(loadTexture(material.GetDiffuseTexturePath(), usedIndex, Texture2D::Usage::Color));
        texturedMaterialCount += material.HasDiffuseTexture();
        material.SetOpacityTexture(loadTexture(material.GetOpacityTexturePath(), usedIndex, Texture2D::Usage::Opacity));
        if (material.GetOpacityTexture())
        {
            material.SetAlphaMode(AlphaMode::Blend);
        }
    }

    if (texturedMaterialCount > 0)
    {
        // 只打印计数与下标类信息，避免 Windows 控制台输出 UTF-8 材质名乱码。
        std::cout << "ObjLoader: bound diffuse texture for " << texturedMaterialCount
                  << " referenced material(s)\n";
    }

    // 包围盒用顶点列表整体计算（模型空间）。
    mesh.boundsMin = glm::vec3(std::numeric_limits<float>::max());
    mesh.boundsMax = glm::vec3(std::numeric_limits<float>::lowest());
    for (const glm::vec4& position : positions)
    {
        mesh.boundsMin = glm::min(mesh.boundsMin, glm::vec3(position));
        mesh.boundsMax = glm::max(mesh.boundsMax, glm::vec3(position));
    }

    // 被跳过的面数作为诊断信息留在结果里（mary.obj 是 0），不影响加载成功。
    mesh.skippedFaceCount = skippedFaces;

    outMesh = std::move(mesh);
    return true;
}

fs::path ObjLoader::ResolveAssetPath(const fs::path& path)
{
    return ResolveExistingPath(path);
}

fs::path ObjLoader::ResolveAssetDirectory(const fs::path& path)
{
    return ResolveExistingPath(path, fs::file_type::directory);
}

void ObjLoader::AddSearchRoot(const fs::path& directory)
{
    if (directory.empty())
    {
        return;
    }

    std::error_code errorCode;
    fs::path absolute = directory;
    if (!absolute.is_absolute())
    {
        absolute = fs::absolute(absolute, errorCode);
        if (errorCode)
        {
            return;
        }
    }
    absolute = absolute.lexically_normal();

    std::vector<fs::path>& roots = SearchRoots();
    if (std::find(roots.begin(), roots.end(), absolute) == roots.end())
    {
        roots.push_back(std::move(absolute));
    }
}

void ObjLoader::ClearSearchRoots()
{
    SearchRoots().clear();
}
