#ifndef FRAME_GLSL
#define FRAME_GLSL
#include "Constants.h"

struct Instance {
    mat4 model;
    mat4 normalMatrix;
    mat4 previousClip;
    uvec4 options; // x 为是否投射阴影
};

// 与 FrameData.h 逐项对齐，所有矩阵按列存储。
layout(std430, binding = 0) readonly buffer Frame {
    mat4 viewProjection;
    mat4 skyMatrix;
    vec4 cameraPosition;
    uint width, height, faceCount, hasHistory;
    vec2 jitter;
    uint useFxaa;
    float previousProjectionDepth;
    uint shadowSlot, lightCount, refreshSky, hasBlend;
    uint giLight, indirectOnly, rsmView, padding;
    Instance instances[];
};
#endif
