/* SPDX-License-Identifier: MIT */
/**
 * @file verify.cpp
 * @brief 独立 C++ 调用者验证头文件、链接版本和 C 示例生成的归档。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#include <dhc.h>
#include <fstream>
#include <iterator>
#include <string>

int main()
{
    if (dhc_version_number() != DHC_VERSION_NUMBER) return 1;
    DhcStats stats{};
    if (dhc_decompress_file("sample.dhc", "cpp.txt", &stats) != DHC_OK) return 1;
    std::ifstream input("input.txt", std::ios::binary);
    if (!input) return 1;
    const std::string expected((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (stats.output_bytes != expected.size() || stats.block_log2 != DHC_DEFAULT_BLOCK_LOG2) return 1;
    for (const char *path : {"restored.txt", "cpp.txt"}) {
        std::ifstream file(path, std::ios::binary);
        if (!file) return 1;
        std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (bytes != expected) return 1;
    }
    return 0;
}
