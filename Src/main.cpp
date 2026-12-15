#include <charconv>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

#include "Utility/ObjLoader.h"
#include "Utility/RenderCommon.h"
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
        << "  --threads <count>    Render threads (auto: min(logical CPUs, 12), at least 1)\n"
        << "                       1 uses the main thread; N > 1 starts N workers\n"
        << "  --scene <name>       character (default), iblgrid or ltc\n"
        << "  --environment <dir>  Environment directory or off (ltc: off, others: assets/cubemap/GraceCathedral)\n"
        << "  --ibl <mode>         full (default), diffuse, specular, or off (sky only)\n"
        << "  --aa <mode>          taa (default), fxaa, or off\n"
        << "  --headless           Use SDL's dummy video driver (no window)\n"
        << "  --snapshot <file>    Save a binary PPM and exit (TAA accumulates 8 samples)\n"
        << "  --diagnostics        Report per-frame rasterization and texture sampling counts\n"
        << "  --time <seconds>     Start the animation at the given time (>= 0, seconds);\n"
        << "                       makes --snapshot deterministic: same --time, same frame\n"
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

template<class Integer>
bool ParsePositiveInteger(std::string_view value, Integer& result)
{
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && result > 0;
}

} // 命名空间

int main(int argc, char** argv)
{
    ScreenConfig config;

    WorldSettings settings;
    bool explicitEnvironment = false;

    // --time：动画起始时刻（秒），用于确定性快照。
    float startTime = 0.0f;

    for (int i = 1; i < argc; ++i)
    {
        const std::string_view argument = argv[i];

        if (argument == "--width" || argument == "--height" || argument == "--threads")
        {
            if (i + 1 >= argc)
            {
                std::cerr << "Missing value for " << argument << '\n';
                return 1;
            }
            const std::string_view value = argv[++i];
            const bool valid = argument == "--threads"
                ? ParsePositiveInteger(value, settings.threadCount)
                : ParsePositiveInteger(value, argument == "--width" ? config.width : config.height);
            if (!valid)
            {
                std::cerr << "Invalid value for " << argument << ": '" << value << "' (expected a positive integer)\n";
                return 1;
            }
        }
        else if (argument == "--scene" || argument == "--environment" || argument == "--ibl" || argument == "--aa")
        {
            if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with('-'))
            {
                std::cerr << "Missing value for " << argument << '\n';
                return 1;
            }
            const std::string_view value = argv[++i];
            if (argument == "--environment" && !value.empty())
            {
                settings.environmentDirectory = value;
                explicitEnvironment = true;
            }
            else if (argument == "--scene" && value == "character")
            {
                settings.sceneKind = SceneKind::Character;
            }
            else if (argument == "--scene" && value == "ltc")
            {
                settings.sceneKind = SceneKind::Ltc;
            }
            else if (argument == "--scene" && value == "iblgrid")
            {
                settings.sceneKind = SceneKind::IblGrid;
            }
            else if (argument == "--ibl" && value == "full")
            {
                settings.iblMode = IblMode::Full;
            }
            else if (argument == "--ibl" && value == "diffuse")
            {
                settings.iblMode = IblMode::Diffuse;
            }
            else if (argument == "--ibl" && value == "specular")
            {
                settings.iblMode = IblMode::Specular;
            }
            else if (argument == "--ibl" && value == "off")
            {
                settings.iblMode = IblMode::Off;
            }
            else if (argument == "--aa" && value == "taa")
            {
                settings.antiAliasing = AntiAliasingMode::Taa;
            }
            else if (argument == "--aa" && value == "fxaa")
            {
                settings.antiAliasing = AntiAliasingMode::Fxaa;
            }
            else if (argument == "--aa" && value == "off")
            {
                settings.antiAliasing = AntiAliasingMode::Off;
            }
            else
            {
                std::cerr << "Invalid value for " << argument << ": '" << value << "'\n";
                return 1;
            }
        }
        else if (argument == "--headless")
        {
            config.headless = true;
        }
        else if (argument == "--snapshot" && i + 1 < argc)
        {
            config.snapshotPath = argv[++i];
        }
        else if (argument == "--time")
        {
            // 显式处理缺参数/非法值，给出比通用 "unknown argument" 更准确的报错。
            if (i + 1 >= argc)
            {
                std::cerr << "Missing value for --time\n\n";
                PrintUsage(argv[0]);
                return 1;
            }
            const char* timeText = argv[++i];
            if (!RenderCommon::ParseTimeSeconds(timeText, &startTime))
            {
                std::cerr << "Invalid value for --time: '" << timeText
                          << "' (expected a non-negative number of seconds)\n";
                return 1;
            }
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

    if (!explicitEnvironment && settings.sceneKind == SceneKind::Ltc)
        settings.environmentDirectory = "off";
    RegisterExecutableDirectory(argv[0]);

    World world;
    // --time 也必须在 Initialize 之前设置：它决定动画起始时刻（首帧旋转 = 30°/s × time）。
    world.SetStartTime(startTime);

    if (!world.Initialize(config, settings))
    {
        std::cerr << "Failed to initialize SoftRender.\n";
        return 1;
    }

    world.Run();

    // 快照模式写盘失败时不吞掉错误，让 CI/脚本能通过退出码发现。
    return world.SnapshotFailed() ? 1 : 0;
}
