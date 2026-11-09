#include <cstdlib>
#include <iostream>
#include <string>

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
        << "  --snapshot <file>    Save the first frame as a PPM file and exit\n"
        << "  -h, --help           Show this help\n"
        << "\n"
        << "Close the window or press ESC to quit.\n";
}

} // 命名空间

int main(int argc, char** argv)
{
    ScreenConfig config;

    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];

        if (argument == "--headless")
        {
            config.headless = true;
        }
        else if (argument == "--width" && i + 1 < argc)
        {
            config.width = std::atoi(argv[++i]);
        }
        else if (argument == "--height" && i + 1 < argc)
        {
            config.height = std::atoi(argv[++i]);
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

    World world;
    if (!world.Initialize(config))
    {
        std::cerr << "Failed to initialize SoftRender.\n";
        return 1;
    }

    world.Run();
    return 0;
}
