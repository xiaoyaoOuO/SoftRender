cmake_minimum_required(VERSION 3.21)
project(SoftRender VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(ANDROID)
    enable_language(C)
    add_library(SoftRender SHARED)
else()
    add_executable(SoftRender)
    target_compile_definitions(SoftRender PRIVATE SDL_MAIN_HANDLED)
endif()

target_sources(SoftRender PRIVATE
    Src/main.cpp
    Src/App/Application.cpp
    Src/World.cpp
    Src/Camera/Camera.cpp
    Src/Color/Color.cpp
    Src/Color/Srgb.cpp
    Src/Editor/AssetCatalog.cpp
    Src/Editor/Picking.cpp
    Src/Editor/SceneEditor.cpp
    Src/Editor/Viewport.cpp
    Src/Light/Ltc.cpp
    Src/Material/Material.cpp
    Src/Objects/Light.cpp
    Src/Objects/Model.cpp
    Src/Objects/Object.cpp
    Src/Objects/Plane.cpp
    Src/Objects/Triangle.cpp
    Src/Renderer/FrameData.cpp
    Src/Renderer/LightingData.cpp
    Src/Renderer/VulkanRenderer.cpp
    Src/Renderer/Vulkan/Buffer.cpp
    Src/Renderer/Vulkan/Device.cpp
    Src/Renderer/Vulkan/Graphics.cpp
    Src/Renderer/Vulkan/Pipelines.cpp
    Src/Renderer/Vulkan/Presenter.cpp
    Src/Screen/Screen.cpp
    Src/Screen/Snapshot.cpp
    Src/Texture/Texture.cpp
    Src/Texture/Environment.cpp
    Src/Utility/ObjLoader.cpp
    Src/Utility/StbImageImpl.cpp
    Src/Vertex/Vertex.cpp
)
target_include_directories(SoftRender PRIVATE Include Shaders)
target_include_directories(SoftRender SYSTEM PRIVATE third_party/stb)
if(MSVC)
    target_compile_options(SoftRender PRIVATE /W4 /utf-8)
else()
    target_compile_options(SoftRender PRIVATE -Wall -Wextra)
endif()

add_library(soft_render_imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/backends/imgui_impl_sdl2.cpp
    third_party/imgui/backends/imgui_impl_vulkan.cpp
)
target_include_directories(soft_render_imgui SYSTEM PUBLIC third_party/imgui)
find_package(Threads REQUIRED)
target_link_libraries(SoftRender PRIVATE soft_render_imgui Threads::Threads)

set(_sdk_hints "$ENV{VULKAN_SDK}" "${CMAKE_SOURCE_DIR}/build/vulkan-tools")
if(ANDROID)
    include(Platform/Android/dependencies.cmake)
    target_link_libraries(SoftRender PRIVATE vulkan)
else()
    get_filename_component(_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(_prefix "${_compiler_dir}" DIRECTORY)
    # 用当前工具链的原生头路径，避免 MinGW 的 include_next 被 -isystem 干扰。
    find_path(GLM_INCLUDE_DIR glm/glm.hpp HINTS "${_prefix}" PATH_SUFFIXES include REQUIRED)
    find_path(SDL2_INCLUDE_DIR SDL.h HINTS "${_prefix}" PATH_SUFFIXES include/SDL2 REQUIRED)
    find_library(SDL2_LIBRARY SDL2 HINTS "${_prefix}/lib" REQUIRED)
    find_path(Vulkan_INCLUDE_DIR vulkan/vulkan.h HINTS ${_sdk_hints} "${_prefix}" PATH_SUFFIXES include REQUIRED)
    find_library(Vulkan_LIBRARY NAMES vulkan-1 vulkan HINTS "${_prefix}/lib" "$ENV{VULKAN_SDK}/Lib" REQUIRED)
    target_include_directories(SoftRender PRIVATE "${GLM_INCLUDE_DIR}")
    foreach(target IN ITEMS SoftRender soft_render_imgui)
        target_include_directories(${target} PRIVATE "${SDL2_INCLUDE_DIR}" "${Vulkan_INCLUDE_DIR}")
        target_link_libraries(${target} PRIVATE "${SDL2_LIBRARY}" "${Vulkan_LIBRARY}")
    endforeach()
    if(MINGW)
        target_link_options(SoftRender PRIVATE -static "-B${_compiler_dir}/")
    endif()
    if(WIN32)
        find_file(SOFTRENDER_SDL2_DLL SDL2.dll HINTS "${_compiler_dir}" REQUIRED)
        add_custom_command(TARGET SoftRender POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SOFTRENDER_SDL2_DLL}" "$<TARGET_FILE_DIR:SoftRender>/SDL2.dll")
    endif()
    configure_file(third_party/ltc/LICENSE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LTC-LICENSE.txt" COPYONLY)
    add_custom_target(run
        COMMAND "$<TARGET_FILE:SoftRender>"
        DEPENDS SoftRender WORKING_DIRECTORY "$<TARGET_FILE_DIR:SoftRender>" USES_TERMINAL)
    add_custom_target(screenshot
        COMMAND "$<TARGET_FILE:SoftRender>" --headless --snapshot "${CMAKE_BINARY_DIR}/screenshot.ppm"
        DEPENDS SoftRender WORKING_DIRECTORY "$<TARGET_FILE_DIR:SoftRender>" USES_TERMINAL)
endif()

include(cmake/Shaders.cmake)
