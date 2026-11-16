#include "World.h"

#include "Objects/Model.h"
#include "Objects/Triangle.h"
#include "Utilty/ObjLoader.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <string>
#include <vector>

namespace WorldConfig
{
    // 场景物体绕自身 Y 轴旋转的角速度（度/秒）。
    constexpr float ROTATION_SPEED_DEGREES = 30.0f;
    // 单步最长时长；窗口拖动或卡顿后避免动画跳变。
    constexpr float MAX_DELTA_TIME = 0.1f;
    // 测试场景的深色背景。
    const Color BACKGROUND_COLOR = Color::Black;

    // 要加载的模型（相对 assets 目录的路径，ObjLoader 会在多个搜索根下查找）。
    const char* const MODEL_PATH = "assets/mary/mary.obj";

    // 模型位置
    const glm::vec4 MODEL_POSITION(0.0f, -1.704f, -5.2f, 1.0f);
    const glm::vec3 MODEL_SCALE(1.0f, 1.0f, 1.0f);

    // 主光：右上前方的白色点光源，负责体积感。
    const glm::vec4 KEY_LIGHT_POSITION(3.0f, 4.0f, -2.0f, 1.0f);
    constexpr float KEY_LIGHT_INTENSITY = 4.5f;
    // 补光：左前方偏下、偏冷的点光源，避免背光面死黑。
    const glm::vec4 FILL_LIGHT_POSITION(-4.0f, 1.0f, -4.0f, 1.0f);
    constexpr float FILL_LIGHT_INTENSITY = 2.5f;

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

        // 两端都做钳制：时钟回跳不能让物体倒退，长时间卡顿也不能让物体瞬移。
        Tick(std::clamp(frameSeconds, 0.0f, WorldConfig::MAX_DELTA_TIME));
    }
}

bool World::ShouldClose() const
{
    return screen.ShouldClose();
}

bool World::SnapshotFailed() const
{
    return screen.SnapshotFailed();
}

void World::Tick(float deltaTime)
{
    screen.PollEvents();
    if (screen.ShouldClose())
    {
        return;
    }

    elapsedTime += deltaTime;

    // 动画：场景里的物体都绕自身 Y 轴缓慢旋转（演示用）。
    for (auto& object : objects)
    {
        object->SetRotation(glm::vec3(0.0f, WorldConfig::ROTATION_SPEED_DEGREES * elapsedTime, 0.0f));
    }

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
        // 这里只需要变换位置（法线已经是世界空间的，不需要再变一次），
        const std::array<glm::vec4, 3> clipPositions = {
            viewProjectionMatrix * triangle[0].getPosition(),
            viewProjectionMatrix * triangle[1].getPosition(),
            viewProjectionMatrix * triangle[2].getPosition()
        };

        // 丢弃存在相机后方顶点的三角形（简单的裁剪替代方案，
        // NDC 之外的三角形由光栅化器丢弃）。
        bool behindCamera = WorldConfig::IsInsideFrustum(clipPositions[0]) == false ||
                             WorldConfig::IsInsideFrustum(clipPositions[1]) == false ||
                             WorldConfig::IsInsideFrustum(clipPositions[2]) == false;
        if (behindCamera)
        {
            continue;
        }

        std::array<VertexOut, 3> ndcTriangle;
        // 透视除法：裁剪空间 -> 归一化设备坐标（NDC）。
        for (int i = 0; i < 3; ++i)
        {
            ndcTriangle[i].inv_w = 1.0f / clipPositions[i].w;
            ndcTriangle[i].clipSpacePosition = clipPositions[i] * ndcTriangle[i].inv_w;
            // getVertices() 已按 Object 的约定返回世界空间位置/法线，这里直接透传。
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
    lights.clear();

    // 从 assets 加载 mary。ObjLoader 会自动在可执行文件目录/工作目录及其祖先里查找。
    auto model = std::make_shared<Model>();
    std::string loadError;
    if (model->Load(WorldConfig::MODEL_PATH, &loadError))
    {
        model->SetPosition(WorldConfig::MODEL_POSITION);
        model->SetRotation(glm::vec3(0.0f));
        model->SetScale(WorldConfig::MODEL_SCALE);
        objects.push_back(model);

        const ObjMesh& mesh = model->GetMesh();
        std::cout << "World: loaded '" << mesh.name << "' from " << WorldConfig::MODEL_PATH
                  << " (" << mesh.GetTriangleCount() << " triangles, "
                  << mesh.materials.size() << " materials, bounds "
                  << mesh.GetBoundsSize().x << " x " << mesh.GetBoundsSize().y << " x "
                  << mesh.GetBoundsSize().z << ")" << std::endl;
        if (mesh.skippedFaceCount > 0)
        {
            std::cout << "World: warning: " << mesh.skippedFaceCount
                      << " malformed faces were skipped" << std::endl;
        }
    }
    else
    {
        std::cerr << "World: failed to load model '" << WorldConfig::MODEL_PATH << "': "
                  << loadError << "\nWorld: falling back to the RGB test triangle." << std::endl;

        // 回退：原来的彩色三角形，保证窗口里仍然有可见内容。
        auto triangle = std::make_shared<Triangle>(
            Vertex(glm::vec4(0.0f, 1.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(0.5f, 1.0f), Color(255, 0, 0, 255)),
            Vertex(glm::vec4(-1.0f, -0.7f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(0.0f, 0.0f), Color(0, 255, 0, 255)),
            Vertex(glm::vec4(1.0f, -0.7f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(1.0f, 0.0f), Color(0, 0, 255, 255)));
        triangle->SetPosition(glm::vec4(0.0f, 0.0f, -3.0f, 1.0f));
        objects.push_back(triangle);
    }

    // 主光：右上前方的白色点光源。
    Light keyLight;
    keyLight.setType(LightType::Point);
    keyLight.SetPosition(WorldConfig::KEY_LIGHT_POSITION);
    keyLight.setColor(Color(255, 255, 255, 255));
    keyLight.setIntensity(WorldConfig::KEY_LIGHT_INTENSITY);
    lights.push_back(keyLight);

    // 补光：左前方偏下的冷色点光源。
    Light fillLight;
    fillLight.setType(LightType::Point);
    fillLight.SetPosition(WorldConfig::FILL_LIGHT_POSITION);
    fillLight.setColor(Color(120, 150, 255, 255));
    fillLight.setIntensity(WorldConfig::FILL_LIGHT_INTENSITY);
    lights.push_back(fillLight);
}
