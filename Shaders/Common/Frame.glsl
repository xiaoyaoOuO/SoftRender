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
    float projectionDepth, previousProjectionDepth;
    uint tileCount, referenceCapacity, shadowSlot, lightCount;
    uint refreshSky;
    Instance instances[];
};

layout(std430, binding = 7) buffer Tiles {
    uint minX, minY, maxX, maxY;
    uint referenceCount;
    uint bins[];
};

struct Pixel {
    uint color;
    float depth;
    uint surface;
    uint flags;
};
layout(std430, binding = 10) buffer Scene { Pixel pixels[]; };
layout(std430, binding = 11) buffer Result { uint outputColor[]; };
#endif
