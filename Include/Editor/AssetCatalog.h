#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct EditorAsset
{
    std::filesystem::path path;
    std::string label;
};

// 只识别资源的目录结构与扩展名，选中后再交给现有加载器解码。
struct AssetCatalog
{
    std::vector<EditorAsset> models;
    std::vector<EditorAsset> skyboxes;
    std::string scanError;

    void Scan();
};

