#include "Common/Mesh.glsl"
#include "Common/Material.glsl"
#include "Bins.glsl"

struct Triangle {
    vec4 a, b, c;
    vec3 weights;
    float inverseArea;
};

struct Bucket {
    uint begin, count;
};

Bucket candidates(uvec2 xy, bool blend)
{
    uint slot = 2 * (tileIndex(xy / TILE_SIZE) + (blend ? tileCount : 0));
    uint start = bins[slot];
    return Bucket(start, start == NONE ? faceCount * MAX_FANS : bins[slot+1]);
}

uint candidate(Bucket bucket, uint i, bool blend)
{
    if (bucket.begin != NONE)
    {
        return bins[4*tileCount + bucket.begin+i];
    }
    uint face = i / MAX_FANS;
    if (i % MAX_FANS + 2 >= polygons[face].count)
    {
        return NONE;
    }
    return (polygons[face].mode == 2) == blend ? i : NONE;
}

bool covered(uint key, vec2 p, out Triangle t)
{
    uint face = key / MAX_FANS;
    uint last = key % MAX_FANS + 2;
    t.a = polygons[face].screen[0];
    t.b = polygons[face].screen[last-1];
    t.c = polygons[face].screen[last];

    vec2 a = t.a.xy, b = t.b.xy, c = t.c.xy;
    float area = edge(a,b,c);
    if (abs(area) < 1e-6)
    {
        return false;
    }
    t.inverseArea = quotient(1.0,area);
    t.weights = vec3(edge(b,c,p), edge(c,a,p), edge(a,b,p)) * t.inverseArea;
    if (polygons[face].mode == 0)
    {
        return all(greaterThanEqual(t.weights, vec3(-1e-6)));
    }
    bool rev = area < 0;
    return ownsEdge(a,b,p,rev) && ownsEdge(b,c,p,rev) && ownsEdge(c,a,p,rev);
}

float planeDepth(Triangle t)
{
    return t.a.z + dot(t.weights.yz, vec2(t.b.z,t.c.z) - t.a.z);
}

vec3 basis(uint f, uint i)
{
    vec2 b = polygons[f].basis[i];
    return vec3(b, 1.0-b.x-b.y);
}

struct Attributes {
    vec3 weights, colorWeights;
    vec2 uv, dx, dy;
};

Attributes interpolate(uint key, Triangle t)
{
    uint f = key / MAX_FANS;
    uint last = key % MAX_FANS + 2;
    // 裁剪交点用原顶点的线性组合表示。先透视校正，再映回原三角形。
    mat3 original = mat3(basis(f,0), basis(f,last-1), basis(f,last));
    vec3 invW = vec3(t.a.w,t.b.w,t.c.w);
    vec3 w = t.weights * invW;
    float sum = w.x + w.y + w.z;
    mat3x2 uv = mat3x2(texcoord(faces[f].v[0]),texcoord(faces[f].v[1]),texcoord(faces[f].v[2]));
    Attributes attr;
    attr.colorWeights = original * t.weights;
    attr.weights = original * (w / sum);
    attr.uv = uv * attr.weights;

    vec3 mx = vec3(t.b.y-t.c.y, t.c.y-t.a.y, t.a.y-t.b.y);
    vec3 my = vec3(t.c.x-t.b.x, t.a.x-t.c.x, t.b.x-t.a.x);
    vec3 dx = mx * invW * t.inverseArea;
    vec3 dy = my * invW * t.inverseArea;
    // UV = N/A，颜色和遮罩共享导数，各自根据纹理尺寸选择 mip。
    attr.dx = abs(sum) < 1e-8 ? vec2(0) : (uv*(original*dx)-attr.uv*(dx.x+dx.y+dx.z))/sum;
    attr.dy = abs(sum) < 1e-8 ? vec2(0) : (uv*(original*dy)-attr.uv*(dy.x+dy.y+dy.z))/sum;
    return attr;
}

float opacity(uint key, Triangle t)
{
    Attributes attr = interpolate(key,t);
    return sampleAlpha(faces[key/MAX_FANS].materialId, attr.uv, attr.dx, attr.dy);
}
