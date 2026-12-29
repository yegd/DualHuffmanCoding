/* SPDX-License-Identifier: MIT */
/**
 * @file roundtrip.c
 * @brief 用法：dhc_example input.bin archive.dhc restored.bin，三个路径应互不相同。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include <dhc.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc != 4 || strcmp(argv[1], argv[3]) == 0) {
        fprintf(stderr, "Usage: dhc_example <input> <archive> <restored>\n");
        return 2;
    }

    DhcStats stats;
    DhcStatus status = dhc_compress_file(argv[1], argv[2], &stats);
    if (status == DHC_OK) {
        printf("%" PRIu64 " -> %" PRIu64 " bytes\n", stats.input_bytes, stats.output_bytes);
        status = dhc_decompress_file(argv[2], argv[3], NULL);
    }
    if (status != DHC_OK) {
        fprintf(stderr, "%s\n", dhc_error_string(status));
        return 1;
    }
    return 0;
}
