# SoftRender · Vulkan 硬件光栅化

迁移开发分支为 `codex/vulkan-mobile`，基于 `main` 的 `2c3ca78e8763caa72512a96a2ed9b88c1d9b8ffa`。本地归档分支 `codex/archive-cpu` 指向该提交。旧版工作区已有的 CMake 修改与 README 草稿不属于归档提交。当前构建没有 CPU 渲染目标、线程池或后端切换入口。

Windows 已构建和运行。[Android arm64 工程与输入说明](Platform/Android/README.md) 已接入同一套 C++ 和着色器，APK 构建和真机验证尚未完成。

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
- 8×8 线程计算工作组。描述符集有 16 个存储缓冲和 4 个组合图像采样器。网格缓冲只对顶点阶段可见，计算阶段需要 15 个存储缓冲、4 个采样器和 4 个采样图像槽，共 19 个资源。透明片元链表需要 `fragmentStoresAndAtomics`。
- 主相机需要 D32_SFLOAT 深度附件和两张可采样颜色附件，格式为 R32G32B32A32_UINT 和 R16G16B16A16_SFLOAT。反射阴影图使用两张 R16G16B16A16_SFLOAT。平行光、聚光灯和点光源的深度图使用可复制到缓冲的 D16_UNORM。选设备时检查格式、附件数和着色器资源上限，分配时再检查分辨率与单缓冲范围。

## 主相机延迟渲染

1. `Raster/Opaque.frag` 先用 UV 导数选择贴图层级，并按 Mask 阈值丢弃片元。硬件深度测试保留可见表面。透明物体沿用该深度，只在 `Blend.frag` 中调用共享的前向光照并写入链表。
2. `Lighting/Deferred.comp` 每帧全屏调度一次。表面号为零时跳过光照。其余像素按像素中心、翻转后的 Y、NDC 深度和当前帧含抖动的逆视投影矩阵重建世界位置。按材质号读取粗糙度、金属度和颜色系数，与 Blend 共用 `Shade.glsl` 的直接光、阴影、LTC、IBL 和自发光。
3. 关闭 GI 时直接进入合成。RSM 在主光照阶段积分，SSDO 在主光照后独立采样和滤波。`Resolve.comp` 先完成 GI，再合成天空和透明层，最后交给 AA。要复现旧的不透明前向路径可单独检出 `494e4e9`，两版使用相同命令行参数。

| 存储位置 | 内容 | 每像素字节 |
| --- | --- | ---: |
| 表面附件，RGBA32_UINT | 表面号、材质号、NDC 深度的浮点位模式、世界法线 XY 的两个 SNORM16 分量 | 16 |
| 采样色附件，RGBA16F | 线性 RGB 纹素与世界法线 Z。材质号为 0 时 RGB 为插值顶点色 | 8 |
| 独立深度附件，D32 | 实体遮挡和透明深度测试 | 4 |
| Scene 缓冲 | 线性 RGB32、低 8 位阴影变化与高 24 位开方编码的漫反射率。合成后原位覆盖成 AA 的 Pixel | 16 |
| GiSources 缓冲 | RSM 的入射量或 SSDO 的直接漫反射与自发光之和，另存引导法线和有效位。SSDO 另存漫反射 IBL | 关闭 0，RSM 8，SSDO 16 |

两张颜色附件合计 24 字节每像素，720p 为 21.09 MiB，1080p 为 47.46 MiB。按每帧写一次、完整读取一次和每秒 60 帧估算，两张附件的原始数据流量分别约为 2.65 和 5.97 GB/s。此估算不计缓存、压缩、过度绘制、GI 邻域访问及其他资源。移动端分块存储和实际带宽仍需实测。

采样色在光照时分别乘 Kd、Ka、Ke，因此 Kd 为黑时仍可显示发光纹理。GI 的邻域读取只访问表面附件和独立的 GI 数据，不读取邻居正在被覆盖的 Scene。图形通道结束时把 G-Buffer 和 RSM 颜色附件转为计算可读，阴影深度复制对 Blend 和延迟光照均可见。主光照、SSDO 采样、滤波、合成和 AA 之间通过计算屏障同步。

## 资源与许可

`assets/` 大部分由 Git 忽略。新检出需按[本机输入清单](validation/assets.sha256)恢复要使用的文件，清单记录校验值，不包含模型和图片。默认 Character 需要 Mary 的 OBJ、MTL 和颜色贴图，球阵和 LTC 需要 Sphere 的 OBJ 与 MTL。额外模型可在 Assets 中加载。三份完整环境为 GraceCathedral、Indoor、Skybox。CornellBox 只有天空，PureSky 的 HDR 不作为六面图加载。

- 教堂预设使用 `assets/cathedral/cathedral.obj`、同目录的 `cathedral.mtl` 和六张 PNG 贴图。
- Sponza 预设使用 `assets/sponza (1)/sponza.obj`、同目录的 `sponza.mtl` 和 12 张颜色贴图。20 个材质中有 19 个引用贴图。模型署名见同目录的 `copyright.txt`。预设启用 UV 重复平铺，将粗糙度设为 0.72，用 Kd 接收漫反射 IBL。原始资产保持不变。
- 资源从当前目录、注册的程序目录及上级目录查找。缺 Mary 会保留地面和太阳，缺环境分量会记录警告。
- 模型、图片和烘焙数据沿用本地输入，未核实对外分发许可。代码和数据表的许可见 [ImGui](third_party/imgui/LICENSE.txt)、[stb](third_party/stb/LICENSE)、[LTC](third_party/ltc/LICENSE)。打包时保留 SDL2 与 GLM 上游许可，桌面构建在程序旁复制 `LTC-LICENSE.txt`。
- 离线工具保留在 `tools/`。检查环境可用 `python tools/bake_ibl.py --check assets/cubemap/GraceCathedral`。球模型与 LTC 表不需要在应用启动时生成。

## 操作与输出

在 Scene 切换预设、选择物体或灯光。在 Assets 刷新、异步载入 OBJ 或切换天空。在 Inspector 编辑变换、材质、灯光、轮廓和抗锯齿。会话结束后不保存编辑。

### 局部光与阴影

在 **Scene → Preset → Mixed Lights** 查看 Mary 和地面的混合照明。左侧为暖红聚光灯，右侧为蓝色点光源，另有白色平行光和 LTC 矩形灯。默认关闭环境。想单独观察某盏灯，可在 Scene 的 Lights 列表逐盏选中，把其他灯的 **Enabled** 关掉。

- 用 **+ Light** 添加 Directional、Spot、Point 或 Rect。局部灯以镜头前方最近物体原点的轴向深度估算观察目标，无前方物体时使用 5 个单位。Spot 默认对准目标。添加后自动选中，用 **Remove Light** 删除。
- 在 **Inspector** 调节线性颜色、强度和位置。**Enabled** 关闭整盏灯，**Shadows** 只关闭它自己的遮挡。**Show light outlines** 显示所选局部灯的范围以及矩形灯轮廓。聚光灯内锥为青色、外锥为金色。辅助线不参与场景绘制和快照。
- **Range** 同时控制球形光照截止和透视远裁面。距离权重为 `max(1 − (d / Range)⁴, 0) / max(d², 0.0001)`，灯心处跳过贡献。Spot 的 **Direction** 指向光照传播方向，按内外半角的余弦做平滑过渡。角度以度输入，要求 `0 ≤ inner < outer < 90`。
- **Shadow near** 只影响投影，必须大于 0 且小于射程。近裁面之前的遮挡可能遗漏。局部灯可选 512 或 1024，点光源按每面设置。固定灯位、方向、外锥、射程和近裁面后，镜头移动、TAA 抖动或物体增删均不改变局部灯投影。深度仍逐帧重绘。

| 灯型 | 默认参数 | 阴影视图 | 双帧 D16 |
| --- | --- | --- | ---: |
| 平行光 | 中心 (0, 0, −5.2)，半宽 2.1，深度偏移 [−4, 4] | 正交 1024² | 4 MiB |
| Spot | 强度 40，射程 10，近裁面 0.05，半角 20° / 30° | 透视 1024² | 4 MiB |
| Point | 强度 14，射程 10，近裁面 0.05 | 六面各 90°、512² | 6 MiB |
| Rect | 沿用 LTC | 无 | 0 |

混合预设共 8 个视图，占用 14 MiB 双帧深度，另有投影表和一张按需扩大的共用深度附件。点光源切为每面 1024² 后，单灯双帧深度为 24 MiB。按灯序检查设备的图像、视口和存储缓冲上限，超限时控制台提示灯号和原因，整盏灯保留无阴影直接光。不能据此保证设备实际剩余显存充足。

### 平行光固定阴影范围

选中 **Directional Light**，在 **Inspector → Fixed shadow bounds** 勾选 **Show shadow bounds**。青色为近平面，金色为远平面。模型和接收影子的地面都要落入框内。框外仍有直接光，靠近边缘时会为 PCF 采样留出少量空白。

- **Shadow center** 设置世界空间参考点。**Ortho half size** 为正交投影的半宽和半高。**Near offset** 与 **Far offset** 是从参考点沿光线传播方向量出的有符号距离。改变光向会绕参考点转动阴影盒。
- **Shadow size** 可选 512、1024 或 2048。默认宽度 4.2，1024 分辨率时每个纹素约覆盖 0.0041 个世界单位。相同分辨率下扩大范围会降低细节。添加灯光、增删模型和移动镜头均不会自动调整范围。
- 静态场景复用平行光深度和所选光源的 RSM。TAA 的两个直接阴影槽各自首次使用时绘制一次。灯表、RSM 来源、网格、模型变换、投影开关或材质等改变时会更新。只移动相机或改变 TAA 抖动不需要重绘。局部光的直接阴影仍逐帧绘制。

### RSM 全局光照

在 **Scene → Preset → Sponza** 打开中庭。用 `--scene sponza` 启动时默认开启 RSM。编辑器从 GI 关闭的场景切入时也会开启 RSM，已选 SSDO 则保留。中庭使用 Skybox 和 8% 强度的 IBL。

在 **Inspector → IBL intensity** 用 0 到 4 的对数滑杆调整漫反射和镜面环境光，也可按住 Ctrl 点击滑杆输入非负数。调到 0 仍保留天空、直射光和 GI 反弹，SSDO 的 **RGB visibility** 会自动切回 **Composite**。**Reset** 恢复当前场景的默认强度，切换预设也会使用新预设的默认值。没有可用的 IBL 数据时滑杆置灰。

1. 保持相机不动，在 **Inspector → GI** 切换 **Off** 与 **RSM**。地面光斑和右侧柱身受到暖色直射光，观察两侧拱腹和柱脚暗面被反弹光照亮的程度。
2. 选 **GI preview → Indirect only**，在 **RSM source** 切换 **Spot Light** 与 **Directional Light**，对比地面反射的暖光和左侧柱列附近的冷光。切回 **Composite**，两盏灯的直接光仍保留。
3. 想单测聚光灯时，关闭平行光的 **Enabled**。选中聚光灯改变位置、方向、内外半角和射程，观察反弹范围。镜头转向拱顶，让地面光斑离开屏幕，可与 SSDO 对照。

在 **Scene → Preset → Cathedral** 进入教堂，保持初始机位和平行光阴影不变。在 **Inspector → GI** 先选 **Off** 看左侧柱身上的直射光，再切到 **RSM** 看右侧柱列、拱顶和中间过道的暗部。用 **GI preview → Indirect only** 单独检查反弹光。用 `--environment off` 启动可排除环境光。

教堂预设将 IBL 强度设为默认值的 15%。仅在这个预设中，彩窗材质 Sapphire 和 Rosace 使用 Blend，石窗棂仍投影。阳光可穿过玻璃，投影没有彩色滤光效果。原始 OBJ 和 MTL 保持不变。

选择 **Character**，关掉环境光，在 **Inspector → GI** 切换 **Off**（默认）和 **RSM**。观察角色下巴、袖口和裙摆下方来自地面的补光，再看脚边地面上来自蓝色衣物的染色。**Mixed Lights** 中可保留红蓝局部灯作对照。

- 每帧只计算一盏灯的一次漫反射。**Auto** 按灯表顺序选择第一盏启用、有效且有正辐射贡献的平行光或聚光灯。指定光源后关闭它，反弹消失。删除指定光源或切换预设时回到 Auto。没有可用光源时合成与 Off 相同，Indirect only 为黑色。Point、LTC、IBL、自发光和镜面项不参与 RSM 反弹。
- **Shadows** 只控制直接阴影。需要更新时，在直接阴影之后独立绘制 512² 的反射阴影图，包含离屏表面和不投射直接阴影的地面。投影槽为 `2 × viewStride`，位于两帧直接阴影视图之后。两张 RGBA16F 分别保存漫反射通量密度与深度、世界法线与命中标记。
- 平行光沿用正交阴影盒，各面向外扩展一个采样半径。聚光灯沿用灯位、方向、外锥半角、Shadow near 和 Range 构成的透视投影，按直接光的距离衰减与光锥过渡计算通量。记录线性轴向深度，沿纹素中心射线重建反射点。将采样面积乘以反射点与采样平面的深度比平方，再计入离轴余弦。光锥外的表面仍可能收到间接光。
- Opaque 和通过裁剪的 Mask 在半径 3.5 的光空间圆盘内取 32 个样本。相邻像素交错使用 25 组序列。合成时按物体编号、深度和法线做 5×5 滤波，再乘中心像素的漫反射率。纯金属能挡光，漫反射贡献为零。Blend 只参与原有透明合成，溢出重绘时实体多画两像素边界供滤波使用。
- 只测试光源到反射面的遮挡。反射面和接收面之间有隔板时仍会漏光。过大的投影范围也会降低反射图对小物体的采样精度。

### SSDO 全局光照

在 **Inspector → GI** 选择 **SSDO**，靠近受光柱脚观察石板和长椅。切换到 **RSM** 时可以保留 **GI preview → Indirect only**。两种算法每帧只执行一种，切换算法或预览会清空 TAA 历史，相机、灯光、模型和抗锯齿设置保持不变。

- **Composite** 保留原来的直接光、镜面 IBL 和自发光，用逐通道可见率衰减漫反射 IBL，再加一次漫反射。**RGB visibility** 单独显示可见率，白色表示无遮挡。需要天空和漫反射 IBL，条件不满足或切到 RSM 时回到合成。关闭环境光仍可看反弹。
- 延迟光照为 Opaque 和通过裁剪的 Mask 输出直接漫反射及自发光。平行光、点光、聚光和 LTC 面光沿用各自的可见性，高光、IBL 和历史反弹不参与。纯金属可以遮挡，漫反射率为零。Blend 在 GI 之后、抗锯齿之前按原透明链表合成。
- 每个 2×2 块选最近有效表面，按余弦分布投影 16 个固定样本。半径 1.25、厚度上限 0.65、深度偏移 0.005，单位均为世界单位。相同的命中同时用于环境遮蔽与反弹。用未卷积的天空按方向取样，按 sRGB 表解码到线性空间。反弹按所有样本数取平均。
- 5×5 半分辨率滤波和 3×3 全分辨率上采样均检查物体编号、深度与法线，最后乘接收面的漫反射率。透明链表溢出时，所有分区复用首次全屏绘制的 SSDO 结果。屏幕边缘逐渐淡出，画面外或被前景挡住的亮面无法持续供光。低采样数下纯反弹视图可见噪声。
- 漫反射 IBL 以三个半精度分量写入 GiSources 后半段。半分辨率缓冲按宽高分别向上取整，原始和滤波结果各占每点 24 字节，离开 SSDO 后缩为占位缓冲。720p 下两份结果共 10.55 MiB，另计 GiSources 的 14.06 MiB。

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
& $exe --scene character --environment off --gi on
& $exe --scene sponza
& $exe --scene sponza --ibl-intensity 0
& $exe --scene sponza --gi off
& $exe --headless --scene sponza --aa off --gi indirect --snapshot sponza-spot.ppm
& $exe --scene cathedral --gi off
& $exe --scene cathedral --gi on --gi-method ssdo
& $exe --headless --scene cathedral --aa off --gi indirect --gi-method ssdo --ssdo-samples 32 --snapshot ssdo.ppm
& $exe --headless --scene cathedral --aa off --gi visibility --gi-method ssdo --snapshot visibility.ppm
& $exe --headless --scene character --environment off --aa off --gi indirect --snapshot bounce.ppm
& $exe --scene lights --gi on
& $exe --scene lights
& $exe --headless --scene lights --aa taa --snapshot lights.ppm
& $exe --headless --scene iblgrid --ibl specular --aa taa --snapshot grid.ppm
& $exe --headless --scene ltc --environment off --aa fxaa --snapshot ltc.ppm
```

| 参数 | 含义 |
| --- | --- |
| `--width`、`--height` | 内部尺寸，默认 1280×720。改变窗口大小只影响显示 |
| `--scene` | `character`、`cathedral`、`sponza`、`iblgrid`、`ltc`、`lights` |
| `--environment` | 六面图目录或 `off`。Sponza 默认 Skybox，LTC 和 Mixed Lights 默认关闭，其余默认 GraceCathedral |
| `--ibl` | `full`、`diffuse`、`specular`、`off`。关闭 IBL 仍可显示天空 |
| `--ibl-intensity` | 环境光强度倍数，非负浮点数。Sponza 默认 0.08，Cathedral 默认 0.15，其余默认 1。不会启用已关闭的 IBL |
| `--gi` | `off`、`on`（合成）、`indirect`（仅反弹）、`visibility`（SSDO 的 RGB 可见率）。Sponza 默认 on，其余默认 off |
| `--gi-method` | `rsm`（默认）、`ssdo`。单独指定算法不会开启 GI |
| `--ssdo-samples` | `8`、`16`（默认）、`32` |
| `--aa` | `taa`、`fxaa`、`off` |
| `--time` | 非负有限的初始秒数，沿用原有时钟，不会自动旋转角色 |
| `--headless` | 跳过 SDL 窗口和交换链，单独使用会连续渲染 |
| `--snapshot <路径>` | 无编辑器，保存首帧 P6 RGB 后退出。可与无窗口模式组合 |

## 代码边界

1. `Application` 协调时钟、输入和编辑。编辑完成后，`World::BuildFrameInput` 按提交顺序借用场景网格。几何上传和时域历史失效分开跟踪。
2. `FrameData` 和 `LightingData` 负责矩阵、数据布局和资源版本。Vulkan 对象只出现在渲染和平台代码中。单队列、单帧在途，重用内存前等待上次提交完成。
3. `LightingData` 按灯序生成视图清单和 D16 纹素偏移。CPU 直接根据灯光参数构造固定的正交或透视投影，计算范围不访问网格。点光源按 +X、−X、+Y、−Y、+Z、−Z 选面，双线性 PCF 越界时重选面并重算透视深度。`Graphics` 用独立于主相机的绘制命令生成阴影深度图，保留两帧深度供 PCF 和 TAA 使用。阴影和主相机共用网格，均由硬件执行裁剪、三角形覆盖测试、插值和深度测试。
4. 主相机先绘制 Opaque 和 Mask，再绘制只测试深度的 Blend。实体只写 G-Buffer，Blend 在片元阶段完成光照。两次绘制沿用原始面序，实体等深时先提交的面可见。
5. `Deferred.comp` 完成实体光照，按设置执行 GI。`Resolve.comp` 从每个像素的透明片元链表中按深度排序，等深时后提交的面先混合。在线性空间合成实体、天空和透明片元后编码。可能超出链表容量时，程序读回 4 字节计数。若溢出，程序沿长边二分绘制区域，用相同视口重新绘制几何和透明链表后分别合成。各分区复用主光照、RSM 积分和 SSDO 结果。高重叠场景会增加同步和重绘成本。
6. TAA 或 FXAA 在整幅画面合成后运行。`Presenter` 将结果复制到 UI 纹理或显示，`Snapshot` 仅在有快照请求时读回场景像素。轮廓与 UI 均不进入场景像素。
