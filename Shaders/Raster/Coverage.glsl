// 表头和 next 使用从 1 开始的下标，0 代表链尾。每个节点占 LAYER_WORDS 个字。
struct Layer
{
    float r, g, b, alpha;
    float depth;
    uint face, next;
};
layout(std430, binding = 6) buffer Fragments { Layer layers[]; };
layout(std430, binding = 7) buffer Coverage
{
    uint minX, minY, maxX, maxY; // FXAA 处理范围
    uint fragmentCount;
    uint heads[];
};
