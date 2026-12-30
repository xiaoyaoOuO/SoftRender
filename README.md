# SoftRender

> 当前分支使用 Vulkan 硬件光栅化。请参考 [Windows 构建与运行说明](VULKAN.md)和 [Android 工程说明](Platform/Android/README.md)。

SoftRender 是一个交互式渲染器。主相机、平行光阴影和局部光阴影使用 Vulkan 图形管线，由硬件完成三角形裁剪、光栅化、属性插值和深度测试。Opaque 和通过裁剪的 Mask 写入两张 G-Buffer 附件，随后由计算着色器完成[延迟光照](VULKAN.md#主相机延迟渲染)。Blend 继续前向着色，在 GI 之后逐像素排序合成，最后按设置运行 TAA 或 FXAA。

在 Scene 选择 **Mixed Lights** 可查看平行光、聚光灯、点光源和 LTC 矩形灯同场效果。用 **+ Light** 添加灯，在 Inspector 调节射程、光锥和阴影。详见[局部光与阴影](VULKAN.md#局部光与阴影)。

平行光使用固定范围的 Shadow Map。选中 **Directional Light**，在 **Fixed shadow bounds** 勾选 **Show shadow bounds** 查看范围。移动、增删模型不会改变范围，框外仍受平行光照明。

在 **Inspector → GI** 切换 **Off**、[RSM](VULKAN.md#rsm-全局光照) 和 [SSDO](VULKAN.md#ssdo-全局光照)。在 **GI preview** 选 **Indirect only** 单独查看反弹光。使用 SSDO 时，如有天空和漫反射 IBL，还可以选 **RGB visibility** 查看方向性遮蔽。

在 **Scene → Preset → Sponza** 打开中庭，或运行 `.\build\mingw64-release\bin\SoftRender.exe --scene sponza`。默认使用暖色聚光灯生成 RSM。先关闭 GI 看地面光斑，再打开 RSM 看两侧拱腹。在 **RSM source** 切换 **Spot Light** 和 **Directional Light**，可在保持直射光不变的情况下比较暖色与冷色反弹。

在 **Inspector → IBL intensity** 调整环境光强度。调到 0 会保留天空背景，方便观察直射光和反弹光。点 **Reset** 恢复当前预设值，Sponza 默认为 0.08。也可用 `--ibl-intensity 0` 启动。

在 **Scene → Preset → Cathedral** 打开教堂。先看右侧背光的石柱和中间过道，再靠近左侧柱脚，转动相机让亮面出屏，对比地面反弹光的变化。

在视口中左键点选物体，按 **M** 拖放、按 **R** 旋转，右键拖动转动相机。更多操作见[视口操作](VULKAN.md#视口操作)。用浏览器打开[四元数旋转交互讲解](Doc/Quaternion.html)，可以对比绕世界轴与局部轴旋转的区别，并跟着鼠标拖动过程查看对应源码。

## 设计目标与预期成果

使用者可以在同一场景中加载模型、调整材质与光照、移动相机，并直接观察不同实时渲染算法对画面的影响。研究重点是几何轮廓是否完整、材质与光影是否可信，以及连续画面能否在保留细节的同时减少闪烁和拖影。

| 研究内容 | 预期效果 | 用于比较的场景 |
| --- | --- | --- |
| 硬件光栅化与可见性 | 模型进出视野时轮廓连续，遮挡稳定，纹理具有正确的透视关系 | 共边三角形、相互遮挡的模型和斜视地面 |
| 材质、光照与阴影 | 体现粗糙度与金属度的差异，高光随灯光变化，阴影随物体移动 | 角色与地面、环境光球阵、矩形面光源 |
| 多层透明 | 相交表面在交线两侧呈现正确的颜色层次 | 相交色片、前景遮挡与不同层数的透明表面 |
| 抗锯齿 | 减少轮廓与高光闪烁、运动阴影残留，同时保留纹理细节 | 固定视角与移动镜头下的 Off、FXAA、TAA 对照 |

预期形成可交互演示的渲染器和源代码、可复现的典型场景与实验数据，以及分析算法适用条件的毕业论文。实验将结合静态图像、连续帧、帧耗时中位数和第 95 百分位数（P95）、峰值内存，说明改善画质带来的计算和存储开销。

### 实现与验证计划

Windows 与 Android（arm64）共用顶点、片元和计算着色器。Windows 已完成构建与离屏回归，Android 真机验证尚未完成。

- **渲染能力。** 提供六组预设、OBJ/MTL 与贴图、PBR 直接光、平行光阴影、天空盒与 IBL、LTC 矩形面光源、Opaque / Mask / Blend 和三种抗锯齿设置。半透明表面保留逐像素排序，其他透明近似方法仅用于文献讨论。
- **平台支持。** 桌面保留现有编辑器、命令行、无窗口渲染、首帧 PPM 快照和离线工具。移动端适配触控、离线启动和后台恢复。
- **工程验证。** 3 组预设、3 种抗锯齿设置和 4 种 IBL 设置组成 36 组基础配置。24 组回归用例按适用平台执行，移动端单独记录真机结果。
- **构建与交付。** 计划提供 Windows 程序、Android 安装包、构建说明和资产与许可清单。旧 CPU 渲染器已归档到 Git 历史分支。当前程序在设备能力不足时会报错。

## 前期 CPU 原型

以下环境、构建和操作说明仅对应 Windows 原型（`2c3ca78`）。其中线程设置只适用于旧版。当前 Vulkan 版本请按 [VULKAN.md](VULKAN.md) 构建。

## 环境要求

- Windows + [MSYS2](https://www.msys2.org/) 的 **MinGW64** 工具链（GCC 14+）
- CMake 3.21+
- glm（header-only）与 SDL2 2.0.18+
- 图片解码：`third_party/stb/stb_image.h`（v2.30，已 vendored 进仓库，**不需要额外安装**）
- 编辑器 UI：Dear ImGui（已随仓库分发，见 `third_party/imgui/README.md`）

## 构建

```powershell
# 在仓库根目录执行
cmake --preset mingw64-release
cmake --build --preset mingw64-release
```

产物：`build/mingw64-release/bin/SoftRender.exe`（`SDL2.dll` 会被自动复制到同目录）。

手动配置（不依赖 CMakePresets.json 或者路径不同）：

```powershell
cmake -S . -B build -G Ninja `
      -DCMAKE_BUILD_TYPE=Release `
      -DCMAKE_CXX_COMPILER=C:/msys64/mingw64/bin/g++.exe `
      -DCMAKE_MAKE_PROGRAM=C:/msys64/mingw64/bin/ninja.exe
cmake --build build
```

## 运行

```powershell
# 打开场景编辑器（关闭窗口或按 ESC 退出）；窗口标题栏会显示实时帧率
# （形如 "SoftRender | FPS 23.0  43.5 ms"，即程序名右侧）
.\build\mingw64-release\bin\SoftRender.exe

# 或者使用 CMake 的便捷目标
cmake --build --preset mingw64-release --target run
```

### 场景编辑器

- 左侧 **Scene** 可切换 Character、Cathedral、Sponza、Mixed Lights、IBL Grid、LTC Area Light 六组预设。从列表选择物体或光源，在右侧编辑。使用 **Unload Object** 卸载物体，使用 **+ Light** 或 **Remove Light** 添加或移除灯光。
- 左侧 **Assets** 递归识别 `assets/` 里的 OBJ 和具备六张天空盒 JPEG 的目录。`Refresh` 重新扫描，**Load Object** 在后台读取所选 OBJ，并将新实例放到当前相机前方。**Skybox** 同时切换画面背景及其 IBL 数据，**Off** 关闭两者。
- 右侧 **Inspector** 可调位置、欧拉角、缩放和物体实际引用的各组材质。选中矩形灯后可调宽高、朝向、颜色与强度。**Anti-aliasing** 可切换 TAA、FXAA 或 Off。
- 右侧 **Render Threads** 显示实际线程数和当前模式。勾选 **Auto**，或取消勾选并输入正整数，再点 **Apply Threads**。设置从下一批渲染任务起生效，仅作用于本次运行。切换失败时会显示错误和实际生效值。
- 材质支持编辑 Kd、Ka、Ke、粗糙度、金属度和 **Alpha Mode**。**Diffuse Texture** 可加载或清除颜色贴图。Mask 和 Blend 模式下还可调整不透明度与 **Opacity Map**，Mask 模式可设 **Alpha Cutoff**。编辑仅在当前会话中生效。

