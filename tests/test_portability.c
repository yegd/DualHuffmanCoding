/* SPDX-License-Identifier: MIT */
/* Cross-check v0 bytes against the x64 encoder at 1def9c2, including the
 * prepared payload which has no embedded model or file-level checksum. */
#include <dhc_block_model.h>
#include "dhc_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "B=%u offset=%u line %d: %s\n", b, shift, __LINE__, #x); \
    return 1; \
} } while (0)

enum { N = 8193, CAP = 2 * N + 32 };
static uint8_t input[N + 16], output[N + 16], packed[CAP + 16], reference[CAP];

/* One row per precision from B=4 through B=15, block then payload. */
static const uint32_t expected[12][2] = {
    {0xe3258b66u, 0x8c8c3b83u},
    {0x378d7a92u, 0xa1d445e7u},
    {0xfe682da1u, 0x48429807u},
    {0xc8f05bc1u, 0x3a5cc11fu},
    {0xb9a9d625u, 0x3a5cc11fu},
    {0x6769502au, 0xfec2baa5u},
    {0x248ef004u, 0xfec2baa5u},
    {0x439a9260u, 0xe0e573e6u},
    {0xaf0f4d8fu, 0xe0e573e6u},
    {0x55dd7122u, 0x8b972cd4u},
    {0x6ac10665u, 0x8b972cd4u},
    {0x3fc281f2u, 0xe6de6836u},
};

static uint32_t checksum(const uint8_t *p, size_t n)
{
    return dhc_crc32c_final(dhc_crc32c_update(dhc_crc32c_init(), p, n));
}

int main(void)
{
    for (unsigned b = 4; b <= 15; ++b) {
        const size_t bytes = dhc_block_context_size(b, N);
        const size_t csize = dhc_ctable_size(b), dsize = dhc_dtable_size(b);
        uint8_t *area = malloc(bytes + 8), *cm = malloc(csize + 8), *dm = malloc(dsize + 8);
        for (unsigned shift = 0; shift < 8; ++shift) {
            uint8_t *src = input + shift;
            uint8_t *dst = output + 8 - shift;
            uint8_t *wire = packed + 1 + shift;
            DhcBlockContext ctx;
            CHECK(area && cm && dm);
            CHECK(dhc_block_context_init(&ctx, area + shift, bytes, b, N) == DHC_OK);
            uint32_t seed = 73;
            for (unsigned i = 0; i < N; ++i) {
                seed = seed * 1664525u + 1013904223u;
                src[i] = (uint8_t)((seed >> 16) % 13 * 19);
            }
            uint32_t counts[256];
            DhcFrequency freq;
            CHECK(dhc_histogram_count(counts, src, N) == DHC_OK);
            CHECK(dhc_frequency_normalize(&freq, ctx.tables, counts, b) == DHC_OK);
            const DhcCTable *ct = dhc_ctable_init(cm + shift, csize, &ctx, &freq);
            const DhcDTable *dt = dhc_dtable_init(dm + shift, dsize, &ctx, &freq);
            CHECK(ct && dt);

            const size_t k = dhc_block_compress_using(&ctx, reference, CAP, src, N, b);
            CHECK(k && k < N && (reference[0] >> 6) == 3);
            wire[-1] = wire[k] = dst[-1] = dst[N] = 0xa5;
            CHECK(dhc_block_compress_ctable(ct, wire, k, src, N, ctx.scratch, ctx.scratch_size) == k);
            CHECK(!memcmp(reference, wire, k) && wire[-1] == 0xa5 && wire[k] == 0xa5);
            CHECK(dhc_block_decompress_using(&ctx, dst, N, wire, k) == N);
            CHECK(!memcmp(src, dst, N) && dst[-1] == 0xa5 && dst[N] == 0xa5);
            const size_t n = dhc_payload_compress(ct, wire, CAP, src, N, ctx.scratch, ctx.scratch_size);
            CHECK(n && n < k);
            memset(dst, 0, N);
            CHECK(dhc_payload_decompress(dt, dst, N, wire, n) == N);
            CHECK(!memcmp(src, dst, N) && dst[-1] == 0xa5 && dst[N] == 0xa5);
            CHECK(checksum(reference, k) == expected[b - 4][0]);
            CHECK(checksum(wire, n) == expected[b - 4][1]);
        }
        free(dm);
        free(cm);
        free(area);
    }
    return 0;
}
