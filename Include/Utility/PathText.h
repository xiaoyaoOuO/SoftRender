#pragma once

#include <filesystem>
#include <string>
#include <string_view>

// 磁盘路径保留原生编码，只在显示或记录日志时转成 UTF-8。
inline std::string PathText(const std::filesystem::path& path)
{
    const auto utf8 = path.generic_u8string();
    return std::string(utf8.begin(), utf8.end());
}

// 编辑器和 OBJ / MTL 文本使用 UTF-8，避免 Windows 根据本地代码页解释路径。
inline std::filesystem::path PathFromUtf8(std::string_view text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}
