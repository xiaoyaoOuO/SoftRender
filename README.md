# SoftRender

一个从零开始实现的 CPU 软件光栅化渲染器（C++20 + pthread + glm + SDL2）。

## 环境要求

- Windows + [MSYS2](https://www.msys2.org/) 的 **MinGW64** 工具链（GCC 14+）
- CMake 3.21+
- glm（header-only）与 SDL2 2.0.18+
- 图片解码：`third_party/stb/stb_image.h`（v2.30，已 vendored 进仓库，**不需要额外安装**）
- 编辑器 UI：Dear ImGui（已随仓库分发，见 `third_party/imgui/README.md`）

> 第三方依赖只有 glm / SDL2 需要 `pacman` 安装；stb_image 是单头文件、随仓库一起分发，
> 离线也能构建（版本 / 来源 / sha256 见 `third_party/stb/README.md`）。

在 MSYS2 终端里安装依赖（一次性）：

```bash
pacman -S --needed mingw-w64-x86_64-gcc \
                   mingw-w64-x86_64-cmake \
                   mingw-w64-x86_64-ninja \
                   mingw-w64-x86_64-glm \
                   mingw-w64-x86_64-SDL2
```

> 注意：本仓库的预设固定使用 `C:/msys64/mingw64`。如果你的 MSYS2 安装路径不同，
> 请修改 `CMakePresets.json` 里的 `CMAKE_CXX_COMPILER` / `CMAKE_MAKE_PROGRAM`，
> 或者使用下面「手动配置」里的命令。
> 不要混用 `ucrt64` 与 `mingw64` 的工具链和库。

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

- 左侧 **Scene Objects** 列出当前场景的物体。选中物体后可在右侧编辑，也可用 **Unload Object** 将它移出场景。
- 左侧 **Assets** 递归识别 `assets/` 里的 OBJ 和具备六张天空盒 JPEG 的目录。`Refresh` 重新扫描，**Load Object** 在后台读取所选 OBJ，并将新实例放到当前相机前方。**Skybox** 同时切换画面背景及其 IBL 数据，**Off** 关闭两者。
- 右侧 **Inspector** 可调位置、欧拉角、缩放，以及 OBJ 实际引用的各组材质。拖动数值即可预览，双击数值可直接输入。手动编辑 Mary 的旋转后，她会停在指定朝向。
- 右侧 **Render Threads** 显示实际线程数和当前模式。勾选 **Auto**，或取消勾选并输入正整数，再点 **Apply Threads**。设置从下一批渲染任务起生效，仅作用于本次运行。切换失败时会显示错误和实际生效值。
- 材质支持编辑 Ka、Kd、Ks、Ke、光泽度、粗糙度和金属度。可在 **Diffuse Texture** 输入图片路径并加载或清除当前漫反射贴图。编辑内容保留在当前运行会话中。

命令行参数：

| 参数 | 说明 |
| --- | --- |
| `--width <px>` / `--height <px>` | 内部分辨率（默认 1280x720），窗口可自由拉伸缩放 |
| `--threads <N>` | 必须是正整数。省略时取逻辑处理器数与 12 中较小的值，至少为 1。1 表示主线程渲染（0 个 pthread 工作线程），大于 1 时创建 N 个工作线程，可超过 12 |
| `--environment <目录\|off>` | 指定启动环境目录，默认 `assets/cubemap/GraceCathedral`。`off` 关闭天空盒和 IBL |
| `--ibl <full\|diffuse\|specular\|off>` | 选择 IBL 分量，默认 `full`。`diffuse` 读取漫反射贴图，`specular` 读取镜面预过滤贴图和 BRDF LUT，`off` 只加载天空盒 |
| `--scene <character\|iblgrid>` | 场景类型，默认 `character`（Mary、地面与平行光）。`iblgrid` 是 IBL 演示场景：3 行 8 列金属球，从左到右粗糙度 0 → 1，背景为环境天空盒 |
| `--headless` | 使用 SDL 的 dummy 视频驱动，不弹窗（适合 CI / 无桌面环境） |
| `--snapshot <file.ppm>` | 渲染第一帧并保存为二进制 PPM（P6），然后退出 |
| `--time <seconds>` | 动画起始时刻（秒，≥0）：首帧旋转角 = 30°/s × time。用于确定性快照 |
| `--benchmark <frames>` | 无窗口预热 15 帧，再以固定 1/60 秒动画步长计时 N 帧（不能与 `--snapshot` 同用）。输出完整帧和 CPU 渲染的均值、P50、P95，以及各阶段均值 |
| `--diagnostics` | 按帧输出光栅覆盖、深度更新、可见片元、行带、获胜索引缓冲占用和材质贴图采样统计 |
| `-h`, `--help` | 帮助 |

> 快照写盘失败（例如目标目录不存在）时进程退出码为 `1`，成功为 `0`，方便 CI/脚本判定。

启动日志中的 `World: CPU render threads` 是实际线程数。显式线程数创建失败时退出，自动配置失败时回退到主线程。基准报告首行同时列出分辨率、场景、实际线程数、模型及贴图加载数量、天空盒状态和实际可用的 IBL 分量。

基准预热保持初始姿态。CPU 渲染时间从几何准备开始，到 FXAA 完成时结束。完整帧还包括事件处理和呈现。颜色初始化阶段包含天空背景的更新和拷贝。P50、P95 按排序后的最近秩取值。诊断运行会增加逐像素统计开销，测性能时省略 `--diagnostics`。

无窗口截图（可用于自动化验证）：
```powershell
.\build\mingw64-release\bin\SoftRender.exe --headless --snapshot frame.ppm
# 或
cmake --build --preset mingw64-release --target screenshot
# 生成 build/mingw64-release/screenshot.ppm
```

PPM 可以用 GIMP / Photoshop / Python(Pillow) / ffmpeg 等工具查看或转换：

```bash
python -c "from PIL import Image; Image.open('frame.ppm').save('frame.png')"
```

> **资源路径**：程序启动时会把 `assets/...` 相对路径解析成真实路径。查找顺序是
> 先在「当前工作目录」、再在「可执行文件所在目录」以及它们各自的各级祖先目录里找，
> 所以从仓库根目录、`build/mingw64-release/bin`、甚至任意其他工作目录启动都能找到
> `assets/mary/mary.obj`，不需要把资源复制到 exe 旁边。

## IBL 环境光照

环境目录的根目录存放天空盒六面 JPEG，IBL 资源分别存放在三个子目录。材质的 IBL 粗糙度来自 `.mtl` 的 `Pr`（缺省 `0`），也可以通过 `Material::SetRoughness` 调整。环境光强度默认为 `1.0`，平行光的 PCF 可见度只影响直接光。

`assets/sphere/sphere.obj` 是验证 IBL 的镜面测试球：单位球（半径 1）、朝外平滑法线、`Ka 1`、`Pr 0`，配套 `sphere.mtl` 与 `tools/make_sphere.py`（可改分段数重新生成）。材质金属度沿用默认值 `1`，所以它就是一颗纯环境反射的铬球；`Ks 0` 保证直接光高光不会干扰观察。把它作为场景主体时，`MODEL_SCALE` 用 2、`MODEL_POSITION` 的 y 用 0 就能让球心落在画面中央、直径约占画面高度的一半。

| 路径 | 内容 |
| --- | --- |
| `diffuse/irradiance.png` | 96×64 的漫反射辐照度贴图，每面 32×32 |
| `specular/prefilter_0.png` 至 `prefilter_7.png` | 八张 GGX 镜面预过滤贴图，粗糙度随编号从 0 增到 1，每面边长从 128 降到 1 |
| `brdf/lut.png` | 128×128 的 BRDF 查找贴图，红色通道存 A，绿色通道存 B，蓝色通道为 0 |

立方体贴图的六面排成 3×2，上排从左到右为 `+X -X +Y`，下排为 `-Y +Z -Z`。PNG 保存 16 位线性 RGB，运行时直接读取通道值。漫反射和镜面反射按方向进行跨面双线性采样，镜面反射再按材质粗糙度在相邻编号的贴图之间插值。BRDF LUT 横轴为 `N·V`，纵轴为粗糙度。

环境目录支持绝对路径和现有资产搜索规则。SoftRender 启动时按 `--ibl` 模式读取贴图，并在资源加载失败时继续使用可用的天空盒和 IBL 分量。镜面反射需要八张预过滤图和一张 BRDF LUT。

`--scene iblgrid` 用测试球搭了一个粗糙度展示场景：同一颗球摆成 3 行 8 列，从左到右
`Material::SetRoughness` 依次取 0、1/7、…、1，金属度固定为 1，且场景里不放任何直接光，
所以球面只由环境贴图照明——左端是清晰的镜面反射，越往右预过滤层越模糊，右端接近
方向无关的平均色。相机用 20° 长焦从远处拍摄，球心间距与画面留白按参考图的排布设置，
背景就是同一个天空盒。截图：

```powershell
.\build\mingw64-release\bin\SoftRender.exe --headless --scene iblgrid `
    --width 1920 --height 960 --threads 12 --time 0 --snapshot ibl_grid.ppm
python -c "from PIL import Image; Image.open('ibl_grid.ppm').save('ibl_grid.png')"
```

烘焙需要 Python、NumPy 和 Pillow。将 `posx.jpg`、`negx.jpg`、`posy.jpg`、`negy.jpg`、`posz.jpg`、`negz.jpg` 放在同一目录，六面尺寸须一致且为正方形。旧版 `.ibl` 或 `.bin` 资源可用原始 JPEG 重新烘焙为 PNG。

```powershell
python tools/bake_ibl.py assets/cubemap/Skybox
python tools/bake_ibl.py assets/cubemap/Skybox --check
# 烘焙后可用 --environment assets/cubemap/GraceCathedral 切换环境
python tools/bake_ibl.py assets/cubemap/GraceCathedral
```

`--check` 逐张校验 PNG 完整性和烘焙来源，任意一张贴图需要重烘时返回 1。更换天空盒源图后，请重新烘焙。

## 当前实现要点

- **屏幕显示**：`Screen` 负责 SDL2 窗口、纹理上传和 ImGui 后端。编辑器的中央视口等比显示渲染结果，命令行 PPM 快照直接读取颜色缓冲。
- **场景编辑**：`SceneEditor` 管理三栏布局、选择和控件，`AssetCatalog` 负责扫描资源，`World` 持有场景并在启动每帧的光栅化任务前应用编辑。
- **OBJ 加载**：`ObjLoader` 解析 `.obj` 的 `v` / `vt` / `vn` / `f`（支持
  `v`、`v/vt`、`v//vn`、`v/vt/vn` 四种索引形式和负索引，多边形面做扇形三角化），
  以及 `usemtl` / `mtllib` / `o` / `g`；`.mtl` 解析 `newmtl` / `Ka` / `Kd` / `Ks` /
  `Ns` / `Pr` / `map_Kd`。每个三角形同时记录一个材质下标（`triangleMaterialIndices`，与
  `triangles` 等长），材质漫反射色 `Kd` 作为顶点色。模型空间包围盒会一并算出来。
- **贴图与材质**：
  - `Texture2D`（`Include/Texture/Texture.h`）用 vendored `stb_image` 解码 PNG/JPG/…，
    统一转成 RGB8；解码后预生成完整 **mip 链**（每级 2x2 box 下采样），采样为
    **三线性过滤**（逐级双线性 + clamp + 半纹素中心 `u*w-0.5 / v*h-0.5`，相邻级按 lod
    小数部分混合），`v=0` 指向图像顶部行；无效贴图返回洋红色。
  - **LOD 由屏幕空间 UV 导数解析计算**（在光栅化阶段用透视校正属性的重心坐标导数
    求出 `du/dx`、`dv/dx` 等，取 `lod = log2(max texel/像素)`），所以贴图缩小时不再
    出现闪烁/摩尔纹；退化 UV（导数为 0）自然落在 lod 0。
  - `Material::ComputeColors` 对每个可见的带贴图片元采样一次 `map_Kd`，再分别乘以钳制到
    `[0, 1]` 的 `Kd`、`Ka`、`Ks` 和 `Ke`。没有有效贴图时直接使用这些系数。没有材质的片元使用顶点色作为基色。
  - 贴图**按材质绑定**（不是按物体）：`ObjLoader` 解析完成后只对“被三角形引用且声明了
    `map_Kd`”的材质解码贴图（同路径去重共享），加载失败会记录警告并使用材质系数。
    `assets/mary/mary.mtl` 已补回缺失的 `newmtl MC003_Kozakura_Mari` + `map_Kd`；
    围裙中央 「202」 贴片（材质 `材质`，UV 退化）不挂贴图，继续走 `Kd` 纯色路径。
  - `ObjLoader` 在解析 `vt` 时统一做一次 `v = 1 - v`（OBJ/OpenGL 的 `v` 以图像底部为
    原点），下游统一约定 `v=0` 指向图像顶部——只翻转这一次，避免上下颠倒。
- **模型物体**：`Model` 持有加载结果，`getVertices()` 把模型空间三角形乘上模型矩阵
  （平移 -> 旋转 XYZ -> 缩放，与 `Triangle` 一致）并返回世界空间顶点；`Vertex::operator*`
  用逆转置（法线矩阵）同步变换法线，因此光照在非均匀缩放下也正确。`Object` 提供
  `GetTriangleMaterial(i)`（默认 `nullptr`），`Model` 用面级材质下标查表实现。
- **场景**：默认场景加载角色 `assets/mary/mary.obj`，放在场景正中间
  （x = 0、相机前方 z = -5.2，脚底 y ≈ -1.70），并绕 Y 轴缓慢旋转（30°/s；
  配合 `--time` 可确定性复现首帧角度）。角色脚底有一块 24x24 的地面 `Plane`
  （水平、法线 +Y，只接收阴影、不参与阴影投射），地面比相机视野大，视锥外的部分
  由裁剪管线处理。直接光是一盏白色**平行光**（传播方向 (0.55, -1, -0.45)，即从左前
  上方照下来），专门用于测试 shadow map。角色模型加载失败时在控制台报错并继续渲染地面。
  加载成功时打印模型的三角形数、包围盒以及每个材质的 `map_Kd`/贴图尺寸
  摘要，便于确认资源是否加载成功。
- **光栅化管线**：模型矩阵 → 视图投影矩阵 → **6 平面视锥裁剪**（Sutherland-Hodgman，
  在齐次裁剪空间里做，w 未除，实现在 `Include/Utility/Clipper.h`）→ 扇形三角化 → 透视除法 →
  视口变换 → 按行带遍历包围盒、计算覆盖和深度、记录每像素的获胜三角形 → 为获胜像素
  插值顶点色、世界位置和法线，带贴图片元同时计算 UV 和 LOD → Blinn-Phong 光照（含 shadow
  map）→ 颜色缓冲。裁剪保证地面这种比视野大的几何不会因为“有顶点在 NDC 外就丢弃整个
  三角形”而消失；光栅化通过 `area` 的符号同时支持顺、逆时针两种绕序。
- **光照与阴影**：`ShaderPass` 负责光照与阴影。
  - Blinn-Phong：环境光 + 各光源的漫反射/镜面反射累加后钳制到 [0, 1]，避免白色材质被
    加法叠加饱和成纯白剪影。平行光没有距离衰减，点光源按 1/d 衰减；有贴图的材质参与
    环境光/漫反射的基色是 `albedo`，镜面反射仍用光源颜色。
  - **Shadow map**：每帧为每个平行光生成一张**固定 1024x1024** 的深度贴图（与窗口 / 帧缓冲
    分辨率无关，2 MiB）。光源正交视锥按**投射体**拟合：取投射体顶点水平质心的竖直轴与最大
    水平距离（绕 Y 自转严格不变），取方形框、纹素对齐（texel snapping）、外扩 14 个纹素
    （2R+4，R 为 PCF 半径）；
    纯接收者（`Object::CastsShadow()` 为 false 的地面）不进入深度通道。深度存“沿光线传播
    方向的世界距离”并**量化成 uint16**（`0xFFFF` = 空纹素），深度通道用扫描线填充（每行只算
    两条活跃边的 x 范围，行内深度用增量加法）。采样是 **8 tap Vogel 盘 + 16 种预旋转核**
    （每个像素按纹素坐标挑一个旋转，避免条带），法线偏移 + 以纹素为单位的深度偏移来抑制
    acne / peter-pan；查询侧用仿射系数（不做矩阵乘法）+ 两级边界提前返回，自阴影区域还有
    一个 1-tap 快速路径。最后只把可见度乘到漫反射与镜面反射上（环境光不受阴影影响）。
    点光/聚光需要 cube shadow map，尚未实现。
- **CPU 并行**：pthread 常驻线程池负责变换、裁剪、主光栅化、光照和 FXAA。
  每条行带由一个任务处理，按提交顺序做深度测试。等深度时由先提交的面胜出。
  主线程完成阴影贴图生成和 SDL 操作。
- **抗锯齿与后处理**：
  - `FillIsolatedBackgroundHoles()`：模型由多个分离壳体拼成，接缝处可能留下 1px
    未被覆盖的像素（背景漏出 → 黑点/黑虚线）；对“自身无片元、四邻域都有片元”的
    像素用四邻域颜色平均补上。
  - `ApplyAntiAliasing()`：简化版 FXAA，按亮度二阶差分判断边缘方向，沿边缘做
    1-2-3-2-1 加权平均并按对比强度混合（只扫描模型包围盒附近），显著减轻轮廓
    锯齿与旋转时的边缘“爬行”。
- **帧率显示**：窗口标题栏在程序名右侧显示实时帧率，形如
  `SoftRender | FPS 23.0  43.5 ms`（0.5s 滑动窗口统计）；每完成一个统计窗口才用
  `SDL_SetWindowTitle` 更新一次，标题文本不变时不重复调用 SDL。统计数据只进标题栏，
  不写进 CPU 颜色缓冲，所以 `--snapshot` 的 PPM 不受影响，画面里也不再有任何 HUD 叠加。
- **调试开关**：`--time` 设置确定性首帧时刻，`--benchmark <N>` 预热后统计帧耗时，`--diagnostics` 输出逐帧计数。

## 已知限制 / 下一步

- **过滤**：已实现 mip 链 + 三线性，但没有各向异性过滤——裙摆/蕾丝等细长条带在
  掠射角下仍可能有轻微拉花；再加各向异性是可选的下一步。
- **抗锯齿**：用的是后处理（简化 FXAA），不是 MSAA/SSAA；边缘会略微变软，
  但成本只有约 3 ms/帧。需要更高质量可以替换为 2x/4x MSAA（渲染器结构需调整）。
- **色彩空间**：`Texture2D::Sample` 返回 sRGB 显示值，不做 sRGB→线性转换，与现有
  `Kd`/光照/背景“全链路无 gamma”保持一致（贴图会比原图略暗，属预期）；正确的线性化 +
  输出编码是独立课题。
- **贴图格式**：统一解码为 RGB8（丢弃 alpha），暂不支持透明/镂空、`map_Ks` / `map_Bump` /
  法线贴图、`repeat` 寻址（本资产 UV 全在 [0,1]，clamp 足够）。
- **阴影**：目前只支持**平行光**的 shadow map；点光/聚光需要 cube shadow map（6 张深度
  图）尚未实现。阴影贴图固定 1024x1024（与分辨率解耦）、按投射体拟合，纹素约 3.9 mm；
  PCF 是固定半径 5 纹素的 8 tap Vogel 核，没有软阴影（PCSS/VSM）、接触硬化或级联（CSM），
  自阴影区域的 1-tap 快速路径也让接触阴影偏硬。紧拟合后深度通道的三角形/行开销随纹素变小
  而上升。地面是纯接收者
  （`Plane::CastsShadow()` 返回 false）——如果以后有位于地面以下的物体需要被地面遮挡，
  要把这个开关改回 true。
- **跑车资产**：本阶段已把跑车从场景移除（`assets/82-koenigsegg-agera/` 文件仍保留，
  但不再加载）；该资产本来也缺 `.mtl` 与贴图。
- 尚未实现：背面剔除、摄像机交互控制、多材质批次合并。
- mary 模型的 mtl 里两个材质同名（Blender 导出问题），同名材质按「后定义覆盖」处理；
  obj 里被引用但 mtl 中不存在的材质会合成默认白色材质。`Color::ToVertexColor` 的
  归一化缺陷已修（Kd 以 [0,1] 存入顶点色），因此围裙「202」现在显示为蓝色。
  模型里还有约 1500 个三角形 UV 面积小于 1 个纹素（Blender 导出瑕疵），它们会采样到
  贴图上相近的像素，属于资产问题，渲染器只能尽量让结果稳定（mip 后基本不可见）。
- 性能：用 `--width 1920 --height 1080 --time 0 --benchmark 90` 在同一场景上对比阶段耗时、完整帧和 CPU 渲染的均值及 P95。
  通过 `--threads` 切换工作线程数以比较效果。开销主要随屏幕覆盖像素数增长。
- `SDL2.dll` 会随构建自动复制；若手动移动 exe，请把它一起带走。
