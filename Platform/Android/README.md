# Android arm64 构建

本目录是单模块 Gradle 工程。SDLActivity 从同一份 SDL2 源码构建 Java 入口和原生库，加载 `libSDL2.so`、`libmain.so`。两端共用仓库根目录的 CMake 目标、场景数据、ImGui、图形管线和计算着色器。

## 构建准备

- 使用 JDK 17、Gradle 8.9 和 Android Gradle Plugin 8.7.3。设置 `ANDROID_HOME` 或在此目录的 `local.properties` 指定 `sdk.dir`。
- 通过 Android SDK Manager 准备 SDK Platform 35、Build Tools、NDK 28.2.13676358、CMake 3.22.1 和 Platform Tools。主机需要能运行 `glslc`，CMake 会搜索 NDK 的 `shader-tools`、Vulkan SDK 和 PATH。
- 将 [SDL 2.30.9 源码](https://www.libsdl.org/release/SDL2-2.30.9.tar.gz) 与 [GLM 1.0.1 源码](https://github.com/g-truc/glm/releases/tag/1.0.1) 分别解压到此目录下的 `deps/SDL2-2.30.9`、`deps/glm-1.0.1`。前者根目录包含 `android-project`，后者包含 `glm/glm.hpp`。也可通过 `-PsdlDir=...`、`-PglmDir=...` 指向已有源码目录。
- 从仓库根目录准备现有 `assets/`。三预设需要 Mary、Sphere 的 OBJ、MTL、引用贴图以及 GraceCathedral 的六面 JPEG 和对应的 IBL 数据。Git 未跟踪全部资产，打包前须自行备齐并确认其使用许可。

在本目录运行以下命令。

```powershell
gradle assembleDebug
Get-ChildItem build/outputs/apk/debug/*.apk
```

调试 APK 面向 Android 9 起的 arm64-v8a 设备。设备需支持 Vulkan 1.1、同一队列上的 Graphics/Compute/Present、`fragmentStoresAndAtomics` 和两张颜色附件、计算阶段至少 15 个存储缓冲和 4 个组合图像采样器，描述符集至少容纳 16 个存储缓冲。颜色与深度附件要求见 [Vulkan 设备要求](../../VULKAN.md#设备要求)。构建成功后还需在目标设备上检查 Vulkan 能力和实际显存占用。

## 包内容与输入

- SPIR-V 随原生库编译。Gradle 的 `packRuntime` 将项目资产和第三方许可打包到 APK，按相对路径排序并生成内容摘要。首次启动或资源版本变化时，程序在应用私有目录下准备 `SoftRenderBundle/assets/`，继续使用原有的目录扫描、OBJ、MTL 和贴图路径规则。需为解包保留足够空间。
- 在场景列表点选对象或灯，拖动控件编辑数值，在面板空白区域滑动或拖动滚动条。路径输入框会请求系统软键盘。视口选 Move 可点选、拖放物体，选 Rotate 可拖动物体或旋转环，选 Look 后拖动控制相机朝向。按住 W、S、A、D、Q、E 移动，点按 3x 切换加速。竖屏时视口移至上方。
- 实机回归应覆盖三预设、文字输入、异步模型加载、转屏、后台恢复和重复进入退出。桌面上的生命周期事件模拟无法验证 Android 原生窗口和实际设备驱动。
