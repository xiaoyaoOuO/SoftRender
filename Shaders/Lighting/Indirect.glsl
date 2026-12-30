layout(binding = 17) uniform sampler2D fluxDepthMap;
layout(binding = 18) uniform sampler2D normalMap;

// 返回白色漫反射接收面的出射辐亮度，合成阶段滤波后再乘接收材质的漫反射率。
vec3 indirectDiffuse(ivec2 pixel, vec3 position, vec3 normal)
{
    ShadowMap m = maps[rsmView];
    float texel = m.direction.w;
    if (texel == 0.0)
    {
        return vec3(0);
    }
    const float pi = 3.14159265359;
    const float radius = RSM_RADIUS;
    bool spot = lights[giLight].type == 2u;
    vec3 rel;
    vec2 center;
    float z;
    if (spot)
    {
        // 在接收点深度处按世界单位采样。靠近灯心时让半径最多覆盖一个光锥直径，
        // 避免除以零或浪费大量样本。锥外接收面也可以采到锥内的反射面。
        rel = position - lights[giLight].center.xyz;
        float tangent = m.direction.w;
        z = max(dot(rel, m.direction.xyz), radius / (2.0 * tangent));
        texel = 2.0 * tangent * z / RSM_SIZE;
        center = projectShadow(m, rel) / texel + 0.5 * RSM_SIZE;
    }
    else
    {
        center = projectShadow(m, position);
        z = dot(position, m.direction.xyz) * m.quantize.x + m.quantize.y;
    }
    if (any(lessThan(center, vec2(-radius / texel))) ||
        any(greaterThanEqual(center, vec2(RSM_SIZE + radius / texel))))
    {
        return vec3(0);
    }
    // 相邻的 5×5 像素交错使用 25 个固定的子序列，合成时只在相同表面内共享。
    const int side = GI_FILTER_RADIUS * 2 + 1;
    ivec2 cell = pixel % side;
    float phase = float(cell.x + cell.y * side) / float(side * side);
    float rotation = 2.0 * pi * phase;
    vec3 sum = vec3(0);
    for (int i = 0; i < RSM_SAMPLES; ++i)
    {
        // 固定黄金角螺旋，r = R t² 增加近处采样。相机抖动、帧号和分区不改变序列。
        float t = (float(i) + fract(phase * 7.0 + 0.5)) / RSM_SAMPLES;
        float r = radius * t * t;
        float angle = float(i) * 2.39996322973 + rotation;
        ivec2 p = ivec2(floor(center + (r / texel) * vec2(cos(angle), sin(angle))));
        if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, ivec2(RSM_SIZE))))
        {
            continue;
        }
        vec4 source = texelFetch(normalMap, p, 0);
        if (source.w == 0.0)
        {
            continue;
        }
        vec4 flux = texelFetch(fluxDepthMap, p, 0);
        // 纹素面积除以抽中该纹素的概率即 2πr dr/dt，另计两次朗伯反射的 1/π。
        float weight = 4.0 * pi * r * radius * t;
        float area = texel * texel;
        vec3 delta;
        if (spot)
        {
            // 把采样平面的面积换到反射点深度，离轴余弦已计入通量。
            delta = perspectiveRay(m, vec2(p) + 0.5) * flux.w - rel;
            float scale = flux.w / z;
            area *= scale * scale;
            weight *= scale * scale;
        }
        else
        {
            vec2 xy = vec2(p) + 0.5 - center;
            delta = (m.xAxis.xyz * xy.x + m.yAxis.xyz * xy.y) * area
                  + m.direction.xyz * ((flux.w * 65535.0 - z) / m.quantize.x);
        }
        float d2 = max(dot(delta,delta), 2.0 * area);
        float geometry = max(dot(normal, delta), 0.0) * max(dot(source.xyz, -delta), 0.0);
        sum += flux.rgb * (geometry * weight / (d2 * d2));
    }
    return sum / (pi * pi * RSM_SAMPLES);
}
