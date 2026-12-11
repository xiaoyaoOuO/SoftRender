#include "Editor/SceneEditor.h"

#include "Material/Material.h"
#include "Objects/Model.h"
#include "Texture/Texture.h"
#include "Utility/PathText.h"
#include "Utility/RenderCommon.h"
#include "World.h"
#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <charconv>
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

void DrawTransform(World& world, Object& object)
{
    ImGui::SeparatorText("Transform");
    const float axisStart = ImGui::GetCursorPosX();
    const float axisWidth = ImGui::GetContentRegionAvail().x / 3.0f;
    ImGui::TextDisabled("X");
    ImGui::SameLine(axisStart + axisWidth);
    ImGui::TextDisabled("Y");
    ImGui::SameLine(axisStart + 2 * axisWidth);
    ImGui::TextDisabled("Z");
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
        // 法线矩阵需要可逆的缩放。保留负缩放，避免在拖动经过零时产生 NaN。
        for (int axis = 0; axis < 3; ++axis)
        {
            if (scale[axis] == 0.0f)
            {
                scale[axis] = std::copysign(0.0001f, object.GetScale()[axis]);
            }
        }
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
    editColor("Specular (Ks)", material.GetSpecular(), &Material::SetSpecular);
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
    float shininess = material.GetShininess();
    Label("Shininess (Ns)");
    if (ImGui::DragFloat("##shininess", &shininess, 1.0f, 0.0f, FLT_MAX, "%.1f", clamp) &&
        std::isfinite(shininess))
    {
        material.SetShininess(shininess);
        changed = true;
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

void DrawViewport(SDL_Texture* frameTexture, int width, int height, const ImVec2& panelSize)
{
    ImGui::BeginChild("Viewport", panelSize, PanelFlags, ImGuiWindowFlags_NoScrollbar);
    ImGui::TextUnformatted("Viewport");
    ImGui::SameLine();
    ImGui::TextDisabled("%d x %d", width, height);
    ImGui::Separator();

    const ImVec2 available = ImGui::GetContentRegionAvail();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(
        origin, {origin.x + available.x, origin.y + available.y}, IM_COL32(9, 12, 16, 255));
    const float fit = std::min(available.x / width, available.y / height);
    if (fit > 0.0f)
    {
        const ImVec2 size(width * fit, height * fit);
        ImGui::SetCursorScreenPos({origin.x + (available.x - size.x) * 0.5f,
                                   origin.y + (available.y - size.y) * 0.5f});
        ImGui::Image(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(frameTexture)), size);
    }
    ImGui::EndChild();
}

std::string MaterialLabel(const Material& material, std::size_t index)
{
    return std::to_string(index + 1) + "  " +
           (material.GetName().empty() ? "Material" : material.GetName());
}
} // namespace

SceneEditor::SceneEditor(const World& world)
    : autoThreads(world.GetThreadSetting() == 0)
{
    ConfigureStyle();
    assets.Scan();
}

void SceneEditor::Draw(World& world, SDL_Texture* frameTexture, int renderWidth, int renderHeight)
{
    if (selectInitialObject && !world.GetObjects().empty())
    {
        SelectObject(world.GetObjects().front().object);
    }
    selectInitialObject = false;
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
    const float leftWidth = std::clamp(available.x * 0.20f, 206.0f, 280.0f);
    const float rightWidth = std::clamp(available.x * 0.24f, 276.0f, 350.0f);
    const float height = available.y - ImGui::GetTextLineHeightWithSpacing();

    ImGui::BeginChild("Scene and assets", {leftWidth, height}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
    DrawObjects(world, height * 0.45f);
    DrawAssets(world);
    ImGui::EndChild();
    ImGui::SameLine();
    DrawViewport(frameTexture, renderWidth, renderHeight, {available.x - leftWidth - rightWidth - 2 * gap, height});
    ImGui::SameLine();
    ImGui::BeginChild("Inspector", {rightWidth, height}, PanelFlags);
    int aaMode = static_cast<int>(world.GetAntiAliasingMode());
    if (ImGui::Combo("Anti-aliasing", &aaMode, "TAA\0FXAA\0Off\0"))
    {
        world.SetAntiAliasingMode(static_cast<AntiAliasingMode>(aaMode));
    }
    DrawRenderThreads(world);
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

void SceneEditor::DrawRenderThreads(World& world)
{
    ImGui::SeparatorText("Render Threads");
    ImGui::Text("Active: %u (%s)", world.GetActiveThreadCount(),
                world.GetThreadSetting() == 0 ? "Auto" : "Manual");
    ImGui::Checkbox("Auto", &autoThreads);
    ImGui::BeginDisabled(autoThreads);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputText("##threadCount", manualThreads.data(), manualThreads.size(), ImGuiInputTextFlags_CharsDecimal);
    ImGui::EndDisabled();
    const std::string_view value(manualThreads.data());
    unsigned count = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), count);
    const bool valid = parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && count > 0;
    ImGui::BeginDisabled(!autoThreads && !valid);
    if (ImGui::Button("Apply Threads"))
    {
        world.RequestThreadCount(autoThreads ? 0 : count);
    }
    ImGui::EndDisabled();
    if (!world.GetThreadError().empty())
    {
        ImGui::TextWrapped("%s", world.GetThreadError().c_str());
    }
}

void SceneEditor::SelectObject(const std::shared_ptr<Object>& object)
{
    selection = object;
    materialIndex = 0;
    texturePath.fill('\0');
    opacityTexturePath.fill('\0');
    selectedMaterials.clear();
    if (const auto* model = dynamic_cast<const Model*>(object.get()))
    {
        const ObjMesh& mesh = model->GetMesh();
        std::vector<bool> used(mesh.materials.size());
        for (const auto index : mesh.triangleMaterialIndices)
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

void SceneEditor::DrawObjects(World& world, float height)
{
    ImGui::BeginChild("Scene objects", {0, height}, PanelFlags);
    ImGui::TextUnformatted("Scene Objects");
    ImGui::SameLine();
    ImGui::TextDisabled("%zu", world.GetObjects().size());
    ImGui::Separator();

    ImGui::BeginChild("Object list", {0, -ImGui::GetFrameHeightWithSpacing()});
    if (world.GetObjects().empty())
    {
        ImGui::TextDisabled("No objects in the scene.");
    }
    for (const SceneObject& entry : world.GetObjects())
    {
        ImGui::PushID(entry.object.get());
        const bool selected = entry.object == selection.lock();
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
    ImGui::EndChild();

    const auto object = selection.lock();
    ImGui::BeginDisabled(!object);
    if (ImGui::Button("Unload Object", {-FLT_MIN, 0}))
    {
        world.RemoveObject(*object);
        SelectObject(nullptr);
        SetStatus("Object unloaded.");
    }
    ImGui::EndDisabled();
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

void SceneEditor::DrawInspector(World& world)
{
    ImGui::TextUnformatted("Inspector");
    ImGui::Separator();
    const auto object = selection.lock();
    if (!object)
    {
        ImGui::TextDisabled("Select a scene object.");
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
    DrawTransform(world, *object);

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
        const std::string_view utf8(pathInput.data());
        const std::filesystem::path path(std::u8string(utf8.begin(), utf8.end()));
        const auto resolved = ObjLoader::ResolveAssetPath(path);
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
