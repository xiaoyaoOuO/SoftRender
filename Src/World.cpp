#include "World.h"

#include "Material/Material.h"
#include "Objects/Model.h"
#include "Objects/Plane.h"
#include "Texture/Environment.h"
#include "Texture/Texture.h"
#include "Utility/ObjLoader.h"
#include "Utility/PathText.h"
#include "Utility/RenderCommon.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace WorldConfig = RenderCommon::World;

namespace
{
    // 材质名可能包含非 ASCII（中文）字符：Windows 控制台默认按 GBK 解释 UTF-8 字节会乱码，
    // 因此只在名字是纯可打印 ASCII 时才原样打印，否则用占位符。
    std::string DescribeMaterialName(const std::string& name)
    {
        return RenderCommon::IsPrintableAscii(name) ? ("'" + name + "'") : "(non-ASCII name)";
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
                          << "' failed to load, use material parameters" << std::endl;
            }
            else
            {
                std::cout << "World: material[" << materialIndex << "] " << materialName
                          << " (no map_Kd)" << std::endl;
            }
        }
        std::cout << "World: " << label << " textures loaded: " << texturedMaterialCount << "/"
                  << mesh.materials.size() << " materials" << std::endl;
    }
}

World::World() = default;
World::~World() = default;

void World::Initialize(const WorldSettings& settings, float aspectRatio)
{
    sceneKind = settings.sceneKind;
    iblMode = settings.iblMode;
    antiAliasing = settings.antiAliasing;
    gi = settings.gi;
    ssdoSamples = settings.ssdoSamples;
    camera = Camera();
    camera.SetAspectRatio(aspectRatio);
    environment.reset();
    environmentDirectory = "off";
    defaultEnvironmentDirectory = "assets/cubemap/GraceCathedral";
    if (settings.environmentDirectory.empty())
    {
        LoadPresetEnvironment();
    }
    else
    {
        std::string details;
        LoadEnvironment(PathFromUtf8(settings.environmentDirectory), false, details);
        if (environment)
        {
            defaultEnvironmentDirectory = environmentDirectory;
        }
    }
    BuildScene();
    SetIblIntensity(settings.iblIntensity);
    SetGiPreview(settings.giPreview);
    if (settings.giPreview == GiPreview::Visibility && giPreview != GiPreview::Visibility)
    {
        std::cerr << "World: visibility requires SSDO, sky and diffuse IBL. Showing composite.\n";
    }
}

FrameInput World::BuildFrameInput(std::uint32_t width, std::uint32_t height) const
{
    FrameInput frame;
    frame.width = width;
    frame.height = height;
    frame.view = camera.getViewMatrix();
    frame.projection = camera.getProjectionMatrix();
    frame.cameraPosition = camera.GetPosition();
    frame.lights = lights;
    frame.environment = environment.get();
    frame.iblIntensity = GetIblIntensity();
    frame.aa = antiAliasing;
    frame.gi = gi;
    frame.rsmSource = rsmSource;
    frame.giPreview = giPreview;
    frame.ssdoSamples = ssdoSamples;
    frame.resetHistory = resetHistory;
    frame.meshChanged = meshChanged;
    frame.instances.reserve(objects.size());
    for (const auto& entry : objects)
    {
        const Object& object = *entry.object;
        frame.instances.push_back({object.GetLocalMesh(), object.GetModelMatrix(), object.CastsShadow()});
    }
    return frame;
}

bool World::LoadEnvironment(const std::filesystem::path& directory, bool requireSky, std::string& details)
{
    details.clear();
    if (directory == "off")
    {
        environment.reset();
        environmentDirectory = "off";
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
    std::cout << "World: loaded environment '" << PathText(resolved) << "' in "
              << std::chrono::duration<double, std::milli>(Clock::now() - start).count() << " ms\n";
    return true;
}

bool World::SwitchSkybox(const std::filesystem::path& directory, std::string& details)
{
    if (!LoadEnvironment(directory, true, details))
    {
        return false;
    }
    if (environmentDirectory != "off")
    {
        defaultEnvironmentDirectory = environmentDirectory;
    }
    SetGiPreview(giPreview);
    InvalidateTemporalHistory();
    return true;
}

void World::LoadPresetEnvironment()
{
    std::string details;
    if (sceneKind == SceneKind::Sponza)
    {
        LoadEnvironment("assets/cubemap/Skybox", false, details);
    }
    else if (sceneKind == SceneKind::Ltc || sceneKind == SceneKind::Lights)
    {
        LoadEnvironment("off", false, details);
    }
    else if (environmentDirectory != defaultEnvironmentDirectory &&
             LoadEnvironment(defaultEnvironmentDirectory, false, details))
    {
        defaultEnvironmentDirectory = environmentDirectory;
    }
}

void World::SwitchScene(SceneKind kind)
{
    sceneKind = kind;
    LoadPresetEnvironment();

    const float aspectRatio = camera.GetAspectRatio();
    camera = Camera();
    camera.SetAspectRatio(aspectRatio);

    BuildScene();
    if (kind == SceneKind::Sponza && gi == GiMode::Off)
    {
        SetGiMode(GiMode::Rsm);
    }
    SetGiPreview(giPreview);
}

void World::SetAntiAliasingMode(AntiAliasingMode mode)
{
    if (antiAliasing != mode)
    {
        antiAliasing = mode;
        InvalidateTemporalHistory();
    }
}

void World::SetGiMode(GiMode mode)
{
    if (gi != mode)
    {
        gi = mode;
        SetGiPreview(giPreview);
        InvalidateTemporalHistory();
    }
}

void World::SetRsmSource(std::uint32_t index)
{
    if (index != rsmSource && (index == UINT32_MAX || (index < lights.size() && lights[index].SupportsRsm())))
    {
        rsmSource = index;
        InvalidateTemporalHistory();
    }
}

bool World::HasIbl() const
{
    return environment && environment->HasIbl();
}

void World::SetIblIntensity(std::optional<float> intensity)
{
    if (intensity && (!std::isfinite(*intensity) || *intensity < 0.f))
    {
        return;
    }
    if (iblIntensityOverride != intensity)
    {
        iblIntensityOverride = intensity;
        // 强度归零后 SSDO 不再计算天空可见率，回到合成预览。
        SetGiPreview(giPreview);
        InvalidateTemporalHistory();
    }
}

bool World::CanPreviewVisibility() const
{
    return gi == GiMode::Ssdo && environment && environment->HasSky() &&
           environment->HasDiffuseIbl() && GetIblIntensity() > 0.0f;
}

void World::SetGiPreview(GiPreview preview)
{
    if (gi == GiMode::Off || (preview == GiPreview::Visibility && !CanPreviewVisibility()))
    {
        preview = GiPreview::Composite;
    }
    if (giPreview != preview)
    {
        giPreview = preview;
        InvalidateTemporalHistory();
    }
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
    InvalidateMeshes();
}

void World::RemoveObject(const Object& object)
{
    if (std::erase_if(objects, [&object](const SceneObject& entry) { return entry.object.get() == &object; }) > 0)
    {
        InvalidateMeshes();
    }
}

void World::BuildScene()
{
    InvalidateMeshes();
    objects.clear();
    lights.clear();
    rsmSource = UINT32_MAX;
    lightConfig = {};
    iblIntensityOverride.reset();

    if (sceneKind == SceneKind::Sponza)
    {
        BuildSponzaScene();
        return;
    }
    if (sceneKind == SceneKind::Cathedral)
    {
        BuildCathedralScene();
        return;
    }
    if (sceneKind == SceneKind::Ltc)
    {
        BuildLtcScene();
        return;
    }
    if (sceneKind == SceneKind::IblGrid)
    {
        BuildIblGridScene();
        return;
    }

    // Mary 缺失时仍保留地面与主光。
    auto model = std::make_shared<Model>();
    std::string error;
    if (model->Load(WorldConfig::MARY_MODEL_PATH, &error))
    {
        model->SetPosition(WorldConfig::MODEL_POSITION);
        model->SetScale(WorldConfig::MODEL_SCALE);
        objects.push_back({"Mary", model});

        const ObjMesh& mesh = model->GetMesh();
        const auto size = mesh.GetBoundsSize();
        std::cout << "World: loaded Mary '" << mesh.name << "' from " << WorldConfig::MARY_MODEL_PATH
                  << " (" << mesh.GetTriangleCount() << " triangles, " << mesh.materials.size()
                  << " materials, bounds " << size.x << " x " << size.y << " x " << size.z << ")\n";
        if (mesh.skippedFaceCount > 0)
        {
            std::cout << "World: warning: " << mesh.skippedFaceCount << " malformed faces were skipped\n";
        }
        LogMaterialSummary(mesh, "Mary");
    }
    else
    {
        std::cerr << "World: failed to load Mary '" << WorldConfig::MARY_MODEL_PATH << "': " << error << '\n';
    }

    auto plane = std::make_shared<Plane>(Color(WorldConfig::PLANE_COLOR));
    plane->SetPosition(WorldConfig::PLANE_POSITION);
    plane->SetScale(WorldConfig::PLANE_SCALE);
    objects.push_back({"Ground", std::move(plane)});

    AddLight(LightType::Directional);
    if (sceneKind == SceneKind::Lights)
    {
        lights.front().setIntensity(0.35f);
        AddLight(LightType::Spot);
        lights.back().setColor(Color(glm::vec3(1.f, 0.12f, 0.05f)));
        AddLight(LightType::Point);
        lights.back().setColor(Color(glm::vec3(0.06f, 0.28f, 1.f)));
        AddLight(LightType::RectArea);
        lights.back().SetPosition({0, 3, -1, 1});
        lights.back().setIntensity(0.65f);
    }
}

void World::BuildCathedralScene()
{
    auto model = std::make_shared<Model>();
    std::string error;
    if (!model->Load(WorldConfig::CATHEDRAL_MODEL_PATH, &error))
    {
        std::cerr << "World: failed to load Cathedral '" << WorldConfig::CATHEDRAL_MODEL_PATH << "': " << error << '\n';
        return;
    }

    // 仅在预设中让彩窗透光。Blend 不写入直接阴影和 RSM，石窗棂仍会投影。
    for (const auto& material : model->GetMesh().materials)
    {
        if (material->GetName() == "Sapphire" || material->GetName() == "Rosace")
        {
            material->SetAlphaMode(AlphaMode::Blend);
            material->SetOpacity(0.90f);
        }
    }

    // 中轴沿 -Z。按同一比例设置模型、相机和固定阴影盒，保留柱脚附近的反弹光细节。
    constexpr float scale = 0.25f;
    model->SetScale(glm::vec3(scale));
    objects.push_back({"Cathedral", model});
    camera = Camera(scale * glm::vec3(-2, 1.95f, -14), {12, -10, 0}, 62.f, camera.GetAspectRatio(), 0.025f, 100.f);
    // 压低环境光，使右侧背光的拱顶和柱身能看出一次漫反射的贡献。
    lightConfig.IblIntensity = 0.15f;

    AddLight(LightType::Directional);
    Light& sun = lights.front();
    sun.SetDirection({-1.f, -1.56f, 0.26f});
    sun.setIntensity(7.8f);
    sun.shadowCenter = scale * glm::vec3(0, 30, -44);
    sun.shadowHalfSize = scale * 72.f;
    sun.shadowMinZ = -scale * 64.f;
    sun.shadowMaxZ = scale * 64.f;
    sun.shadowSize = 2048;
    LogMaterialSummary(model->GetMesh(), "Cathedral");
}

void World::BuildSponzaScene()
{
    auto model = std::make_shared<Model>();
    std::string error;
    if (!model->Load(WorldConfig::SPONZA_MODEL_PATH, &error))
    {
        std::cerr << "World: failed to load Sponza '" << WorldConfig::SPONZA_MODEL_PATH << "': " << error << '\n';
        return;
    }
    // 这版中庭的石板和墙面用跨越多个整数区间的 UV 平铺。原材质大多将 Ka 设为黑色，
    // 预设用 Kd 接收少量天空光，使侧廊仍可辨认，也方便切换到 SSDO 看遮蔽。
    for (const auto& material : model->GetMesh().materials)
    {
        material->SetRepeatUv(true);
        material->SetAmbient(material->GetDiffuse());
        material->SetRoughness(0.72f);
    }
    objects.push_back({"Sponza", model});
    camera = Camera({8.3f, 1.48f, 1.1f}, {10.5f, 82.f, 0}, 64.f, camera.GetAspectRatio(), 0.05f, 80.f);
    lightConfig.IblIntensity = 0.08f;

    // 沿中庭长轴看向柱脚。暖色聚光灯排在首位，自动模式用它生成反射阴影图。
    AddLight(LightType::Spot);
    Light& spot = lights.back();
    spot.SetPosition({3.6f, 5.9f, 0.3f, 1});
    spot.SetDirection({-2.8f, -5.8f, -1.4f});
    spot.setColor(Color(glm::vec3(1.f, 0.55f, 0.245f)));
    spot.setIntensity(370.f);
    spot.range = 13.f;
    spot.innerDegrees = 18.f;
    spot.outerDegrees = 38.f;

    // 冷色天光从天井照入，切换 RSM 来源时保留两盏灯的直接光。
    AddLight(LightType::Directional);
    Light& sun = lights.back();
    sun.SetDirection({-0.56f, -1.f, 0.205f});
    sun.setColor(Color(glm::vec3(0.40f, 0.68f, 1.f)));
    sun.setIntensity(4.f);
    sun.shadowCenter = {0.f, 7.f, 0.f};
    sun.shadowHalfSize = 21.f;
    sun.shadowMinZ = -20.f;
    sun.shadowMaxZ = 20.f;
    sun.shadowSize = 2048;
    LogMaterialSummary(model->GetMesh(), "Sponza");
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

    // 相机放在原点，球阵位于相机前方。距离同时满足水平和垂直取景。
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
}

void World::AddLight(LightType type)
{
    Light light;
    light.setType(type);
    if (type == LightType::Directional)
    {
        light.SetDirection(WorldConfig::SUN_LIGHT_DIRECTION);
        light.setColor(Color(255, 255, 255, 255));
        light.setIntensity(WorldConfig::SUN_LIGHT_INTENSITY);
        light.shadowCenter = {0, 0, -5.2f};
        light.shadowHalfSize = 2.1f;
        light.shadowMinZ = -4.f;
        light.shadowMaxZ = 4.f;
        light.shadowSize = 1024;
    }
    else if (type == LightType::RectArea)
    {
        light.SetPosition({0, 3, 4, 1});
        light.SetRotation({145, 0, -9});
        light.width = 7.f;
        light.height = 2.4f;
        light.setIntensity(1.15f);
    }
    else if (light.IsLocal())
    {
        // 用场景物体原点的最近正向深度定位观察目标，兼顾长焦球阵。
        const auto basis = camera.GetViewToWorldRotation();
        const auto eye = camera.GetPosition();
        float depth = 0;
        for (const auto& entry : objects)
        {
            const float z = glm::dot(eye - glm::vec3(entry.object->GetPosition()), basis[2]);
            if (z > 0.1f && (depth == 0 || z < depth))
            {
                depth = z;
            }
        }
        const bool spot = type == LightType::Spot;
        const glm::vec3 target = eye - basis[2] * (depth > 0 ? depth : 5.f);
        const auto offset = basis * (spot ? glm::vec3(-2, 2.8f, 2) : glm::vec3(2, 1, 1));
        light.SetPosition(glm::vec4(target + offset, 1));
        light.SetDirection(-offset);
        light.setIntensity(spot ? 40.f : 14.f);
    }
    lights.push_back(light);
    InvalidateTemporalHistory();
}

void World::UpdateLight(std::size_t index, const Light& light)
{
    if (index >= lights.size() || !light.IsValid())
    {
        return;
    }
    Light& old = lights[index];
    if (old.getType() == light.getType() && old.GetPosition() == light.GetPosition() &&
        old.GetRotation() == light.GetRotation() && old.getDirection() == light.getDirection() &&
        old.width == light.width && old.height == light.height && old.twoSided == light.twoSided &&
        old.range == light.range && old.shadowNear == light.shadowNear && old.shadows == light.shadows &&
        old.innerDegrees == light.innerDegrees && old.outerDegrees == light.outerDegrees &&
        old.shadowCenter == light.shadowCenter && old.shadowHalfSize == light.shadowHalfSize &&
        old.shadowMinZ == light.shadowMinZ && old.shadowMaxZ == light.shadowMaxZ &&
        old.shadowSize == light.shadowSize && old.enabled == light.enabled &&
        old.getIntensity() == light.getIntensity() &&
        old.getColor().getLinearColor() == light.getColor().getLinearColor())
    {
        return;
    }
    old = light;
    if (rsmSource == index && !light.SupportsRsm())
    {
        rsmSource = UINT32_MAX;
    }
    InvalidateTemporalHistory();
}

void World::RemoveLight(std::size_t index)
{
    if (index >= lights.size())
    {
        return;
    }
    lights.erase(lights.begin() + static_cast<std::ptrdiff_t>(index));
    if (rsmSource == index)
    {
        rsmSource = UINT32_MAX;
    }
    else if (rsmSource != UINT32_MAX && rsmSource > index)
    {
        --rsmSource;
    }
    InvalidateTemporalHistory();
}

void World::BuildLtcScene()
{
    const float aspect = camera.GetAspectRatio();
    const float depth = std::max(3.5f, 6.2f / aspect) / std::tan(glm::radians(12.f));
    camera = Camera({0, 0, depth}, glm::vec3(0), 24.f, aspect, 0.1f, 1000.f);
    AddLight(LightType::RectArea);
    auto floor = std::make_shared<Plane>(Color(glm::vec3(0.42f)));
    floor->SetPosition({0, -2.22f, 0, 1});
    floor->SetScale({32, 1, 24});
    objects.push_back({"Ground", floor});

    constexpr float roughness[] = {0.03f, 0.1f, 0.25f, 0.5f, 0.8f};
    for (int row = 0; row < 2; ++row)
    {
        const glm::vec3 color = row ? glm::vec3(0.88f, 0.44f, 0.16f) : glm::vec3(0.15f, 0.56f, 0.87f);
        for (int col = 0; col < 5; ++col)
        {
            auto sphere = std::make_shared<Model>();
            std::string error;
            if (!sphere->Load(WorldConfig::SPHERE_MODEL_PATH, &error))
            {
                std::cerr << "LTC sphere: " << error << ". Run python tools/make_sphere.py\n";
                return;
            }
            for (const auto& material : sphere->GetMesh().materials)
            {
                material->SetDiffuse(color);
                material->SetAmbient(color);
                material->SetMetallic(float(row));
                material->SetRoughness(roughness[col]);
            }
            sphere->SetPosition({(col-2)*2.35f, row ? -1.2f : 1.2f, 0, 1});
            objects.push_back({std::string(row ? "Metal " : "Dielectric ") + std::to_string(col+1), sphere});
        }
    }
}
