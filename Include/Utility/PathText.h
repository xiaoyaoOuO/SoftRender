#pragma once

#include <filesystem>
#include <string>

// 磁盘路径保留原生编码，只在显示或记录日志时转成 UTF-8。
inline std::string PathText(const std::filesystem::path& path)
{
    const auto utf8 = path.generic_u8string();
    return std::string(utf8.begin(), utf8.end());
}
