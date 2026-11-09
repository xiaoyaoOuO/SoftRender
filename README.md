# SoftRender

一个从零开始实现的 CPU 软件光栅化渲染器（C++20 + glm + SDL2）。

当前阶段的目标：**把光栅化结果真正显示到屏幕上**，并在 `World` 里放一个三角形验证整条管线。

```
应用程序
  └── World        场景、相机、渲染循环（逐帧：变换 -> 光栅化 -> 显示）
        ├── Camera      视图矩阵 / 透视投影矩阵
        ├── Object      可渲染物体基类（Triangle 在这里实现）
        ├── Rasterizer  CPU 光栅化：视口变换、重心坐标、深度测试、颜色插值
        └── Screen      SDL2 窗口 + 纹理上传 + 逐帧呈现（唯一的平台层代码）
```

## 目录结构

```
Include/
  World.h                 场景与渲染循环
  Camera/Camera.h         相机（位置 / 旋转 / FOV / 宽高比 / 近远平面）
  Objects/Object.h        物体基类（模型变换、顶点获取）
  Objects/Triangle.h      三角形图元
  Rasterizer/Rasterizer.h 光栅化器（颜色缓冲 + 深度缓冲）
  Screen/Screen.h         屏幕/窗口接口（SDL2 实现）
  Vertex/Vertex.h         顶点（位置 / 法线 / UV / 颜色）
Src/                      对应的实现
CMakeLists.txt            构建脚本
CMakePresets.json         MSYS2 MinGW64 预设（Ninja + Release/Debug）
```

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

## 当前实现要点

- **屏幕显示**：`Screen` 负责 SDL2 的窗口、渲染器和流式纹理；`Rasterizer` 只产出
  `std::vector<glm::vec4>` 颜色缓冲，`Screen::Present` 把它转成 ARGB8888 上传显示。
  窗口缩放使用 `SDL_RenderSetLogicalSize`，保持画面比例（黑边填充）。
- **测试三角形**：`World` 场景里有一个 RGB 渐变三角形（红/绿/蓝三个顶点颜色），
  放在相机前方 `z = -3` 处，绕 Y 轴旋转，用来验证模型/视图/投影变换、
  重心坐标插值、深度测试和屏幕输出。
- **渲染管线**：模型矩阵（物体局部顶点）→ 视图投影矩阵（相机）→ 透视除法 →
  视口变换 → 包围盒遍历 + 边函数重心坐标 → 深度测试 + 颜色插值 → 颜色缓冲。
- **背面/绕序**：光栅化通过 `area` 的符号同时支持顺、逆时针两种绕序。

## 已知限制 / 下一步

- 裁剪：目前只完整保留三个顶点都位于 NDC 立方体内的三角形，跨视锥的三角形会被丢弃，
  后续可以补上视锥体裁剪（6 个裁剪平面 / Sutherland-Hodgman）。
- 插值：颜色/深度使用屏幕空间线性插值，尚未做透视校正插值（1/w 插值）。
- 尚未实现：纹理采样、光照、背面剔除、MSAA、摄像机交互控制。
- `SDL2.dll` 会随构建自动复制；若手动移动 exe，请把它一起带走。
