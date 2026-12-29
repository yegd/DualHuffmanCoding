/* SPDX-License-Identifier: MIT */
/**
 * @file compare_blocks.c
 * @brief 在相同大小的独立内存块上独立测量 DHC 和 FSE。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#include "dhc_workspace.h"
#include "dhc.h"
#include "dhc_block_format.h"
#include "dhc_compress.h"
#include "dhc_decompress.h"
#include "dhc_profile.h"
#include "dhc_subchannel.h"
#include <fse.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#  include <fcntl.h>
#  include <io.h>
#endif

enum {
    BLOCK = 1 << DHC_DEFAULT_BLOCK_LOG2,
    CAP = 2 * BLOCK + 1024 + DHC_BLK_HDR_MAX_SIZE,
    MAX_FILE = 256 * 1024 * 1024
};
enum Codec { DHC, FSE, CODECS };
static const char *const names[] = { "dhc", "fse" };

/* A block boundary and both lengths are known to both decoders. */
static int encode(enum Codec codec, DhcCtx *ctx, const uint8_t *src, int n, uint8_t *dst)
{
    switch (codec) {
    case DHC:
        return dhc_compress_block(ctx, src, n, dst, CAP);
    case FSE: {
#ifdef DHC_COMPARE_TABLELOG12
        /* 传入 12 作为表精度上限，FSE_optimalTableLog 仍可选择更小值。 */
        size_t written = FSE_compress2(dst, CAP, src, (size_t)n, 255, 12);
#else
        size_t written = FSE_compress(dst, CAP, src, (size_t)n);
#endif
        if (FSE_isError(written)) return -1;
        /* FSE delegates raw and single-symbol payloads to its caller. */
        if (!written) {
            memcpy(dst, src, (size_t)n);
            return n;
        }
        if (written == 1) dst[0] = src[0];
        return (int)written;
    }
    default:
        return -1;
    }
}

static int decode(enum Codec codec, DhcCtx *ctx, const uint8_t *src, int len,
                  uint8_t *dst, int expected)
{
    switch (codec) {
    case DHC:
        return dhc_decompress_block(ctx, src, (uint32_t)len, dst, (uint32_t)expected);
    case FSE: {
        if (len == expected) {
            memcpy(dst, src, (size_t)expected);
            return expected;
        }
        if (len == 1) {
            memset(dst, src[0], (size_t)expected);
            return expected;
        }
        size_t n = FSE_decompress(dst, (size_t)expected, src, (size_t)len);
        return FSE_isError(n) ? -1 : (int)n;
    }
    default:
        return -1;
    }
}

/* Time complete passes over one file. Allocation, file I/O and comparison
 * happen outside the two intervals. Each codec uses the same output space. */
static int measure(enum Codec codec, DhcCtx *ctx, const uint8_t *input, int size,
                   uint8_t *packed, uint8_t *decoded, int *lens)
{
    size_t bytes = 0;
    int count = 0;
    memset(decoded, 0xa5, (size_t)size);
    double start = dhc_now_sec();
    for (int pos = 0; pos < size; pos += BLOCK) {
        int n = size - pos < BLOCK ? size - pos : BLOCK;
        int len = encode(codec, ctx, input + pos, n, packed + bytes);
        if (len <= 0 || len > CAP) return 1;
        lens[count++] = len;
        bytes += (size_t)len;
    }
    double split = dhc_now_sec();
    size_t offset = 0;
    for (int pos = 0, i = 0; pos < size; pos += BLOCK, ++i) {
        int n = size - pos < BLOCK ? size - pos : BLOCK;
        if (decode(codec, ctx, packed + offset, lens[i], decoded + pos, n) != n) return 1;
        offset += (size_t)lens[i];
    }
    double end = dhc_now_sec();
    if (offset != bytes || memcmp(input, decoded, (size_t)size) != 0) return 1;
    printf("%s,%d,%zu,%.0f,%.0f\n", names[codec], count, bytes,
           (split - start) * 1e9, (end - split) * 1e9);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--block-size") == 0) {
        printf("%d\n", BLOCK);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("%s,%s\n", dhc_version_string(), FSE_VERSION_STRING);
        return 0;
    }
    if (argc != 3 || FSE_compressBound(BLOCK) > CAP)
        return 2;
    char *end;
    long length = strtol(argv[1], &end, 10);
    if (*end || length <= 0 || length > MAX_FILE) return 2;
    long first = strtol(argv[2], &end, 10);
    if (*end || first < 0 || first >= CODECS) return 2;
#ifdef _WIN32
    if (_setmode(_fileno(stdin), _O_BINARY) == -1) return 1;
#endif
    int status = 1;
    size_t size = (size_t)length;
    size_t count = (size + BLOCK - 1) / BLOCK;
    uint8_t *src = malloc(size);
    uint8_t *packed = malloc(count * CAP);
    uint8_t *restored = malloc(size);
    int *lens = malloc(count * sizeof(*lens));
    DhcCtx ctx = {0};
    if (!src || !packed || !restored || !lens || dhc_arena_init(&ctx.ar, dhc_roundtrip_workspace(DHC_DEFAULT_B, BLOCK)) < 0)
        goto cleanup;
    ctx.B = DHC_DEFAULT_B;
    ctx.dhc_cache = dhc_arena_alloc_aligned(&ctx.ar, sizeof(DhcTables), 8);
    if (!ctx.dhc_cache || fread(src, 1, size, stdin) != size) goto cleanup;
    dhc_tables_init(ctx.dhc_cache);
    memset(packed, 0, count * CAP);
    for (int i = 0; i < CODECS; ++i) {
        enum Codec codec = (enum Codec)((i + first) % CODECS);
        if (measure(codec, &ctx, src, (int)length, packed, restored, lens)) {
            fprintf(stderr, "Round trip failed for %s\n", names[codec]);
            goto cleanup;
        }
    }
    status = 0;
cleanup:
    dhc_arena_free(&ctx.ar);
    free(lens);
    free(restored);
    free(packed);
    free(src);
    return status;
}
