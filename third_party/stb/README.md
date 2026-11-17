# stb_image（vendored，仓库内副本）

本目录是单头文件图片解码库 `stb_image` 的仓库内副本（vendored）。采用 vendored
而不是 `FetchContent` 的原因：本机 / CI 离线也能构建，单头文件可复现，没有
`_deps` 目录锁文件残留的风险。**禁止联网拉取。**

| 项目 | 内容 |
| --- | --- |
| 文件 | `stb_image.h`（283 010 B，7988 行） |
| 版本 | `stb_image - v2.30`（2024-05-31） |
| 官方地址 | <http://nothings.org/stb> |
| 源码地址 | <https://github.com/nothings/stb/blob/master/stb_image.h> |
| 本机拷贝来源 | `E:\mySoftRender\build\_deps\stb-src\stb_image.h` |
| sha256 | `594C2FE35D49488B4382DBFAEC8F98366DEFCA819D916AC95BECF3E75F4200B3` |
| 许可 | MIT 或 Public Domain (Unlicense) 二选一；本仓库采用 MIT，全文见 `LICENSE` |

## 用法（重要）

**全项目只在一个编译单元里定义 `STB_IMAGE_IMPLEMENTATION`**：`Src/Utility/StbImageImpl.cpp`。

```cpp
// Src/Utility/StbImageImpl.cpp
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
```

其它文件只包含声明，不要定义实现：

```cpp
#include <stb_image.h>   // 只用 stbi_load / stbi_image_free / stbi_failure_reason 等声明
```

如果定义了 0 次：链接期报 `undefined reference to stbi_load`；
如果定义了多次：链接期报 `multiple definition of stbi__...`。

## CMake 接入

本目录以 SYSTEM include 方式加入，`stb_image.h` 自身的警告不会污染项目的
`-Wall -Wextra`：

```cmake
target_include_directories(SoftRender SYSTEM PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb")
```

该目录只含 stb 头文件，不会像 MSYS2 前缀 include 目录那样干扰
`#include_next <math.h>` 的查找（参见 `CMakeLists.txt` 里 glm/SDL2 的注释）。

## 升级方法

1. 用新版本覆盖 `stb_image.h`（保持这个文件名）；
2. 更新本文件里的版本 / 文件大小 / 行数 / sha256；
3. 重跑 `g++ -std=c++20 -Wall -Wextra -fsyntax-only Src/Utility/StbImageImpl.cpp`
   （带 `-I third_party/stb`）确认实现仍能编译。
