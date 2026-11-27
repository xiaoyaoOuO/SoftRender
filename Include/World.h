#pragma once
#include "Camera/Camera.h"
#include "Color/Color.h"
#include "Light/LightConfig.h"
#include "Objects/Object.h"
#include "Rasterizer/Rasterizer.h"
#include "Screen/Screen.h"
#include "Shader/ShaderPass.h"
#include "Utility/Clipper.h"
#include <memory>
#include <string>
#include <vector>

// 负责持有场景、相机与光栅化器，并驱动帧循环。
// Screen 负责把渲染得到的颜色缓冲显示到 SDL 窗口中。
class World
{
public:
    World();
    ~World();

    bool Initialize(const ScreenConfig& config);
    void Run();
    bool ShouldClose() const;
    void Tick(float deltaTime);

    // 准备三角形数据
    void PrepareTriangles(std::array<ClipVertex, 3ULL>& inputTriangle, std::array<ClipVertex, 9ULL>& clippedPolygon);

    /// --time <seconds>：让动画从指定时刻开始（必须在 Initialize 之前调用）。
    void SetStartTime(float seconds);

    /// 快照模式（--snapshot）写盘失败时为 true，调用方可用它返回非零退出码。
    bool SnapshotFailed() const;

private:
    // 创建场景
    void BuildScene();

    // 帧率统计
    void UpdateFrameStatistics(float frameSeconds);

    // 把当前帧率/帧时间拼进窗口标题（如 "SoftRender | FPS 59.9  16.7 ms"）。
    std::string FormatWindowTitle() const;

    void RefreshWorldTriangles();

    std::vector<std::shared_ptr<Object>> objects;

    // 角色物体（绕自身 Y 轴旋转、并投射阴影）；模型加载失败时为空。
    std::shared_ptr<Object> characterObject;

    std::vector<Light> lights;

    Camera camera;

    Rasterizer rasterizer;

    Screen screen;

    WorldLightConfig lightConfig;

    ShaderPass shaderPass;

    std::string baseWindowTitle = "SoftRender"; // 窗口标题里的程序名部分（来自 ScreenConfig）。

    float elapsedTime = 0.0f; // 自第一帧起累计的秒数，用于驱动动画。

    float startTime = 0.0f;          // --time 指定的起始时刻（秒）。
    bool startTimeSpecified = false; // 是否调用过 SetStartTime（--time）。
    bool firstTick = true;           // 首帧标记：--time 时首帧严格停在起始时刻。

    double statisticsWindowSeconds = 0.0;  // 当前统计窗口内累计的真实帧时长（秒）。
    int statisticsWindowFrames = 0;        // 当前统计窗口内的帧数。
    float displayFps = 0.0f;               // 最近一个完整窗口的平均帧率。
    float displayFrameMilliseconds = 0.0f; // 最近一个完整窗口的平均帧时间（毫秒）。

private:
    // 世界空间三角形：既送给阴影贴图的光源深度通道，也用于主相机光栅化。
    std::vector<std::array<Vertex, 3>> worldTriangles;
    // 只包含阴影投射者的三角形（地面这类纯接收者不参与深度通道）。
    std::vector<std::array<Vertex, 3>> shadowCasterTriangles;
    // 完全位于视锥内的三角形（已做透视除法），交给主光栅化器。
    std::vector<std::array<VertexOut, 3>> ndcTriangles;
};
