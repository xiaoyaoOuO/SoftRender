#pragma once

#include "Editor/AssetCatalog.h"

#include <array>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class Material;
class Model;
class Object;
class World;
struct SDL_Texture;

// 持有界面状态，场景对象及天空盒由 World 管理。
class SceneEditor
{
public:
    explicit SceneEditor(const World& world);
    void Draw(World& world, SDL_Texture* frameTexture, int renderWidth, int renderHeight, float deltaTime);

private:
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
    void DrawInspector(World& world);
    void DrawLightInspector(World& world, std::size_t lightIndex);
    void DrawRenderThreads(World& world);
    bool DrawTexture(Material& material, bool opacityMap);
    void StartModelLoad(const EditorAsset& asset);
    void FinishModelLoad(World& world);
    void ApplySkybox(World& world, const std::filesystem::path& directory, const std::string& label);
    void SetStatus(std::string message, std::string details = {});

    AssetCatalog assets;
    std::filesystem::path selectedAsset;
    std::weak_ptr<Object> selection;
    std::optional<std::size_t> selectedLight;
    bool selectInitialObject = true;
    bool revealSelection = false;
    std::vector<Material*> selectedMaterials;
    std::size_t materialIndex = 0;
    std::array<char, 1024> texturePath{};
    std::array<char, 1024> opacityTexturePath{};
    bool showLights = false;
    bool autoThreads;
    std::array<char, 32> manualThreads{};

    std::string status;
    std::string statusDetails;
    std::string loadingName;
    std::future<ModelLoadResult> modelLoad;
};
