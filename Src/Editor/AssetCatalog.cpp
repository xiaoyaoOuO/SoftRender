#include "Editor/AssetCatalog.h"

#include "Texture/Environment.h"
#include "Utility/ObjLoader.h"
#include "Utility/PathText.h"

#include <algorithm>
#include <cctype>

namespace fs = std::filesystem;

void AssetCatalog::Scan()
{
    models.clear();
    skyboxes.clear();
    scanError.clear();

    const fs::path root = ObjLoader::ResolveAssetDirectory("assets");
    if (root.empty())
    {
        scanError = "Assets directory not found.";
        return;
    }

    if (Environment::HasSkyFaces(root))
    {
        skyboxes.push_back({root, "assets/"});
    }
    std::error_code error;
    fs::recursive_directory_iterator entry(root, fs::directory_options::skip_permission_denied, error);
    const fs::recursive_directory_iterator end;
    for (; !error && entry != end; entry.increment(error))
    {
        std::error_code typeError;
        const fs::path& path = entry->path();
        if (entry->is_directory(typeError) && Environment::HasSkyFaces(path))
        {
            skyboxes.push_back({path, PathText(path.lexically_relative(root))});
        }
        else if (entry->is_regular_file(typeError))
        {
            std::string extension = PathText(path.extension());
            std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
                return static_cast<char>(std::tolower(value));
            });
            if (extension == ".obj")
            {
                models.push_back({path, PathText(path.lexically_relative(root))});
            }
        }
    }
    if (error)
    {
        scanError = "Asset scan incomplete: " + error.message();
    }

    std::ranges::sort(models, {}, &EditorAsset::label);
    std::ranges::sort(skyboxes, {}, &EditorAsset::label);
}
