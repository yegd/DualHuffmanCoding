/* SPDX-License-Identifier: MIT */
/**
 * @file verify.cpp
 * @brief 独立 C++ 调用者验证头文件、链接版本和 C 示例生成的归档。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#include <dhc.h>
#include <dhc_block.h>
#include <dhc_block_model.h>
#include <vector>
#include <fstream>
#include <iterator>
#include <string>

int main()
{
    if (dhc_version_number() != DHC_VERSION_NUMBER) return 1;
    const unsigned char source[] = { 7, 7, 7, 7 };
    unsigned char decoded[sizeof(source)]{};
    std::vector<unsigned char> packed(dhc_block_compress_bound(sizeof(source)));
    auto len = dhc_block_compress(packed.data(), packed.size(), source, sizeof(source));
    if (dhc_block_status(len) != DHC_OK ||
        dhc_block_decompress(decoded, sizeof(decoded), packed.data(), len) != sizeof(source))
        return 1;
    for (auto value : decoded) if (value != 7) return 1;
    uint32_t counts[256]{};
    if (dhc_histogram_count(counts, source, sizeof(source)) != DHC_OK ||
        counts[7] != sizeof(source)) return 1;
    counts[2] = 3;
    const unsigned b = 10;
    std::vector<unsigned char> memory(dhc_block_context_size(b, sizeof(source)));
    DhcBlockContext ctx{};
    if (dhc_block_context_init(&ctx, memory.data(), memory.size(), b, sizeof(source)) != DHC_OK)
        return 1;
    DhcFrequency freq{};
    if (dhc_frequency_normalize(&freq, ctx.tables, counts, b) != DHC_OK) return 1;
    std::vector<unsigned char> c(dhc_ctable_size(b)), d(dhc_dtable_size(b));
    const DhcCTable *ct = nullptr;
    const DhcDTable *dt = nullptr;
    if (dhc_ctable_build(&ct, c.data(), c.size(), &ctx, &freq) != DHC_OK ||
        dhc_dtable_build(&dt, d.data(), d.size(), &ctx, &freq) != DHC_OK) return 1;
    packed.resize(dhc_payload_compress_bound(b, sizeof(source)));
    len = dhc_payload_compress(ct, packed.data(), packed.size(), source, sizeof(source),
                               ctx.scratch, ctx.scratch_size);
    if (dhc_block_status(len) != DHC_OK ||
        dhc_payload_decompress(dt, decoded, sizeof(decoded), packed.data(), len) != sizeof(source))
        return 1;
    for (auto value : decoded) if (value != 7) return 1;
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
