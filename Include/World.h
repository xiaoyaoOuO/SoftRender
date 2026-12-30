#pragma once
#include "Camera/Camera.h"
#include "Light/LightConfig.h"
#include "Renderer/FrameInput.h"
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

class Model;

enum class SceneKind
{
    Character,
    IblGrid,
    Ltc,
    Lights,
    Cathedral,
};

struct SceneObject
{
    std::string name;
    std::shared_ptr<Object> object;
};

struct WorldSettings
{
    std::string environmentDirectory = "assets/cubemap/GraceCathedral";
    IblMode iblMode = IblMode::Full;
    SceneKind sceneKind = SceneKind::Character;
    AntiAliasingMode antiAliasing = AntiAliasingMode::Taa;
    GiMode gi = GiMode::Off;
    GiPreview giPreview = GiPreview::Composite;
    std::uint32_t ssdoSamples = 16;
};

class World
{
public:
    World();
    ~World();

    void Initialize(const WorldSettings& settings, float aspectRatio);
    FrameInput BuildFrameInput(std::uint32_t width, std::uint32_t height) const;
    void FrameSubmitted() { resetHistory = meshChanged = false; }

    const std::vector<SceneObject>& GetObjects() const { return objects; }
    Camera& GetCamera() { return camera; }
    const Camera& GetCamera() const { return camera; }
    const std::vector<Light>& GetLights() const { return lights; }
    SceneKind GetSceneKind() const { return sceneKind; }
    void SwitchScene(SceneKind kind);
    void AddLight(LightType type);
    void UpdateLight(std::size_t index, const Light& light);
    void RemoveLight(std::size_t index);
    void AddModel(std::string name, std::shared_ptr<Model> model);
    void RemoveObject(const Object& object);
    AntiAliasingMode GetAntiAliasingMode() const { return antiAliasing; }
    void SetAntiAliasingMode(AntiAliasingMode mode);
    GiMode GetGiMode() const { return gi; }
    void SetGiMode(GiMode mode);
    GiPreview GetGiPreview() const { return giPreview; }
    void SetGiPreview(GiPreview preview);
    bool CanPreviewVisibility() const;
    // 场景结构、材质或天空盒变化后调用，让 TAA 从新的画面重新累积。
    void InvalidateTemporalHistory() { resetHistory = true; }

    bool SwitchSkybox(const std::filesystem::path& directory, std::string& details);
    const std::filesystem::path& GetEnvironmentDirectory() const { return environmentDirectory; }

private:
    void InvalidateMeshes() { resetHistory = meshChanged = true; }
    bool LoadEnvironment(const std::filesystem::path& directory, bool requireSky, std::string& details);
    // 创建场景（按 sceneKind 分派）。
    void BuildScene();
    // 3 行 8 列的镜面球阵：从左到右粗糙度 0 -> 1，用于展示 IBL 预过滤效果。
    void BuildIblGridScene();
    void BuildLtcScene();
    void BuildCathedralScene();

    std::vector<SceneObject> objects;
    std::vector<Light> lights;
    Camera camera;
    WorldLightConfig lightConfig;
    AntiAliasingMode antiAliasing = AntiAliasingMode::Taa;
    GiMode gi = GiMode::Off;
    GiPreview giPreview = GiPreview::Composite;
    std::uint32_t ssdoSamples = 16;
    bool resetHistory = true;
    bool meshChanged = true;
    SceneKind sceneKind = SceneKind::Character;

    std::unique_ptr<const Environment> environment;
    std::filesystem::path environmentDirectory = "off";
    std::filesystem::path defaultEnvironmentDirectory = "assets/cubemap/GraceCathedral";
    IblMode iblMode = IblMode::Full;
};
