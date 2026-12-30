float pow5(float x) { return x * x * x * x * x; }

layout(std430, binding = 4) readonly buffer EnvironmentBuffer
{
    uvec2 sky;
    uvec2 diffuse;
    uvec2 brdf;
    uvec2 specular[8];
    float ltc[64 * 64 * 6];
    uint pixels[];
} environment;

struct CubeCoord
{
    uint face;
    vec2 uv;
};

CubeCoord projectCube(vec3 direction)
{
    // 方向并列按 Z、Y、X 选面，与预填邻面边框时使用的坐标系一致。
    vec3 a = abs(direction);
    uint axis = a.z >= max(a.x, a.y) ? 2u : a.y >= a.x ? 1u : 0u;
    float side = direction[axis] < 0.0 ? -1.0 : 1.0;
    vec2 st = axis == 2u ? vec2(side * direction.x, -direction.y) :
              axis == 1u ? vec2(direction.x, side * direction.z) :
                           vec2(-side * direction.z, -direction.y);
    float scale = a[axis] > 0.0 ? 0.5 / a[axis] : 0.0;
    return CubeCoord(2u * axis + uint(side < 0.0), st * scale + 0.5);
}

vec3 cubeTexel(uint offset, uint index, bool sky)
{
    if (sky)
    {
        // JPEG 天空的插值在字节空间完成，10 位编码保留角点三个面的平均值。
        uint rgb = environment.pixels[offset + index];
        return vec3(rgb & 1023u, (rgb >> 10) & 1023u, rgb >> 20) / 3.0;
    }
    uint i = offset + index * 3u;
    return uintBitsToFloat(uvec3(environment.pixels[i], environment.pixels[i + 1], environment.pixels[i + 2]));
}

vec3 sampleCube(uvec2 level, CubeCoord coord, bool sky)
{
    vec2 pixel = coord.uv * float(level.y) + 0.5;
    uvec2 corner = uvec2(pixel);
    vec2 f = fract(pixel);
    uint stride = level.y + 2u;
    uint i = (coord.face * stride + corner.y) * stride + corner.x;
    vec3 a = cubeTexel(level.x, i, sky);
    vec3 b = cubeTexel(level.x, i + 1u, sky);
    vec3 c = cubeTexel(level.x, i + stride, sky);
    vec3 d = cubeTexel(level.x, i + stride + 1u, sky);
    vec3 top = a + (b - a) * f.x;
    vec3 bottom = c + (d - c) * f.x;
    return top + (bottom - top) * f.y;
}

uint sampleSky(vec3 direction)
{
    if (environment.sky.y == 0u)
    {
        return 0xff000000u;
    }
    uvec3 rgb = uvec3(sampleCube(environment.sky, projectCube(direction), true) + 0.5);
    return rgb.r | (rgb.g << 8) | (rgb.b << 16) | 0xff000000u;
}

vec2 brdfTexel(uint index)
{
    uint i = environment.brdf.x + 2u * index;
    return uintBitsToFloat(uvec2(environment.pixels[i], environment.pixels[i + 1]));
}

vec2 sampleBrdf(float nv, float roughness)
{
    uint size = environment.brdf.y;
    vec2 p = clamp(vec2(nv, roughness) * float(size) - 0.5, vec2(0), vec2(size - 1u));
    uvec2 lo = uvec2(p), hi = min(lo + 1u, size - 1u);
    uint top = lo.y * size, bottom = hi.y * size;
    return mix(mix(brdfTexel(top + lo.x), brdfTexel(top + hi.x), fract(p.x)),
               mix(brdfTexel(bottom + lo.x), brdfTexel(bottom + hi.x), fract(p.x)), fract(p.y));
}

vec3 imageBasedLighting(vec3 n, vec3 v, vec3 ka, float roughness, float metallic, out vec3 diffuseIbl)
{
    float nv = max(dot(n, v), 0.0);
    vec3 f0 = mix(vec3(0.04), ka, metallic);
    vec3 indirect = vec3(0);
    if (environment.brdf.y != 0u)
    {
        vec2 ab = sampleBrdf(nv, roughness);
        CubeCoord reflection = projectCube(2.0 * nv * n - v);
        float lod = roughness * 7.0;
        int level = int(lod);
        vec3 specular = sampleCube(environment.specular[level], reflection, false);
        if (fract(lod) > 0.0)
        {
            specular = mix(specular, sampleCube(environment.specular[level + 1], reflection, false), fract(lod));
        }
        indirect = specular * (f0 * ab.x + ab.y);
    }
    diffuseIbl = vec3(0);
    if (environment.diffuse.y != 0u)
    {
        vec3 fresnel = f0 + (max(vec3(1.0 - roughness), f0) - f0) * pow5(1.0 - nv);
        vec3 irradiance = sampleCube(environment.diffuse, projectCube(n), false);
        diffuseIbl = irradiance * ka * (1.0 - metallic) * (1.0 - fresnel);
        indirect += diffuseIbl;
    }
    return indirect;
}
