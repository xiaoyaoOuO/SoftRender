#include "Editor/SceneEditor.h"

#include "Light/Ltc.h"
#include "Material/Material.h"
#include "Objects/Model.h"
#include "Texture/Texture.h"
#include "Utility/PathText.h"
#include "Utility/RenderCommon.h"
#include "World.h"
#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <exception>
#include <string_view>
#include <utility>

#include <glm/gtc/type_ptr.hpp>

namespace
{
constexpr ImVec4 ToImVec4(const glm::vec4& color)
{
    return {color.x, color.y, color.z, color.w};
}

constexpr ImVec4 Accent = ToImVec4(RenderCommon::Editor::Accent);
constexpr ImVec4 Muted = ToImVec4(RenderCommon::Editor::Muted);
constexpr auto PanelFlags = ImGuiChildFlags_Borders;

struct ScenePreset
{
    SceneKind kind;
    const char* label;
};

constexpr std::array<ScenePreset, 6> ScenePresets{{
    {SceneKind::Character, "Character"},
    {SceneKind::Cathedral, "Cathedral"},
    {SceneKind::Sponza, "Sponza"},
    {SceneKind::Lights, "Mixed Lights"},
    {SceneKind::IblGrid, "IBL Grid"},
    {SceneKind::Ltc, "LTC Area Light"},
}};

const char* ScenePresetLabel(SceneKind kind)
{
    for (const ScenePreset& preset : ScenePresets)
    {
        if (preset.kind == kind)
        {
            return preset.label;
        }
    }
    return "Character";
}

void ConfigureStyle()
{
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding = {12, 12};
    style.ItemSpacing = {8, 8};
    style.FramePadding = {8, 5};
    style.FrameRounding = 4;
    style.ChildRounding = 6;
    style.PopupRounding = 5;
    style.GrabRounding = 3;
    style.IndentSpacing = 12;
    style.Colors[ImGuiCol_Text] = {0.89f, 0.92f, 0.95f, 1.0f};
    style.Colors[ImGuiCol_TextDisabled] = Muted;
    style.Colors[ImGuiCol_WindowBg] = {0.06f, 0.08f, 0.10f, 1.0f};
    style.Colors[ImGuiCol_ChildBg] = {0.095f, 0.116f, 0.145f, 1.0f};
    style.Colors[ImGuiCol_PopupBg] = {0.12f, 0.15f, 0.18f, 1.0f};
    style.Colors[ImGuiCol_Border] = {0.18f, 0.23f, 0.28f, 1.0f};
    style.Colors[ImGuiCol_FrameBg] = {0.15f, 0.19f, 0.23f, 1.0f};
    style.Colors[ImGuiCol_FrameBgHovered] = {0.22f, 0.29f, 0.34f, 1.0f};
    style.Colors[ImGuiCol_FrameBgActive] = {0.23f, 0.35f, 0.40f, 1.0f};
    style.Colors[ImGuiCol_Header] = {0.14f, 0.32f, 0.34f, 1.0f};
    style.Colors[ImGuiCol_HeaderHovered] = {0.18f, 0.37f, 0.39f, 1.0f};
    style.Colors[ImGuiCol_HeaderActive] = {0.20f, 0.42f, 0.42f, 1.0f};
    style.Colors[ImGuiCol_Button] = style.Colors[ImGuiCol_FrameBg];
    style.Colors[ImGuiCol_ButtonHovered] = style.Colors[ImGuiCol_HeaderHovered];
    style.Colors[ImGuiCol_ButtonActive] = style.Colors[ImGuiCol_HeaderActive];
    style.Colors[ImGuiCol_CheckMark] = Accent;
    style.Colors[ImGuiCol_SliderGrab] = Accent;
    style.Colors[ImGuiCol_SliderGrabActive] = Accent;
#ifdef __ANDROID__
    style.ScaleAllSizes(ImGui::GetIO().FontGlobalScale);
#endif
}

void Label(const char* text)
{
    ImGui::TextColored(Muted, "%s", text);
    ImGui::SetNextItemWidth(-FLT_MIN);
}

bool EditVector(const char* label, glm::vec3& value, float speed, const char* format)
{
    ImGui::PushID(label);
    Label(label);
    const bool changed = ImGui::DragFloat3("##vector", glm::value_ptr(value), speed, 0, 0, format);
    ImGui::PopID();
    return changed && std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

void DrawAxisHeaders()
{
    const float axisStart = ImGui::GetCursorPosX();
    const float axisWidth = ImGui::GetContentRegionAvail().x / 3.0f;
    ImGui::TextDisabled("X");
    ImGui::SameLine(axisStart + axisWidth);
    ImGui::TextDisabled("Y");
    ImGui::SameLine(axisStart + 2 * axisWidth);
    ImGui::TextDisabled("Z");
}

void DrawTransform(Object& object)
{
    ImGui::SeparatorText("Transform");
    DrawAxisHeaders();
    glm::vec3 position(object.GetPosition());
    if (EditVector("Position", position, 0.02f, "%.3f"))
    {
        object.SetPosition(glm::vec4(position, object.GetPosition().w));
    }

    glm::vec3 rotation = object.GetRotation();
    if (EditVector("Rotation (deg)", rotation, 0.5f, "%.1f"))
    {
        object.SetRotation(rotation);
    }


    glm::vec3 scale = object.GetScale();
    if (EditVector("Scale", scale, 0.01f, "%.5g"))
    {
        object.SetScale(scale);
    }
}

bool DrawMaterialParameters(Material& material)
{
    bool changed = false;
    const auto editColor = [&material, &changed](const char* label, glm::vec3 value, auto setter)
    {
        ImGui::PushID(label);
        Label(label);
        if (ImGui::ColorEdit3("##rgb", glm::value_ptr(value), ImGuiColorEditFlags_Float) &&
            std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z))
        {
            (material.*setter)(value);
            changed = true;
        }
        ImGui::PopID();
    };
    editColor("Diffuse (Kd)", material.GetDiffuse(), &Material::SetDiffuse);
    editColor("Ambient (Ka)", material.GetAmbient(), &Material::SetAmbient);
    editColor("Emissive (Ke)", material.GetEmissive(), &Material::SetEmissive);

    constexpr ImGuiSliderFlags clamp = ImGuiSliderFlags_AlwaysClamp;
    int alphaMode = static_cast<int>(material.GetAlphaMode());
    Label("Alpha Mode");
    if (ImGui::Combo("##alpha-mode", &alphaMode, "Opaque\0Mask\0Blend\0"))
    {
        material.SetAlphaMode(static_cast<AlphaMode>(alphaMode));
        changed = true;
    }
    if (material.GetAlphaMode() != AlphaMode::Opaque)
    {
        float opacity = material.GetOpacity();
        Label("Opacity");
        if (ImGui::SliderFloat("##opacity", &opacity, 0.0f, 1.0f, "%.3f", clamp))
        {
            material.SetOpacity(opacity);
            changed = true;
        }
    }
    if (material.GetAlphaMode() == AlphaMode::Mask)
    {
        float cutoff = material.GetAlphaCutoff();
        Label("Alpha Cutoff");
        if (ImGui::SliderFloat("##alpha-cutoff", &cutoff, 0.0f, 1.0f, "%.3f", clamp))
        {
            material.SetAlphaCutoff(cutoff);
            changed = true;
        }
    }
    float roughness = material.GetRoughness();
    Label("Roughness");
    if (ImGui::SliderFloat("##roughness", &roughness, 0.0f, 1.0f, "%.3f", clamp))
    {
        material.SetRoughness(roughness);
        changed = true;
    }
    float metallic = material.GetMetallic();
    Label("Metallic");
    if (ImGui::SliderFloat("##metallic", &metallic, 0.0f, 1.0f, "%.3f", clamp))
    {
        material.SetMetallic(metallic);
        changed = true;
    }
    return changed;
}

bool EditShadowSize(Light& light)
{
    Label(light.getType() == LightType::Point ? "Shadow size per face" : "Shadow size");
    const char* sizes[] = {"512", "1024", "2048"};
    int size = light.shadowSize == 512 ? 0 : light.shadowSize == 1024 ? 1 : 2;
    if (!ImGui::Combo("##size", &size, sizes, light.IsLocal() ? 2 : 3))
    {
        return false;
    }
    light.shadowSize = 512u << size;
    return true;
}

void DrawLightOutlines(const World& world, std::optional<std::size_t> selectedLight,
                       bool showLights, bool showShadowBounds, ImVec2 start, ImVec2 size)
{
    const Camera& camera = world.GetCamera();
    const auto vp = camera.getProjectionMatrix() * camera.getViewMatrix();
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(start, {start.x + size.x, start.y + size.y}, true);
    const auto project = [&](glm::vec4 p) {
        return ImVec2(start.x + size.x * (0.5f + 0.5f*p.x/p.w),
                      start.y + size.y * (0.5f - 0.5f*p.y/p.w));
    };
    const auto line = [&](glm::dvec3 from, glm::dvec3 to, ImU32 color, float thickness) {
        auto a = vp * glm::vec4(from, 1), b = vp * glm::vec4(to, 1);
        // 相机可能位于阴影盒内。按相机的 OpenGL 裁剪空间截取可见线段，再做透视除法。
        for (int axis = 0; axis < 3; ++axis)
        {
            for (float side : {-1.f, 1.f})
            {
                const float da = a.w + side * a[axis], db = b.w + side * b[axis];
                if (da < 0 && db < 0)
                {
                    return;
                }
                if (da < 0 || db < 0)
                {
                    auto& outside = da < 0 ? a : b;
                    outside = glm::mix(a, b, da / (da - db));
                }
            }
        }
        if (a.w > 0 && b.w > 0)
        {
            draw->AddLine(project(a), project(b), color, thickness);
        }
    };
    const auto& lights = world.GetLights();
    for (std::size_t i = 0; i < lights.size(); ++i)
    {
        const Light& light = lights[i];
        if (showShadowBounds && selectedLight == i && light.getType() == LightType::Directional)
        {
            const auto basis = light.ShadowBasis();
            const auto x = basis[0] * light.shadowHalfSize, y = basis[1] * light.shadowHalfSize;
            const auto nearCenter = light.shadowCenter + basis[2] * light.shadowMinZ;
            const auto farCenter = light.shadowCenter + basis[2] * light.shadowMaxZ;
            const glm::vec3 corners[] = {-x-y, x-y, x+y, -x+y};
            for (int j = 0; j < 4; ++j)
            {
                const auto a = corners[j], b = corners[(j + 1) % 4];
                line(nearCenter + a, nearCenter + b, IM_COL32(88, 240, 218, 230), 2.f);
                line(farCenter + a, farCenter + b, IM_COL32(255, 217, 106, 230), 2.f);
                line(nearCenter + a, farCenter + a, IM_COL32(220, 230, 240, 180), 1.5f);
            }
        }
        if (!showLights)
        {
            continue;
        }
        if (light.IsLocal() && selectedLight == i && light.enabled)
        {
            const glm::vec3 center(light.GetPosition());
            constexpr ImU32 gold = IM_COL32(255, 217, 106, 200);
            constexpr ImU32 cyan = IM_COL32(88, 240, 218, 180);
            const auto lamp = vp * glm::vec4(center, 1);
            if (lamp.w > 0)
            {
                draw->AddCircleFilled(project(lamp), 4.f, gold);
            }
            const auto ring = [&](glm::vec3 origin, glm::vec3 x, glm::vec3 y, ImU32 color, bool cone) {
                auto previous = origin + x;
                for (int j = 1; j <= 64; ++j)
                {
                    const float a = glm::radians(j * (360.f / 64));
                    const auto point = origin + x * std::cos(a) + y * std::sin(a);
                    line(previous, point, color, 1.5f);
                    if (cone && j % 16 == 0)
                    {
                        line(center, point, color, 1.f);
                    }
                    previous = point;
                }
            };
            if (light.getType() == LightType::Point)
            {
                const glm::mat3 axes(light.range);
                for (int axis = 0; axis < 3; ++axis)
                {
                    ring(center, axes[axis], axes[(axis+1)%3], gold, false);
                }
            }
            else
            {
                const auto d = light.getDirection();
                const auto up = std::abs(d.y) > 0.99f ? glm::vec3(0,0,1) : glm::vec3(0,1,0);
                const auto x = glm::normalize(glm::cross(up, d));
                for (float angle : {light.innerDegrees, light.outerDegrees})
                {
                    const float radius = light.range * std::sin(glm::radians(angle));
                    ring(center + d * (light.range * std::cos(glm::radians(angle))), x * radius,
                         glm::cross(d, x) * radius, angle == light.innerDegrees ? cyan : gold, true);
                }
            }
            continue;
        }
        const auto r = Ltc::Prepare(light);
        if (!r.active)
        {
            continue;
        }
        const bool isSelected = selectedLight && *selectedLight == i;
        const float thickness = isSelected ? 3.0f : 2.0f;
        const ImU32 borderColor = isSelected ? IM_COL32(255, 232, 128, 255) : IM_COL32(255, 211, 97, 210);
        for (int corner = 0; corner < 4; ++corner)
        {
            line(r.corners[corner], r.corners[(corner+1)%4], borderColor, thickness);
        }
        const auto offset = r.normal * glm::length(r.w);
        line(r.center, r.center + offset, IM_COL32(88,240,218,255), thickness);
        if (r.twoSided)
        {
            line(r.center, r.center - offset, IM_COL32(88,240,218,255), thickness);
        }
    }
    draw->PopClipRect();
}

void UpdateCameraControls(World& world, bool viewportActive, bool viewportJustActivated, float deltaTime)
{
    const ImGuiIO& io = ImGui::GetIO();
    Camera& camera = world.GetCamera();

    if (viewportActive && !viewportJustActivated &&
        (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f))
    {
        camera.Rotate(-io.MouseDelta.x * RenderCommon::Editor::CameraMouseSensitivity,
                      -io.MouseDelta.y * RenderCommon::Editor::CameraMouseSensitivity);
    }

    const bool allowKeyboard = !io.WantTextInput &&
                               !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) &&
                               !io.KeyCtrl && !io.KeyAlt && !io.KeySuper &&
                               (viewportActive || !ImGui::IsAnyItemActive());
    if (!allowKeyboard || deltaTime <= 0.0f)
    {
        return;
    }

    const float forward = (ImGui::IsKeyDown(ImGuiKey_W) ? 1.0f : 0.0f) -
                          (ImGui::IsKeyDown(ImGuiKey_S) ? 1.0f : 0.0f);
    const float right = (ImGui::IsKeyDown(ImGuiKey_D) ? 1.0f : 0.0f) -
                        (ImGui::IsKeyDown(ImGuiKey_A) ? 1.0f : 0.0f);
    const float up = (ImGui::IsKeyDown(ImGuiKey_E) ? 1.0f : 0.0f) -
                     (ImGui::IsKeyDown(ImGuiKey_Q) ? 1.0f : 0.0f);
    if (forward != 0.0f || right != 0.0f || up != 0.0f)
    {
        float speed = RenderCommon::Editor::CameraMoveSpeed;
        if (io.KeyShift)
        {
            speed *= RenderCommon::Editor::CameraFastMultiplier;
        }
        camera.Move(forward, right, up, speed * deltaTime);
    }
}

#ifdef __ANDROID__
// 手机沿用桌面的六个移动方向。加速用开关，单指也可按住方向持续移动。
void DrawTouchMovement(Camera& camera, float deltaTime)
{
    const ImGuiID fastId = ImGui::GetID("fast");
    const bool fast = ImGui::GetStateStorage()->GetBool(fastId);
    const float width = (ImGui::GetContentRegionAvail().x - 6 * ImGui::GetStyle().ItemSpacing.x) / 7;
    const ImVec2 size(width, ImGui::GetFrameHeight() * 1.25f);
    constexpr const char* keys[] = {"W", "S", "A", "D", "Q", "E"};
    constexpr glm::vec3 directions[] = {{1,0,0}, {-1,0,0}, {0,-1,0}, {0,1,0}, {0,0,-1}, {0,0,1}};
    const float speed = RenderCommon::Editor::CameraMoveSpeed *
                        (fast ? RenderCommon::Editor::CameraFastMultiplier : 1.0f);
    for (int i = 0; i < 6; ++i)
    {
        ImGui::Button(keys[i], size);
        if (ImGui::IsItemActive() && !ImGui::GetIO().WantTextInput)
        {
            const glm::vec3 dir = directions[i];
            camera.Move(dir.x, dir.y, dir.z, speed * deltaTime);
        }
        ImGui::SameLine();
    }
    if (fast)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    }
    const bool toggle = ImGui::Button("3x", size);
    if (fast)
    {
        ImGui::PopStyleColor();
    }
    if (toggle)
    {
        ImGui::GetStateStorage()->SetBool(fastId, !fast);
    }
}
#endif

} // namespace

void SceneEditor::DrawViewport(World& world, std::uint64_t frameTexture, int width, int height,
                               const ImVec2& panelSize, float deltaTime)
{
    ImGui::BeginChild("Viewport", panelSize, PanelFlags, ImGuiWindowFlags_NoScrollbar);
    const ImGuiIO& io = ImGui::GetIO();
    if (!drag && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper &&
        !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup))
    {
        if (ImGui::IsKeyPressed(ImGuiKey_M, false))
        {
            tool = Tool::Move;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_R, false))
        {
            tool = Tool::Rotate;
        }
    }
    const auto option = [&](Tool mode, const char* label, const char* hint) {
        if (ImGui::RadioButton(label, tool == mode))
        {
            tool = mode;
        }
        ImGui::SetItemTooltip("%s", hint);
    };
    option(Tool::Move, "Move", "M   Drag an object or a world axis to move it.");
    ImGui::SameLine();
    option(Tool::Rotate, "Rotate", "R   Drag the object freely or drag a colored ring around a world axis.");
    ImGui::SameLine();
    option(Tool::Look, "Look", "Drag to turn the camera. Right drag works in any tool.");
#ifdef __ANDROID__
    DrawTouchMovement(world.GetCamera(), deltaTime);
#else
    ImGui::SameLine();
    const char* hint = "M/R tools  |  RMB look  |  WASD/QE move, Shift fast";
    const float room = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(hint).x;
    if (room > 0)
    {
        ImGui::TextDisabled("%s", hint);
        if (room > ImGui::CalcTextSize("  |  0000 x 0000").x)
        {
            ImGui::SameLine();
            ImGui::TextDisabled("|  %d x %d", width, height);
        }
    }
    else
    {
        ImGui::TextDisabled("RMB look");
    }
#endif
    ImGui::Separator();

    const ImVec2 available = ImGui::GetContentRegionAvail();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(
        origin, {origin.x + available.x, origin.y + available.y}, IM_COL32(9, 12, 16, 255));
    const float fit = std::min(available.x / width, available.y / height);
    if (fit > 0.0f)
    {
        const ImVec2 imageSize{width * fit, height * fit};
        const ImVec2 imageMin{origin.x + (available.x - imageSize.x) * 0.5f,
                              origin.y + (available.y - imageSize.y) * 0.5f};
        ImGui::GetWindowDrawList()->AddImage(
            static_cast<ImTextureID>(frameTexture),
            imageMin, {imageMin.x + imageSize.x, imageMin.y + imageSize.y});

        // 只让图像区域响应按下，按住后移出图像仍由同一次拖拽接管。
        ImGui::SetCursorScreenPos(imageMin);
        ImGui::InvisibleButton("##viewport-canvas", imageSize,
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        const bool look = ImGui::IsItemActive() && !drag &&
                          (tool == Tool::Look || ImGui::IsMouseDown(ImGuiMouseButton_Right));
        if (!drag)
        {
            UpdateCameraControls(world, look, ImGui::IsItemActivated(), deltaTime);
        }
        if (showLights || (showShadowBounds && selectedLight))
        {
            DrawLightOutlines(world, selectedLight, showLights, showShadowBounds, imageMin, imageSize);
        }
        if (!look && tool != Tool::Look)
        {
            EditViewport(world, imageMin, imageSize);
        }
    }
    else
    {
        drag.reset();
    }
    ImGui::EndChild();
}

namespace
{
std::string MaterialLabel(const Material& material, std::size_t index)
{
    return std::to_string(index + 1) + "  " +
           (material.GetName().empty() ? "Material" : material.GetName());
}

std::string LightLabel(const std::vector<Light>& lights, std::size_t index)
{
    const LightType type = lights[index].getType();
    std::size_t ordinal = 0;
    std::size_t total = 0;
    for (std::size_t i = 0; i < lights.size(); ++i)
    {
        if (lights[i].getType() == type)
        {
            ++total;
            if (i <= index)
            {
                ++ordinal;
            }
        }
    }
    const char* base = "Light";
    switch (type)
    {
    case LightType::Directional:
        base = "Directional Light";
        break;
    case LightType::Point:
        base = "Point Light";
        break;
    case LightType::Spot:
        base = "Spot Light";
        break;
    case LightType::RectArea:
        base = "Rectangle Light";
        break;
    }
    if (type == LightType::RectArea || total > 1)
    {
        return std::string(base) + " " + std::to_string(ordinal);
    }
    return base;
}
} // namespace

SceneEditor::SceneEditor()
{
    ConfigureStyle();
    assets.Scan();
}

void SceneEditor::Draw(World& world, std::uint64_t frameTexture, int renderWidth, int renderHeight, float deltaTime)
{
    if (selectInitialObject)
    {
        SelectInitialItem(world);
    }
    selectInitialObject = false;
    if (selectedLight && *selectedLight >= world.GetLights().size())
    {
        selectedLight.reset();
    }
    FinishModelLoad(world);

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    ImGui::Begin("SoftRender editor", nullptr, ImGuiWindowFlags_NoDecoration |
                  ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextColored(Accent, "SoftRender");
    ImGui::Separator();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float scale = ImGui::GetFontSize() / 16.0f;
    const bool stacked = available.x < available.y;
    const float leftWidth = stacked ? available.x * 0.44f :
        std::min(available.x * 0.27f, std::clamp(available.x * 0.20f, 206 * scale, 280 * scale));
    const float rightWidth = stacked ? available.x - leftWidth - gap :
        std::min(available.x * 0.32f, std::clamp(available.x * 0.24f, 276 * scale, 350 * scale));
    float height = available.y - ImGui::GetTextLineHeightWithSpacing();

    // 竖屏时把视口移到两栏上方，保留同一组场景操作与输入逻辑。
    if (stacked)
    {
        DrawViewport(world, frameTexture, renderWidth, renderHeight,
                     {available.x, height * 0.4f}, deltaTime);
        height = height * 0.6f - ImGui::GetStyle().ItemSpacing.y;
    }
    ImGui::BeginChild("Scene and assets", {leftWidth, height}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
    DrawObjects(world, height * 0.45f);
    DrawAssets(world);
    ImGui::EndChild();
    ImGui::SameLine();
    if (!stacked)
    {
        DrawViewport(world, frameTexture, renderWidth, renderHeight,
                     {available.x - leftWidth - rightWidth - 2 * gap, height}, deltaTime);
        ImGui::SameLine();
    }
    ImGui::BeginChild("Inspector", {rightWidth, height}, PanelFlags);
    int aaMode = static_cast<int>(world.GetAntiAliasingMode());
    if (ImGui::Combo("Anti-aliasing", &aaMode, "TAA\0FXAA\0Off\0"))
    {
        world.SetAntiAliasingMode(static_cast<AntiAliasingMode>(aaMode));
    }
    int giMode = static_cast<int>(world.GetGiMode());
    if (ImGui::Combo("GI", &giMode, "Off\0RSM\0SSDO\0"))
    {
        world.SetGiMode(static_cast<GiMode>(giMode));
    }
    ImGui::SetItemTooltip("RSM bounces one directional or spot light. SSDO uses visible surfaces and directional occlusion.");
    if (world.GetGiMode() == GiMode::Rsm)
    {
        const auto& lights = world.GetLights();
        const auto source = world.GetRsmSource();
        const std::string name = source < lights.size() ? LightLabel(lights, source) : "Auto";
        if (ImGui::BeginCombo("RSM source", name.c_str()))
        {
            if (ImGui::Selectable("Auto", source == UINT32_MAX))
            {
                world.SetRsmSource(UINT32_MAX);
            }
            for (std::uint32_t i = 0; i < lights.size(); ++i)
            {
                if (lights[i].SupportsRsm() && ImGui::Selectable(LightLabel(lights, i).c_str(), source == i))
                {
                    world.SetRsmSource(i);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Auto uses the first active directional or spot light. A disabled selection gives no bounce.");
    }
    if (world.GetGiMode() != GiMode::Off)
    {
        int preview = static_cast<int>(world.GetGiPreview());
        const char* options = world.CanPreviewVisibility() ?
            "Composite\0Indirect only\0RGB visibility\0" : "Composite\0Indirect only\0";
        if (ImGui::Combo("GI preview", &preview, options))
        {
            world.SetGiPreview(static_cast<GiPreview>(preview));
        }
        ImGui::SetItemTooltip("RGB visibility requires SSDO, sky and diffuse IBL. White means fully visible.");
    }
    const bool hasIbl = world.HasIbl();
    ImGui::BeginDisabled(!hasIbl);
    ImGui::TextColored(Muted, "IBL intensity");
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset##ibl"))
    {
        world.SetIblIntensity(std::nullopt);
    }
    float intensity = world.GetIblIntensity();
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::SliderFloat("##ibl-intensity", &intensity, 0.f, 4.f, "%.3f", ImGuiSliderFlags_Logarithmic))
    {
        world.SetIblIntensity(intensity);
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip))
    {
        ImGui::SetTooltip("%s", hasIbl ?
            "Scales diffuse and specular environment lighting. Zero keeps the sky visible. Ctrl+click to type a value." :
            "Select a skybox with IBL data in Assets and enable IBL at startup.");
    }
    DrawInspector(world);
    ImGui::EndChild();

    if (modelLoad.valid())
    {
        ImGui::TextColored(Accent, "Loading %s...", loadingName.c_str());
    }
    else if (!status.empty())
    {
        ImGui::TextColored(Muted, "%s", status.c_str());
        if (!statusDetails.empty() && ImGui::BeginItemTooltip())
        {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 46.0f);
            ImGui::TextUnformatted(statusDetails.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
    ImGui::End();
}

void SceneEditor::SelectInitialItem(const World& world)
{
    // 中庭默认选中聚光灯，方便调整光锥，也避免模型的移动手柄遮挡地面光斑。
    const auto& objects = world.GetObjects();
    if (!world.GetLights().empty() && (world.GetSceneKind() == SceneKind::Sponza || objects.empty()))
    {
        SelectLight(0);
    }
    else
    {
        SelectObject(objects.empty() ? nullptr : objects.front().object);
    }
}

void SceneEditor::SelectObject(const std::shared_ptr<Object>& object)
{
    drag.reset();
    selectedLight.reset();
    selection = object;
    materialIndex = 0;
    texturePath.fill('\0');
    opacityTexturePath.fill('\0');
    selectedMaterials.clear();
    if (object)
    {
        const MeshView mesh = object->GetLocalMesh();
        if (const auto* model = dynamic_cast<const Model*>(object.get()))
        {
            boundsMin = model->GetMesh().boundsMin;
            boundsMax = model->GetMesh().boundsMax;
        }
        else
        {
            boundsMin = glm::vec3(FLT_MAX);
            boundsMax = glm::vec3(-FLT_MAX);
            for (const auto& face : mesh.triangles)
            {
                for (const Vertex& vertex : face)
                {
                    const glm::vec3 p(vertex.getPosition());
                    boundsMin = glm::min(boundsMin, p);
                    boundsMax = glm::max(boundsMax, p);
                }
            }
        }
        std::vector<bool> used(mesh.materials.size());
        for (const auto index : mesh.materialIndices)
        {
            if (index < used.size())
            {
                used[index] = true;
            }
        }
        for (std::size_t index = 0; index < used.size(); ++index)
        {
            if (used[index])
            {
                selectedMaterials.push_back(mesh.materials[index].get());
            }
        }
    }
}

void SceneEditor::SelectLight(std::optional<std::size_t> index)
{
    SelectObject(nullptr);
    selectedLight = index;
}

void SceneEditor::DrawObjects(World& world, float height)
{
    ImGui::BeginChild("Scene objects", {0, height}, PanelFlags);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Scene");
    ImGui::SameLine();
    ImGui::TextDisabled("%zu", world.GetObjects().size() + world.GetLights().size());
    ImGui::SameLine();
    if (ImGui::SmallButton("+ Light"))
    {
        ImGui::OpenPopup("Add Light");
    }
    if (ImGui::BeginPopup("Add Light"))
    {
        const auto add = [&](const char* name, LightType type) {
            if (ImGui::MenuItem(name))
            {
                world.AddLight(type);
                SelectLight(world.GetLights().size() - 1);
                revealSelection = true;
                SetStatus(std::string(name) + " added.");
            }
        };
        add("Directional Light", LightType::Directional);
        add("Spot Light", LightType::Spot);
        add("Point Light", LightType::Point);
        add("Rect Light", LightType::RectArea);
        ImGui::EndPopup();
    }
    ImGui::Separator();

    const SceneKind currentScene = world.GetSceneKind();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Muted, "Preset");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::BeginDisabled(modelLoad.valid());
    if (ImGui::BeginCombo("##scene-preset", ScenePresetLabel(currentScene)))
    {
        for (const ScenePreset& preset : ScenePresets)
        {
            const bool selected = preset.kind == currentScene;
            if (ImGui::Selectable(preset.label, selected) && !selected)
            {
                world.SwitchScene(preset.kind);
                SelectInitialItem(world);
                revealSelection = true;
                SetStatus(std::string("Scene: ") + preset.label);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();

    ImGui::BeginChild("Object list", {0, -ImGui::GetFrameHeightWithSpacing()});
    ImGui::SeparatorText("Objects");
    if (world.GetObjects().empty())
    {
        ImGui::TextDisabled("No objects in the scene.");
    }
    ImGui::PushID("Objects");
    for (const SceneObject& entry : world.GetObjects())
    {
        ImGui::PushID(entry.object.get());
        const bool selected = !selectedLight && entry.object == selection.lock();
        if (ImGui::Selectable(entry.name.c_str(), selected) && !selected)
        {
            SelectObject(entry.object);
        }
        if (selected && revealSelection)
        {
            ImGui::SetScrollHereY();
            revealSelection = false;
        }
        ImGui::PopID();
    }
    ImGui::PopID();

    ImGui::SeparatorText("Lights");
    const auto& lights = world.GetLights();
    if (lights.empty())
    {
        ImGui::TextDisabled("No lights in the scene.");
    }
    ImGui::PushID("Lights");
    for (std::size_t i = 0; i < lights.size(); ++i)
    {
        ImGui::PushID(static_cast<int>(i));
        const bool selected = selectedLight && *selectedLight == i;
        const std::string label = LightLabel(lights, i);
        if (!lights[i].enabled)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, Muted);
        }
        if (ImGui::Selectable(label.c_str(), selected) && !selected)
        {
            SelectLight(i);
        }
        if (!lights[i].enabled)
        {
            ImGui::PopStyleColor();
        }
        if (selected && revealSelection)
        {
            ImGui::SetScrollHereY();
            revealSelection = false;
        }
        ImGui::PopID();
    }
    ImGui::PopID();
    ImGui::EndChild();

    if (selectedLight && *selectedLight < lights.size())
    {
        if (ImGui::Button("Remove Light", {-FLT_MIN, 0}))
        {
            world.RemoveLight(*selectedLight);
            SelectLight(std::nullopt);
            SetStatus("Light removed.");
        }
    }
    else
    {
        const auto object = selection.lock();
        ImGui::BeginDisabled(!object);
        if (ImGui::Button("Unload Object", {-FLT_MIN, 0}))
        {
            world.RemoveObject(*object);
            SelectObject(nullptr);
            SetStatus("Object unloaded.");
        }
        ImGui::EndDisabled();
    }
    ImGui::EndChild();
}

void SceneEditor::DrawAssets(World& world)
{
    ImGui::BeginChild("Assets", {0, 0}, PanelFlags);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Assets");
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh"))
    {
        assets.Scan();
        SetStatus(assets.scanError.empty() ? "Asset catalog refreshed." : assets.scanError);
    }
    ImGui::Separator();
    if (!assets.scanError.empty())
    {
        ImGui::TextWrapped("%s", assets.scanError.c_str());
    }

    DrawSkyboxes(world);
    ImGui::SeparatorText("OBJ Models");
    const EditorAsset* choice = nullptr;
    ImGui::BeginChild("OBJ asset list", {0, -ImGui::GetFrameHeightWithSpacing()});
    if (assets.models.empty())
    {
        ImGui::TextDisabled("No OBJ assets found.");
    }
    for (const EditorAsset& asset : assets.models)
    {
        if (ImGui::Selectable(asset.label.c_str(), selectedAsset == asset.path))
        {
            selectedAsset = asset.path;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        {
            ImGui::SetTooltip("%s", asset.label.c_str());
        }
        if (selectedAsset == asset.path)
        {
            choice = &asset;
        }
    }
    ImGui::EndChild();

    ImGui::BeginDisabled(!choice || modelLoad.valid());
    if (ImGui::Button("Load Object", {-FLT_MIN, 0}))
    {
        StartModelLoad(*choice);
    }
    ImGui::EndDisabled();
    ImGui::EndChild();
}

void SceneEditor::DrawSkyboxes(World& world)
{
    const std::filesystem::path current = world.GetEnvironmentDirectory();
    const std::string label = current == "off" ? "Off" : PathText(current.filename());
    Label("Skybox");
    if (ImGui::BeginCombo("##skybox", label.c_str()))
    {
        if (ImGui::Selectable("Off", current == "off") && current != "off")
        {
            ApplySkybox(world, "off", "Off");
        }
        for (const EditorAsset& asset : assets.skyboxes)
        {
            if (ImGui::Selectable(asset.label.c_str(), current == asset.path) && current != asset.path)
            {
                ApplySkybox(world, asset.path, asset.label);
            }
        }
        ImGui::EndCombo();
    }
}

void SceneEditor::DrawLightInspector(World& world, std::size_t lightIndex)
{
    const auto& lights = world.GetLights();
    if (lightIndex >= lights.size())
    {
        return;
    }

    Light light = lights[lightIndex];
    const LightType type = light.getType();
    const std::string label = LightLabel(lights, lightIndex);
    ImGui::TextColored(Accent, "%s", label.c_str());

    ImGui::PushID("Light");
    ImGui::PushID(static_cast<int>(lightIndex));

    bool changed = false;
    constexpr ImGuiSliderFlags clamp = ImGuiSliderFlags_AlwaysClamp;

    ImGui::SeparatorText("Light");
    changed |= ImGui::Checkbox("Enabled", &light.enabled);
    if (type == LightType::RectArea)
    {
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Two-sided", &light.twoSided);
    }
    else
    {
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Shadows", &light.shadows);
    }
    if (type != LightType::Directional)
    {
        ImGui::Checkbox("Show light outlines", &showLights);
    }

    glm::vec3 color = light.getColor().getLinearColor();
    Label("Color (Linear RGB)");
    if (ImGui::ColorEdit3("##color", glm::value_ptr(color), ImGuiColorEditFlags_Float) &&
        std::isfinite(color.x) && std::isfinite(color.y) && std::isfinite(color.z))
    {
        light.setColor(Color(color));
        changed = true;
    }

    float intensity = light.getIntensity();
    Label("Intensity");
    if (ImGui::DragFloat("##intensity", &intensity, 0.01f, 0.0f, FLT_MAX, "%.3f", clamp) &&
        std::isfinite(intensity))
    {
        light.setIntensity(intensity);
        changed = true;
    }

    if (light.IsLocal())
    {
        Label("Range");
        changed |= ImGui::DragFloat("##range", &light.range, 0.05f, light.shadowNear + 0.001f, FLT_MAX, "%.3f", clamp);
        if (type == LightType::Spot)
        {
            Label("Inner half angle (deg)");
            changed |= ImGui::DragFloat("##inner", &light.innerDegrees, 0.1f, 0, light.outerDegrees - 0.1f, "%.1f", clamp);
            Label("Outer half angle (deg)");
            changed |= ImGui::DragFloat("##outer", &light.outerDegrees, 0.1f, light.innerDegrees + 0.1f, 89.9f, "%.1f", clamp);
        }
        ImGui::BeginDisabled(!light.shadows && type != LightType::Spot);
        Label("Shadow near");
        changed |= ImGui::DragFloat("##near", &light.shadowNear, 0.005f, 0.001f, light.range - 0.001f, "%.3f", clamp);
        ImGui::SetItemTooltip("The near plane clips shadow casters and spot RSM surfaces.");
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!light.shadows);
        changed |= EditShadowSize(light);
        ImGui::EndDisabled();
    }

    ImGui::SeparatorText("Transform");
    DrawAxisHeaders();
    if (type == LightType::Directional || type == LightType::Spot)
    {
        glm::vec3 direction = light.getDirection();
        if (EditVector("Direction", direction, 0.02f, "%.3f") &&
            glm::dot(direction, direction) > 1e-8f)
        {
            light.SetDirection(direction);
            changed = true;
        }
    }
    if (type != LightType::Directional)
    {
        glm::vec3 position(light.GetPosition());
        if (EditVector("Position", position, 0.02f, "%.3f"))
        {
            light.SetPosition(glm::vec4(position, 1.0f));
            changed = true;
        }
    }
    if (type == LightType::RectArea)
    {
        glm::vec3 rotation = light.GetRotation();
        if (EditVector("Rotation (deg)", rotation, 0.5f, "%.1f"))
        {
            light.SetRotation(rotation);
            changed = true;
        }

        ImGui::SeparatorText("Area");
        float width = light.width;
        Label("Width");
        if (ImGui::DragFloat("##width", &width, 0.02f, 0.001f, FLT_MAX, "%.3f", clamp) &&
            std::isfinite(width))
        {
            light.width = width;
            changed = true;
        }
        float height = light.height;
        Label("Height");
        if (ImGui::DragFloat("##height", &height, 0.02f, 0.001f, FLT_MAX, "%.3f", clamp) &&
            std::isfinite(height))
        {
            light.height = height;
            changed = true;
        }
    }

    if (type == LightType::Directional)
    {
        ImGui::SeparatorText("Fixed shadow bounds");
        ImGui::Checkbox("Show shadow bounds", &showShadowBounds);
        ImGui::SetItemTooltip("Cyan marks the near plane, gold the far plane. Move back to see the whole box.");
        ImGui::TextWrapped("Direct shadows apply only inside this box. Offsets follow the light direction.");
        changed |= EditVector("Shadow center", light.shadowCenter, 0.05f, "%.3f");
        Label("Ortho half size");
        changed |= ImGui::DragFloat("##half", &light.shadowHalfSize, 0.05f, 0.01f, FLT_MAX, "%.3f", clamp);
        // 偏移沿光线方向，可为负。限值向外取整，确保浮点相减后深度跨度仍至少为 0.01。
        Label("Near offset");
        const float maxNear = std::nextafter(light.shadowMaxZ - 0.01f, -FLT_MAX);
        changed |= ImGui::DragFloat("##minZ", &light.shadowMinZ, 0.05f, -FLT_MAX, maxNear, "%.3f", clamp);
        Label("Far offset");
        const float minFar = std::nextafter(light.shadowMinZ + 0.01f, FLT_MAX);
        changed |= ImGui::DragFloat("##maxZ", &light.shadowMaxZ, 0.05f, minFar, FLT_MAX, "%.3f", clamp);
        changed |= EditShadowSize(light);
    }

    if (changed)
    {
        world.UpdateLight(lightIndex, light);
    }

    ImGui::PopID();
    ImGui::PopID();
}

void SceneEditor::DrawInspector(World& world)
{
    ImGui::TextUnformatted("Inspector");
    ImGui::Separator();
    if (selectedLight && *selectedLight < world.GetLights().size())
    {
        DrawLightInspector(world, *selectedLight);
        return;
    }
    const auto object = selection.lock();
    if (!object)
    {
        ImGui::TextDisabled("Select a scene object or light.");
        return;
    }
    const auto entry = std::ranges::find_if(world.GetObjects(),
        [&](const SceneObject& candidate) { return candidate.object == object; });
    if (entry == world.GetObjects().end())
    {
        return;
    }

    ImGui::TextColored(Accent, "%s", entry->name.c_str());
    ImGui::PushID(object.get());
    DrawTransform(*object);

    ImGui::SeparatorText("Material");
    if (selectedMaterials.empty())
    {
        ImGui::TextDisabled("This object uses vertex colors.");
    }
    else
    {
        ImGui::SetNextItemWidth(-FLT_MIN);
        const std::string active = MaterialLabel(*selectedMaterials[materialIndex], materialIndex);
        if (ImGui::BeginCombo("##material", active.c_str()))
        {
            for (std::size_t index = 0; index < selectedMaterials.size(); ++index)
            {
                if (ImGui::Selectable(MaterialLabel(*selectedMaterials[index], index).c_str(), materialIndex == index))
                {
                    materialIndex = index;
                    texturePath.fill('\0');
                    opacityTexturePath.fill('\0');
                }
            }
            ImGui::EndCombo();
        }
        Material& material = *selectedMaterials[materialIndex];
        ImGui::PushID(&material);
        const bool parametersChanged = DrawMaterialParameters(material);
        const bool diffuseChanged = DrawTexture(material, false);
        const bool opacityChanged = material.GetAlphaMode() != AlphaMode::Opaque && DrawTexture(material, true);
        if (parametersChanged || diffuseChanged || opacityChanged)
        {
            world.InvalidateTemporalHistory();
        }
        ImGui::PopID();
    }
    ImGui::PopID();
}

bool SceneEditor::DrawTexture(Material& material, bool opacityMap)
{
    bool changed = false;
    const char* label = opacityMap ? "Opacity Map" : "Diffuse Texture";
    const Texture2D* bound = opacityMap ? material.GetOpacityTexture() : material.GetDiffuseTexture();
    auto& pathInput = opacityMap ? opacityTexturePath : texturePath;
    const auto bind = [&](std::shared_ptr<Texture2D> texture, const char* path) {
        if (opacityMap)
        {
            material.SetOpacityTexture(std::move(texture));
            material.SetOpacityTexturePath(path);
        }
        else
        {
            material.SetDiffuseTexture(std::move(texture));
            material.SetDiffuseTexturePath(path);
        }
    };
    ImGui::PushID(label);
    ImGui::SeparatorText(label);
    if (bound)
    {
        ImGui::TextWrapped("%s", PathText(bound->GetSourcePath().filename()).c_str());
        ImGui::TextDisabled("%d x %d", bound->GetWidth(), bound->GetHeight());
    }
    else if (opacityMap && material.GetAlphaTexture())
    {
        ImGui::TextDisabled("Using diffuse texture alpha.");
    }
    else
    {
        ImGui::TextDisabled("No texture bound.");
    }

    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool submit = ImGui::InputTextWithHint("##texture-path", "Image path", pathInput.data(),
                                                pathInput.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::BeginDisabled(pathInput.front() == '\0');
    const bool load = ImGui::Button("Load Texture");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!bound);
    if (ImGui::Button("Clear"))
    {
        bind(nullptr, "");
        SetStatus(std::string(label) + " cleared.");
        changed = true;
    }
    ImGui::EndDisabled();

    if ((submit || load) && pathInput.front() != '\0')
    {
        const auto resolved = ObjLoader::ResolveAssetPath(PathFromUtf8(pathInput.data()));
        auto texture = std::make_shared<Texture2D>();
        std::string error;
        const auto usage = opacityMap ? Texture2D::Usage::Opacity : Texture2D::Usage::Color;
        if (!resolved.empty() && texture->LoadFromFile(resolved, &error, usage))
        {
            bind(std::move(texture), pathInput.data());
            SetStatus(std::string(label) + " loaded.");
            changed = true;
        }
        else
        {
            SetStatus(std::string("Could not load ") + label + ".", error.empty() ? pathInput.data() : error);
        }
    }
    ImGui::PopID();
    return changed;
}

void SceneEditor::StartModelLoad(const EditorAsset& asset)
{
    loadingName = PathText(asset.path.stem());
    try
    {
        modelLoad = std::async(std::launch::async, [path = asset.path] {
            ModelLoadResult result;
            auto model = std::make_shared<Model>();
            if (model->Load(path, &result.error))
            {
                result.model = std::move(model);
            }
            return result;
        });
    }
    catch (const std::exception& error)
    {
        SetStatus("Could not start OBJ loading.", error.what());
    }
}

void SceneEditor::FinishModelLoad(World& world)
{
    if (!modelLoad.valid() || modelLoad.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    {
        return;
    }

    try
    {
        ModelLoadResult result = modelLoad.get();
        if (result.model)
        {
            world.AddModel(loadingName, result.model);
            SelectObject(result.model);
            revealSelection = true;
            SetStatus("Loaded " + loadingName + ".");
        }
        else
        {
            SetStatus("Could not load " + loadingName + ".", std::move(result.error));
        }
    }
    catch (const std::exception& error)
    {
        SetStatus("Could not load " + loadingName + ".", error.what());
    }
}

void SceneEditor::ApplySkybox(World& world, const std::filesystem::path& directory, const std::string& label)
{
    std::string details;
    if (!world.SwitchSkybox(directory, details))
    {
        SetStatus("Could not switch skybox.", std::move(details));
        return;
    }
    std::string message = directory == "off" ? "Skybox and IBL disabled." : "Skybox: " + label;
    if (!details.empty())
    {
        message += " (some IBL resources unavailable)";
    }
    SetStatus(std::move(message), std::move(details));
}

void SceneEditor::SetStatus(std::string message, std::string details)
{
    status = std::move(message);
    statusDetails = std::move(details);
}
