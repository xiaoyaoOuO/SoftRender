#include "Light/Ltc.h"
#include "Objects/Light.h"
#include "Utility/RenderCommon.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace Ltc
{
namespace
{
using Vec = glm::dvec3;
using Mat = glm::dmat3;
// LTC（线性变换余弦）用变形后的余弦分布近似 GGX 镜面反射。
// 每个表项的前四个数描述逆变换，后两个数用于计算含菲涅耳效应的反射强度。
using Entry = std::array<float, 6>;
constexpr Entry table[] = {
#include "../../third_party/ltc/LtcGgxData.inl"
};
static_assert(sizeof(table) == 96 * 1024);

Entry Sample(float roughness, float nv)
{
    // 64×64 表的横轴是粗糙度，纵轴是 √(1−N·V)。正视时落在第 0 行，掠射时接近第 63 行。
    const float x = 63 * std::clamp(roughness, 0.f, 1.f);
    const float y = 63 * std::sqrt(1 - std::clamp(nv, 0.f, 1.f));
    const int i = int(x), j = int(y);
    const int right = std::min(i + 1, 63), next = std::min(j + 1, 63);
    // 对六个分量分别做双线性插值。先沿每行的 x 方向插值，再沿 y 方向混合两行。
    Entry result;
    for (int k = 0; k < 6; ++k)
    {
        const auto row = [&](int r) {
            return glm::mix(table[r*64+i][k], table[r*64+right][k], x-i);
        };
        result[k] = glm::mix(row(j), row(next), y-j);
    }
    return result;
}

Mat ToLocal(Vec n, Vec v)
{
    // 将视线投影到切平面作为局部 X 轴，使视线位于局部 XZ 平面，Z 轴沿表面法线。
    Vec t = v - n * glm::dot(n, v);
    if (glm::dot(t, t) < 1e-12)
    {
        // 正视时投影接近零，选与法线最接近垂直的坐标轴做叉积，避免归一化零向量。
        const Vec a = glm::abs(n);
        const Vec axis = a.x <= a.y && a.x <= a.z ? Vec(1,0,0)
                       : a.y <= a.z ? Vec(0,1,0) : Vec(0,0,1);
        t = glm::cross(axis, n);
    }
    t = glm::normalize(t);
    // GLM 按列构造矩阵。正交基转置后，矩阵乘向量就等于分别与三个基向量做点积。
    return glm::transpose(Mat(t, glm::cross(n, t), n));
}

// A convex quad gains at most one vertex per clipping plane.
struct Polygon
{
    Vec points[6];
    int size = 0;

    // 保留当前坐标系中 z ≥ 0 的部分。先裁剪再归一化，这样可以直接在线段上求交点。
    void Clip()
    {
        int inside = 0;
        for (int i = 0; i < size; ++i)
        {
            inside += points[i].z >= 0;
        }
        if (inside == size) return;
        if (!inside) { size = 0; return; }

        Polygon out;
        Vec a = points[size-1];
        for (int i = 0; i < size; ++i)
        {
            const Vec b = points[i];
            // 如果 a、b 在 z 轴两侧，求出交点 p 并加入输出。交点在线段上，比例 t = a.z / (a.z-b.z)。
            if ((a.z < 0 && b.z > 0) || (a.z > 0 && b.z < 0))
            {
                // 令 a.z + t * (b.z − a.z) = 0，解出交点在线段上的比例 t。
                Vec p = a + (b-a) * (a.z / (a.z-b.z));
                p.z = 0;
                out.points[out.size++] = p;
            }
            if (b.z >= 0)
            {
                out.points[out.size++] = b;
            } 
            a = b;
        }
        size = out.size;
        std::copy_n(out.points, size, points);
    }

    float Integral(double winding) const
    {
        if (size < 3) return 0;
        // 以着色点为球心，把顶点投影到单位球面。目标是对球面多边形积分 cosθ / π，
        // 其中 θ 是入射方向与局部 Z 轴的夹角。光源越远，通常占据的立体角越小。
        Vec directions[6];
        for (int i = 0; i < size; ++i)
        {
            const double length = glm::length(points[i]);
            if (!(length > 0)) return 0;
            directions[i] = points[i] / length;
        }
        double sum = 0;
        Vec a = directions[size-1];
        for (int i = 0; i < size; ++i)
        {
            const Vec b = directions[i];
            // 球面积分可化为沿边求和。设相邻方向夹角为 α，每条边贡献 (a×b).z · α / (2π sinα)。
            // 这里 c = cosα，z 是叉积的有符号 Z 分量，最后用 winding 统一绕序。
            const double c = glm::dot(a,b);
            const double z = a.x*b.y - a.y*b.x;
            if (c < -0.9999)
            {
                // 方向接近相反时，用叉积长度算 sinα，再用 atan2 恢复夹角，避免 1−c² 相消。
                const double s = glm::length(glm::cross(a,b));
                if (s == 0) return 0;
                sum += z * std::atan2(s,c) / (2 * std::numbers::pi * s);
            }
            else
            {
                // 用有理函数近似锐角对应的系数。钝角时利用 α = π − acos(|c|) 还原。
                const double y = std::abs(c);
                const double v = (0.8543985 + (0.4965155 + 0.0145206*y)*y) /
                                 (3.4175940 + (4.1616724 + y)*y);
                sum += z * (c >= 0 ? v : 0.5/std::sqrt(1-c*c) - v);
            }
            a = b;
        }
        return float(std::clamp(winding * sum, 0., 1.));
    }
};
}

Rectangle Prepare(const Light& light)
{
    Rectangle rect{};
    if (light.getType() != LightType::RectArea ||
        !light.enabled || light.getIntensity() == 0) return rect;

    const glm::mat4 model = light.GetModelMatrix();
    // 模型矩阵的平移列给出灯心。沿局部 X、Y 轴取半宽和半高，得到世界空间半边向量。
    // 按固定绕序组合 ±u 和 ±w，四角的顺序与法线 u×w 一致。
    rect.center = Vec(model[3]);
    rect.u = Vec(model[0]) * (0.5 * light.width);
    rect.w = Vec(model[1]) * (0.5 * light.height);
    rect.normal = glm::normalize(glm::cross(rect.u, rect.w));
    rect.corners[0] = rect.center - rect.u - rect.w;
    rect.corners[1] = rect.center + rect.u - rect.w;
    rect.corners[2] = rect.center + rect.u + rect.w;
    rect.corners[3] = rect.center - rect.u + rect.w;
    rect.radiance = light.getColor().getLinearColor() * light.getIntensity();
    rect.epsilon = 1e-6 * std::max(light.width, light.height);
    rect.twoSided = light.twoSided;
    rect.active = true;
    return rect;
}

glm::vec3 Evaluate(std::span<const Rectangle> lights, glm::vec3 position, glm::vec3 normal,
                   glm::vec3 view, glm::vec3 albedo, float roughness, float metallic)
{
    const float nDotV = glm::dot(normal, view);
    if (!(nDotV > 0) || !std::isfinite(nDotV) || !std::isfinite(roughness) || !std::isfinite(metallic)){
        return glm::vec3(0);
    }

    const Vec p(position), n(normal);
    bool ready = false;
    Mat local, inverse;
    glm::vec3 diffuse, specular, result(0);
    for (const Rectangle& r : lights)
    {
        if (!r.active) continue;
        // side 是着色点到灯平面的有符号距离。单面灯只照亮正面，双面灯也要排除近乎共面的点。
        // 第二项求四角沿着色法线的最大高度。若最高点仍不高于切平面，整盏灯都没有贡献。
        const double side = glm::dot(r.normal, p-r.center);
        if ((r.twoSided ? std::abs(side) : side) <= r.epsilon ||
            glm::dot(n,r.center-p) + std::abs(glm::dot(n,r.u)) + std::abs(glm::dot(n,r.w)) <= 0)
            continue;

        // 局部基和材质参数只依赖当前着色点，等第一盏灯通过筛选后再计算，后续灯直接复用。
        if (!ready)
        {
            local = ToLocal(glm::normalize(n), Vec(view));
            const auto [a,b,c,d,A,B] = Sample(roughness, nDotV);
            // 按列填入 LTC 逆矩阵，将镜面反射的积分区域映射到标准余弦分布下。
            // 变换后 x′ = ax + cz，y′ = y，z′ = bx + dz。
            inverse = Mat(Vec(a,0,b), Vec(0,1,0), Vec(c,0,d));
            albedo = glm::clamp(albedo, 0.f, 1.f);
            metallic = std::clamp(metallic, 0.f, 1.f);
            // F0 是正入射反射率。金属度越高，F0 越接近基色，漫反射越弱。
            const auto f0 = glm::mix(glm::vec3(RenderCommon::Environment::DielectricReflectance),
                                     albedo, metallic);
            diffuse = albedo * (1.f-metallic) * (1.f-f0);
            // 将 Schlick 菲涅耳项拆成两部分加权，A 是总幅度，B 是带掠射权重的积分值。
            specular = f0*A + (1.f-f0)*B;
            ready = true;
        }

        // 先以着色点为原点，把灯的四角转到局部空间。第一次裁剪去掉表面下方的部分。
        Polygon poly;
        for (Vec corner : r.corners){
            poly.points[poly.size++] = local * (corner-p);
        }
        poly.Clip();
        if (poly.size < 3) continue;
        // 从灯的正面看，顶点绕序对应的法线指向着色点，与从着色点指向灯的方向相反，故取负号。
        const double winding = side > 0 ? -1 : 1;
        // 漫反射直接对裁剪后的区域积分。纯金属的漫反射权重为零，可以跳过。
        const float jd = metallic == 1 ? 0 : poly.Integral(winding);
        // 逆变换会改变顶点的高度。原本 z ≥ 0 的点可能落到 z′ < 0，因此镜面积分前要再裁剪一次。
        for (int i = 0; i < poly.size; ++i){
            poly.points[i] = inverse * poly.points[i];
        }
        poly.Clip();
        result += r.radiance * (diffuse * jd + specular * poly.Integral(winding));
    }
    return result;
}
}
