struct LightData
{
    uint type;
    uint enabled;
    uint twoSided;
    float epsilon;
    vec4 center;
    vec4 direction;
    vec4 radiance;
    vec4 halfU;
    vec4 halfV;
    float range, innerCos, outerCos, nearZ;
    uint firstView, viewCount, size, padding;
};

layout(std430, binding = 5) readonly buffer Lights
{
    uint hasAreaLights;
    float iblIntensity;
    uint viewStride, lightPadding;
    LightData lights[];
};
