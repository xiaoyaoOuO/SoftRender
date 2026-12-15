cmake_minimum_required(VERSION 3.21)

project(SoftRender VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

# ---------------------------------------------------------------------------
# 可执行文件
# ---------------------------------------------------------------------------
add_executable(SoftRender
    Src/main.cpp
    Src/Light/Ltc.cpp
    Src/World.cpp
    Src/Camera/Camera.cpp
    Src/Color/Color.cpp
    Src/Color/Srgb.cpp
    Src/Editor/AssetCatalog.cpp
    Src/Editor/SceneEditor.cpp
    Src/Fragment/Fragment.cpp
    Src/Material/Material.cpp
    Src/Objects/Light.cpp
    Src/Objects/Model.cpp
    Src/Objects/Object.cpp
    Src/Objects/Plane.cpp
    Src/Objects/Triangle.cpp
    Src/Utility/Clipper.cpp
    Src/Rasterizer/Rasterizer.cpp
    Src/Screen/Screen.cpp
    Src/Texture/Texture.cpp
    Src/Texture/Environment.cpp
    Src/Utility/ObjLoader.cpp
    Src/Utility/PthreadPool.cpp
    Src/Utility/StbImageImpl.cpp
    Src/Vertex/Vertex.cpp
    Src/Shader/ShaderPass.cpp
    Src/Shader/SkyBackground.cpp
    Src/Shader/TemporalAA.cpp
)

target_include_directories(SoftRender PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Include")
configure_file(third_party/ltc/LICENSE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LTC-LICENSE.txt" COPYONLY)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads REQUIRED)
if(NOT CMAKE_USE_PTHREADS_INIT)
    message(FATAL_ERROR "SoftRender requires a pthread toolchain (use MSYS2 MinGW64 on Windows).")
endif()
target_link_libraries(SoftRender PRIVATE Threads::Threads)

# vendored 第三方头：用 SYSTEM 引入，让 stb_image.h 自身的警告不进入 -Wall -Wextra
# 的项目警告里。该目录只含 stb 头文件，不会像 MSYS2 前缀 include 那样干扰
# #include_next <math.h> 的查找（对比下方 glm/SDL2 的注释）。
target_include_directories(SoftRender SYSTEM PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb")

if(MSVC)
    target_compile_options(SoftRender PRIVATE /W4)
else()
    target_compile_options(SoftRender PRIVATE -Wall -Wextra)
endif()

# 把可执行文件输出到 <build>/bin，并把 SDL2 运行时复制到它旁边。
set_target_properties(SoftRender PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# ---------------------------------------------------------------------------
# 第三方依赖
# ---------------------------------------------------------------------------
# 优先在所选编译器旁边查找头文件和库：这样 MSYS2 MinGW64 工具链
# （C:/msys64/mingw64/bin/g++.exe）可以自己定位到依赖。
get_filename_component(_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
get_filename_component(_toolchain_prefix "${_compiler_dir}" DIRECTORY)

set(_dependency_hints
    "${_toolchain_prefix}"
    "C:/msys64/mingw64"
    "C:/msys64/ucrt64"
    "$ENV{MSYS2_ROOT}/mingw64"
    "$ENV{MSYS2_ROOT}/ucrt64"
)

# --- glm（仅头文件）--------------------------------------------------------
find_package(glm CONFIG QUIET)
if(TARGET glm::glm)
    target_link_libraries(SoftRender PRIVATE glm::glm)
    message(STATUS "glm: using CMake package")
else()
    find_path(GLM_INCLUDE_DIR NAMES glm/glm.hpp
        HINTS ${_dependency_hints}
        PATH_SUFFIXES include
    )
    if(NOT GLM_INCLUDE_DIR)
        message(FATAL_ERROR
            "glm was not found.\n"
            "  MSYS2 MinGW64: pacman -S mingw-w64-x86_64-glm\n"
            "  or configure with -DGLM_INCLUDE_DIR=<directory containing glm/glm.hpp>")
    endif()
    # 用普通 -I 而不是 -isystem：当 glm 位于编译器自己的前缀 include 目录
    # （MSYS2 的布局）时，-isystem 会被排在 C++ 标准头文件之前，
    # 破坏 libstdc++ 里 #include_next <math.h> 的查找。
    target_include_directories(SoftRender PRIVATE "${GLM_INCLUDE_DIR}")
    message(STATUS "glm: ${GLM_INCLUDE_DIR}")
endif()

# --- SDL2（窗口 / 画面呈现）-----------------------------------------------
# 直接查找头文件和导入库，而不用 SDL2 的 CMake 包：在 MSYS2 上那个包会把
# 工具链的整个 include 目录作为 SYSTEM 包含目录（-isystem）暴露出来，
# 它会排在 C++ 标准库头文件之前，破坏它们 #include_next <math.h>/<stdlib.h> 的查找。
find_path(SDL2_INCLUDE_DIR NAMES SDL.h
    HINTS ${_dependency_hints}
    PATH_SUFFIXES include/SDL2 include
)
find_library(SDL2_LIBRARY NAMES SDL2
    HINTS ${_dependency_hints}
    PATH_SUFFIXES lib
)
if(NOT SDL2_INCLUDE_DIR OR NOT SDL2_LIBRARY)
    message(FATAL_ERROR
        "SDL2 was not found.\n"
        "  MSYS2 MinGW64: pacman -S mingw-w64-x86_64-SDL2\n"
        "  or configure with -DSDL2_INCLUDE_DIR=<.../include/SDL2> -DSDL2_LIBRARY=<.../lib/libSDL2.dll.a>")
endif()
target_include_directories(SoftRender PRIVATE "${SDL2_INCLUDE_DIR}")
target_link_libraries(SoftRender PRIVATE "${SDL2_LIBRARY}")
message(STATUS "SDL2: ${SDL2_INCLUDE_DIR} / ${SDL2_LIBRARY}")

# Dear ImGui 使用现有的 SDL2 窗口和 renderer，CPU 渲染管线无需依赖 UI。
add_library(soft_render_imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/backends/imgui_impl_sdl2.cpp
    third_party/imgui/backends/imgui_impl_sdlrenderer2.cpp
)
target_include_directories(soft_render_imgui SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui"
)
target_include_directories(soft_render_imgui PRIVATE "${SDL2_INCLUDE_DIR}")
target_link_libraries(soft_render_imgui PRIVATE "${SDL2_LIBRARY}")
target_link_libraries(SoftRender PRIVATE soft_render_imgui)

# 程序自己提供普通的 main()；不要让 SDL2main 改写入口点。
target_compile_definitions(SoftRender PRIVATE SDL_MAIN_HANDLED)

if(MINGW)
    # 静态链接 MinGW 运行时（libstdc++、libgcc、libwinpthread），
    # 这样可执行文件旁边只需要一个 SDL2.dll。
    target_link_options(SoftRender PRIVATE -static)

    # 让链接器固定使用与编译器同目录的 ld.exe。
    # 若 PATH 中别的 MSYS2 环境（例如 C:/msys64/ucrt64/bin）排在工具链前面，
    # collect2 可能找到那个环境的 ld.exe，或让本工具链的 ld.exe 加载到那个
    # 环境的 libwinpthread / libintl / libzstd 等 DLL；ABI 不匹配时 ld 会在
    # “打印诊断信息”时直接崩溃，构建日志里只剩
    #   collect2.exe: error: ld returned 5 exit status
    # 而真正的链接错误（例如 multiple definition）被完全吞掉。
    # -B 会进入 COMPILER_PATH，使 collect2 优先在该目录下找 ld，
    # 从而加载它同目录里配套的 DLL。
    if(_compiler_dir)
        target_link_options(SoftRender PRIVATE "-B${_compiler_dir}/")
    endif()
endif()

# 把 SDL2.dll 复制到可执行文件旁边，方便直接启动。
if(WIN32)
    find_file(SOFTRENDER_SDL2_DLL NAMES SDL2.dll
        HINTS ${_dependency_hints}
        PATH_SUFFIXES bin
    )
    if(SOFTRENDER_SDL2_DLL)
        add_custom_command(TARGET SoftRender POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SOFTRENDER_SDL2_DLL}"
                "$<TARGET_FILE_DIR:SoftRender>/SDL2.dll"
            COMMENT "Copying SDL2.dll next to SoftRender"
        )
        message(STATUS "SDL2 runtime: ${SOFTRENDER_SDL2_DLL}")
    else()
        message(WARNING
            "SDL2.dll was not found. Add the MSYS2 MinGW64 bin directory to PATH "
            "before running SoftRender.")
    endif()
endif()

# ---------------------------------------------------------------------------
# 便捷目标
# ---------------------------------------------------------------------------
# 注意：这里的工作目录是 exe 所在目录（<build>/bin）；ObjLoader 会从该目录
# 向上逐级查找 assets/，所以不需要额外复制资源。
add_custom_target(run
    COMMAND "$<TARGET_FILE:SoftRender>"
    DEPENDS SoftRender
    WORKING_DIRECTORY "$<TARGET_FILE_DIR:SoftRender>"
    USES_TERMINAL
    COMMENT "Running SoftRender"
)

add_custom_target(screenshot
    COMMAND "$<TARGET_FILE:SoftRender>" --headless --snapshot "${CMAKE_BINARY_DIR}/screenshot.ppm"
    DEPENDS SoftRender
    WORKING_DIRECTORY "$<TARGET_FILE_DIR:SoftRender>"
    USES_TERMINAL
    COMMENT "Rendering one frame to ${CMAKE_BINARY_DIR}/screenshot.ppm"
)

add_executable(LtcTests EXCLUDE_FROM_ALL
    tests/LtcTests.cpp Src/Light/Ltc.cpp Src/Objects/Light.cpp
    Src/Objects/Object.cpp Src/Vertex/Vertex.cpp Src/Color/Color.cpp)
target_include_directories(LtcTests PRIVATE Include)
if(TARGET glm::glm)
    target_link_libraries(LtcTests PRIVATE glm::glm)
else()
    target_include_directories(LtcTests PRIVATE "${GLM_INCLUDE_DIR}")
endif()
