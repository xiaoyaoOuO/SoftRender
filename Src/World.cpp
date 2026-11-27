#include "World.h"

#include "Material/Material.h"
#include "Objects/Model.h"
#include "Objects/Plane.h"
#include "Objects/Triangle.h"
#include "Texture/Texture.h"
#include "Utility/ObjLoader.h"
#include "Utility/Clipper.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace WorldConfig
{
    // 角色绕自身 Y 轴旋转的角速度（度/秒）。
    constexpr float ROTATION_SPEED_DEGREES = 30.0f;
    // 单步最长时长；窗口拖动或卡顿后避免动画跳变。
    constexpr float MAX_DELTA_TIME = 0.1f;
    // 帧率统计窗口（秒）：窗口越长数字越稳定，越短越灵敏。
    constexpr double FPS_STATISTICS_WINDOW_SECONDS = 0.5;
    // 测试场景的深色背景：阴影/暗部仍然能和背景区分开。
    const Color BACKGROUND_COLOR = Color::Black;

    // 要加载的模型（相对 assets 目录的路径，ObjLoader 会在多个搜索根下查找）。
    const char* const MODEL_PATH = "assets/mary/mary.obj";

    // 角色位置：放在场景正中间（x = 0，相机正前方 z = -5.2，画面水平居中）。
    // y = -1.704 让模型脚底（模型空间 y ≈ 0）落在 y ≈ -1.70 的地面上。
    const glm::vec4 MODEL_POSITION(0.0f, -1.704f, -5.2f, 1.0f);
    const glm::vec3 MODEL_SCALE(1.0f, 1.0f, 1.0f);

    // 地面：Plane 是 1x1 的单位平面（以自身中心为原点、法线 +Y），
    // 这里缩放到 24x24。平面比相机视野大，超出视锥的部分由裁剪管线切掉。
    // 放在角色脚底略低一点，避免脚和地面深度完全相同。
    const glm::vec4 PLANE_POSITION(0.0f, -1.706f, -5.2f, 1.0f);
    const glm::vec3 PLANE_SCALE(24.0f, 1.0f, 24.0f);
    const Color PLANE_COLOR(176, 176, 176, 255);

    // 主光：平行光，shadow map 的测试重点。
    // direction 是光线的“传播方向”：从上往下、略向 +x/-z 偏，即从画面左前上方照过来。
    // 这样角色正面受光，阴影投在她的右后方地面上，不会被角色自己挡住。
    const glm::vec3 SUN_LIGHT_DIRECTION(0.55f, -1.0f, -0.45f);
    constexpr float SUN_LIGHT_INTENSITY = 1.0f;

    // 材质名可能包含非 ASCII（中文）字符：Windows 控制台默认按 GBK 解释 UTF-8 字节会乱码，
    // 因此只在名字是纯可打印 ASCII 时才原样打印，否则用占位符。
    bool IsPrintableAscii(const std::string& text)
    {
        for (const char character : text)
        {
            const unsigned char value = static_cast<unsigned char>(character);
            if (value < 0x20u || value > 0x7Eu)
            {
                return false;
            }
        }
        return true;
    }

    std::string DescribeMaterialName(const std::string& name)
    {
        return IsPrintableAscii(name) ? ("'" + name + "'") : "(non-ASCII name)";
    }

    // 材质 / 贴图摘要：贴图按材质绑定，这里是验收贴图是否加载成功的第一关。
    // 材质名可能是 UTF-8 中文，控制台会乱码，所以只原样打印纯 ASCII 的名字。
    void LogMaterialSummary(const ObjMesh& mesh, const char* label)
    {
        std::size_t texturedMaterialCount = 0;
        for (std::size_t materialIndex = 0; materialIndex < mesh.materials.size(); ++materialIndex)
        {
            const Material* material = mesh.materials[materialIndex].get();
            const std::string materialName = DescribeMaterialName(material->GetName());
            const std::string& texturePath = material->GetDiffuseTexturePath();

            if (material->HasDiffuseTexture())
            {
                ++texturedMaterialCount;
                const Texture2D* texture = material->GetDiffuseTexture();
                std::cout << "World: material[" << materialIndex << "] " << materialName
                          << " texture '" << texturePath << "' ("
                          << texture->GetWidth() << "x" << texture->GetHeight() << ")" << std::endl;
            }
            else if (!texturePath.empty())
            {
                std::cout << "World: material[" << materialIndex << "] " << materialName
                          << " texture '" << texturePath
                          << "' failed to load, use vertex color" << std::endl;
            }
            else
            {
                std::cout << "World: material[" << materialIndex << "] " << materialName
                          << " (no map_Kd, use vertex color)" << std::endl;
            }
        }
        std::cout << "World: " << label << " textures loaded: " << texturedMaterialCount << "/"
                  << mesh.materials.size() << " materials" << std::endl;
    }
}

World::World()
{
}

World::~World()
{
}

bool World::Initialize(const ScreenConfig& config, unsigned threadCount)
{
    if (!screen.Initialize(config))
    {
        return false;
    }

    constexpr unsigned defaultThreadLimit = 12;
    const unsigned defaultThreadCount = std::clamp(std::thread::hardware_concurrency(), 1u, defaultThreadLimit);
    const int threadError = workers.Start(threadCount == 0 ? defaultThreadCount : threadCount);
    if (threadError != 0)
    {
        std::cerr << "World: failed to start pthread workers: " << std::strerror(threadError) << "\n";
        if (threadCount != 0)
        {
            return false;
        }
    }
    std::cout << "World: CPU render threads: " << std::max<std::size_t>(1, workers.GetWorkerCount()) << "\n";

    rasterizer.Resize(screen.GetWidth(), screen.GetHeight());

    // 投影矩阵取决于帧缓冲的宽高比，
    camera.SetAspectRatio(static_cast<float>(screen.GetWidth()) / static_cast<float>(screen.GetHeight()));

    // --time：让动画从指定时刻开始（首帧旋转角 = 30°/s × startTime）。
    elapsedTime = startTimeSpecified ? startTime : 0.0f;
    firstTick = true;

    // 窗口标题里的程序名来自 ScreenConfig；帧率会在统计窗口结束时追加到它右侧。
    baseWindowTitle = config.title;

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

        // 帧率统计用未钳制的真实帧时长（卡顿才不会被 0.1s 的钳制掩盖）。
        UpdateFrameStatistics(frameSeconds);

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

void World::SetStartTime(float seconds)
{
    // 解析层的非法值（负数/非数字）已在 main.cpp 拒绝；这里再做一次防御性钳制。
    startTime = seconds >= 0.0f ? seconds : 0.0f;
    startTimeSpecified = true;
}

void World::UpdateFrameStatistics(float frameSeconds)
{
    // 时钟精度不足时可能测到 0 或负值，跳过以避免除零。
    if (frameSeconds <= 0.0f)
    {
        return;
    }

    statisticsWindowSeconds += static_cast<double>(frameSeconds);
    ++statisticsWindowFrames;
    if (statisticsWindowSeconds < WorldConfig::FPS_STATISTICS_WINDOW_SECONDS)
    {
        return;
    }

    // 一个窗口结束：用「帧数 / 窗口时长」和「窗口时长 / 帧数」更新显示值，
    // 而不是每帧刷新，数字才不会抖动。
    displayFps = static_cast<float>(static_cast<double>(statisticsWindowFrames) / statisticsWindowSeconds);
    displayFrameMilliseconds = static_cast<float>(statisticsWindowSeconds * 1000.0 /
                                                  static_cast<double>(statisticsWindowFrames));
    statisticsWindowSeconds = 0.0;
    statisticsWindowFrames = 0;

    // 帧率显示在窗口标题栏（程序名右侧），不再绘制在画面里。
    screen.SetWindowTitle(FormatWindowTitle());
}

std::string World::FormatWindowTitle() const
{
    char statistics[64];
    const int length = std::snprintf(statistics, sizeof(statistics), "FPS %.1f  %.1f ms",
                                     static_cast<double>(displayFps), static_cast<double>(displayFrameMilliseconds));
    if (length <= 0)
    {
        return baseWindowTitle;
    }
    return baseWindowTitle + " | " + statistics;
}

void World::Tick(float deltaTime)
{
    screen.PollEvents();
    if (screen.ShouldClose())
    {
        return;
    }

    // --time 指定起始时刻时，首帧严格停在起始时刻（不叠加启动瞬间测到的
    // 极小 delta），这样同一时刻的快照才能逐像素复现；默认路径行为不变。
    if (!(startTimeSpecified && firstTick))
    {
        elapsedTime += deltaTime;
    }
    firstTick = false;

    // 角色绕自身 Y 轴缓慢旋转（--time 决定起始角度）。阴影贴图每帧重建，
    // 所以地面上的阴影会跟随角色一起旋转。
    if (characterObject != nullptr)
    {
        characterObject->SetRotation(
            glm::vec3(0.0f, WorldConfig::ROTATION_SPEED_DEGREES * elapsedTime, 0.0f));
    }

    PrepareTriangles();

    // 阴影贴图必须在光照之前生成：光照阶段用它在光源空间做深度比较。
    shaderPass.GenerateShadowMaps(lights, shadowCasterTriangles);

    rasterizer.Rasterize(ndcTriangles, workers);
    shaderPass.SetFXAAParameters(rasterizer.GetWidth(), rasterizer.GetHeight(),
        rasterizer.dirtyMinX, rasterizer.dirtyMaxX, rasterizer.dirtyMinY, rasterizer.dirtyMaxY);

    // 对各片元执行 Blinn-Phong 光照（平行光带 shadow map）并写回颜色缓冲。
    shaderPass.HandleLight(rasterizer, lights, camera.GetPosition(), lightConfig, workers);

    screen.Present(shaderPass.GetColorBuffer());
}

void World::PrepareTriangles()
{
    constexpr std::size_t trianglesPerBatch = 1024; // 每个批次的三角形数：每个线程处理一个批次。
    shadowCasterTriangles.clear();
    ndcTriangles.clear();

    const glm::mat4 viewProjectionMatrix = camera.getProjectionMatrix() * camera.getViewMatrix();
    for (const auto& object : objects)
    {
        object->GetWorldTriangles(objectTriangles, &workers);
        if (object->CastsShadow())
        {
            shadowCasterTriangles.insert(shadowCasterTriangles.end(), objectTriangles.begin(), objectTriangles.end());
        }

        const std::size_t batchCount = (objectTriangles.size() + trianglesPerBatch - 1) / trianglesPerBatch;
        if (clippedBatches.size() < batchCount)
        {
            clippedBatches.resize(batchCount);
        }
        workers.Run(batchCount, [&](std::size_t batchIndex) {
            std::array<ClipVertex, 3> inputTriangle;
            std::array<ClipVertex, kMaxClipPolygonVertices> clippedPolygon;
            auto& output = clippedBatches[batchIndex];
            output.clear();
            const std::size_t begin = batchIndex * trianglesPerBatch;
            const std::size_t end = std::min(begin + trianglesPerBatch, objectTriangles.size());
            output.reserve(end - begin);
            for (std::size_t triangleIndex = begin; triangleIndex < end; ++triangleIndex)
            {
                const std::array<Vertex, 3>& triangle = objectTriangles[triangleIndex];
                // 材质是面级属性：同一三角形的三个顶点共享同一个材质指针。
                const Material* material = object->GetTriangleMaterial(triangleIndex);

                for (int i = 0; i < 3; ++i)
                {
                    // 只变换位置（法线已经变到世界空间）。
                    inputTriangle[i].clipPosition = viewProjectionMatrix * triangle[i].getPosition();
                    inputTriangle[i].worldPosition = triangle[i].getPosition();
                    inputTriangle[i].worldNormal = triangle[i].getNormal();
                    inputTriangle[i].uv = triangle[i].getUv();
                    inputTriangle[i].color = triangle[i].getColor();
                    inputTriangle[i].material = material;
                }

                // 把三角形裁剪到 6 个视锥平面内（齐次裁剪空间，w 尚未除）。
                const int polygonVertexCount = ClipTriangleAgainstFrustum(inputTriangle, clippedPolygon);
                if (polygonVertexCount < 3)
                {
                    continue;
                }

                // 扇形三角化：裁剪得到的凸多边形拆成若干完全位于视锥内的三角形。
                for (int k = 1; k + 1 < polygonVertexCount; ++k)
                {
                    const std::array<const ClipVertex*, 3> polygonTriangle = {
                        &clippedPolygon[0], &clippedPolygon[k], &clippedPolygon[k + 1]};
                    std::array<VertexOut, 3> ndcTriangle;
                    for (int i = 0; i < 3; ++i)
                    {
                        const ClipVertex& vertex = *polygonTriangle[i];
                        // 透视除法：裁剪空间 -> 归一化设备坐标（NDC）。
                        ndcTriangle[i].inv_w = 1.0f / vertex.clipPosition.w;
                        ndcTriangle[i].clipSpacePosition = vertex.clipPosition * ndcTriangle[i].inv_w;
                        ndcTriangle[i].worldPosition = vertex.worldPosition;
                        ndcTriangle[i].worldNormal = vertex.worldNormal;
                        ndcTriangle[i].uv = vertex.uv;
                        ndcTriangle[i].material = vertex.material;
                        ndcTriangle[i].color = vertex.color;
                    }
                    output.push_back(ndcTriangle);
                }
            }
        });

        // 保持原提交顺序，使等深度片元仍由先提交的三角形胜出。
        for (std::size_t batchIndex = 0; batchIndex < batchCount; ++batchIndex)
        {
            const auto& batch = clippedBatches[batchIndex];
            ndcTriangles.insert(ndcTriangles.end(), batch.begin(), batch.end());
        }
    }
}

void World::BuildScene()
{
    objects.clear();
    lights.clear();

    // 加载一个模型并按「位置 / 初始朝向 / 缩放」摆进场景；失败时返回 nullptr。
    const auto addModel = [this](const char* path, const char* label, const glm::vec4& position,
                                 const glm::vec3& baseRotation, const glm::vec3& scale
                                 ) -> std::shared_ptr<Model>
    {
        auto model = std::make_shared<Model>();
        std::string loadError;
        if (!model->Load(path, &loadError))
        {
            std::cerr << "World: failed to load " << label << " '" << path << "': " << loadError << std::endl;
            return nullptr;
        }

        model->SetPosition(position);
        model->SetRotation(baseRotation);
        model->SetScale(scale);
        objects.push_back(model);

        const ObjMesh& mesh = model->GetMesh();
        std::cout << "World: loaded " << label << " '" << mesh.name << "' from " << path << " ("
                  << mesh.GetTriangleCount() << " triangles, " << mesh.materials.size() << " materials, bounds "
                  << mesh.GetBoundsSize().x << " x " << mesh.GetBoundsSize().y << " x " << mesh.GetBoundsSize().z
                  << ")" << std::endl;
        if (mesh.skippedFaceCount > 0)
        {
            std::cout << "World: warning: " << mesh.skippedFaceCount << " malformed faces were skipped"
                      << std::endl;
        }
        WorldConfig::LogMaterialSummary(mesh, label);
        return model;
    };

    // 角色模型：放在场景正中间，是场景主体；加载失败时回退到测试三角形。
    characterObject = addModel(WorldConfig::MODEL_PATH, "character model", WorldConfig::MODEL_POSITION,
                               glm::vec3(0.0f), WorldConfig::MODEL_SCALE);
    if (characterObject == nullptr)
    {
        // 回退：原来的彩色三角形，保证窗口里仍然有可见内容。
        auto triangle = std::make_shared<Triangle>(
            Vertex(glm::vec4(0.0f, 1.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(0.5f, 1.0f), Color(255, 0, 0, 255)),
            Vertex(glm::vec4(-1.0f, -0.7f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(0.0f, 0.0f), Color(0, 255, 0, 255)),
            Vertex(glm::vec4(1.0f, -0.7f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(1.0f, 0.0f), Color(0, 0, 255, 255)));
        triangle->SetPosition(glm::vec4(0.0f, 0.0f, -3.0f, 1.0f));
        objects.push_back(triangle);
    }

    // 地面：角色脚底的平面，用来接收角色投下的阴影。
    auto groundPlane = std::make_shared<Plane>(WorldConfig::PLANE_COLOR);
    groundPlane->SetPosition(WorldConfig::PLANE_POSITION);
    groundPlane->SetScale(WorldConfig::PLANE_SCALE);
    objects.push_back(groundPlane);
    std::cout << "World: added ground plane " << WorldConfig::PLANE_SCALE.x << " x " << WorldConfig::PLANE_SCALE.z
              << " at y = " << WorldConfig::PLANE_POSITION.y << std::endl;

    // 主光：平行光。所有几何都投/接阴影，阴影贴图由 ShaderPass 生成。
    Light sunLight;
    sunLight.setType(LightType::Directional);
    sunLight.SetDirection(WorldConfig::SUN_LIGHT_DIRECTION);
    sunLight.setColor(Color(255, 255, 255, 255));
    sunLight.setIntensity(WorldConfig::SUN_LIGHT_INTENSITY);
    lights.push_back(sunLight);

    shadowCasterTriangles.reserve(objects.size() * 10000);
    ndcTriangles.reserve(shadowCasterTriangles.capacity());
}
