# SoftRender · Vulkan 硬件光栅化

迁移开发分支为 `codex/vulkan-mobile`，基于 `main` 的 `2c3ca78e8763caa72512a96a2ed9b88c1d9b8ffa`。本地归档分支 `codex/archive-cpu` 指向该提交。旧版工作区已有的 CMake 修改与 README 草稿不属于归档提交。当前构建没有 CPU 渲染目标、线程池或后端切换入口。

Windows 已构建和运行。[Android arm64 工程与输入说明](Platform/Android/README.md) 已接入同一套 C++ 和着色器，APK 构建和真机验证尚未完成。[验证记录](validation/Vulkan.md) 列出覆盖范围和实测数据。

## Windows 构建

使用 CMake 3.21+、Ninja、支持 C++20 的 MinGW64、GLM、SDL2 和 Vulkan 开发包。仓库带有 stb_image、Dear ImGui 1.91.9b 和 LTC 数据。在 MSYS2 MinGW64 终端可安装以下依赖。

```sh
pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-ninja mingw-w64-x86_64-glm \
  mingw-w64-x86_64-SDL2 mingw-w64-x86_64-vulkan-headers mingw-w64-x86_64-vulkan-loader \
  mingw-w64-x86_64-shaderc
```

预设使用 `C:/msys64/mingw64/bin`。也可以通过 `VULKAN_SDK`，或 CMake 变量 `GLSLC`、`Vulkan_INCLUDE_DIR`、`Vulkan_LIBRARY` 指定路径。当前电脑另有忽略目录 `build/vulkan-tools` 中的头文件和主机编译器。SPIR-V 在构建时生成并链接进程序，更新 GLSL 包含文件会触发重新编译。

```powershell
cmake --preset mingw64-release
cmake --build --preset mingw64-release
cmake --build --preset mingw64-release --target run
cmake --build --preset mingw64-release --target screenshot
```

将预设换成 `mingw64-debug` 可构建调试版。Release 程序位于 `build/mingw64-release/bin/SoftRender.exe`，旁边需要 `SDL2.dll`。截图目标生成 `build/mingw64-release/screenshot.ppm`。

## 设备要求

- Vulkan 1.1，同一队列支持图形和计算。窗口模式还需该队列支持呈现，并有可用的 RGBA8 或 BGRA8 UNORM 表面。无窗口模式也使用硬件光栅化。
- 128 线程计算工作组，每阶段和每描述符集至少 14 个存储缓冲。透明片元链表需要 `fragmentStoresAndAtomics`。
- 主相机使用 D32_SFLOAT 深度附件及可采样的 R32G32B32A32_SFLOAT、R32G32_UINT 颜色附件。平行光、聚光灯和点光源使用可复制到缓冲的 D16_UNORM 深度附件。设备不兼容时查看控制台错误。

## 资源与许可

`assets/` 大部分由 Git 忽略。新检出需按[本机输入清单](validation/assets.sha256)恢复要使用的文件，清单记录校验值，不包含模型和图片。默认 Character 需要 Mary 的 OBJ、MTL 和颜色贴图，球阵和 LTC 需要 Sphere 的 OBJ 与 MTL。额外模型可在 Assets 中加载。三份完整环境为 GraceCathedral、Indoor、Skybox。CornellBox 只有天空，PureSky 的 HDR 不作为六面图加载。

- 资源从当前目录、注册的程序目录及上级目录查找。缺 Mary 会保留地面和太阳，缺环境分量会记录警告。
- 模型、图片和烘焙数据沿用本地输入，未核实对外分发许可。代码和数据表的许可见 [ImGui](third_party/imgui/LICENSE.txt)、[stb](third_party/stb/LICENSE)、[LTC](third_party/ltc/LICENSE)。打包时保留 SDL2 与 GLM 上游许可，桌面构建在程序旁复制 `LTC-LICENSE.txt`。
- 离线工具保留在 `tools/`。检查环境可用 `python tools/bake_ibl.py --check assets/cubemap/GraceCathedral`。球模型与 LTC 表不需要在应用启动时生成。

## 操作与输出

在 Scene 切换预设、选择物体或灯光。在 Assets 刷新、异步载入 OBJ 或切换天空。在 Inspector 编辑变换、材质、灯光、轮廓和抗锯齿。会话结束后不保存编辑。

### 局部光与阴影

在 **Scene → Preset → Mixed Lights** 查看 Mary 和地面的混合照明。左侧为暖红聚光灯，右侧为蓝色点光源，另有白色平行光和 LTC 矩形灯。默认关闭环境。想单独观察某盏灯，可在 Scene 的 Lights 列表逐盏选中，把其他灯的 **Enabled** 关掉。

- 用 **+ Light** 添加 Spot、Point 或 Rect。局部灯以镜头前方最近物体原点的轴向深度估算观察目标，无前方物体时使用 5 个单位。Spot 默认对准目标。添加后自动选中，用 **Remove Light** 删除。
- 在 **Inspector** 调节线性颜色、强度和位置。**Enabled** 关闭整盏灯，**Shadows** 只关闭它自己的遮挡。**Show light outlines** 显示所选局部灯的范围以及矩形灯轮廓。聚光灯内锥为青色、外锥为金色。辅助线不参与场景绘制和快照。
- **Range** 同时控制球形光照截止和透视远裁面。距离权重为 `max(1 − (d / Range)⁴, 0) / max(d², 0.0001)`，灯心处跳过贡献。Spot 的 **Direction** 指向光照传播方向，按内外半角的余弦做平滑过渡。角度以度输入，要求 `0 ≤ inner < outer < 90`。
- **Shadow near** 只影响投影，必须大于 0 且小于射程。近裁面之前的遮挡可能遗漏。局部灯可选 512 或 1024，点光源按每面设置。固定灯位、方向、外锥、射程和近裁面后，镜头移动、TAA 抖动或物体增删均不改变局部灯投影。深度仍逐帧重绘。

| 灯型 | 默认参数 | 阴影视图 | 双帧 D16 |
| --- | --- | --- | ---: |
| 平行光 | 自动拟合投射者 | 正交 1024² | 4 MiB |
| Spot | 强度 40，射程 10，近裁面 0.05，半角 20° / 30° | 透视 1024² | 4 MiB |
| Point | 强度 14，射程 10，近裁面 0.05 | 六面各 90°、512² | 6 MiB |
| Rect | 沿用 LTC | 无 | 0 |

混合预设共 8 个视图，占用 14 MiB 双帧深度，另有投影表和一张按需扩大的共用深度附件。点光源切为每面 1024² 后，单灯双帧深度为 24 MiB。按灯序检查设备的图像、视口和存储缓冲上限，超限时控制台提示灯号和原因，整盏灯保留无阴影直接光。不能据此保证设备实际剩余显存充足。

### 视口操作

| 操作 | 效果 |
| --- | --- |
| 左键点物体 | 选中鼠标下最近的网格，金色框角标出选中范围，Scene 和 Inspector 同步。点天空取消选择。地面也是可选物体，灯光仍从 Scene 选择 |
| **Move**（M） | 直接按住物体拖动，抓取点沿平行于画面的平面移动，松开即放置。拖动彩色箭头只沿指定的世界轴移动 |
| **Rotate**（R） | 直接拖动物体自由旋转，或拖动彩色环绕指定的世界轴旋转。中心为模型自身原点，例如 Mary 的脚下 |
| **Look** 或按住右键拖动 | 转动相机。W/S、A/D、Q/E 分别控制前后、左右、下降和上升，Shift 加速。Look 模式隐藏物体手柄，左键拖动也能转向 |

红、绿、蓝分别表示世界 X、Y、Z 轴。正对某条轴时，可拖斜向箭头调节深度。旋转环侧对相机时，沿它在画面里投影出的线段拖动。Inspector 的 Rotation (deg) 仍可输入角度，物体内部用单位四元数保存姿态。可以在[四元数旋转交互讲解](Doc/Quaternion.html)里对比世界轴和局部轴的乘法顺序。

### 命令行

```powershell
$exe = '.\build\mingw64-release\bin\SoftRender.exe'
& $exe --help
& $exe --headless --scene character --aa off --snapshot mary.ppm
& $exe --scene lights
& $exe --headless --scene lights --aa taa --snapshot lights.ppm
& $exe --headless --scene iblgrid --ibl specular --aa taa --snapshot grid.ppm
& $exe --headless --scene ltc --environment off --aa fxaa --snapshot ltc.ppm
```

| 参数 | 含义 |
| --- | --- |
| `--width`、`--height` | 内部尺寸，默认 1280×720。改变窗口大小只影响显示 |
| `--scene` | `character`、`iblgrid`、`ltc`、`lights` |
| `--environment` | 六面图目录或 `off`。默认 GraceCathedral，LTC 和 Mixed Lights 默认关闭 |
| `--ibl` | `full`、`diffuse`、`specular`、`off`。关闭 IBL 仍可显示天空 |
| `--aa` | `taa`、`fxaa`、`off` |
| `--time` | 非负有限的初始秒数，沿用原有时钟，不会自动旋转角色 |
| `--headless` | 跳过 SDL 窗口和交换链，单独使用会连续渲染 |
| `--snapshot <路径>` | 无编辑器，保存首帧 P6 RGB 后退出。可与无窗口模式组合 |

## 代码边界

1. `Application` 协调时钟、输入和编辑。编辑完成后，`World::BuildFrameInput` 按提交顺序借用场景网格。几何上传和时域历史失效分开跟踪。
2. `FrameData` 和 `LightingData` 负责矩阵、数据布局和资源版本。Vulkan 对象只出现在渲染和平台代码中。单队列、单帧在途，重用内存前等待上次提交完成。
3. `LightingData` 按灯序生成视图清单和 D16 纹素偏移。局部光由 CPU 固定投影，平行光由 `Fit.comp` 写入指定槽位。点光源按 +X、−X、+Y、−Y、+Z、−Z 选面，双线性 PCF 越界时重选面并重算透视深度。`Graphics` 用独立于主相机的绘制命令生成阴影深度图，保留两帧深度供 PCF 和 TAA 使用。阴影和主相机共用网格，均由硬件执行裁剪、三角形覆盖测试、插值和深度测试。
4. 主相机先绘制 Opaque 和 Mask，再绘制只测试深度的 Blend。片元着色器共享 PBR、LTC、IBL 和贴图采样逻辑。两次绘制沿用原始面序，实体等深时先提交的面可见。
5. `Resolve.comp` 从每个像素的透明片元链表中按深度排序，等深时后提交的面先混合。在线性空间合成实体、天空和透明片元后编码。可能超出链表容量时，程序读回 4 字节计数。若溢出，程序沿长边二分绘制区域，用相同视口重新绘制后分别合成。高重叠场景会增加同步和重绘成本。
6. TAA 或 FXAA 在整幅画面合成后运行。`Presenter` 将结果复制到 UI 纹理或显示，`Snapshot` 仅在有快照请求时读回场景像素。轮廓与 UI 均不进入场景像素。
