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

// 直接光与反射阴影图使用相同的距离衰减、射程和光锥过渡。
float localAttenuation(LightData light, float d2, float cosTheta)
{
    float t = d2 / (light.range * light.range);
    float attenuation = max(1.0 - t*t, 0.0) / max(d2, 1e-4);
    if (light.type == 2u)
    {
        attenuation *= smoothstep(light.outerCos, light.innerCos, cosTheta);
    }
    return attenuation;
}
