#include "World.h"
#include "Objects/Triangle.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <vector>

namespace WorldConfig
{
    // 场景三角形绕自身 Y 轴旋转的角速度。
    constexpr float ROTATION_SPEED_DEGREES = 45.0f;
    // 单步最长时长；窗口拖动或卡顿后避免动画跳变。
    constexpr float MAX_DELTA_TIME = 0.1f;
    // 测试场景的深色背景。
    const Color BACKGROUND_COLOR = Color::Black;

    bool IsInsideFrustum(const glm::vec4& position)
    {
        if(abs(position.w) <= RasterizerUtils::EPSILON)
        {
            return false; // w = 0 的顶点位于无穷远处，无法判断是否在视锥内。
        }

        // 简单的裁剪替代方案：只要有一个顶点位于 clip space 之外，整个三角形就被丢弃。
        return position.x >= -position.w && position.x <= position.w &&
            position.y >= -position.w && position.y <= position.w &&
            position.z >= -position.w && position.z <= position.w;
    }
}

World::World()
{
}

World::~World()
{
}

bool World::Initialize(const ScreenConfig& config)
{
    if (!screen.Initialize(config))
    {
        return false;
    }

    rasterizer.Resize(screen.GetWidth(), screen.GetHeight());

    // 投影矩阵取决于帧缓冲的宽高比，
    camera.SetAspectRatio(static_cast<float>(screen.GetWidth()) / static_cast<float>(screen.GetHeight()));

    BuildScene();
    return true;
}

void World::Run()
{
    using Clock = std::chrono::steady_clock;

    Clock::time_point previousTime = Clock::now();
    while (!ShouldClose())
    {
        const Clock::time_point currentTime = Clock::now();
        const float frameSeconds = std::chrono::duration<float>(currentTime - previousTime).count();
        previousTime = currentTime;

        // 两端都做钳制：时钟回跳不能让三角形倒退，
        // 长时间卡顿也不能让三角形瞬移。
        Tick(std::clamp(frameSeconds, 0.0f, WorldConfig::MAX_DELTA_TIME));
    }
}

bool World::ShouldClose() const
{
    return screen.ShouldClose();
}

void World::Tick(float deltaTime)
{
    screen.PollEvents();
    if (screen.ShouldClose())
    {
        return;
    }

    elapsedTime += deltaTime;

    // 模型变换：收集每个物体的世界空间三角形。
    std::vector<std::array<Vertex, 3>> worldTriangles;
    for (auto& object : objects)
    {
        const std::vector<std::array<Vertex, 3>> objectTriangles = object->getVertices();
        worldTriangles.insert(worldTriangles.end(), objectTriangles.begin(), objectTriangles.end());
    }

    // 视图投影变换：世界空间 -> 裁剪空间。
    const glm::mat4 viewProjectionMatrix = camera.getProjectionMatrix() * camera.getViewMatrix();

    std::vector<std::array<VertexOut, 3>> ndcTriangles;
    ndcTriangles.reserve(worldTriangles.size());
    for (auto& triangle : worldTriangles)
    {
        std::array<Vertex, 3> transformedTriangle = {
            triangle[0] * viewProjectionMatrix,
            triangle[1] * viewProjectionMatrix,
            triangle[2] * viewProjectionMatrix
        };

        // 丢弃存在相机后方顶点的三角形（简单的裁剪替代方案，
        // NDC 之外的三角形由光栅化器丢弃）。
        bool behindCamera = WorldConfig::IsInsideFrustum(transformedTriangle[0].getPosition()) == false ||
                             WorldConfig::IsInsideFrustum(transformedTriangle[1].getPosition()) == false ||
                             WorldConfig::IsInsideFrustum(transformedTriangle[2].getPosition()) == false;
        if (behindCamera)
        {
            continue;
        }

        std::array<VertexOut, 3> ndcTriangle;
        // 透视除法：裁剪空间 -> 归一化设备坐标（NDC）。
        for (int i = 0; i < 3; ++i)
        {
            Vertex vertex = transformedTriangle[i];
            ndcTriangle[i].inv_w = 1.0f / vertex.getPosition().w;
            ndcTriangle[i].clipSpacePosition = transformedTriangle[i].getPosition() * ndcTriangle[i].inv_w;
            ndcTriangle[i].worldPosition = triangle[i].getPosition();
            ndcTriangle[i].worldNormal = triangle[i].getNormal();
            ndcTriangle[i].uv = triangle[i].getUv();
            ndcTriangle[i].color = triangle[i].getColor();
        }
        ndcTriangles.push_back(ndcTriangle);
    }

    rasterizer.Clear(WorldConfig::BACKGROUND_COLOR);
    rasterizer.Rasterize(ndcTriangles);
    rasterizer.HandleLight(lights, camera.GetPosition(), lightConfig); // 处理光照
    screen.Present(rasterizer.GetColorBuffer());
}

void World::BuildScene()
{
    objects.clear();

    // 场景中只有一个三角形：顶端为红色，左下角为绿色，右下角为蓝色。
    // 其模型位置在相机前方三个单位处（z = -3）。
    auto triangle = std::make_shared<Triangle>(
        Vertex(glm::vec4(0.0f, 1.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(0.5f, 1.0f), Color(255, 0, 0, 255)),
        Vertex(glm::vec4(-1.0f, -0.7f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(0.0f, 0.0f), Color(0, 255, 0, 255)),
        Vertex(glm::vec4(1.0f, -0.7f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(1.0f, 0.0f), Color(0, 0, 255, 255)));
    triangle->SetPosition(glm::vec4(0.0f, 0.0f, -3.0f, 1.0f));
    objects.push_back(triangle);
}
