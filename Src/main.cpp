#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

#include "Utility/ObjLoader.h"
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
        << "  --threads <count>    CPU worker count (default: auto; 1 runs on the main thread)\n"
        << "  --environment <dir|off>  Environment asset directory (default: "
        << World::DefaultEnvironmentDirectory << ")\n"
        << "  --ibl <full|diffuse|specular|off>  IBL components to load (default: full)\n"
        << "  --scene <character|iblgrid>  Scene to build (default: character).\n"
        << "                       iblgrid renders 3x8 metal spheres with roughness 0 -> 1\n"
        << "                       (left -> right) against the environment, for IBL inspection\n"
        << "  --headless           Use SDL's dummy video driver (no window)\n"
        << "  --snapshot <file>    Render the first frame to a binary PPM file, then exit\n"
        << "  --benchmark <frames> Render N frames headless, print average ms/frame, then exit\n"
        << "  --time <seconds>     Start the animation at the given time (>= 0, seconds);\n"
        << "                       makes --snapshot deterministic: same --time, same frame\n"
        << "  -h, --help           Show this help\n"
        << "\n"
        << "Close the window or press ESC to quit.\n";
}

// 解析 --time 的取值：必须是完整的非负十进制浮点数（允许小数/科学计数法），
// 拒绝缺省、尾部垃圾、负数、inf/nan 和溢出。
bool ParseTimeSeconds(const char* text, float* seconds)
{
    if (text == nullptr || text[0] == '\0')
    {
        return false;
    }

    char* end = nullptr;
    errno = 0;
    const float value = std::strtof(text, &end);
    if (end == text || *end != '\0' || errno == ERANGE || !std::isfinite(value) || value < 0.0f)
    {
        return false;
    }

    *seconds = value;
    return true;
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

    // 渲染管线调试开关（见 --help）
    bool benchmarkRequested = false;
    int benchmarkFrames = 0;
    unsigned threadCount = 0;
    std::string environmentDirectory = World::DefaultEnvironmentDirectory;
    IblMode iblMode = IblMode::Full;
    SceneKind sceneKind = SceneKind::Character;

    // --time：动画起始时刻（秒），用于确定性快照。
    float startTime = 0.0f;
    bool startTimeSpecified = false;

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
        else if (argument == "--threads" && i + 1 < argc)
        {
            const std::string_view value = argv[++i];
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), threadCount);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() || threadCount == 0)
            {
                std::cerr << "Invalid thread count: '" << value << "' (expected a positive integer)\n";
                return 1;
            }
        }
        else if (argument == "--environment")
        {
            if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with("--") || argv[i + 1][0] == '\0')
            {
                std::cerr << "Missing directory or 'off' for --environment\n";
                return 1;
            }
            environmentDirectory = argv[++i];
        }
        else if (argument == "--ibl")
        {
            const std::string_view mode = i + 1 < argc ? argv[++i] : "";
            if (mode == "full")
            {
                iblMode = IblMode::Full;
            }
            else if (mode == "diffuse")
            {
                iblMode = IblMode::Diffuse;
            }
            else if (mode == "specular")
            {
                iblMode = IblMode::Specular;
            }
            else if (mode == "off")
            {
                iblMode = IblMode::Off;
            }
            else
            {
                std::cerr << "Invalid --ibl mode (expected full, diffuse, specular, or off)\n";
                return 1;
            }
        }
        else if (argument == "--scene")
        {
            const std::string_view scene = i + 1 < argc ? argv[++i] : "";
            if (scene == "character")
            {
                sceneKind = SceneKind::Character;
            }
            else if (scene == "iblgrid")
            {
                sceneKind = SceneKind::IblGrid;
            }
            else
            {
                std::cerr << "Invalid --scene value (expected character or iblgrid)\n";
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
        else if (argument == "--benchmark" && i + 1 < argc)
        {
            benchmarkRequested = true;
            benchmarkFrames = std::atoi(argv[++i]);
            // 基准测试只看渲染耗时，不需要可见窗口（也不希望受窗口 vsync 影响）。
            config.headless = true;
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
            if (!ParseTimeSeconds(timeText, &startTime))
            {
                std::cerr << "Invalid value for --time: '" << timeText
                          << "' (expected a non-negative number of seconds)\n";
                return 1;
            }
            startTimeSpecified = true;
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

    if (benchmarkRequested && benchmarkFrames <= 0)
    {
        std::cerr << "Invalid benchmark frame count: " << benchmarkFrames << "\n";
        return 1;
    }
    if (benchmarkRequested && !config.snapshotPath.empty())
    {
        // 快照模式渲染一帧就退出，与“连渲 N 帧取平均”的语义冲突。
        std::cerr << "--benchmark cannot be combined with --snapshot\n";
        return 1;
    }

    RegisterExecutableDirectory(argv[0]);

    World world;
    // --time 也必须在 Initialize 之前设置：它决定动画起始时刻（首帧旋转 = 30°/s × time）。
    if (startTimeSpecified)
    {
        world.SetStartTime(startTime);
    }

    if (!world.Initialize(config, threadCount, environmentDirectory, iblMode, sceneKind))
    {
        std::cerr << "Failed to initialize SoftRender.\n";
        return 1;
    }

    if (benchmarkRequested)
    {
        using Clock = std::chrono::steady_clock;

        // 用固定步长驱动动画，避免把实际耗时反馈进场景状态；预热一帧，
        // 让第一帧里的一次性开销（缓冲分配、SDL 纹理上传等）不计入平均值。
        constexpr float FIXED_DELTA_TIME = 1.0f / 60.0f;
        world.Tick(FIXED_DELTA_TIME);

        const Clock::time_point startTime = Clock::now();
        for (int frame = 0; frame < benchmarkFrames; ++frame)
        {
            world.Tick(FIXED_DELTA_TIME);
        }
        const double elapsedMilliseconds =
            std::chrono::duration<double, std::milli>(Clock::now() - startTime).count();

        std::cout << "Benchmark: " << benchmarkFrames << " frames in " << elapsedMilliseconds
                  << " ms (" << (elapsedMilliseconds / static_cast<double>(benchmarkFrames))
                  << " ms/frame)" << std::endl;
        return 0;
    }

    world.Run();

    // 快照模式写盘失败时不吞掉错误，让 CI/脚本能通过退出码发现。
    return world.SnapshotFailed() ? 1 : 0;
}
