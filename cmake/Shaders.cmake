# 在主机编译，SPIR-V 以 uint32_t 数组链接进程序，APK 和桌面端没有运行时路径依赖。
if(ANDROID)
    file(GLOB _ndk_shader_dirs "${CMAKE_ANDROID_NDK}/shader-tools/*")
endif()
find_program(GLSLC glslc HINTS ${_ndk_shader_dirs} ${_sdk_hints} "${_compiler_dir}"
             PATH_SUFFIXES bin NO_CMAKE_FIND_ROOT_PATH REQUIRED)
set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${shader_dir}")
target_include_directories(SoftRender PRIVATE "${shader_dir}")
set(shader_header "#pragma once\n#include <cstdint>\nnamespace Shader {\n")
foreach(pass IN ITEMS Raster/Scene.vert Raster/Opaque.frag Raster/SsdoOpaque.frag Raster/Blend.frag
                      Lighting/Shadow.vert Lighting/Mask.frag
                      Lighting/Rsm.vert Lighting/Flux.frag
                      Lighting/Ssdo.comp Lighting/SsdoFilter.comp Lighting/Resolve.comp AA/Taa.comp AA/Fxaa.comp)
    get_filename_component(name "${pass}" NAME_WE)
    set(defines)
    if(name STREQUAL "SsdoOpaque")
        set(pass Raster/Opaque.frag)
        set(defines -DSSDO_PASS)
    endif()
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/${pass}")
    set(output "${shader_dir}/${name}.inc")
    add_custom_command(OUTPUT "${output}"
        COMMAND "${GLSLC}" --target-env=vulkan1.1 -I "${CMAKE_CURRENT_SOURCE_DIR}/Shaders"
                ${defines} -mfmt=num -MD -MF "${output}.d" "${source}" -o "${output}"
        DEPENDS "${source}" DEPFILE "${output}.d" VERBATIM)
    target_sources(SoftRender PRIVATE "${output}")
    string(APPEND shader_header "inline constexpr std::uint32_t ${name}[] = {\n#include \"${name}.inc\"\n};\n")
endforeach()
file(GENERATE OUTPUT "${shader_dir}/Shaders.h" CONTENT "${shader_header}}\n")
