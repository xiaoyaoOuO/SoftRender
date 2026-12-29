#pragma once

#include "Editor/AssetCatalog.h"

#include <array>
#include <cstdint>
#include <future>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class Material;
class Model;
class Object;
class World;
struct ImVec2;

// 持有界面状态，场景对象及天空盒由 World 管理。
class SceneEditor
{
public:
    SceneEditor();
    void Draw(World& world, std::uint64_t frameTexture, int renderWidth, int renderHeight, float deltaTime);

private:
    enum class Tool { Move, Rotate, Look };
    struct ObjectDrag
    {
        glm::vec2 mouse;
        glm::vec4 position;
        glm::quat orientation;
        float unitsPerPixel;
        int axis; // -1 表示直接拖物体，0/1/2 分别锁定世界 X/Y/Z 轴。
    };

    struct ModelLoadResult
    {
        std::shared_ptr<Model> model;
        std::string error;
    };

    void SelectInitialItem(const World& world);
    void SelectObject(const std::shared_ptr<Object>& object);
    void SelectLight(std::optional<std::size_t> index);
    void DrawObjects(World& world, float height);
    void DrawAssets(World& world);
    void DrawSkyboxes(World& world);
    void DrawViewport(World& world, std::uint64_t frameTexture, int width, int height,
                      const ImVec2& panelSize, float deltaTime);
    void EditViewport(World& world, ImVec2 imageMin, ImVec2 imageSize);
    void DrawInspector(World& world);
    void DrawLightInspector(World& world, std::size_t lightIndex);
    bool DrawTexture(Material& material, bool opacityMap);
    void StartModelLoad(const EditorAsset& asset);
    void FinishModelLoad(World& world);
    void ApplySkybox(World& world, const std::filesystem::path& directory, const std::string& label);
    void SetStatus(std::string message, std::string details = {});

    AssetCatalog assets;
    std::filesystem::path selectedAsset;
    std::weak_ptr<Object> selection;
    glm::vec3 boundsMin{}, boundsMax{};
    Tool tool = Tool::Move;
    std::optional<ObjectDrag> drag;
    std::optional<std::size_t> selectedLight;
    bool selectInitialObject = true;
    bool revealSelection = false;
    std::vector<Material*> selectedMaterials;
    std::size_t materialIndex = 0;
    std::array<char, 1024> texturePath{};
    std::array<char, 1024> opacityTexturePath{};
    bool showLights = false;
    bool showShadowBounds = false;
    std::string status;
    std::string statusDetails;
    std::string loadingName;
    std::future<ModelLoadResult> modelLoad;
};
