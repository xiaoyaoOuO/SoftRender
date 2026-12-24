#include "Screen/Screen.h"

#include "Renderer/FrameInput.h"
#include "Renderer/Vulkan/Device.h"
#include "Renderer/Vulkan/Presenter.h"
#include "Renderer/VulkanRenderer.h"
#include "Screen/Snapshot.h"

#include <SDL.h>
#include "imgui.h"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_vulkan.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

#ifdef __ANDROID__
#include "Platform/AndroidAssets.h"
#include <SDL_syswm.h>
#endif

namespace
{
void ConfigureEditorFonts(ImGuiIO& io)
{
#ifdef _WIN32
    if (const char* windowsDirectory = SDL_getenv("WINDIR"))
    {
        const std::string fonts = std::string(windowsDirectory) + "/Fonts/";
        const std::string segoe = fonts + "segoeui.ttf";
        const std::string yahei = fonts + "msyh.ttc";
        if (std::ifstream(segoe))
        {
            io.Fonts->AddFontFromFileTTF(segoe.c_str(), 16.0f);
        }
        if (std::ifstream(yahei))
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
#elif defined(__ANDROID__)
    if (std::ifstream("/system/fonts/Roboto-Regular.ttf"))
    {
        io.Fonts->AddFontFromFileTTF("/system/fonts/Roboto-Regular.ttf", 16.0f);
    }
    if (std::ifstream("/system/fonts/NotoSansCJK-Regular.ttc"))
    {
        ImFontConfig config;
        config.MergeMode = !io.Fonts->Fonts.empty();
        io.Fonts->AddFontFromFileTTF("/system/fonts/NotoSansCJK-Regular.ttc", 16.0f, &config,
                                     io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
    }
#else
    (void)io;
#endif
}

struct Window
{
    SDL_Window* handle{};
    bool started = false;
    bool editor = false;
    bool paused = false;
#ifdef __ANDROID__
    ANativeWindow* nativeWindow = nullptr; // 仅用来识别窗口替换，由 SDL 持有。
#endif

    void Open(const ScreenConfig& config)
    {
#ifdef __ANDROID__
        SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
        SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
#endif
        if (SDL_Init(SDL_INIT_VIDEO) != 0)
        {
            throw std::runtime_error(SDL_GetError());
        }
        started = true;
#ifdef __ANDROID__
        PrepareAndroidAssets();
#endif
        editor = config.snapshotPath.empty();
        // 创建支持 Vulkan 的 SDL 窗口，后续用它创建显示画面所需的窗口表面。
        handle = SDL_CreateWindow(config.title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  editor ? 1440 : config.width, editor ? 810 : config.height,
                                  SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN);
        if (!handle)
        {
            throw std::runtime_error(SDL_GetError());
        }
        if (!editor)
        {
            return;
        }

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
#ifdef __ANDROID__
        int width{};
        SDL_GetWindowSize(handle, &width, nullptr);
        io.FontGlobalScale = std::clamp(width / 1200.0f, 1.0f, 2.0f);
#else
        SDL_SetWindowMinimumSize(handle, 960, 540);
#endif
        ConfigureEditorFonts(io);
        // 为 Vulkan 窗口初始化 ImGui 的 SDL 平台后端，让编辑器能接收窗口和输入事件。
        if (!ImGui_ImplSDL2_InitForVulkan(handle))
        {
            throw std::runtime_error("Cannot initialize ImGui SDL2 backend");
        }
    }

    ~Window()
    {
        if (editor && ImGui::GetCurrentContext())
        {
            if (ImGui::GetIO().BackendPlatformUserData)
            {
                ImGui_ImplSDL2_Shutdown();
            }
            ImGui::DestroyContext();
        }
        if (handle)
        {
            SDL_DestroyWindow(handle);
        }
        if (started)
        {
            SDL_Quit();
        }
    }
};
} // namespace

struct Screen::Session
{
    // 声明顺序保证先释放 GPU 资源，再销毁设备和 SDL 原生窗口。
    Window window;
    Device gpu;
    std::unique_ptr<VulkanRenderer> renderer;
    std::unique_ptr<Presenter> presenter;

    ~Session()
    {
        if (gpu.device)
        {
            // 等设备上已提交的工作全部完成，再释放本次会话的渲染和显示资源。
            vkDeviceWaitIdle(gpu.device);
        }
    }
};

Screen::Screen() = default;
Screen::~Screen() = default;

bool Screen::Initialize(const ScreenConfig& options)
{
    session.reset();
    shouldClose = snapshotFailed = false;
    config = options;
    if (config.width <= 0 || config.height <= 0)
    {
        return false;
    }

    try
    {
        auto next = std::make_unique<Session>();
        if (!config.headless)
        {
            next->window.Open(config);
        }
        next->gpu.Initialize(next->window.handle);
        next->renderer = std::make_unique<VulkanRenderer>(next->gpu);
        if (!config.headless)
        {
            const VkExtent2D size{uint32_t(config.width), uint32_t(config.height)};
            next->presenter = std::make_unique<Presenter>(next->gpu, next->window.handle, size, next->window.editor);
        }
        session = std::move(next);
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Screen: " << error.what() << '\n';
#ifdef __ANDROID__
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", error.what());
#endif
        return false;
    }
}

bool Screen::PollEvents()
{
    if (!session || shouldClose)
    {
        return false;
    }
    if (!session->presenter)
    {
        return true;
    }
    auto& window = session->window;
    SDL_Event event{};
    while (SDL_PollEvent(&event))
    {
        if (window.editor)
        {
            ImGui_ImplSDL2_ProcessEvent(&event);
        }
        switch (event.type)
        {
        case SDL_QUIT:
        case SDL_APP_TERMINATING:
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
                (!window.editor || (!ImGui::GetIO().WantTextInput &&
                 !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup))))
            {
                shouldClose = true;
            }
            break;
        case SDL_APP_WILLENTERBACKGROUND:
            window.paused = true;
            session->presenter->Suspend();
            break;
        case SDL_APP_DIDENTERFOREGROUND:
            window.paused = false;
            break;
#ifdef __ANDROID__
        case SDL_FINGERMOTION:
            // SDL 生成的鼠标事件负责点按和拖动，仅在没有控件接管手势时滚动面板。
            if (window.editor && !ImGui::IsAnyItemActive())
            {
                ImGui::GetIO().AddMouseWheelEvent(0.0f, event.tfinger.dy * 12.0f);
            }
            break;
#endif
        default:
            break;
        }
    }
    if (shouldClose)
    {
        return false;
    }
#ifdef __ANDROID__
    // Android 可能在两次事件轮询之间单独替换 Surface，等原生窗口就绪后再重建。
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window.handle, &info))
    {
        throw std::runtime_error(SDL_GetError());
    }
    if (session->gpu.surface && window.nativeWindow && window.nativeWindow != info.info.android.window)
    {
        session->presenter->Suspend();
    }
    window.nativeWindow = info.info.android.window;
    if (!window.nativeWindow)
    {
        SDL_Delay(16);
        return false;
    }
#endif
    if (window.paused || !session->presenter->Acquire())
    {
        SDL_Delay(16);
        return false;
    }
    return true;
}

std::uint64_t Screen::BeginEditorFrame()
{
    if (!session->window.editor)
    {
        return 0;
    }
    // 让 ImGui 的 Vulkan 后端准备新一帧，缺少字体纹理时先上传它，以便绘制文字。
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();
#ifdef __ANDROID__
    if (ImGui::GetIO().WantTextInput != bool(SDL_IsTextInputActive()))
    {
        if (ImGui::GetIO().WantTextInput)
        {
            SDL_StartTextInput();
        }
        else
        {
            SDL_StopTextInput();
        }
    }
#endif
    return session->presenter->Texture();
}

bool Screen::Present(const FrameInput& frame)
{
    if (frame.width != uint32_t(config.width) || frame.height != uint32_t(config.height))
    {
        throw std::runtime_error("Scene and viewport dimensions differ");
    }
    if (session->window.editor)
    {
        ImGui::Render();
    }

    Device& gpu = session->gpu;
    const auto [command, pixels] = session->renderer->Record(frame);
    Snapshot snapshot(gpu);
    if (!config.snapshotPath.empty())
    {
        snapshot.Record(command, pixels, {frame.width, frame.height});
    }

    if (!session->presenter)
    {
        gpu.Submit();
    }
    else if (!session->presenter->Present(command, pixels))
    {
        session->renderer->ResetHistory();
        return false;
    }

    if (!config.snapshotPath.empty())
    {
        // 无论写入成功与否都只尝试一次，避免无窗口模式无法退出。
        shouldClose = true;
        snapshotFailed = !snapshot.Save(config.snapshotPath);
        if (snapshotFailed)
        {
            std::cerr << "Screen: failed to save snapshot to '" << config.snapshotPath << "'\n";
        }
        else
        {
            std::cout << "Saved snapshot to " << config.snapshotPath << '\n';
        }
    }
    return true;
}

void Screen::SetWindowTitle(const std::string& title)
{
    if (!session || !session->window.handle || title == config.title)
    {
        return;
    }
    SDL_SetWindowTitle(session->window.handle, title.c_str());
    config.title = title;
}
