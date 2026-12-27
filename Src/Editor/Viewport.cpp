#include "Editor/SceneEditor.h"

#include "Editor/Picking.h"
#include "World.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr ImU32 Gold = IM_COL32(255, 210, 96, 255);
constexpr ImU32 Shadow = IM_COL32(12, 15, 20, 190);
constexpr ImU32 Colors[] = {IM_COL32(255, 93, 91, 255), IM_COL32(99, 228, 132, 255), IM_COL32(80, 163, 255, 255)};

ImVec2 Pixel(glm::vec2 point)
{
    return {point.x, point.y};
}

struct View
{
    glm::vec2 origin, size;
    glm::mat4 vp;

    glm::vec2 Project(glm::vec4 clip) const
    {
        return origin + size * (0.5f + glm::vec2(0.5f, -0.5f) * glm::vec2(clip) / clip.w);
    }

    PickHit Pick(const World& world, glm::vec2 mouse) const
    {
        // 与相机的无抖动投影对应。这里还没有经过顶点着色器的 Vulkan 深度变换。
        const glm::vec2 ndc = ((mouse - origin) / size - 0.5f) * glm::vec2(2, -2);
        const auto inverseVP = glm::inverse(glm::dmat4(vp));
        const auto atDepth = [&](double z) {
            const auto p = inverseVP * glm::dvec4(ndc, z, 1);
            return glm::vec3(p / p.w);
        };
        return PickObject(world.GetObjects(), atDepth(-1), atDepth(1));
    }

    void DrawBounds(const Object& object, glm::vec3 low, glm::vec3 high) const
    {
        const auto mvp = vp * object.GetModelMatrix();
        auto* draw = ImGui::GetWindowDrawList();
        // 只画包围盒的角，便于观察物体转动，又不遮住材质。
        for (int i = 0; i < 8; ++i)
        {
            const glm::vec3 corner = glm::mix(low, high, glm::bvec3(i & 1, i & 2, i & 4));
            const auto p = mvp * glm::vec4(corner, 1);
            if (std::abs(p.z) > p.w || p.w <= 0)
            {
                continue;
            }
            for (int axis = 0; axis < 3; ++axis)
            {
                const auto end = p + mvp[axis] * (low[axis] + high[axis] - 2 * corner[axis]) * 0.15f;
                if (end.w > 0)
                {
                    draw->AddLine(Pixel(Project(p)), Pixel(Project(end)), Gold, 1.5f);
                }
            }
        }
    }
};

// 手柄保持固定的屏幕尺寸。绘制与命中测试共用同一组折线，坐标相对物体原点。
struct Gizmo
{
    static constexpr int Segments = 64;
    glm::vec2 points[3][Segments + 1]{};
    glm::vec2 axes[3];
    float projectedLength[3]{};
    float radius;
    bool rotate;

    Gizmo(const glm::mat3& camera, float radius, bool rotate, glm::vec2 offset) : radius(radius), rotate(rotate)
    {
        for (int i = 0; i < 3; ++i)
        {
            axes[i] = {camera[0][i], -camera[1][i]};
        }
        for (int i = 0; i < 3; ++i)
        {
            const int u = (i + 1) % 3, v = (i + 2) % 3;
            if (rotate)
            {
                // 斜看时只显示朝向相机的半环，避免两个环投影到同一个椭圆上。
                const bool faceOn = std::abs(camera[2][i]) > 0.98f;
                const float start = faceOn ? 0 : std::atan2(camera[2][v], camera[2][u]) - glm::half_pi<float>();
                const float arc = faceOn ? glm::two_pi<float>() : glm::pi<float>();
                for (int j = 0; j <= Segments; ++j)
                {
                    const float angle = start + arc * j / Segments;
                    points[i][j] = radius * (axes[u] * std::cos(angle) + axes[v] * std::sin(angle));
                }
            }
            else
            {
                // 透视投影下，离开画面中心后，深度变化也会产生屏幕位移。
                const auto direction = axes[i] + camera[2][i] * offset;
                const float length = glm::length(direction);
                if (length < 0.2f || (std::abs(camera[2][i]) > 0.98f && length < 0.35f))
                {
                    // 近乎正对视线时用斜向深度手柄，每像素移动量与自由拖动相同。
                    axes[i] = glm::normalize(glm::vec2(-camera[0][u] - camera[0][v], camera[1][u] + camera[1][v]));
                }
                else
                {
                    axes[i] = direction / length;
                    projectedLength[i] = length;
                }
                for (int j = 0; j < i; ++j)
                {
                    if (glm::dot(axes[i], axes[j]) > 0.94f)
                    {
                        // 同向的箭头稍微错开，保留各自的拾取区域。
                        const glm::vec2 side(-axes[j].y, axes[j].x);
                        axes[i] = glm::normalize(axes[j] + std::copysign(0.5f, glm::dot(axes[i], side)) * side);
                    }
                }
                points[i][0] = axes[i] * 10.0f;
                points[i][1] = axes[i] * radius;
            }
        }
    }

    int Hit(glm::vec2 mouse) const
    {
        int best = -1;
        float distance = ImGui::GetFontSize() * 0.45f;
        for (int i = 0; i < 3; ++i)
        {
            for (int j = 0; j < (rotate ? Segments : 1); ++j)
            {
                const auto a = points[i][j];
                // 箭头末尾的轴名也可拖动。
                const auto end = rotate ? points[i][j + 1] : axes[i] * (radius + 11);
                const auto edge = end - a;
                const float t = glm::dot(mouse - a, edge) / std::max(glm::dot(edge, edge), 1e-6f);
                const float d = glm::length(mouse - a - glm::clamp(t, 0.0f, 1.0f) * edge);
                if (d < distance)
                {
                    distance = d;
                    best = i;
                }
            }
        }
        return best;
    }

    void Draw(glm::vec2 center, int highlight) const
    {
        auto* draw = ImGui::GetWindowDrawList();
        for (int i = 0; i < 3; ++i)
        {
            const ImU32 color = i == highlight ? Gold : Colors[i];
            ImVec2 path[Segments + 1];
            const int count = rotate ? Segments + 1 : 2;
            for (int j = 0; j < count; ++j)
            {
                path[j] = Pixel(center + points[i][j]);
            }
            draw->AddPolyline(path, count, Shadow, 0, 4.5f);
            draw->AddPolyline(path, count, color, 0, i == highlight ? 3.5f : 2.4f);
            if (!rotate)
            {
                const auto tip = center + points[i][1];
                const auto base = tip - axes[i] * 12.0f;
                const auto side = glm::vec2(-axes[i].y, axes[i].x) * 5.0f;
                draw->AddTriangleFilled(Pixel(tip), Pixel(base + side), Pixel(base - side), color);
                const char label[] = {char('X' + i), 0};
                const auto text = ImGui::CalcTextSize(label);
                auto pos = tip + axes[i] * 11.0f - glm::vec2(text.x, text.y) * 0.5f;
                if (pos.y + text.y > draw->GetClipRectMax().y)
                {
                    pos = tip - glm::vec2(text.x + 6, text.y);
                }
                draw->AddText(Pixel(pos + 1.0f), Shadow, label);
                draw->AddText(Pixel(pos), color, label);
            }
        }
        draw->AddCircleFilled(Pixel(center), 6, Shadow);
        draw->AddCircleFilled(Pixel(center), 4, IM_COL32_WHITE);
    }

    glm::vec3 Move(int axis, glm::vec2 delta, const glm::mat3& basis, float focal, float unitsPerPixel) const
    {
        if (axis < 0)
        {
            return (basis[0] * delta.x - basis[1] * delta.y) * unitsPerPixel;
        }

        float pixels = glm::dot(delta, axes[axis]);
        if (projectedLength[axis] > 0)
        {
            // 反解透视除法后的轴上位移，接近消失点时限制放大倍数。
            const float scale = projectedLength[axis] + basis[2][axis] * pixels / focal;
            pixels /= std::max(scale, 0.2f);
        }
        return glm::mat3(1)[axis] * (pixels * unitsPerPixel);
    }

    float RingAngle(int axis, glm::vec2 from, glm::vec2 to) const
    {
        const glm::mat2 plane(axes[(axis + 1) % 3], axes[(axis + 2) % 3]);
        if (std::abs(glm::determinant(plane)) < 0.2f)
        {
            // 环侧对相机时几乎退化为直线，沿靠近相机一侧的正向切线拖动。
            const auto tangent = glm::normalize(glm::vec2(-axes[axis].y, axes[axis].x));
            return glm::dot(to - from, tangent) / radius;
        }
        const auto inverse = glm::inverse(plane);
        const auto a = inverse * from;
        const auto b = inverse * to;
        return std::atan2(a.x * b.y - a.y * b.x, glm::dot(a, b));
    }
};
} // namespace

void SceneEditor::EditViewport(World& world, ImVec2 imageMin, ImVec2 imageSize)
{
    const auto& camera = world.GetCamera();
    const auto projection = camera.getProjectionMatrix();
    const auto basis = camera.GetViewToWorldRotation();
    const View view{{imageMin.x, imageMin.y}, {imageSize.x, imageSize.y}, projection * camera.getViewMatrix()};
    const float focal = 0.5f * imageSize.y * projection[1][1];
    const float radius = std::clamp(imageSize.y * 0.095f, 24.0f, 3.5f * ImGui::GetFontSize());
    const ImVec2 pos = ImGui::GetMousePos();
    const glm::vec2 mouse(pos.x, pos.y);
    auto object = selection.lock();
    const auto pivot = [&]() { return view.vp * glm::vec4(glm::vec3(object->GetPosition()), 1); };
    const auto makeGizmo = [&]() {
        // 计算拖动量时固定使用按下时的投影，避免深度改变反过来影响输入。
        const auto p = drag ? view.vp * drag->position : (object ? pivot() : glm::vec4(0));
        const auto offset = p.w > 0 ? (view.Project(p) - view.origin - view.size * 0.5f) / focal : glm::vec2(0);
        return Gizmo(basis, radius, tool == Tool::Rotate, offset);
    };
    auto gizmo = makeGizmo();
    int hot = -1;
    bool center = false;
    if (object && ImGui::IsItemHovered() && pivot().w > 0 && std::abs(pivot().z) <= pivot().w)
    {
        const auto offset = mouse - view.Project(pivot());
        center = glm::length(offset) < 8;
        if (!center)
        {
            hot = gizmo.Hit(offset);
        }
    }

    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        float depth;
        if (hot >= 0 || center)
        {
            depth = pivot().w;
        }
        else
        {
            const auto hit = view.Pick(world, mouse);
            if (hit.object != object || selectedLight)
            {
                SelectObject(hit.object);
                object = hit.object;
                gizmo = makeGizmo();
                revealSelection = bool(object);
            }
            depth = (view.vp * glm::vec4(hit.point, 1)).w;
        }
        if (object)
        {
            // 抓取点所在的等深平面上，每像素对应的世界长度。按下时固定，避免吸到中心。
            const float units = depth / focal;
            drag = ObjectDrag{mouse, object->GetPosition(), object->GetOrientation(), units, hot};
        }
    }
    if (!object || !ImGui::IsMousePosValid() ||
        (!ImGui::IsItemActive() && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)))
    {
        drag.reset();
    }
    if (!object)
    {
        return;
    }

    // 快速拖放可能在同一帧收到最后的位移和抬键，此时 ImGui 尚未更新拖动峰值。
    const auto delta = drag ? mouse - drag->mouse : glm::vec2(0);
    if (drag && std::max(glm::dot(delta, delta), ImGui::GetIO().MouseDragMaxDistanceSqr[0]) >= 9)
    {
        const int axis = drag->axis;
        if (tool == Tool::Move)
        {
            const auto shift = gizmo.Move(axis, delta, basis, focal, drag->unitsPerPixel);
            object->SetPosition(drag->position + glm::vec4(shift, 0));
        }
        else
        {
            glm::vec3 worldAxis;
            float angle;
            if (axis >= 0)
            {
                const auto origin = view.Project(pivot());
                worldAxis = glm::mat3(1)[axis];
                angle = gizmo.RingAngle(axis, drag->mouse - origin, mouse - origin);
            }
            else
            {
                const auto spin = basis[1] * delta.x + basis[0] * delta.y;
                worldAxis = glm::length(spin) > 0 ? glm::normalize(spin) : basis[1];
                angle = glm::length(delta) / gizmo.radius;
            }
            // 增量绕世界轴，左乘按下时的姿态。每帧都从同一起点计算。
            object->SetOrientation(glm::angleAxis(angle, worldAxis) * drag->orientation);
            ImGui::SetTooltip("%+.1f deg", glm::degrees(angle));
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        drag.reset();
    }
    if (drag || hot >= 0 || center)
    {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }
    if (!drag && hot >= 0)
    {
        ImGui::SetTooltip("World %c", 'X' + hot);
    }
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(imageMin, Pixel(view.origin + view.size), true);
    view.DrawBounds(*object, boundsMin, boundsMax);
    if (pivot().w > 0 && std::abs(pivot().z) <= pivot().w)
    {
        gizmo.Draw(view.Project(pivot()), drag ? drag->axis : hot);
    }
    draw->PopClipRect();
}
