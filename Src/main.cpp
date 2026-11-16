#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

#include "Utilty/ObjLoader.h"
#include "World.h"

namespace
{

void PrintUsage(const char* executable)
{
    std::cout
        << "SoftRender - CPU software rasterizer\n"
        << "\n"
        << "Usage: " << executable << " [options]\n"
        << "\n"
        << "Options:\n"
        << "  --width <pixels>     Framebuffer width  (default: 1280)\n"
        << "  --height <pixels>    Framebuffer height (default: 720)\n"
        << "  --headless           Use SDL's dummy video driver (no window)\n"
        << "  --snapshot <file>    Render the first frame to a binary PPM file, then exit\n"
        << "  -h, --help           Show this help\n"
        << "\n"
        << "Close the window or press ESC to quit.\n";
}

// 把可执行文件所在目录注册为资产搜索根：这样即使从别的工作目录启动，
// 也能找到仓库里的 assets/（ObjLoader 会向上逐级查找）。
void RegisterExecutableDirectory(const char* executable)
{
    std::error_code errorCode;
    const std::filesystem::path executablePath = std::filesystem::absolute(executable, errorCode);
    if (errorCode || !executablePath.has_parent_path())
    {
        return;
    }
    ObjLoader::AddSearchRoot(executablePath.parent_path().string());
}

} // 命名空间

int main(int argc, char** argv)
{
    ScreenConfig config;

    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];

        if (argument == "--width" && i + 1 < argc)
        {
            config.width = std::atoi(argv[++i]);
        }
        else if (argument == "--height" && i + 1 < argc)
        {
            config.height = std::atoi(argv[++i]);
        }
        else if (argument == "--headless")
        {
            config.headless = true;
        }
        else if (argument == "--snapshot" && i + 1 < argc)
        {
            config.snapshotPath = argv[++i];
        }
        else if (argument == "-h" || argument == "--help")
        {
            PrintUsage(argv[0]);
            return 0;
        }
        else
        {
            std::cerr << "Unknown or incomplete argument: " << argument << "\n\n";
            PrintUsage(argv[0]);
            return 1;
        }
    }

    if (config.width <= 0 || config.height <= 0)
    {
        std::cerr << "Invalid framebuffer size: " << config.width << "x" << config.height << "\n";
        return 1;
    }

    RegisterExecutableDirectory(argv[0]);

    World world;
    if (!world.Initialize(config))
    {
        std::cerr << "Failed to initialize SoftRender.\n";
        return 1;
    }

    world.Run();

    // 快照模式写盘失败时不吞掉错误，让 CI/脚本能通过退出码发现。
    return world.SnapshotFailed() ? 1 : 0;
}
