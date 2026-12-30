#pragma once

#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string_view>

#include <glm/glm.hpp>

namespace RenderCommon
{
    namespace World
    {
        inline constexpr float TIME_PERIOD_SECONDS = 12.0f;
        // 单步最长时长；窗口拖动或卡顿后避免动画跳变。
        inline constexpr float MAX_DELTA_TIME = 0.1f;
        // 帧率统计窗口（秒）：窗口越长数字越稳定，越短越灵敏。
        inline constexpr double FPS_STATISTICS_WINDOW_SECONDS = 0.5;
        // 要加载的模型（相对 assets 目录的路径，ObjLoader 会在多个搜索根下查找）。
        inline constexpr const char* MARY_MODEL_PATH = "assets/mary/mary.obj";
        inline constexpr const char* CATHEDRAL_MODEL_PATH = "assets/cathedral/cathedral.obj";
        inline constexpr const char* SPONZA_MODEL_PATH = "assets/sponza (1)/sponza.obj";
        inline constexpr const char* SPHERE_MODEL_PATH = "assets/sphere/sphere.obj";
        // 角色位置：放在场景正中间（x = 0，相机正前方 z = -5.2，画面水平居中）。
        // y = -1.704 让模型脚底（模型空间 y ≈ 0）落在 y ≈ -1.70 的地面上。
        inline constexpr glm::vec4 MODEL_POSITION(0.0f, -1.704f, -5.2f, 1.0f);
        inline constexpr glm::vec3 MODEL_SCALE(1.0f, 1.0f, 1.0f);

        // 地面：Plane 是 1x1 的单位平面（以自身中心为原点、法线 +Y），
        // 这里缩放到 24x24。平面比相机视野大，超出视锥的部分由裁剪管线切掉。
        // 放在角色脚底略低一点，避免脚和地面深度完全相同。
        inline constexpr glm::vec4 PLANE_POSITION(0.0f, -1.706f, -5.2f, 1.0f);
        inline constexpr glm::vec3 PLANE_SCALE(24.0f, 1.0f, 24.0f);
        inline constexpr glm::vec3 PLANE_COLOR(176.0f / 255.0f);

        // 主光：平行光，shadow map 的测试重点。
        // direction 是光线的“传播方向”：从上往下、略向 +x/-z 偏，即从画面左前上方照过来。
        // 这样角色正面受光，阴影投在她的右后方地面上，不会被角色自己挡住。
        inline constexpr glm::vec3 SUN_LIGHT_DIRECTION(0.55f, -1.0f, -0.45f);
        inline constexpr float SUN_LIGHT_INTENSITY = 2.6f;

        // ---------------------------------------------------------------------
        // IBL 粗糙度球阵（--scene iblgrid）
        // 与参考图一致：8 列 3 行，同一列的球只差在相机里的相对位置，粗糙度
        // 从左到右由 0 递增到 1（镜面 -> 完全模糊），球阵之外的背景就是环境天空盒。
        // ---------------------------------------------------------------------
        inline constexpr int GRID_COLUMNS = 8;
        inline constexpr int GRID_ROWS = 3;
        // 球是单位球（半径 1），相邻球心间距略大于直径，留出与参考图相近的缝隙。
        inline constexpr float GRID_COLUMN_SPACING = 2.28f;
        inline constexpr float GRID_ROW_SPACING = 2.40f;
        inline constexpr float GRID_SPHERE_RADIUS = 1.0f;
        // 球阵边缘到画面边缘留出的世界单位余量，避免最外圈的球贴边被裁掉。
        inline constexpr float GRID_FRAME_MARGIN = 0.25f;
        // 长焦（小 FOV）从远处拍摄：各列透视形变很小，和参考图的“平铺”观感一致。
        inline constexpr float GRID_FOV_DEGREES = 20.0f;
        // 整组球绕 Y 轴转到的朝向（度）。默认 Skybox 里朝 -X（negx）的一面被阳光照亮、
        // 山体受光，镜面球上的高光对比比背光的 -Z 面明显得多，所以让相机朝这一面。
        inline constexpr float GRID_YAW_DEGREES = 90.0f;
        // 相机仰角（度）：略抬头，让环境的地平线落在画面下部（约七成高度），
        // 背景以天空为主，和参考图的构图接近。
        inline constexpr float GRID_PITCH_DEGREES = 5.0f;
    }// namespace World

    namespace Environment
    {
        // 贴图的尺寸和层数须与 bake_ibl.py 一致。
        inline constexpr int FaceCount = 6;
        inline constexpr std::array<const char*, FaceCount> SkyFaceFiles = {
            "posx.jpg", "negx.jpg", "posy.jpg", "negy.jpg", "posz.jpg", "negz.jpg"};
        inline constexpr int DiffuseSize = 32;
        inline constexpr int SpecularSize = 128;
        inline constexpr int SpecularLevels = 8;
        inline constexpr int BrdfSize = 128;
        inline constexpr int AtlasColumns = 3;
        inline constexpr int AtlasRows = FaceCount / AtlasColumns;

        struct FaceAxes
        {
            int sAxis, tAxis;
            float sSign, tSign;
        };

        // 面顺序为 +X、-X、+Y、-Y、+Z、-Z，局部 t 轴朝图像下方。
        inline constexpr FaceAxes Axes[FaceCount] = {
            {2, 1, -1, -1},
            {2, 1,  1, -1},
            {0, 2,  1,  1},
            {0, 2,  1, -1},
            {0, 1,  1, -1},
            {0, 1, -1, -1},
        };

        inline constexpr int MaxImageBytes = std::numeric_limits<int>::max();
        inline constexpr float PngToLinear = 1.0f / 65535.0f;
        inline constexpr std::uint8_t PngSignature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
        inline constexpr char BakeKeyTag[] = "SoftRenderBake";
        inline constexpr std::size_t BakeKeyLength = 64;
        inline constexpr std::size_t PngChunkOverhead = 12; // length、type、CRC
    }// namespace Environment

    namespace Light
    {
        inline constexpr float IblIntensity = 1.0f;
    }

    namespace Material
    {
        inline constexpr float DefaultRoughness = 0.5f;
        inline constexpr float DefaultMetallic = 0.0f;
    }

    namespace Srgb
    {
        inline constexpr int EncodeSteps = 4096;
    }

    namespace Editor
    {
        inline constexpr glm::vec4 Accent{0.41f, 0.84f, 0.81f, 1.0f};
        inline constexpr glm::vec4 Muted{0.59f, 0.65f, 0.71f, 1.0f};
        inline constexpr float CameraMoveSpeed = 5.0f;
        inline constexpr float CameraFastMultiplier = 3.0f;
        inline constexpr float CameraMouseSensitivity = 0.15f; // 度 / 像素
        inline constexpr float CameraMaxPitchDegrees = 89.0f;
    }

    inline bool IsPrintableAscii(std::string_view text)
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

    // 时间和环境光强度都要求完整的非负浮点数，拒绝缺省、尾部垃圾、inf/nan 和溢出。
    inline bool ParseNonNegativeFloat(const char* text, float* result)
    {
        if (text == nullptr || text[0] == '\0')
        {
            return false;
        }

        char* end = nullptr;
        errno = 0;
        const float value = std::strtof(text, &end);
        if (end == text || *end != '\0' || errno == ERANGE || !std::isfinite(value) || value < 0.0f)
        {
            return false;
        }

        *result = value;
        return true;
    }
}// namespace RenderCommon
