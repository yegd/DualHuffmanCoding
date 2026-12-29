/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_silesia.c
 * @brief Silesia 命名文件集的计时、完整性检查和分块零阶熵统计。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#include "dhc_bench.h"
#include "dhc.h"
#include "dhc_platform.h"
#include "dhc_profile.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char files[][12] = {
    "dickens", "mozilla", "mr", "nci", "ooffice", "osdb",
    "reymont", "samba", "sao", "webster", "xml", "x-ray"
};
enum { FILE_COUNT = sizeof(files) / sizeof(files[0]) };
enum { ENTROPY_BUFFER_SIZE = 64 * 1024 };

/* 累计各块 n × H0 的理想比特数。文件间按字节加权，不能直接平均压缩率。 */
static int entropy_bits(FILE *input, uint8_t *block, size_t cap, uint64_t expected, double *bits)
{
    if (dhc_fseek64(input, 0, SEEK_SET)) return 1;
    *bits = 0;
    uint64_t total = 0;
    size_t n;
    while (total < expected) {
        size_t length = expected - total < cap ? (size_t)(expected - total) : cap;
        uint32_t count[256] = {0};
        for (size_t left = length; left; left -= n) {
            n = left < ENTROPY_BUFFER_SIZE ? left : ENTROPY_BUFFER_SIZE;
            if (fread(block, 1, n, input) != n) return 1;
            for (size_t i = 0; i < n; ++i) ++count[block[i]];
        }
        for (int j = 0; j < 256; ++j) {
            if (count[j]) *bits += count[j] * log2((double)length / count[j]);
        }
        total += length;
    }
    return fgetc(input) != EOF || ferror(input);
}

static void print_row(const char *name, const DhcBenchStats *s, double bits)
{
    double mib = (double)s->in_size / (1u << 20);
    double enc = s->enc_time > 0 ? mib / s->enc_time : 0.0;
    double dec = s->dec_time > 0 ? mib / s->dec_time : 0.0;
    printf("%-10s %10.2f %9.5f %9.5f %11.2f %11.2f\n", name, mib,
           (double)s->out_size / s->in_size, bits / (8.0 * s->in_size), enc, dec);
}

int dhc_bench_silesia(const char *directory, int allow_partial)
{
    const size_t cap = (size_t)1 << DHC_DEFAULT_BLOCK_LOG2;
    const size_t path_cap = strlen(directory) + 1 + sizeof(files[0]);
    char *path = malloc(path_cap);
    uint8_t *block = malloc(ENTROPY_BUFFER_SIZE);
    int tested = 0;
    double total_bits = 0;
    DhcBenchStats total = {0};
    int status = 1;

    if (!path || !block) {
        fputs("silesia: insufficient memory\n", stderr);
        goto done;
    }
    printf("Silesia | DHC %s | block %zu KiB\n", dhc_version_string(), cap >> 10);
    printf("%-10s %10s %9s %9s %11s %11s\n", "File", "MiB", "Ratio", "H0/8",
           "Enc MiB/s", "Dec MiB/s");
    for (size_t i = 0; i < FILE_COUNT; ++i) {
        snprintf(path, path_cap, "%s/%s", directory, files[i]);
        FILE *input = fopen(path, "rb");
        if (!input) {
            if (errno == ENOENT) {
                fprintf(stderr, "Missing: %s\n", path);
                continue;
            }
            fprintf(stderr, "Cannot open: %s (%s)\n", path, strerror(errno));
            goto done;
        }
        double bits = 0;
        DhcBenchStats stats = {0};
        int failed = dhc_bench_stream(input, files[i], &stats, 0) || !stats.in_size ||
                     entropy_bits(input, block, cap, stats.in_size, &bits);
        if (fclose(input) || failed) {
            fprintf(stderr, "Silesia verification or input error: %s\n", path);
            goto done;
        }
        print_row(files[i], &stats, bits);
        ++tested;
        total.in_size += stats.in_size;
        total.out_size += stats.out_size;
        total.enc_time += stats.enc_time;
        total.dec_time += stats.dec_time;
        total_bits += bits;
    }

    if (!tested || (tested != FILE_COUNT && !allow_partial)) {
        fprintf(stderr, "INCOMPLETE %d/%d: no aggregate reported\n", tested, FILE_COUNT);
        goto done;
    }
    printf("%s %d/%d\n", tested == FILE_COUNT ? "COMPLETE" : "PARTIAL", tested, FILE_COUNT);
    print_row(tested == FILE_COUNT ? "TOTAL" : "SUBTOTAL", &total, total_bits);
    printf("Gap to block H0/8 (percentage points): %.4f\n",
           100.0 * ((double)total.out_size - total_bits / 8.0) / total.in_size);
    dhc_prof_print("Silesia");
    status = 0;
done:
    free(block);
    free(path);
    return status;
}
