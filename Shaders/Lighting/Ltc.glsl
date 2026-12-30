// GGX 的 LTC 表按行存储 a、b、c、d、A、B，横轴为粗糙度，纵轴为 √(1−N·V)。
void sampleLtc(float roughness, float nv, out mat3 transform, out vec2 amplitude)
{
    vec2 p = 63.0 * vec2(roughness, sqrt(1.0 - clamp(nv, 0.0, 1.0)));
    uvec2 lo = uvec2(p), hi = min(lo + 1u, 63u);
    uint left = lo.x * 6u, right = hi.x * 6u;
    uint top = lo.y * 384u, bottom = hi.y * 384u;
    float entry[6];
    for (uint i = 0u; i < 6u; ++i)
    {
        entry[i] = mix(mix(environment.ltc[top + left + i], environment.ltc[top + right + i], fract(p.x)),
                       mix(environment.ltc[bottom + left + i], environment.ltc[bottom + right + i], fract(p.x)),
                       fract(p.y));
    }
    transform = mat3(entry[0], 0, entry[1], 0, 1, 0, entry[2], 0, entry[3]);
    amplitude = vec2(entry[4], entry[5]);
}

mat3 tangentSpace(vec3 n, vec3 v)
{
    vec3 t = v - dot(n, v) * n;
    if (dot(t, t) < 1e-12)
    {
        vec3 a = abs(n);
        vec3 axis = a.x <= min(a.y, a.z) ? vec3(1,0,0) : a.y <= a.z ? vec3(0,1,0) : vec3(0,0,1);
        t = cross(axis, n);
    }
    t = normalize(t);
    return transpose(mat3(t, cross(n, t), n));
}

// 凸四边形依次裁剪两次，最多产生六个顶点。落在平面上的点只保留一次。
int clipHorizon(inout vec3 points[6], int count)
{
    vec3 clipped[6];
    int size = 0;
    vec3 a = points[count - 1];
    for (int i = 0; i < count; ++i)
    {
        vec3 b = points[i];
        if ((a.z < 0.0 && b.z > 0.0) || (a.z > 0.0 && b.z < 0.0))
        {
            vec2 xy = a.xy + (b.xy - a.xy) * (a.z / (a.z - b.z));
            clipped[size++] = vec3(xy, 0.0);
        }
        if (b.z >= 0.0)
        {
            clipped[size++] = b;
        }
        a = b;
    }
    for (int i = 0; i < size; ++i)
    {
        points[i] = clipped[i];
    }
    return size;
}

float cosineIntegral(vec3 points[6], int count, float winding)
{
    if (count < 3)
    {
        return 0.0;
    }
    float sum = 0.0;
    vec3 a = points[count - 1];
    if (dot(a, a) == 0.0)
    {
        return 0.0;
    }
    a = normalize(a);
    for (int i = 0; i < count; ++i)
    {
        vec3 b = points[i];
        if (dot(b, b) == 0.0)
        {
            return 0.0;
        }
        b = normalize(b);
        float c = dot(a, b);
        vec3 edge = cross(a, b);
        if (c < -0.9999)
        {
            // 近反向边用叉积恢复正弦，避免 1−c² 的消减误差。
            float s = length(edge);
            if (s == 0.0)
            {
                return 0.0;
            }
            sum += edge.z * atan(s, c) / (6.28318530718 * s);
        }
        else
        {
            float y = abs(c);
            float v = (0.8543985 + (0.4965155 + 0.0145206 * y) * y) /
                      (3.4175940 + (4.1616724 + y) * y);
            sum += edge.z * (c >= 0.0 ? v : 0.5 * inversesqrt(1.0 - c * c) - v);
        }
        a = b;
    }
    return clamp(sum * winding, 0.0, 1.0);
}

vec3 areaLighting(vec3 position, vec3 n, vec3 v, vec3 base, float roughness, float metallic,
                  inout vec3 source)
{
    if (hasAreaLights == 0u)
    {
        return vec3(0);
    }
    float nv = dot(n, v);
    if (!(nv > 0.0) || isinf(nv))
    {
        return vec3(0);
    }
    bool ready = false;
    mat3 local, transform;
    vec3 diffuse, specular, total = vec3(0);
    for (uint i = 0u; i < lightCount; ++i)
    {
        LightData light = lights[i];
        if (light.enabled == 0u || light.type != 3u)
        {
            continue;
        }
        vec3 center = light.center.xyz - position;
        vec3 u = light.halfU.xyz, w = light.halfV.xyz;
        float side = dot(light.direction.xyz, -center);
        if ((light.twoSided != 0u ? abs(side) : side) <= light.epsilon ||
            dot(n, center) + abs(dot(n, u)) + abs(dot(n, w)) <= 0.0)
        {
            continue;
        }

        if (!ready)
        {
            local = tangentSpace(n, v);
            vec2 ab;
            sampleLtc(roughness, nv, transform, ab);
            vec3 f0 = mix(vec3(0.04), base, metallic);
            diffuse = base * (1.0 - metallic) * (1.0 - f0);
            specular = f0 * ab.x + (1.0 - f0) * ab.y;
            ready = true;
        }

        vec3 p[6];
        p[0] = local * (center - u - w);
        p[1] = local * (center + u - w);
        p[2] = local * (center + u + w);
        p[3] = local * (center - u + w);
        int count = clipHorizon(p, 4);
        if (count < 3)
        {
            continue;
        }
        float winding = side > 0.0 ? -1.0 : 1.0;
        float jd = metallic == 1.0 ? 0.0 : cosineIntegral(p, count, winding);
#ifdef DEFERRED_PASS
        source += light.radiance.rgb * (diffuse * jd);
#endif

        // 逆变换会改变顶点高度，镜面积分必须在新的半球里再次裁剪。
        for (int j = 0; j < count; ++j)
        {
            p[j] = transform * p[j];
        }
        count = clipHorizon(p, count);
        total += light.radiance.rgb * (diffuse * jd + specular * cosineIntegral(p, count, winding));
    }
    return total;
}
