#include "Lights.glsl"
#include "Shadow.glsl"
#include "Environment.glsl"
#include "Ltc.glsl"

float schlickGgx(float cosine, float k)
{
    return cosine / (cosine * (1.0 - k) + k);
}

vec3 directLighting(vec3 position, vec3 n, vec3 v, vec3 base, float roughness, float metallic,
                    out uint shadowChange, inout vec3 source)
{
    const float pi = 3.14159265359;
    float nv = max(dot(n, v), 1e-4);
    float r = max(roughness, 0.04);
    float alpha = r * r;
    float k = (r + 1.0) * (r + 1.0) * 0.125;
    vec3 f0 = mix(vec3(0.04), base, metallic);
    vec3 total = vec3(0);
    float weight = 0.0, changed = 0.0;
    for (uint i = 0u; i < lightCount; ++i)
    {
        LightData light = lights[i];
        if (light.enabled == 0u || light.type == 3u)
        {
            continue;
        }
        vec3 l = -light.direction.xyz;
        vec3 radiance = light.radiance.rgb;
        if (light.type != 0u)
        {
            vec3 toLight = light.center.xyz - position;
            float d2 = dot(toLight, toLight);
            float range2 = light.range * light.range;
            if (!(d2 > 0.0 && d2 < range2))
            {
                continue;
            }
            l = toLight * inversesqrt(d2);
            float t = d2 / range2;
            float attenuation = max(1.0 - t*t, 0.0) / max(d2, 1e-4);
            if (light.type == 2u)
            {
                attenuation *= smoothstep(light.outerCos, light.innerCos, dot(light.direction.xyz, -l));
            }
            radiance *= attenuation;
        }
        float nl = dot(n, l);
        if (!(nl > 0.0) || !any(greaterThan(radiance, vec3(0))))
        {
            continue;
        }
        uint delta = 0u;
        float visibility = light.viewCount == 0u ? 1.0 : shadowVisibility(light, position, n, nl, delta);
        float incident = nl * dot(radiance, vec3(0.2126, 0.7152, 0.0722));
        weight += incident;
        changed += incident * float(delta);

        vec3 h = l + v;
        h = dot(h, h) > 1e-8 ? normalize(h) : n;
        float nh = max(dot(n, h), 0.0);
        float hv = clamp(dot(h, v), 0.0, 1.0);
        float denom = nh * nh * (alpha * alpha - 1.0) + 1.0;
        float distribution = alpha * alpha / (pi * denom * denom);
        float geometry = schlickGgx(nv, k) * schlickGgx(nl, k);
        vec3 fresnel = f0 + (1.0 - f0) * pow5(1.0 - hv);
        vec3 specular = distribution * geometry * fresnel / max(4.0 * nv * nl, 1e-6);
        vec3 diffuse = (1.0 - fresnel) * (1.0 - metallic) * base / pi;
#ifdef SSDO_PASS
        source += diffuse * (radiance * visibility) * nl;
#endif
        total += (diffuse + specular) * (radiance * visibility) * nl;
    }
    shadowChange = weight > 0.0 ? uint(clamp(changed / weight, 0.0, 255.0) + 0.5) : 0u;
    return total;
}

// 所有透明模式共用直接光与 IBL。仅实体路径会继续计算反弹。
vec3 shade(uint matId, vec3 position, vec3 normal, vec3 color, vec2 uv, vec2 dx, vec2 dy,
           out uint shadowChange, out vec3 diffuse, out vec3 n, out vec3 source, out vec3 diffuseIbl)
{
    MaterialData m = materials[matId];
    vec3 texel = sampleMap(m.diffuseMap, uv, dx, dy).rgb;
    vec3 base = baseColor(matId, color, texel);
    vec3 ka = matId == 0u ? vec3(0) : m.ambientMetallic.rgb * texel;
    vec3 emissive = m.emissiveOpacity.rgb * texel;
    float roughness = m.diffuseRoughness.a, metallic = m.ambientMetallic.a;
    n = dot(normal, normal) > 0.0 ? normalize(normal) : vec3(0);
    diffuse = base * (1.0 - metallic);
#ifndef SSDO_PASS
    // SSDO 实体在预览时仍须写入反弹源，底色留到合成阶段隐藏。
    if (indirectOnly != 0u || visibilityOnly != 0u)
    {
        shadowChange = 0u;
        return vec3(0);
    }
#endif
    vec3 eye = cameraPosition.xyz - position;
    vec3 v = dot(eye, eye) > 0.0 ? normalize(eye) : vec3(0);

    vec3 indirect = imageBasedLighting(n, v, ka, roughness, metallic, diffuseIbl) * iblIntensity;
    diffuseIbl *= iblIntensity;
    source = emissive;
    vec3 direct = directLighting(position, n, v, base, roughness, metallic, shadowChange, source);
    vec3 area = areaLighting(position, n, v, base, roughness, metallic, source);
    return indirect + direct + emissive + area;
}
