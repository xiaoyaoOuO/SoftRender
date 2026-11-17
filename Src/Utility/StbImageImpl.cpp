// 全项目唯一的 stb_image 实现定义点。
// 其它编译单元只 #include <stb_image.h> 取得声明；如果这里之外也定义了
// STB_IMAGE_IMPLEMENTATION，链接期会出现 multiple definition of stbi__...。
#define STB_IMAGE_IMPLEMENTATION

// 第三方头文件：CMake 里通过 SYSTEM include 引入本目录，抑制 stb 自身的警告。
#include <stb_image.h>
