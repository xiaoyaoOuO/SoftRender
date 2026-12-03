#include "World.h"

#include "Editor/SceneEditor.h"
#include "Material/Material.h"
#include "Objects/Model.h"
#include "Objects/Plane.h"
#include "Objects/Triangle.h"
#include "Texture/Environment.h"
#include "Texture/Texture.h"
#include "Utility/ObjLoader.h"
#include "Utility/PathText.h"
#include "Utility/Clipper.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <thread>
#include <utility>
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
    const char* const MARY_MODEL_PATH = "assets/mary/mary.obj";
    const char* const SPHERE_MODEL_PATH = "assets/sphere/sphere.obj";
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

    // ---------------------------------------------------------------------
    // IBL 粗糙度球阵（--scene iblgrid）
    // 与参考图一致：8 列 3 行，同一列的球只差在相机里的相对位置，粗糙度
    // 从左到右由 0 递增到 1（镜面 -> 完全模糊），球阵之外的背景就是环境天空盒。
    // ---------------------------------------------------------------------
    constexpr int GRID_COLUMNS = 8;
    constexpr int GRID_ROWS = 3;
    // 球是单位球（半径 1），相邻球心间距略大于直径，留出与参考图相近的缝隙。
    constexpr float GRID_COLUMN_SPACING = 2.28f;
    constexpr float GRID_ROW_SPACING = 2.40f;
    constexpr float GRID_SPHERE_RADIUS = 1.0f;
    // 球阵边缘到画面边缘留出的世界单位余量，避免最外圈的球贴边被裁掉。
    constexpr float GRID_FRAME_MARGIN = 0.25f;
    // 长焦（小 FOV）从远处拍摄：各列透视形变很小，和参考图的“平铺”观感一致。
    constexpr float GRID_FOV_DEGREES = 20.0f;
    // 整组球绕 Y 轴转到的朝向（度）。默认 Skybox 里朝 -X（negx）的一面被阳光照亮、
    // 山体受光，镜面球上的高光对比比背光的 -Z 面明显得多，所以让相机朝这一面。
    constexpr float GRID_YAW_DEGREES = 90.0f;
    // 相机仰角（度）：略抬头，让环境的地平线落在画面下部（约七成高度），
    // 背景以天空为主，和参考图的构图接近。
    constexpr float GRID_PITCH_DEGREES = 5.0f;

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
                          << " (no map_Kd)" << std::endl;
            }
            std::cout<<"material Name: "<<materialName<<std::endl;
            std::cout<<"Ambient: "<<material->GetAmbient().x<<","<<material->GetAmbient().y<<","<<material->GetAmbient().z<<std::endl;
            std::cout<<"Diffuse: "<<material->GetDiffuse().x<<","<<material->GetDiffuse().y<<","<<material->GetDiffuse().z<<std::endl;
            std::cout<<"Specular: "<<material->GetSpecular().x<<","<<material->GetSpecular().y<<","<<material->GetSpecular().z<<std::endl;
            std::cout<<"Shininess: "<<material->GetShininess()<<std::endl;
            std::cout<<"Roughness: "<<material->GetRoughness()<<", Metallic: "<<material->GetMetallic()<<std::endl;
            std::cout<<"-------------------------"<<std::endl;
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

bool World::Initialize(const ScreenConfig& config, const WorldSettings& settings)
{
    editor.reset();
    sceneKind = settings.sceneKind;
    this->iblMode = settings.iblMode;
    environmentDirectory = settings.environmentDirectory;

    if (!screen.Initialize(config))
    {
        return false;
    }

    constexpr unsigned defaultThreadLimit = 12;
    const unsigned defaultThreadCount = std::clamp(std::thread::hardware_concurrency(), 1u, defaultThreadLimit);
    const int threadError = workers.Start(settings.threadCount == 0 ? defaultThreadCount : settings.threadCount);
    if (threadError != 0)
    {
        std::cerr << "World: failed to start pthread workers: " << std::strerror(threadError) << "\n";
        if (settings.threadCount != 0)
        {
            return false;
        }
    }
    std::cout << "World: CPU render threads: " << std::max<std::size_t>(1, workers.GetWorkerCount()) << "\n";

    rasterizer.Resize(screen.GetWidth(), screen.GetHeight());

    // 投影矩阵取决于帧缓冲的宽高比，
    camera = Camera();
    camera.SetAspectRatio(static_cast<float>(screen.GetWidth()) / static_cast<float>(screen.GetHeight()));

    std::string environmentDetails;
    LoadEnvironment(environmentDirectory, false, environmentDetails);

    // --time：让动画从指定时刻开始（首帧旋转角 = 30°/s × startTime）。
    elapsedTime = startTimeSpecified ? startTime : 0.0f;
    firstTick = true;

    // 窗口标题里的程序名来自 ScreenConfig；帧率会在统计窗口结束时追加到它右侧。
    baseWindowTitle = config.title;

    BuildScene();
    if (!config.headless && config.snapshotPath.empty())
    {
        editor = std::make_unique<SceneEditor>();
    }
    return true;
}

bool World::LoadEnvironment(const std::filesystem::path& directory, bool requireSky, std::string& details)
{
    details.clear();
    if (directory == "off")
    {
        environment.reset();
        environmentDirectory = "off";
        skyBackground = {};
        return true;
    }

    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    const std::filesystem::path resolved = ObjLoader::ResolveAssetDirectory(directory);
    if (resolved.empty())
    {
        details = "Environment directory not found: " + PathText(directory);
        std::cerr << "World: " << details << '\n';
        return false;
    }

    auto loaded = Environment::Load(resolved, iblMode, details);
    if (!details.empty())
    {
        std::cerr << "World: environment resources unavailable:" << details << '\n';
    }
    if (!loaded || (requireSky && !loaded->HasSky()))
    {
        return false;
    }
    environment = std::move(loaded);
    environmentDirectory = resolved;
    skyBackground = {};
    std::cout << "World: loaded environment '" << PathText(resolved) << "' in "
              << std::chrono::duration<double, std::milli>(Clock::now() - start).count() << " ms\n";
    return true;
}

bool World::SwitchSkybox(const std::filesystem::path& directory, std::string& details)
{
    return LoadEnvironment(directory, true, details);
}

void World::AddModel(std::string name, std::shared_ptr<Model> model)
{
    // 用包围盒把不同单位的 OBJ 摆进当前相机画面，再由用户调整变换。
    const glm::vec3 size = model->GetLocalBoundsSize();
    const float extent = std::max({size.x, size.y, size.z});
    const float uniformScale = extent > 0.0001f ? 2.0f / extent : 1.0f;
    const glm::mat3 viewToWorld = camera.GetViewToWorldRotation();
    const glm::vec3 target = camera.GetPosition() + viewToWorld * glm::vec3(0.0f, 0.0f, -5.0f);
    model->SetScale(glm::vec3(uniformScale));
    model->SetPosition(glm::vec4(target - model->GetLocalBoundsCenter() * uniformScale, 1.0f));
    objects.push_back({std::move(name), std::move(model)});
}

void World::RemoveObject(const Object& object)
{
    std::erase_if(objects, [&object](const SceneObject& entry) { return entry.object.get() == &object; });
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

    if (editor)
    {
        SDL_Texture* frameTexture = screen.BeginEditorFrame();
        editor->Draw(*this, frameTexture, rasterizer.GetWidth(), rasterizer.GetHeight());
    }

    PrepareTriangles();

    // 阴影贴图必须在光照之前生成：光照阶段用它在光源空间做深度比较。
    shaderPass.GenerateShadowMaps(lights, shadowCasterTriangles);

    rasterizer.Rasterize(ndcTriangles, workers);
    const int width = rasterizer.GetWidth();
    const int height = rasterizer.GetHeight();
    std::span<const glm::u8vec4> background;
    if (environment && environment->HasSky())
    {
        background = skyBackground.Update(*environment, camera.GetViewToWorldRotation(),
                                          camera.getProjectionMatrix(), width, height, workers);
    }
    shaderPass.SetFXAAParameters(width, height,
        rasterizer.dirtyMinX, rasterizer.dirtyMaxX, rasterizer.dirtyMinY, rasterizer.dirtyMaxY, background);
    const Environment* ibl = environment && environment->HasIbl() ? environment.get() : nullptr;
    shaderPass.HandleLight(rasterizer, lights, camera.GetPosition(), lightConfig, workers, ibl);

    screen.Present(shaderPass.GetColorBuffer());
}

void World::PrepareTriangles()
{
    constexpr std::size_t trianglesPerBatch = 1024; // 每个批次的三角形数：每个线程处理一个批次。
    shadowCasterTriangles.clear();
    ndcTriangles.clear();

    const glm::mat4 viewProjectionMatrix = camera.getProjectionMatrix() * camera.getViewMatrix();
    for (const auto& entry : objects)
    {
        const auto& object = entry.object;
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

    if (sceneKind == SceneKind::IblGrid)
    {
        BuildIblGridScene();
        return;
    }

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
        objects.push_back({label, model});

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
    auto characterObject = addModel(WorldConfig::MARY_MODEL_PATH, "Mary", WorldConfig::MODEL_POSITION,
                               glm::vec3(0.0f), WorldConfig::MODEL_SCALE);

    auto plane = std::make_shared<Plane>(WorldConfig::PLANE_COLOR);
    plane->SetPosition(WorldConfig::PLANE_POSITION);
    plane->SetScale(WorldConfig::PLANE_SCALE);
    objects.push_back({"Ground", std::move(plane)});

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

// IBL 展示场景：一颗颗同样的镜面球从左到右粗糙度由 0 递增到 1。
// 场景里没有直接光，球表面只由环境贴图照明，所以画面就是“天空盒 + 24 个球”：
// 左端的球像镜子一样映出环境细节，越往右预过滤层越模糊，最后只剩低频的明暗。
void World::BuildIblGridScene()
{
    const float halfWidth =
        0.5f * static_cast<float>(WorldConfig::GRID_COLUMNS - 1) * WorldConfig::GRID_COLUMN_SPACING +
        WorldConfig::GRID_SPHERE_RADIUS;
    const float halfHeight =
        0.5f * static_cast<float>(WorldConfig::GRID_ROWS - 1) * WorldConfig::GRID_ROW_SPACING +
        WorldConfig::GRID_SPHERE_RADIUS;

    // 相机放在原点、朝 -Z 看；球阵挂在 -Z 方向上。距离同时满足水平/垂直取景：
    // 宽屏时由宽度决定，窗口变窄时自动后退，保证最外圈的球始终完整。
    const float aspectRatio = camera.GetAspectRatio();
    const float tanHalfFovY = std::tan(glm::radians(WorldConfig::GRID_FOV_DEGREES) * 0.5f);
    const float tanHalfFovX = tanHalfFovY * aspectRatio;
    const float viewDepth =
        std::max((halfWidth + WorldConfig::GRID_FRAME_MARGIN) / tanHalfFovX,
                 (halfHeight + WorldConfig::GRID_FRAME_MARGIN) / tanHalfFovY);

    // 长焦镜头：透视形变小，三行球看起来大小一致，接近参考图的平铺效果。
    camera = Camera(glm::vec3(0.0f),
                    glm::vec3(WorldConfig::GRID_PITCH_DEGREES, WorldConfig::GRID_YAW_DEGREES, 0.0f),
                    WorldConfig::GRID_FOV_DEGREES, aspectRatio, 0.1f, 1000.0f);
    // 球阵按相机自身的基向量摆放：向右、向上、向后各占一个轴，
    // 这样抬头/转头时球阵仍然正对画面中心。
    const glm::mat3 cameraBasis = camera.GetViewToWorldRotation();

    objects.reserve(static_cast<std::size_t>(WorldConfig::GRID_COLUMNS) * WorldConfig::GRID_ROWS);
    for (int row = 0; row < WorldConfig::GRID_ROWS; ++row)
    {
        for (int column = 0; column < WorldConfig::GRID_COLUMNS; ++column)
        {
            // 每颗球单独加载一份模型：材质是逐模型持有的，这样才能给每颗球
            // 设置不同的 IBL 粗糙度（模型只有 4k 三角形，24 份的代价可以接受）。
            auto sphere = std::make_shared<Model>();
            std::string loadError;
            if (!sphere->Load(WorldConfig::SPHERE_MODEL_PATH, &loadError))
            {
                std::cerr << "World: failed to load IBL sphere '" << WorldConfig::SPHERE_MODEL_PATH << "': "
                          << loadError << std::endl;
                return;
            }

            // 从左到右：0（镜面）-> 1（完全粗糙）。粗到细的层间插值是 Shade 内部完成的。
            const float roughness =
                static_cast<float>(column) / static_cast<float>(WorldConfig::GRID_COLUMNS - 1);
            for (const auto& material : sphere->GetMesh().materials)
            {
                material->SetRoughness(roughness);
                material->SetMetallic(1.0f); // 纯金属：没有漫反射，只有环境镜面反射。
            }

            const glm::vec3 gridPosition(
                (static_cast<float>(column) - 0.5f * static_cast<float>(WorldConfig::GRID_COLUMNS - 1)) *
                    WorldConfig::GRID_COLUMN_SPACING,
                (0.5f * static_cast<float>(WorldConfig::GRID_ROWS - 1) - static_cast<float>(row)) *
                    WorldConfig::GRID_ROW_SPACING,
                -viewDepth);
            sphere->SetPosition(glm::vec4(cameraBasis * gridPosition, 1.0f));
            sphere->SetScale(glm::vec3(WorldConfig::GRID_SPHERE_RADIUS));
            objects.push_back({"Sphere " + std::to_string(row * WorldConfig::GRID_COLUMNS + column + 1),
                               std::move(sphere)});
        }
    }

    std::cout << "World: IBL roughness grid " << WorldConfig::GRID_COLUMNS << " x " << WorldConfig::GRID_ROWS
              << ", roughness 0.00 -> 1.00 (left -> right), camera depth " << viewDepth << std::endl;

    // 不添加任何直接光：球面完全由 IBL 照明，避免 Blinn-Phong 高光干扰对比。
    shadowCasterTriangles.reserve(objects.size() * 4096);
    ndcTriangles.reserve(shadowCasterTriangles.capacity());
}
