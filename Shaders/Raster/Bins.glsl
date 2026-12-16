// 每个源三角形只保存一个裁剪多边形。扇形编号隐含在提交键里，
// 不需要为最多 7 个子三角形分别复制全部属性。
struct Polygon {
    vec4 screen[MAX_VERTICES]; // xy 为屏幕位置，zw 为 NDC 深度和 1/w
    vec2 basis[MAX_VERTICES];  // 在原三角形上的重心坐标前两项
    uint count, mode;
};
layout(std430, binding = 6) buffer Geometry { Polygon polygons[]; };
const uint NONE = 0xffffffffu;

uint tileIndex(uvec2 tile)
{
    return tile.y * ((width + TILE_SIZE - 1) / TILE_SIZE) + tile.x;
}

uvec4 tileBounds(vec2 a, vec2 b, vec2 c)
{
    vec2 size = vec2(width, height) - 1.0;
    vec2 lo = clamp(floor(min(a,min(b,c))), vec2(0), size);
    vec2 hi = clamp(ceil(max(a,max(b,c))), vec2(0), size);
    return uvec4(lo, hi) / TILE_SIZE;
}

// 每个桶两个字，分别为起始地址和元素数。前一半放实体，后一半放透明。
void visitTiles(uint face, bool fill, uint lane, uint stride)
{
    uint base = polygons[face].mode == 2 ? tileCount : 0;
    for (uint i = 2; i < polygons[face].count; ++i) {
        vec2 a = polygons[face].screen[0].xy;
        vec2 b = polygons[face].screen[i-1].xy;
        vec2 c = polygons[face].screen[i].xy;
        if (abs(edge(a,b,c)) < 1e-6)
        {
            continue;
        }
        uvec4 box = tileBounds(a,b,c);
        for (uint y = box.y; y <= box.w; ++y) {
            for (uint x = box.x+lane; x <= box.z; x += stride) {
                uint slot = 2 * (base + tileIndex(uvec2(x,y)));
                if (!fill) {
                    atomicAdd(bins[slot+1], 1);
                } else if (bins[slot] != NONE) {
                    uint dst = bins[slot] + atomicAdd(bins[slot+1], 1);
                    bins[4 * tileCount + dst] = face * MAX_FANS + i - 2;
                }
            }
        }
    }
}
