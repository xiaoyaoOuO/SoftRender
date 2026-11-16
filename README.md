# SoftRender

一个从零开始实现的 CPU 软件光栅化渲染器（C++20 + glm + SDL2）。

## 环境要求

- Windows + [MSYS2](https://www.msys2.org/) 的 **MinGW64** 工具链（GCC 14+）
- CMake 3.21+
- glm（header-only）与 SDL2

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
# 打开窗口实时显示（关闭窗口或按 ESC 退出）
.\build\mingw64-release\bin\SoftRender.exe

# 或者使用 CMake 的便捷目标
cmake --build --preset mingw64-release --target run
```

命令行参数：

| 参数 | 说明 |
| --- | --- |
| `--width <px>` / `--height <px>` | 内部分辨率（默认 1280x720），窗口可自由拉伸缩放 |
| `--headless` | 使用 SDL 的 dummy 视频驱动，不弹窗（适合 CI / 无桌面环境） |
| `--snapshot <file.ppm>` | 渲染第一帧并保存为二进制 PPM（P6），然后退出 |
| `-h`, `--help` | 帮助 |

> 快照写盘失败（例如目标目录不存在）时进程退出码为 `1`，成功为 `0`，方便 CI/脚本判定。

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

## 当前实现要点

- **屏幕显示**：`Screen` 负责 SDL2 的窗口、渲染器和流式纹理；`Rasterizer` 只产出
  `std::vector<glm::vec4>` 颜色缓冲，`Screen::Present` 把它转成 ARGB8888 上传显示。
  窗口缩放使用 `SDL_RenderSetLogicalSize`，保持画面比例（黑边填充）。
- **OBJ 加载**：`ObjLoader` 解析 `.obj` 的 `v` / `vt` / `vn` / `f`（支持
  `v`、`v/vt`、`v//vn`、`v/vt/vn` 四种索引形式和负索引，多边形面做扇形三角化），
  以及 `usemtl` / `mtllib` / `o`；`.mtl` 解析 `newmtl` / `Ka` / `Kd` / `Ks` / `Ns` /
  `map_Kd`。材质漫反射色 `Kd` 直接作为顶点颜色。模型空间包围盒会一并算出来。
- **模型物体**：`Model` 持有加载结果，`getVertices()` 把模型空间三角形乘上模型矩阵
  （平移 -> 旋转 XYZ -> 缩放，与 `Triangle` 一致）并返回世界空间顶点；`Vertex::operator*`
  用逆转置（法线矩阵）同步变换法线，因此光照在非均匀缩放下也正确。
- **场景**：`World::BuildScene` 加载 `assets/mary/mary.obj`，摆到相机前方并绕 Y 轴缓慢
  旋转；配一盏主光（右上前方）和一盏冷色补光。加载失败时回退到彩色测试三角形并在
  控制台报错。
- **光栅化管线**：模型矩阵 → 视图投影矩阵 → 透视除法 → 视口变换 → 包围盒遍历 +
  边函数重心坐标 → 深度测试 → 颜色/法线插值（法线用 1/w 透视校正）→ 片段 →
  Blinn-Phong 光照 → 颜色缓冲。光栅化通过 `area` 的符号同时支持顺、逆时针两种绕序。
- **光照**：`Rasterizer::HandleLight` 用乘性 Blinn-Phong：环境光 + 各点光源的
  漫反射/镜面反射累加后钳制到 [0, 1]，避免白色材质被加法叠加饱和成纯白剪影。

## 已知限制 / 下一步

- **纹理采样还没有实现**：`ObjLoader` 会解析 `map_Kd` 并保留路径，但光栅化器只使用
  材质漫反射色，没有 UV 采样。另外 `assets/mary/mary.mtl` 本身**没有 `map_Kd` 行**
  （Blender 导出时丢了贴图引用），所以目前 mary 显示为素模；`MC003_Kozakura_Mari.png`
  的文件名和 obj 里第一个 `usemtl MC003_Kozakura_Mari` 同名，下一步可以在金属性里
  接上这张图并实现纹理采样。
- 裁剪：目前只完整保留三个顶点都位于 NDC 立方体内的三角形，跨视锥的三角形会被丢弃，
  后续可以补上视锥体裁剪（6 个裁剪平面 / Sutherland-Hodgman）。
- 尚未实现：纹理、背面剔除、MSAA、摄像机交互控制、多材质批次合并。
- mary 模型的 mtl 里两个材质同名（Blender 导出问题），同名材质按「后定义覆盖」处理；
  obj 第一个 `usemtl MC003_Kozakura_Mari` 在 mtl 中不存在，这类缺失材质回退为白色。
- `SDL2.dll` 会随构建自动复制；若手动移动 exe，请把它一起带走。
