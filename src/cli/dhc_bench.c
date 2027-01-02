/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_bench.c
 * @brief CLI 基准使用匿名临时流，避免改动输入旁的文件。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#if defined(_WIN32) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif
#include "dhc_bench.h"
#include "dhc_stream.h"
#include "dhc_workspace.h"
#include "dhc_temp.h"
#include "dhc_profile.h"
#include "dhc_platform.h"

#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#include <wchar.h>
#else
#include <sys/statvfs.h>
#endif

static double speed(uint64_t bytes, double seconds)
{
    return seconds > 0 ? (double)bytes / (1 << 20) / seconds : 0.0;
}

static double ratio_of(const DhcBenchStats *bs)
{
    return bs->in_size ? (double)bs->out_size / (double)bs->in_size : 0.0;
}

/* 校验单独计时之外执行，两个流必须同时到达 EOF。 */
static int identical(FILE *a, FILE *b)
{
    unsigned char lhs[8192], rhs[8192];
    if (dhc_fseek64(a, 0, SEEK_SET) || dhc_fseek64(b, 0, SEEK_SET)) return 0;
    for (;;) {
        size_t n = fread(lhs, 1, sizeof(lhs), a);
        if (fread(rhs, 1, sizeof(rhs), b) != n || memcmp(lhs, rhs, n)) return 0;
        if (n < sizeof(lhs)) return feof(a) && feof(b) && !ferror(a) && !ferror(b);
    }
}

int dhc_bench_stream(FILE *source, const char *name, DhcBenchStats *bs, int report)
{
    FILE *archive = dhc_temp_stream();
    FILE *restored = dhc_temp_stream();
    DhcStats enc = {0}, dec = {0};
    DhcStatus status = DHC_IO_ERROR;
    double wall_enc = 0, wall_dec = 0;
    if (archive && restored) {
        double t = dhc_now_sec();
        status = dhc_encode_stream(source, archive, &enc);
        if (status == DHC_OK && dhc_fseek64(archive, 0, SEEK_SET)) status = DHC_IO_ERROR;
        wall_enc = dhc_now_sec() - t;
        if (status == DHC_OK) {
            t = dhc_now_sec();
            status = dhc_decode_stream(archive, restored, &dec);
            if (status == DHC_OK && fflush(restored)) status = DHC_IO_ERROR;
            wall_dec = dhc_now_sec() - t;
        }
        if (status == DHC_OK && !identical(source, restored)) status = DHC_INVALID_FORMAT;
    }
    if (archive && fclose(archive)) status = DHC_IO_ERROR;
    if (restored && fclose(restored)) status = DHC_IO_ERROR;
    if (status != DHC_OK) {
        fprintf(stderr, "bench %s: %s\n", name, dhc_error_string(status));
        return 1;
    }

    bs->in_size = enc.input_bytes;
    bs->out_size = enc.output_bytes;
    bs->enc_time = enc.codec_seconds;
    bs->dec_time = dec.codec_seconds;
    if (report) {
        printf("  File Name: %s  B=%d, block=%u KiB, %" PRIu32 " blocks\n",
               name, enc.precision_bits, (1u << enc.block_log2) >> 10, enc.block_count);
        printf("  Encode   : %.2f ms (%.2f MiB/s)  wall: %.2f ms\n",
               bs->enc_time * 1000, speed(bs->in_size, bs->enc_time), wall_enc * 1000);
        printf("  Decode   : %.2f ms (%.2f MiB/s)  wall: %.2f ms\n",
               bs->dec_time * 1000, speed(bs->in_size, bs->dec_time), wall_dec * 1000);
        printf("  Bench    : %" PRIu64 " B -> %" PRIu64 " B", bs->in_size, bs->out_size);
        if (bs->in_size) printf("  ratio %.4f", ratio_of(bs));
        printf("\n  Verify   : OK (byte comparison)\n");
        dhc_prof_print(name);
        dhc_prof_reset();
    }
    return 0;
}

static int bench_path(const char *path, DhcBenchStats *bs, int report)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        fprintf(stderr, "bench: cannot open %s\n", path);
        return 1;
    }
    int result = dhc_bench_stream(file, path, bs, report);
    return fclose(file) ? 1 : result;
}

int dhc_bench_one(const char *path)
{
    DhcBenchStats bs = {0};
    return bench_path(path, &bs, 1);
}

#define PROB_DEFAULT_MB 16

/* 旧样本只取递推状态的第 11..21 位。按模 2^22 计算即可精确复现，
 * 初值和系数见 docs/EXAMPLES.md。生成过程不计入编解码耗时。 */
static int write_prob_sample(FILE *file, uint64_t size, double p, double *entropy)
{
    enum { slots = 1 << 11 };
    uint8_t symbol_at[slots], chunk[65536];
    uint64_t counts[256] = {0};

    /* 每一档至少占一个位置。档号超出字节范围时按 256 取模。 */
    size_t first = 0;
    for (unsigned level = 0; first < slots; ++level) {
        const size_t share = (size_t)((slots - first) * p);
        const size_t width = share ? share : 1;
        memset(symbol_at + first, (uint8_t)level, width);
        first += width;
    }

    uint32_t state = 1;
    uint64_t written = 0;
    while (written < size) {
        const uint64_t bytes = size - written;
        const size_t length = bytes > sizeof(chunk) ? sizeof(chunk) : (size_t)bytes;
        for (size_t i = 0; i < length; ++i) {
            state = (3635633u * state + 2869879u) & ((1u << 22) - 1);
            chunk[i] = symbol_at[state >> 11];
            ++counts[chunk[i]];
        }
        if (fwrite(chunk, 1, length, file) != length) return -1;
        written += length;
    }

    *entropy = 0.0;
    for (size_t i = 0; i < 256; ++i) {
        if (counts[i]) {
            const double fraction = (double)counts[i] / (double)size;
            *entropy -= fraction * log2(fraction);
        }
    }
    return 0;
}

/* 只查询实际临时流所在卷。查询不可用时仍由写入和关闭操作报告错误。 */
static int prob_space_available(FILE *file, uint64_t size)
{
    /* 三个临时流同时存活。每个 RAW 块最多多 5 字节，索引每项最多 4 字节。
     * 另外预留一页给固定字段及参数。 */
    uint64_t blocks = 1 + ((size - 1) >> DHC_DEFAULT_BLOCK_LOG2);
    uint64_t need = 3ULL * size + 9 * blocks + 4096;
#ifdef _WIN32
    WCHAR path[1024];
    HANDLE handle = (HANDLE)_get_osfhandle(_fileno(file));
    DWORD len = GetFinalPathNameByHandleW(handle, path, 1024, FILE_NAME_OPENED);
    if (!len || len >= 1024) return 1;
    WCHAR *end = wcsrchr(path, L'\\');
    if (!end) return 1;
    end[1] = 0;
    ULARGE_INTEGER available;
    return !GetDiskFreeSpaceExW(path, &available, NULL, NULL) || available.QuadPart >= need;
#else
    struct statvfs fs;
    if (fstatvfs(fileno(file), &fs) || !fs.f_frsize) return 1;
    return fs.f_bavail >= 1 + (need - 1) / fs.f_frsize;
#endif
}

/* 合成样本必须能在此构建中完成往返。倍率待压缩后由解码器核实。 */
static int prob_fits(uint64_t size)
{
    if (!size || size > DHC_WRITER_LIMIT || size > DHC_DECODE_MAX_BYTES) return 0;
    const uint64_t blocks = 1 + ((size - 1) >> DHC_DEFAULT_BLOCK_LOG2);
    if (blocks > DHC_DECODE_MAX_BLOCKS) return 0;
    const size_t index = blocks > 1 ? (size_t)blocks * sizeof(uint32_t) : 0;
    const uint32_t block = 1u << DHC_DEFAULT_BLOCK_LOG2;
    const uint32_t raw = size < block ? (uint32_t)size : block;
    int sync = 1;
    const size_t scratch = dhc_encode_scratch(DHC_DEFAULT_B, raw);
    return dhc_pipeline_capacity(dhc_codec_workspace(DHC_DEFAULT_B, scratch), raw,
                                 raw + DHC_BLK_HDR_MAX_SIZE, index, DHC_MEMORY_BUDGET, &sync) != 0;
}

int dhc_bench_prob(double p, uint64_t size) {
    if (!size) {
        size = (uint64_t)PROB_DEFAULT_MB << 20;
        if (size > ((uint64_t)DHC_PROB_LIMIT_MIB << 20)) size = (uint64_t)DHC_PROB_LIMIT_MIB << 20;
        if (size > DHC_DECODE_MAX_BYTES) size = DHC_DECODE_MAX_BYTES;
        const uint64_t by_count = (uint64_t)DHC_DECODE_MAX_BLOCKS << DHC_DEFAULT_BLOCK_LOG2;
        if (size > by_count) size = by_count;
        while (size && !prob_fits(size)) size >>= 1;
    }
    if (!size || !prob_fits(size)) {
        fprintf(stderr, "prob: sample exceeds local output, block count or workspace limit\n");
        return 1;
    }
    if (size > ((uint64_t)DHC_PROB_LIMIT_MIB << 20) || !(p > 0.0 && p <= 1.0)) return 2;
    if (p < 0.005) p = 0.005;
    double h;
    FILE *file = dhc_temp_stream();
    if (file && !prob_space_available(file, size)) {
        fprintf(stderr, "prob: insufficient temporary space for requested sample\n");
        fclose(file);
        return 1;
    }
    if (!file || write_prob_sample(file, size, p, &h)) {
        fprintf(stderr, "prob: cannot write temporary input\n");
        if (file) fclose(file);
        return 1;
    }
    printf("  Prob: P=%.1f%%  entropy %.4f bit/byte\n", p * 100.0, h);
    DhcBenchStats bs = {0};
    int rc = dhc_bench_stream(file, "prob", &bs, 1);
    return fclose(file) ? 1 : rc;
}

/* ===== selftest ===== */
int dhc_bench_selftest(void) {
    printf("==============================================================================\n");
    printf("  Self-test (synthetic data)\n");
    printf("==============================================================================\n");

    struct { const char *name; int n; int kind; } cases[] = {
        {"random_500K", 500000, 0},
        {"biased_500K", 500000, 1},
        {"text_300K",   300000, 2},
        {"tiny_5K",     5000,   0},
    };

    int all_ok = 1;
    unsigned seed = 42;
    for (int c = 0; c < 4; c++) {
        FILE *f = dhc_temp_stream();
        if (!f) return 1;
        int n = cases[c].n;
        while (n > 1 && !prob_fits((size_t)n)) n >>= 1;
        for (int i = 0; i < n; i++) {
            seed = seed * 1103515245u + 12345u;
            uint8_t b;
            if (cases[c].kind == 0) {
                b = (uint8_t)(seed >> 16);
            } else if (cases[c].kind == 1) {
                int v = (int)((seed >> 16) % 256);
                int w = 256 - (v - 128 < 0 ? 128 - v : v - 128);
                seed = seed * 1103515245u + 12345u;
                int r = (int)((seed >> 16) % 256);
                if (r < w) b = (uint8_t)v;
                else       b = (uint8_t)((seed >> 8) & 0xFF);
            } else {
                static const char *txt = "The quick brown fox jumps over the lazy dog. ";
                b = (uint8_t)txt[i % 45];
            }
            if (fputc(b, f) == EOF) { fclose(f); return 1; }
        }
        DhcBenchStats bs = {0};
        if (dhc_bench_stream(f, cases[c].name, &bs, 1) != 0) all_ok = 0;
        if (fclose(f)) all_ok = 0;
    }
    return all_ok ? 0 : 1;
}
