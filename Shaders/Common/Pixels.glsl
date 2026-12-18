#include "Frame.glsl"

struct Pixel {
    uint color;
    float depth;
    uint surface;
    uint flags;
};
layout(std430, binding = 10) buffer Scene { Pixel pixels[]; };
layout(std430, binding = 11) buffer Result { uint outputColor[]; };
