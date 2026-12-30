#include <charconv>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "Utility/ObjLoader.h"
#include "Utility/PathText.h"
#include "Utility/RenderCommon.h"
#include "App/Application.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#elif defined(__ANDROID__)
#include <SDL_main.h>
#endif

namespace
{

void PrintUsage(const std::string& executable)
{
    std::cout
        << "SoftRender - Vulkan hardware rasterization\n"
        << "\n"
        << "Usage: " << executable << " [options]\n"
        << "\n"
        << "Options:\n"
        << "  --width <pixels>     Framebuffer width  (default: 1280)\n"
        << "  --height <pixels>    Framebuffer height (default: 720)\n"
        << "  --scene <name>       character (default), cathedral, sponza, iblgrid, ltc or lights\n"
        << "  --environment <dir>  Environment directory or off (sponza: Skybox, ltc/lights: off, others: GraceCathedral)\n"
        << "  --ibl <mode>         full (default), diffuse, specular, or off (sky only)\n"
        << "  --ibl-intensity <n>  Environment lighting multiplier (>= 0, default from scene preset)\n"
        << "  --gi <mode>          off, on, indirect (bounce only) or visibility (SSDO + diffuse IBL). Default: sponza on, others off.\n"
        << "  --gi-method <name>   rsm (default) or ssdo. Does not enable GI by itself.\n"
        << "  --ssdo-samples <n>   8, 16 (default) or 32 samples per half-resolution pixel\n"
        << "  --aa <mode>          taa (default), fxaa, or off\n"
        << "  --headless           Render offscreen without a window\n"
        << "  --snapshot <file>    Save the first frame as a binary PPM and exit\n"
        << "  --time <seconds>     Set the initial clock (>= 0, seconds)\n"
        << "  -h, --help           Show this help\n"
        << "\n"
        << "Close the window or press ESC to quit.\n";
}

// 把可执行文件所在目录注册为资产搜索根：这样即使从别的工作目录启动，
// 也能找到仓库里的 assets/（ObjLoader 会向上逐级查找）。
void RegisterExecutableDirectory(const std::string& executable)
{
    std::error_code errorCode;
    const std::filesystem::path executablePath = std::filesystem::absolute(PathFromUtf8(executable), errorCode);
    if (errorCode || !executablePath.has_parent_path())
    {
        return;
    }
    ObjLoader::AddSearchRoot(executablePath.parent_path());
}

bool ParsePositiveInteger(std::string_view value, int& result)
{
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && result > 0;
}

} // 命名空间

int main(int argc, char** args)
try
{
#ifdef _WIN32
    // Windows 的窄字符 argv 会丢失系统代码页之外的文件名，入口统一为 UTF-8。
    (void)args;
    std::unique_ptr<wchar_t*, decltype(&LocalFree)> wide(
        CommandLineToArgvW(GetCommandLineW(), &argc), LocalFree);
    if (!wide)
    {
        throw std::runtime_error("Could not read command line");
    }
    std::vector<std::string> argv;
    for (int i = 0; i < argc; ++i)
    {
        const auto utf8 = std::filesystem::path(wide.get()[i]).u8string();
        argv.emplace_back(utf8.begin(), utf8.end());
    }
#else
    const std::vector<std::string> argv(args, args + argc);
#endif
    ScreenConfig config;
    WorldSettings settings;
    std::optional<bool> giEnabled;
    GiMode giMethod = GiMode::Rsm;
    float startTime = 0.0f;

    for (int i = 1; i < argc; ++i)
    {
        const std::string_view argument = argv[i];

        if (argument == "--width" || argument == "--height")
        {
            if (i + 1 >= argc)
            {
                std::cerr << "Missing value for " << argument << '\n';
                return 1;
            }
            const std::string_view value = argv[++i];
            const bool valid = ParsePositiveInteger(value, argument == "--width" ? config.width : config.height);
            if (!valid)
            {
                std::cerr << "Invalid value for " << argument << ": '" << value << "' (expected a positive integer)\n";
                return 1;
            }
        }
        else if (argument == "--scene" || argument == "--environment" || argument == "--ibl" ||
                 argument == "--gi" || argument == "--gi-method" || argument == "--ssdo-samples" ||
                 argument == "--aa")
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
            }
            else if (argument == "--scene" && value == "character")
            {
                settings.sceneKind = SceneKind::Character;
            }
            else if (argument == "--scene" && value == "cathedral")
            {
                settings.sceneKind = SceneKind::Cathedral;
            }
            else if (argument == "--scene" && value == "sponza")
            {
                settings.sceneKind = SceneKind::Sponza;
            }
            else if (argument == "--scene" && value == "lights")
            {
                settings.sceneKind = SceneKind::Lights;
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
            else if (argument == "--gi" && (value == "off" || value == "on"))
            {
                giEnabled = value == "on";
                settings.giPreview = GiPreview::Composite;
            }
            else if (argument == "--gi" && (value == "indirect" || value == "visibility"))
            {
                giEnabled = true;
                settings.giPreview = value == "indirect" ? GiPreview::Indirect : GiPreview::Visibility;
            }
            else if (argument == "--gi-method" && (value == "rsm" || value == "ssdo"))
            {
                giMethod = value == "rsm" ? GiMode::Rsm : GiMode::Ssdo;
            }
            else if (argument == "--ssdo-samples")
            {
                int samples = 0;
                if (!ParsePositiveInteger(value, samples) || (samples != 8 && samples != 16 && samples != 32))
                {
                    std::cerr << "Invalid value for --ssdo-samples: '" << value << "' (expected 8, 16 or 32)\n";
                    return 1;
                }
                settings.ssdoSamples = samples;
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
        else if (argument == "--time" || argument == "--ibl-intensity")
        {
            // 显式处理缺参数/非法值，给出比通用 "unknown argument" 更准确的报错。
            if (i + 1 >= argc)
            {
                std::cerr << "Missing value for " << argument << "\n\n";
                PrintUsage(argv[0]);
                return 1;
            }
            const char* text = argv[++i].c_str();
            float value;
            if (!RenderCommon::ParseNonNegativeFloat(text, &value))
            {
                std::cerr << "Invalid value for " << argument << ": '" << text << "' (expected a non-negative number)\n";
                return 1;
            }
            if (argument == "--time")
            {
                startTime = value;
            }
            else
            {
                settings.iblIntensity = value;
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

    settings.gi = giEnabled.value_or(settings.sceneKind == SceneKind::Sponza) ? giMethod : GiMode::Off;
    RegisterExecutableDirectory(argv[0]);
    Application app;
    if (!app.Initialize(config, settings, startTime))
    {
        std::cerr << "Failed to initialize SoftRender.\n";
        return 1;
    }
    return app.Run();
}
catch (const std::exception& error)
{
    std::cerr << "SoftRender: " << error.what() << '\n';
    return 1;
}
