#include "Platform/AndroidAssets.h"

#include <SDL.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace
{
namespace fs = std::filesystem;

// SDL 在 Android 上能直接读取 APK 内文件。解包到独立目录，避免覆盖同名用户资源。
auto LoadAsset(const std::string& name, std::size_t& size)
{
    auto* data = static_cast<char*>(SDL_LoadFile(name.c_str(), &size));
    if (!data)
    {
        throw std::runtime_error("APK asset " + name + ": " + SDL_GetError());
    }
    return std::unique_ptr<char, decltype(&SDL_free)>(data, SDL_free);
}

void Install(const std::vector<std::string>& files, const fs::path& destination, const std::string& version)
{
    // 只有全部文件成功写入后才能发布版本号。失败或异常退出时下次启动重试。
    fs::remove_all(destination);
    fs::create_directories(destination);
    for (const auto& name : files)
    {
        std::size_t size{};
        const auto data = LoadAsset(name, size);
        const auto output = destination / name;
        fs::create_directories(output.parent_path());
        std::ofstream file(output, std::ios::binary);
        file.write(data.get(), static_cast<std::streamsize>(size));
        file.close();
        if (!file)
        {
            throw std::runtime_error("Failed to extract " + name);
        }
    }
    std::ofstream marker(destination / ".version");
    marker << version;
    marker.close();
    if (!marker)
    {
        throw std::runtime_error("Failed to publish Android assets");
    }
}
} // namespace

void PrepareAndroidAssets()
{
    const auto* storage = SDL_AndroidGetInternalStoragePath();
    if (!storage || !fs::path(storage).is_absolute())
    {
        throw std::runtime_error("Android internal storage unavailable");
    }
    const fs::path destination = fs::path(storage) / "SoftRenderBundle";
    std::size_t size{};
    const auto data = LoadAsset("runtime.index", size);
    std::istringstream manifest(std::string(data.get(), size));
    std::string version, installed;
    if (!(manifest >> version) || version.size() != 64)
    {
        throw std::runtime_error("Missing or invalid APK asset index");
    }
    std::ifstream(destination / ".version") >> installed;
    bool complete = installed == version;
    std::vector<std::string> files;
    std::string name;
    while (std::getline(manifest, name))
    {
        if (name.ends_with('\r'))
        {
            name.pop_back();
        }
        if (name.empty())
        {
            continue;
        }
        const fs::path path(name);
        if (!name.starts_with("assets/") || path.lexically_normal() != path)
        {
            throw std::runtime_error("Invalid APK asset path: " + name);
        }
        complete = complete && fs::is_regular_file(destination / path);
        files.push_back(name);
    }
    if (files.empty())
    {
        throw std::runtime_error("No assets in APK index");
    }
    if (!complete)
    {
        Install(files, destination, version);
    }
    fs::current_path(destination);
}
