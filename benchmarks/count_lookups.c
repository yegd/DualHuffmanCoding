/* SPDX-License-Identifier: MIT */
/**
 * @file count_lookups.c
 * @brief 单独记录解码状态转移的实际输出分布，不进行速度测量。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include "dhc_workspace.h"
#include "dhc.h"
#include "dhc_block_format.h"
#include "dhc_compress.h"
#include "dhc_decode_engine.h"
#include "dhc_decompress.h"
#include "dhc_subchannel.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#  include <fcntl.h>
#  include <io.h>
#endif

enum { BLOCK = 1 << DHC_DEFAULT_BLOCK_LOG2, CAP = BLOCK + DHC_BLK_HDR_MAX_SIZE };

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--block-size") == 0) {
        printf("%d\n", BLOCK);
        return 0;
    }
    if (argc != 1) return 2;
    static uint8_t src[BLOCK], packed[CAP], dst[BLOCK];
    uint64_t total = 0, coded = 0, blocks = 0;
    DhcCtx ctx = {0};
    int rc = 1;
#ifdef _WIN32
    if (_setmode(_fileno(stdin), _O_BINARY) == -1) return 1;
#endif
    if (dhc_arena_init(&ctx.ar, dhc_roundtrip_workspace(DHC_DEFAULT_B, BLOCK))) return 1;
    ctx.B = DHC_DEFAULT_B;
    ctx.dhc_cache = dhc_arena_alloc_aligned(&ctx.ar, sizeof(DhcTables), 8);
    if (!ctx.dhc_cache) goto done;
    dhc_tables_init(ctx.dhc_cache);
    for (;;) {
        size_t size = fread(src, 1, BLOCK, stdin);
        if (!size) break;
        int n = dhc_compress_block(&ctx, src, (int)size, packed, CAP);
        if (n <= 0) goto done;
        memset(dst, 0xa5, size);
        int got = dhc_decompress_block(&ctx, packed, (uint32_t)n, dst, (uint32_t)size);
        if (got != (int)size || memcmp(src, dst, size)) goto done;
        total += size;
        if ((packed[0] >> 6) == DHC_BTYPE_MULTI) {
            coded += size;
            ++blocks;
        }
    }
    if (ferror(stdin)) goto done;
    uint64_t produced = 0;
    for (unsigned i = 0; i <= 4; ++i) produced += i * dhc_lookup_histogram[i];
    if (produced != coded) goto done;
    printf("%" PRIu64 ",%" PRIu64 ",%" PRIu64, total, coded, blocks);
    for (unsigned i = 0; i <= 4; ++i) printf(",%" PRIu64, dhc_lookup_histogram[i]);
    putchar('\n');
    rc = 0;
done:
    dhc_arena_free(&ctx.ar);
    if (rc) fputs("Lookup count or round trip mismatch\n", stderr);
    return rc;
}
