#include "Screen/Screen.h"
#include "Utility/RenderCommon.h"

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#else
#error "SDL headers not found; configure the SDL include path"
#endif

#include "imgui.h"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_sdlrenderer2.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace
{

/// SDL 是进程级子系统，因此它的状态无法放进（固定的）Screen
/// 头文件中。本项目约定 Screen 是唯一的平台层拥有者，
/// 所以在这里跟踪该子系统已经足够；Shutdown 被重复调用时
/// 仍然保持幂等。
bool g_sdlVideoInitialized = false;

void LogSdlError(const char* context)
{
    const char* error = SDL_GetError();
    std::cerr << "Screen: " << context << " failed: "
              << ((error != nullptr && error[0] != '\0') ? error : "unknown SDL error") << "\n";
}

/// 在 SDL_Init 之前选择 SDL 的视频驱动；SDL_Init 只在初始化时
/// 读取一次环境变量。
void SetVideoDriverEnvironment(bool headless)
{
#ifdef _WIN32
    _putenv_s("SDL_VIDEODRIVER", headless ? "dummy" : "");
#else
    if (headless)
    {
        setenv("SDL_VIDEODRIVER", "dummy", 1);
    }
    else
    {
        unsetenv("SDL_VIDEODRIVER");
    }
#endif
}

void ConfigureEditorFonts(ImGuiIO& io)
{
#ifdef _WIN32
    if (const char* windowsDirectory = SDL_getenv("WINDIR"))
    {
        const std::string fonts = std::string(windowsDirectory) + "/Fonts/";
        const std::string segoe = fonts + "segoeui.ttf";
        const std::string yahei = fonts + "msyh.ttc";
        const auto fontExists = [](const std::string& path) { return std::ifstream(path).good(); };
        if (fontExists(segoe))
        {
            io.Fonts->AddFontFromFileTTF(segoe.c_str(), 16.0f);
        }
        if (fontExists(yahei))
        {
            if (io.Fonts->Fonts.empty())
            {
                io.Fonts->AddFontDefault();
            }
            ImFontConfig config;
            config.MergeMode = true;
            io.Fonts->AddFontFromFileTTF(yahei.c_str(), 16.0f, &config,
                                         io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
        }
    }
#else
    (void)io;
#endif
}
} // 命名空间

Screen::Screen() = default;

Screen::~Screen()
{
    Shutdown();
}

bool Screen::Initialize(const ScreenConfig& config)
{
    // 重复调用也是安全的：释放上一次调用创建的所有资源。
    Shutdown();

    if (config.width <= 0 || config.height <= 0)
    {
        std::cerr << "Screen: invalid framebuffer size " << config.width << "x" << config.height << "\n";
        return false;
    }

    this->config = config;
    width = config.width;
    height = config.height;
    shouldClose = false;
    initialized = false;
    windowTitle.clear();
    pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), RenderCommon::Screen::OpaqueBlack);

    SetVideoDriverEnvironment(config.headless);

    if (SDL_Init(SDL_INIT_VIDEO) != 0)
    {
        LogSdlError("SDL_Init(SDL_INIT_VIDEO)");
        width = 0;
        height = 0;
        pixels.clear();
        this->config = ScreenConfig{};
        return false;
    }
    g_sdlVideoInitialized = true;

    Uint32 windowFlags = SDL_WINDOW_RESIZABLE;
    if (config.headless)
    {
        windowFlags |= SDL_WINDOW_HIDDEN;
    }

    const bool showEditor = !config.headless && config.snapshotPath.empty();
    window = SDL_CreateWindow(config.title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              showEditor ? 1440 : width, showEditor ? 810 : height, windowFlags);
    if (window == nullptr)
    {
        LogSdlError("SDL_CreateWindow");
        Shutdown();
        return false;
    }
    windowTitle = config.title;

    // 有窗口时首选路径：让 SDL 挑选最合适的渲染器（优先硬件，软件作为回退）。
    // 无窗口（--headless / dummy 驱动）时直接请求软件渲染器：硬件驱动在这里
    // 一定会失败，逐个探测反而会白等几百毫秒（快照模式常用于 CI）。
    if (config.headless)
    {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }
    else
    {
        renderer = SDL_CreateRenderer(window, -1, 0);
        if (renderer == nullptr)
        {
            SDL_ClearError();
            renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
        }
    }
    if (renderer == nullptr)
    {
        LogSdlError("SDL_CreateRenderer");
        Shutdown();
        return false;
    }

    // 编辑器以窗口坐标布局，视口单独等比缩放渲染纹理。
    if (!showEditor && SDL_RenderSetLogicalSize(renderer, width, height) != 0)
    {
        LogSdlError("SDL_RenderSetLogicalSize");
        Shutdown();
        return false;
    }

    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
    if (texture == nullptr)
    {
        LogSdlError("SDL_CreateTexture");
        Shutdown();
        return false;
    }

    if (SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE) != 0)
    {
        LogSdlError("SDL_SetTextureBlendMode");
        Shutdown();
        return false;
    }

    if (showEditor)
    {
        SDL_SetWindowMinimumSize(window, 960, 540);
        SDL_SetTextureScaleMode(texture, SDL_ScaleModeLinear);
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        ConfigureEditorFonts(io);

        const bool platformReady = ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
        if (!platformReady || !ImGui_ImplSDLRenderer2_Init(renderer))
        {
            if (platformReady)
            {
                ImGui_ImplSDL2_Shutdown();
            }
            ImGui::DestroyContext();
            std::cerr << "Screen: failed to initialize the editor UI backend\n";
            Shutdown();
            return false;
        }
        editorInitialized = true;
    }

    initialized = true;
    return true;
}

void Screen::Shutdown()
{
    if (editorInitialized)
    {
        ImGui_ImplSDLRenderer2_Shutdown();
        ImGui_ImplSDL2_Shutdown();
        ImGui::DestroyContext();
        editorInitialized = false;
    }

    if (texture != nullptr)
    {
        SDL_DestroyTexture(texture);
        texture = nullptr;
    }
    if (renderer != nullptr)
    {
        SDL_DestroyRenderer(renderer);
        renderer = nullptr;
    }
    if (window != nullptr)
    {
        SDL_DestroyWindow(window);
        window = nullptr;
    }

    pixels.clear();

    if (g_sdlVideoInitialized)
    {
        SDL_Quit();
        g_sdlVideoInitialized = false;
    }

    config = ScreenConfig{};
    width = 0;
    height = 0;
    initialized = false;
    shouldClose = false;
    windowTitle.clear();
    snapshotWritten = false;
    snapshotFailed = false;
}

bool Screen::IsInitialized() const
{
    return initialized;
}

void Screen::PollEvents()
{
    if (!initialized)
    {
        return;
    }

    SDL_Event event{};
    while (SDL_PollEvent(&event) != 0)
    {
        if (editorInitialized)
        {
            ImGui_ImplSDL2_ProcessEvent(&event);
        }
        switch (event.type)
        {
        case SDL_QUIT:
            shouldClose = true;
            break;
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_CLOSE)
            {
                shouldClose = true;
            }
            break;
        case SDL_KEYDOWN:
            if (event.key.keysym.scancode == SDL_SCANCODE_ESCAPE &&
                (!editorInitialized || (!ImGui::GetIO().WantTextInput &&
                 !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup))))
            {
                shouldClose = true;
            }
            break;
        default:
            break;
        }
    }
}

SDL_Texture* Screen::BeginEditorFrame()
{
    if (!editorInitialized)
    {
        return nullptr;
    }
    ImGui_ImplSDLRenderer2_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();
    return texture;
}

bool Screen::ShouldClose() const
{
    return shouldClose;
}

void Screen::RequestClose()
{
    shouldClose = true;
}

bool Screen::SnapshotFailed() const
{
    return snapshotFailed;
}

void Screen::Present(const std::vector<glm::u8vec4>& colorBuffer)
{
    if (!initialized || texture == nullptr || renderer == nullptr)
    {
        std::cerr << "Screen::Present: screen is not initialized\n";
        return;
    }

    if (editorInitialized)
    {
        ImGui::Render();
    }

    const std::size_t expectedPixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (colorBuffer.size() != expectedPixels)
    {
        std::cerr << "Screen::Present: expected " << expectedPixels << " pixels, got " << colorBuffer.size()
                  << "\n";
        return;
    }

    if (pixels.size() != expectedPixels)
    {
        pixels.assign(expectedPixels, RenderCommon::Screen::OpaqueBlack);
    }

    // RGBA 浮点 -> 0xAARRGGBB（小端下的 SDL_PIXELFORMAT_ARGB8888）。
    for (std::size_t i = 0; i < expectedPixels; ++i)
    {
        const glm::u8vec4& color = colorBuffer[i];
        const std::uint32_t a = color.a;
        const std::uint32_t r = color.r;
        const std::uint32_t g = color.g;
        const std::uint32_t b = color.b;
        pixels[i] = (a << 24) | (r << 16) | (g << 8) | b;  //ARGB8888
    }

    if (SDL_UpdateTexture(texture, nullptr, pixels.data(), width * static_cast<int>(sizeof(std::uint32_t))) != 0)
    {
        LogSdlError("SDL_UpdateTexture");
        return;
    }
    if (SDL_RenderClear(renderer) != 0)
    {
        LogSdlError("SDL_RenderClear");
        return;
    }
    if (editorInitialized)
    {
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
    }
    else if (SDL_RenderCopy(renderer, texture, nullptr, nullptr) != 0)
    {
        LogSdlError("SDL_RenderCopy");
        return;
    }

    SDL_RenderPresent(renderer);

    // --snapshot：把第一帧写盘，然后请求关闭（见 SaveConfiguredSnapshot）。
    SaveConfiguredSnapshot();
}

bool Screen::SaveSnapshot(const std::string& path) const
{
    const std::size_t expectedPixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (width <= 0 || height <= 0 || pixels.size() != expectedPixels)
    {
        std::cerr << "Screen::SaveSnapshot: no presented frame is available\n";
        return false;
    }

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.is_open())
    {
        std::cerr << "Screen::SaveSnapshot: failed to open '" << path << "' for writing\n";
        return false;
    }

    char header[64];
    const int headerLength = std::snprintf(header, sizeof(header), "P6\n%d %d\n255\n", width, height);
    if (headerLength <= 0 || static_cast<std::size_t>(headerLength) >= sizeof(header))
    {
        std::cerr << "Screen::SaveSnapshot: failed to format the PPM header\n";
        return false;
    }
    file.write(header, headerLength);
    if (!file)
    {
        std::cerr << "Screen::SaveSnapshot: failed to write the PPM header to '" << path << "'\n";
        return false;
    }

    // 二进制 PPM 以 RGB 三元组存储，第一行位于文件最前面。
    std::vector<unsigned char> rgb(expectedPixels * 3u);
    for (std::size_t i = 0; i < expectedPixels; ++i)
    {
        const std::uint32_t argb = pixels[i];
        rgb[i * 3u + 0u] = static_cast<unsigned char>((argb >> 16) & 0xFFu);
        rgb[i * 3u + 1u] = static_cast<unsigned char>((argb >> 8) & 0xFFu);
        rgb[i * 3u + 2u] = static_cast<unsigned char>(argb & 0xFFu);
    }
    file.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    if (!file)
    {
        std::cerr << "Screen::SaveSnapshot: failed to write pixel data to '" << path << "'\n";
        return false;
    }

    file.close();
    if (!file)
    {
        std::cerr << "Screen::SaveSnapshot: failed to flush '" << path << "'\n";
        return false;
    }
    return true;
}

void Screen::SetWindowTitle(const std::string& title)
{
    // 标题栏由操作系统绘制（SDL_SetWindowTitle），不进入 CPU 颜色缓冲，
    // 因此 --snapshot 的 PPM 里不会有任何统计信息。
    if (window == nullptr || title == windowTitle)
    {
        return;
    }
    SDL_SetWindowTitle(window, title.c_str());
    windowTitle = title;
}

int Screen::GetWidth() const
{
    return width;
}

int Screen::GetHeight() const
{
    return height;
}

void Screen::SaveConfiguredSnapshot()
{
    if (config.snapshotPath.empty() || snapshotWritten)
    {
        return;
    }
    // 只尝试一次：失败也要退出，否则无窗口（headless）模式下会一直渲染下去。
    snapshotWritten = true;

    if (SaveSnapshot(config.snapshotPath))
    {
        std::cout << "Saved snapshot to " << config.snapshotPath << "\n";
    }
    else
    {
        snapshotFailed = true;
        std::cerr << "Screen: failed to save snapshot to '" << config.snapshotPath << "'\n";
    }
    std::cout.flush();
    // 快照模式下渲染完第一帧就退出。
    RequestClose();
}
