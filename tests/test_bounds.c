/* SPDX-License-Identifier: MIT */
/* Regression coverage for bounded output and v0 state handling. */
#include "dhc_workspace.h"
#include "dhc_compress.h"
#include "dhc_decompress.h"
#include "dhc_subchannel.h"
#include "dhc_block_format.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        return 1; \
    } \
} while (0)

int main(void)
{
    enum { BLOCK = 1 << 17, GUARD = 32 };
    static uint8_t src[BLOCK], dst[BLOCK + 5 + 2 * GUARD], decoded[BLOCK];
    static DhcTables tables;
    DhcCtx ctx = {0};
    ctx.dhc_cache = &tables;
    dhc_tables_init(&tables);
    CHECK(dhc_arena_init(&ctx.ar, dhc_roundtrip_workspace(DHC_B_MAX, BLOCK)) == 0);

    /* Adjacent lengths exercise all segment remainders and fused tails. */
    for (ctx.B = DHC_B_MIN; ctx.B <= DHC_B_MAX; ++ctx.B) {
        for (int n = 4093; n <= 4099; ++n) {
            for (int j = 0; j < n; ++j) src[j] = (uint8_t)(j % 4 == 3);
            int size = dhc_compress_block(&ctx, src, n, dst, n + 5);
            CHECK(size > 0 && (dst[0] >> 6) == DHC_BTYPE_MULTI);
            CHECK(dhc_decompress_block(&ctx, dst, (uint32_t)size, decoded, (uint32_t)n) == n);
            CHECK(!memcmp(decoded, src, (size_t)n));
        }
    }

    ctx.B = DHC_DEFAULT_B;
    for (int i = 0; i < BLOCK; ++i) src[i] = (uint8_t)(i < BLOCK / 2 ? 0 : i);
    const int caps[] = {0, 1, 32, BLOCK, BLOCK + 5};
    for (size_t i = 0; i < sizeof(caps) / sizeof(caps[0]); ++i) {
        int cap = caps[i];
        memset(dst, 0xcd, sizeof(dst));
        int n = dhc_compress_block(&ctx, src, BLOCK, dst + GUARD, cap);
        CHECK(n <= cap);
        if (cap >= BLOCK) {
            CHECK(n > 0);
            CHECK(dhc_decompress_block(&ctx, dst + GUARD, (uint32_t)n, decoded, BLOCK) == BLOCK);
            CHECK(!memcmp(src, decoded, BLOCK));
        } else CHECK(n < 0);
        for (int j = 0; j < GUARD; ++j)
            CHECK(dst[j] == 0xcd && dst[GUARD + cap + j] == 0xcd);
    }
    /* Incompressible input overwrites both provisional streams with RAW.
     * The second stream can also overlap its final position on a MULTI block. */
    for (int mask = 127; mask <= 255; mask += 128) {
        uint32_t state = 11;
        for (size_t i = 0; i < BLOCK; ++i) {
            state = state * 1664525u + 1013904223u;
            src[i] = (uint8_t)((state >> 24) & mask);
        }
        memset(dst, 0xcd, sizeof(dst));
        int size = dhc_compress_block(&ctx, src, BLOCK, dst + GUARD, BLOCK + 1);
        CHECK(size > 0 && size <= BLOCK + 1);
        CHECK((dst[GUARD] >> 6) == (mask == 127 ? DHC_BTYPE_MULTI : DHC_BTYPE_RAW));
        CHECK(dhc_decompress_block(&ctx, dst + GUARD, (uint32_t)size, decoded, BLOCK) == BLOCK);
        CHECK(!memcmp(src, decoded, BLOCK));
        for (int j = 0; j < GUARD; ++j)
            CHECK(dst[j] == 0xcd && dst[GUARD + BLOCK + 1 + j] == 0xcd);
    }
    dhc_arena_free(&ctx.ar);
    return 0;
}
