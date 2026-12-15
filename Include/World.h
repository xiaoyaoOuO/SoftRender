#pragma once
#include "Camera/Camera.h"
#include "Color/Color.h"
#include "Light/LightConfig.h"
#include "Objects/Object.h"
#include "Rasterizer/Rasterizer.h"
#include "Screen/Screen.h"
#include "Shader/ShaderPass.h"
#include "Shader/SkyBackground.h"
#include "Shader/TemporalAA.h"
#include "Utility/PthreadPool.h"
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class Environment;
class Model;
class SceneEditor;

// 场景类型：默认的角色场景，或用于展示 IBL 粗糙度变化的球阵。
enum class SceneKind
{
    Character,
    IblGrid,
    Ltc,
};

enum class AntiAliasingMode
{
    Taa,
    Fxaa,
    Off,
};

struct SceneObject
{
    std::string name;
    std::shared_ptr<Object> object;
};

struct WorldSettings
{
    unsigned threadCount = 0; // 0 表示自动选择线程数
    std::string environmentDirectory = "assets/cubemap/GraceCathedral";
    IblMode iblMode = IblMode::Full;
    SceneKind sceneKind = SceneKind::Character;
    AntiAliasingMode antiAliasing = AntiAliasingMode::Taa;
};

// 负责持有场景、相机与光栅化器，并驱动帧循环。
// Screen 负责把渲染得到的颜色缓冲显示到 SDL 窗口中。
class World
{
public:
    World();
    ~World();

    bool Initialize(const ScreenConfig& config, const WorldSettings& settings);
    void Run();
    bool ShouldClose() const;
    void Tick(float deltaTime);

    /// --time <seconds>：让动画从指定时刻开始（必须在 Initialize 之前调用）。
    void SetStartTime(float seconds);

    /// 快照模式（--snapshot）写盘失败时为 true，调用方可用它返回非零退出码。
    bool SnapshotFailed() const;

    const std::vector<SceneObject>& GetObjects() const { return objects; }
    Camera& GetCamera() { return camera; }
    const Camera& GetCamera() const { return camera; }
    const std::vector<Light>& GetLights() const { return lights; }
    SceneKind GetSceneKind() const { return sceneKind; }
    void SwitchScene(SceneKind kind);
    void AddRectangle();
    void UpdateLight(std::size_t index, const Light& light);
    void RemoveLight(std::size_t index);
    void AddModel(std::string name, std::shared_ptr<Model> model);
    void RemoveObject(const Object& object);
    unsigned GetThreadSetting() const { return threadSetting; }
    unsigned GetActiveThreadCount() const { return activeThreadCount; }
    const std::string& GetThreadError() const { return threadError; }
    void RequestThreadCount(unsigned count) { pendingThreadCount = count; }
    AntiAliasingMode GetAntiAliasingMode() const { return antiAliasing; }
    void SetAntiAliasingMode(AntiAliasingMode mode);
    // 场景结构、材质或天空盒变化后调用，让 TAA 从新的画面重新累积。
    void InvalidateTemporalHistory();

    bool SwitchSkybox(const std::filesystem::path& directory, std::string& details);
    const std::filesystem::path& GetEnvironmentDirectory() const { return environmentDirectory; }

private:
    bool LoadEnvironment(const std::filesystem::path& directory, bool requireSky, std::string& details);
    // 创建场景（按 sceneKind 分派）。
    void BuildScene();
    // 3 行 8 列的镜面球阵：从左到右粗糙度 0 -> 1，用于展示 IBL 预过滤效果。
    void BuildIblGridScene();
    void BuildLtcScene();

    // 帧率统计
    void UpdateFrameStatistics(float frameSeconds);

    // 把当前帧率/帧时间拼进窗口标题（如 "SoftRender | FPS 59.9  16.7 ms"）。
    std::string FormatWindowTitle() const;

    // 执行几何准备、光栅化、着色和抗锯齿，返回用于呈现的颜色缓冲。
    const std::vector<glm::u8vec4>& RenderFrame();
    // 生成光栅化和阴影通道所需的三角形，以及 TAA 重投影矩阵。
    void PrepareTriangles(const glm::mat4& viewProjection);
    void ApplyPendingThreadCount();

    std::vector<SceneObject> objects;

    std::vector<Light> lights;

    Camera camera;

    Rasterizer rasterizer;

    Screen screen;
    std::unique_ptr<SceneEditor> editor;

    WorldLightConfig lightConfig;

    ShaderPass shaderPass;
    TemporalAA temporalAA;
    AntiAliasingMode antiAliasing = AntiAliasingMode::Taa;
    glm::mat4 previousViewProjection{1.0f};      // 上一帧从世界空间到无抖动裁剪空间的矩阵。
    // 以下两个数组均与 objects 同序，物体增删时会重置历史。
    std::vector<glm::mat4> previousModelMatrices; // 上一帧各物体从模型空间到世界空间的矩阵。
    std::vector<glm::mat4> currentToPreviousClip; // 各物体从当前抖动 NDC 到上一帧无抖动裁剪空间的矩阵。
    
    SceneKind sceneKind = SceneKind::Character; // 当前场景类型（--scene）。
    
    std::string baseWindowTitle = "SoftRender"; // 窗口标题里的程序名部分（来自 ScreenConfig）。

    float elapsedTime = 0.0f; // 自第一帧起累计的秒数，用于驱动动画。
    
    float startTime = 0.0f;          // --time 指定的起始时刻（秒）。
    
    double statisticsWindowSeconds = 0.0;  // 当前统计窗口内累计的真实帧时长（秒）。
    int statisticsWindowFrames = 0;        // 当前统计窗口内的帧数。
    float displayFps = 0.0f;               // 最近一个完整窗口的平均帧率。
    float displayFrameMilliseconds = 0.0f; // 最近一个完整窗口的平均帧时间（毫秒）。
    
    std::unique_ptr<const Environment> environment;
    std::filesystem::path environmentDirectory = "off";
    std::filesystem::path defaultEnvironmentDirectory = "assets/cubemap/GraceCathedral";
    IblMode iblMode = IblMode::Full;
    SkyBackground skyBackground;
private:
    std::vector<std::array<Vertex, 3>> objectTriangles;
    // 只包含阴影投射者的三角形（地面这类纯接收者不参与深度通道）。
    std::vector<ShadowCasterTriangle> shadowCasterTriangles;
    // 完全位于视锥内的三角形（已做透视除法），交给主光栅化器。
    std::vector<std::array<VertexOut, 3>> ndcTriangles;
    std::vector<std::vector<std::array<VertexOut, 3>>> clippedBatches;
    PthreadPool workers;
    unsigned threadSetting = 0;
    unsigned activeThreadCount = 1;
    std::optional<unsigned> pendingThreadCount;
    std::string threadError;
};
