#include "Common/Frame.glsl"
#include "Common/Material.glsl"
#include "Lighting/Shadow.glsl"
#include "Lighting/Shade.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) noperspective in vec3 color;
layout(location = 3) in vec2 uv;
layout(location = 4) flat in uvec3 ids; // 材质、TAA 表面编号、原始面序
