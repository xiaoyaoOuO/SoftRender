# SoftRender

> 当前分支已切换到 Vulkan Compute。请使用 [Windows 构建与运行说明](VULKAN.md)、[Android 工程说明](Platform/Android/README.md) 和 [验证记录](validation/Vulkan.md)。下方保留前期原型的说明，其中线程设置只适用于旧版。

一个从零开始实现的 CPU 软件光栅化渲染器（C++20 + pthread + glm + SDL2）。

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

- 左侧 **Scene Objects** 列出当前场景的物体。选中物体后可在右侧编辑，也可用 **Unload Object** 将它移出场景。
- 左侧 **Assets** 递归识别 `assets/` 里的 OBJ 和具备六张天空盒 JPEG 的目录。`Refresh` 重新扫描，**Load Object** 在后台读取所选 OBJ，并将新实例放到当前相机前方。**Skybox** 同时切换画面背景及其 IBL 数据，**Off** 关闭两者。
- 右侧 **Inspector** 可调位置、欧拉角、缩放，以及 OBJ 实际引用的各组材质。拖动数值即可预览，双击数值可直接输入。手动编辑 Mary 的旋转后，她会停在指定朝向。
- 右侧 **Render Threads** 显示实际线程数和当前模式。勾选 **Auto**，或取消勾选并输入正整数，再点 **Apply Threads**。设置从下一批渲染任务起生效，仅作用于本次运行。切换失败时会显示错误和实际生效值。
- 材质支持编辑 Ka、Kd、Ks、Ke、光泽度、粗糙度和金属度。可在 **Diffuse Texture** 输入图片路径并加载或清除当前漫反射贴图。编辑内容保留在当前运行会话中。

