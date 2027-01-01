/* SPDX-License-Identifier: MIT */
/**
 * @file test_api.c
 * @brief 公共文件接口回归测试。检查不依赖 assert，Release 构建也会执行。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include <dhc.h>
#include "dhc_resource_limits.h"
#ifndef _WIN32
#include <sys/stat.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

static void put(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    CHECK(f);
    CHECK(fwrite(data, 1, size, f) == size);
    CHECK(fclose(f) == 0);
}

static void expect(const char *path, const unsigned char *data, size_t size)
{
    FILE *f = fopen(path, "rb");
    CHECK(f);
    while (size) {
        unsigned char buffer[8192];
        size_t n = size < sizeof(buffer) ? size : sizeof(buffer);
        CHECK(fread(buffer, 1, n, f) == n);
        CHECK(memcmp(buffer, data, n) == 0);
        data += n;
        size -= n;
    }
    CHECK(fgetc(f) == EOF && !ferror(f));
    CHECK(fclose(f) == 0);
}

static int exceeds_limit(uint64_t n, uint32_t blocks, uint64_t archive_bytes)
{
#if DHC_DECODE_MAX_RATIO > 0
    if (n && (n - 1) / DHC_DECODE_MAX_RATIO >= archive_bytes) return 1;
#else
    (void)archive_bytes;
#endif
    return n > DHC_DECODE_MAX_BYTES || blocks > DHC_DECODE_MAX_BLOCKS;
}

static void roundtrip(void)
{
    enum { BLOCK = 1 << 17, CONFIGURED = 1 << DHC_DEFAULT_BLOCK_LOG2 };
    static unsigned char data[3 * BLOCK + 1];
    const size_t lengths[] = {0, 1, 3, 255, 3499, 3500, BLOCK - 1, BLOCK, BLOCK + 1, 2 * BLOCK, sizeof(data)};
    for (size_t i = BLOCK; i < 2 * BLOCK; ++i) data[i] = (unsigned char)i;
    for (size_t i = 2 * BLOCK; i < sizeof(data); ++i) data[i] = (unsigned char)(i % 7);

    for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
        size_t n = lengths[i];
        put("round.in", data, n);
        DhcStats enc, dec;
        CHECK(dhc_compress_file("round.in", "round.dhc", &enc) == DHC_OK);
#ifndef _WIN32
        struct stat mode;
        CHECK(stat("round.dhc", &mode) == 0 && !(mode.st_mode & 0077));
#endif
        CHECK(enc.input_bytes == n && enc.output_bytes > 0);
        /* 元信息 32 字节，加一项索引、3 字节前缀和一个 RLE 符号。 */
        if (n == 3499 || n == 3500)
            CHECK(enc.output_bytes == 36 + (DHC_DEFAULT_BLOCK_LOG2 + 8) / 8);
        CHECK(enc.block_count == (n + CONFIGURED - 1) / CONFIGURED);
        CHECK(enc.precision_bits == DHC_DEFAULT_B && enc.block_log2 == DHC_DEFAULT_BLOCK_LOG2);
        if (exceeds_limit(n, enc.block_count, enc.output_bytes)) {
            put("round.out", "!", 1);
            memset(&dec, 0x55, sizeof(dec));
            CHECK(dhc_decompress_file("round.dhc", "round.out", &dec) == DHC_SIZE_LIMIT);
            CHECK(!dec.input_bytes && !dec.output_bytes && !dec.block_count &&
                  !dec.precision_bits && !dec.block_log2 && !dec.codec_seconds);
            expect("round.out", (const unsigned char *)"!", 1);
            continue;
        }
        CHECK(dhc_decompress_file("round.dhc", "round.out", &dec) == DHC_OK);
        CHECK(dec.input_bytes == enc.output_bytes && dec.output_bytes == n);
        CHECK(dec.block_count == enc.block_count);
        CHECK(dec.codec_seconds >= 0 && enc.codec_seconds >= 0);
        expect("round.out", data, n);
    }
    remove("round.in");
    remove("round.dhc");
    remove("round.out");
}

static void skew_data(unsigned char *data)
{
    for (unsigned i = 0; i < 4096; ++i)
        data[i] = (unsigned char)((i * 73 + 17) % 100 < 80 ? 0 : 1 + i % 13);
}

static void check_vector(const char *path, const unsigned char *data, size_t n, uint32_t blocks,
                   DhcStatus expected)
{
    FILE *file = fopen(path, "rb");
    CHECK(file && fseek(file, 0, SEEK_END) == 0);
    long length = ftell(file);
    CHECK(length > 0 && fclose(file) == 0);
    if (exceeds_limit(n, blocks, (uint64_t)length)) expected = DHC_SIZE_LIMIT;
    put("compat.out", "!", 1);
    CHECK(dhc_decompress_file(path, "compat.out", NULL) == expected);
    if (expected == DHC_OK) expect("compat.out", data, n);
    else expect("compat.out", (const unsigned char *)"!", 1);
}

static void compatibility(void)
{
    static unsigned char data[131072 + 3];
    check_vector("vectors/empty.dhc", data, 0, 0, DHC_OK);
    for (size_t i = 0; i < 32; ++i) data[i] = (unsigned char)i;
    check_vector("vectors/raw.dhc", data, 32, 1, DHC_OK);
    memset(data, 'Z', 131072);
    memcpy(data + 131072, "abc", 3);
    check_vector("vectors/rle.dhc", data, 3499, 1, DHC_OK);
    check_vector("vectors/mixed.dhc", data, sizeof(data), 2, DHC_OK);
    for (size_t i = 0; i < 4096; ++i) data[i] = (i % 4 == 3);
    check_vector("vectors/multi.dhc", data, 4096, 1, DHC_OK);
    check_vector("vectors/page-multi.dhc", data, 4096, 1, DHC_OK);
    check_vector("vectors/truncated.dhc", data, 3499, 1, DHC_INVALID_FORMAT);
    check_vector("vectors/bad-crc.dhc", data, 3499, 1, DHC_CHECKSUM_MISMATCH);
    skew_data(data);
    check_vector("vectors/skew.dhc", data, 4096, 1, DHC_OK);
    check_vector("vectors/page-skew.dhc", data, 4096, 1, DHC_OK);
    remove("compat.out");
}

/* 在固定精度下逐字节比较。页模式有独立向量，大块使用 B=14 向量。 */
static void expect_golden(const char *path)
{
    unsigned char fixture[4097];
    FILE *f = fopen(path, "rb");
    CHECK(f);
    size_t length = fread(fixture, 1, sizeof(fixture), f);
    CHECK(length > 35 && length < sizeof(fixture) && feof(f) && !ferror(f));
    CHECK(fclose(f) == 0 && fixture[25] == DHC_DEFAULT_B);
#if DHC_DEFAULT_BLOCK_LOG2 != 12
    CHECK(fixture[26] == 17 && fixture[27] == 18);
    fixture[26] = DHC_DEFAULT_BLOCK_LOG2;
    fixture[27] = DHC_DEFAULT_BLOCK_LOG2 + 1;
    if (fixture[27] > 24) {
        memmove(fixture + 36, fixture + 35, length - 35);
        fixture[35] = 0;
        ++length;
    }
#endif
    expect("golden.dhc", fixture, length);
}

static void golden(void)
{
    unsigned char data[4096];
    for (size_t i = 0; i < sizeof(data); ++i) data[i] = (i % 4 == 3);
    put("golden.in", data, sizeof(data));
    CHECK(dhc_compress_file("golden.in", "golden.dhc", NULL) == DHC_OK);
    expect_golden(DHC_DEFAULT_B == 10 ? "vectors/page-multi.dhc" : "vectors/multi.dhc");
    skew_data(data);
    put("golden.in", data, sizeof(data));
    CHECK(dhc_compress_file("golden.in", "golden.dhc", NULL) == DHC_OK);
    expect_golden(DHC_DEFAULT_B == 10 ? "vectors/page-skew.dhc" : "vectors/skew.dhc");
    remove("golden.in");
    remove("golden.dhc");
}

static void errors(void)
{
    const unsigned char original[] = "preserve existing destination";
    put("error.out", original, sizeof(original));
    DhcStats stats;
    memset(&stats, 0x55, sizeof(stats));
    CHECK(dhc_compress_file(NULL, "error.out", &stats) == DHC_INVALID_ARGUMENT);
    CHECK(!stats.input_bytes && !stats.output_bytes && !stats.block_count && !stats.codec_seconds);
    CHECK(dhc_decompress_file("error.out", "", NULL) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_compress_file("error.out", "error.out", NULL) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_decompress_file("error.out", "./error.out", NULL) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_compress_file("missing/input", "error.out", NULL) == DHC_IO_ERROR);
    CHECK(dhc_compress_file("error.out", "missing/output", NULL) == DHC_IO_ERROR);
    CHECK(dhc_error_string(DHC_OK) && dhc_error_string((DhcStatus)1234));

    unsigned char bytes[430];
    FILE *f = fopen("vectors/multi.dhc", "rb");
    CHECK(f && fread(bytes, 1, sizeof(bytes), f) == sizeof(bytes));
    CHECK(fclose(f) == 0);
    /* The file format is encoded as a little-endian 32-bit integer. */
    CHECK(bytes[4] == 0 && bytes[5] == 0 && bytes[6] == 0 && bytes[7] == 0);
    for (size_t i = 4; i < 8; ++i) {
        bytes[i] = 1;
        put("error.dhc", bytes, sizeof(bytes));
        bytes[i] = 0;
        CHECK(dhc_decompress_file("error.dhc", "error.out", NULL) == DHC_INVALID_FORMAT);
        expect("error.out", original, sizeof(original));
    }
    const size_t cuts[] = {0, 4, 20, 25, 33, sizeof(bytes) - 1};
    for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); ++i) {
        put("error.dhc", bytes, cuts[i]);
        DhcStatus expected = cuts[i] >= 32 && exceeds_limit(4096, 1, cuts[i])
                           ? DHC_SIZE_LIMIT : DHC_INVALID_FORMAT;
        CHECK(dhc_decompress_file("error.dhc", "error.out", NULL) == expected);
        expect("error.out", original, sizeof(original));
    }
    /* 此样本的版本、参数 ID、精度、块前缀及 CRC 分别位于下列固定偏移。 */
    const size_t fields[] = {0, 4, 21, 25, 26, 27, 35, 28};
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        size_t at = fields[i];
        bytes[at] ^= 0xff;
        put("error.dhc", bytes, sizeof(bytes));
        bytes[at] ^= 0xff;
        DhcStatus code = at == 28 ? DHC_CHECKSUM_MISMATCH : DHC_INVALID_FORMAT;
        if ((at == 28 || at == 35) && exceeds_limit(4096, 1, sizeof(bytes))) code = DHC_SIZE_LIMIT;
        memset(&stats, 0x55, sizeof(stats));
        CHECK(dhc_decompress_file("error.dhc", "error.out", &stats) == code);
        CHECK(!stats.input_bytes && !stats.output_bytes && !stats.block_count && !stats.codec_seconds);
        expect("error.out", original, sizeof(original));
    }
    /* A file contains exactly one archive, including the empty case. */
    for (int empty = 0; empty <= 1; ++empty) {
        put("extra.in", original, empty ? 0 : sizeof(original));
        CHECK(dhc_compress_file("extra.in", "error.dhc", NULL) == DHC_OK);
        f = fopen("error.dhc", "ab");
        CHECK(f && fputc(0, f) == 0 && fclose(f) == 0);
        CHECK(dhc_decompress_file("error.dhc", "error.out", NULL) == DHC_INVALID_FORMAT);
        expect("error.out", original, sizeof(original));
    }
    remove("extra.in");
    remove("error.dhc");
    remove("error.out");
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    CHECK(dhc_version_number() == DHC_VERSION_NUMBER);
    CHECK(strcmp(dhc_version_string(), DHC_TEST_VERSION) == 0);
    if (!strcmp(argv[1], "roundtrip")) roundtrip();
    else if (!strcmp(argv[1], "golden")) golden();
    else if (!strcmp(argv[1], "errors")) errors();
    else if (!strcmp(argv[1], "compatibility")) compatibility();
    else return 2;
    return 0;
}
