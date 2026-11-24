#include "World.h"

#include "Material/Material.h"
#include "Objects/Model.h"
#include "Objects/Triangle.h"
#include "Texture/Texture.h"
#include "Utilty/ObjLoader.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace WorldConfig
{
    // 场景物体绕自身 Y 轴旋转的角速度（度/秒）。
    constexpr float ROTATION_SPEED_DEGREES = 30.0f;
    // 单步最长时长；窗口拖动或卡顿后避免动画跳变。
    constexpr float MAX_DELTA_TIME = 0.1f;
    // 帧率统计窗口（秒）：窗口越长数字越稳定，越短越灵敏。
    constexpr double FPS_STATISTICS_WINDOW_SECONDS = 0.5;
    // 测试场景的深色背景。
    const Color BACKGROUND_COLOR = Color::Black;

    // 要加载的模型（相对 assets 目录的路径，ObjLoader 会在多个搜索根下查找）。
    const char* const MODEL_PATH = "assets/mary/mary.obj";

    // 模型位置：角色略偏左，给右侧的跑车让出取景空间。
    const glm::vec4 MODEL_POSITION(-1.9f, -1.704f, -5.2f, 1.0f);
    const glm::vec3 MODEL_SCALE(1.0f, 1.0f, 1.0f);

    // 跑车模型：资产包里只有 .obj/.fbx/.blend，没有 .mtl，所以它的材质会退化成
    // 默认白材质（ObjLoader 会打印一行 warning）。模型自身尺寸约 38 x 10 x 20
    // （长 Z x 高 Y x 宽 X），缩放 0.22 后长度约 8.4、高度约 2.2，与 mary（高 3.4）
    // 保持真实比例；初始朝向绕 Y 轴 20°，呈三分之四视角。
    const char* const CAR_MODEL_PATH = "assets/82-koenigsegg-agera/uploads_files_2792345_Koenigsegg.obj";
    const glm::vec4 CAR_POSITION(0.85f, -1.688f, -10.8f, 1.0f);
    const glm::vec3 CAR_SCALE(0.22f, 0.22f, 0.22f);
    const glm::vec3 CAR_BASE_ROTATION(0.0f, 20.0f, 0.0f);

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

bool World::Initialize(const ScreenConfig& config)
{
    if (!screen.Initialize(config))
    {
        return false;
    }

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

    // 视图投影变换：世界空间 -> 裁剪空间。
    const glm::mat4 viewProjectionMatrix = camera.getProjectionMatrix() * camera.getViewMatrix();

    // 模型变换 + 视图投影：逐物体、逐三角形处理
    std::vector<std::array<VertexOut, 3>> ndcTriangles;
    std::vector<std::array<Vertex, 3>> AllTriangles;
    AllTriangles.reserve(objects.size() * 10000); // 预分配空间，避免频繁 realloc。
    for (auto& object : objects)
    {
        const std::vector<std::array<Vertex, 3>> objectTriangles = object->getVertices();
        AllTriangles.insert(AllTriangles.end(), objectTriangles.begin(), objectTriangles.end());
        ndcTriangles.reserve(ndcTriangles.size() + objectTriangles.size());

        for (std::size_t triangleIndex = 0; triangleIndex < objectTriangles.size(); ++triangleIndex)
        {
            const std::array<Vertex, 3>& triangle = objectTriangles[triangleIndex];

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
                // 材质是面级属性：同一三角形的三个顶点共享同一个材质指针。
                ndcTriangle[i].material = object->GetTriangleMaterial(triangleIndex);
                ndcTriangle[i].color = triangle[i].getColor();
            }
            ndcTriangles.push_back(ndcTriangle);
        }
    }

    rasterizer.Clear(WorldConfig::BACKGROUND_COLOR);
    rasterizer.Rasterize(ndcTriangles);
    shaderPass.SetFXAAParameters(rasterizer.GetWidth(), rasterizer.GetHeight(),
        rasterizer.dirtyMinX, rasterizer.dirtyMaxX, rasterizer.dirtyMinY, rasterizer.dirtyMaxY);

    shaderPass.GenerateShadowMaps(lights, AllTriangles);
    // 对各片元执行 Blinn-Phong 光照并写回颜色缓冲。
    shaderPass.HandleLight(rasterizer.GetFragments(), lights, camera.GetPosition(), lightConfig);

    screen.Present(shaderPass.GetColorBuffer());
}

void World::BuildScene()
{
    objects.clear();
    lights.clear();

    // 加载一个模型并按「位置 / 初始朝向 / 缩放 / 自转角速度」摆进场景；失败时返回 nullptr。
    // ObjLoader 会自动在可执行文件目录、工作目录及其祖先里查找 assets/...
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

    // 角色模型：相机正前方偏左，是场景主体；加载失败时回退到测试三角形。
    if (addModel(WorldConfig::MODEL_PATH, "character model", WorldConfig::MODEL_POSITION, glm::vec3(0.0f),
                 WorldConfig::MODEL_SCALE) == nullptr)
    {
        // 回退：原来的彩色三角形，保证窗口里仍然有可见内容。
        auto triangle = std::make_shared<Triangle>(
            Vertex(glm::vec4(0.0f, 1.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(0.5f, 1.0f), Color(255, 0, 0, 255)),
            Vertex(glm::vec4(-1.0f, -0.7f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(0.0f, 0.0f), Color(0, 255, 0, 255)),
            Vertex(glm::vec4(1.0f, -0.7f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), glm::vec2(1.0f, 0.0f), Color(0, 0, 255, 255)));
        triangle->SetPosition(glm::vec4(0.0f, 0.0f, -3.0f, 1.0f));
        objects.push_back(triangle);
    }

    // 跑车模型：角色右后方，静止摆放（自转角速度为 0），初始 20° 朝向呈三分之四视角。
    addModel(WorldConfig::CAR_MODEL_PATH, "car model", WorldConfig::CAR_POSITION, WorldConfig::CAR_BASE_ROTATION,
             WorldConfig::CAR_SCALE);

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
