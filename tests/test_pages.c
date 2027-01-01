/* SPDX-License-Identifier: MIT */
/* Independent page regression tests, including the last short segment. */
#include "dhc_workspace.h"
#include "dhc_resource_limits.h"
#include "dhc_compress.h"
#include "dhc_decompress.h"
#include "dhc_subchannel.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static uint32_t seed = 419;
static uint32_t draw(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

/* A single non-zero EG-k word followed by the canonical zero padding. */
static void check_levels(void)
{
    uint16_t levels[256];
    for (unsigned k = 0; k <= DHC_EG_K_MAX; ++k) {
        for (unsigned value = 1; value <= DHC_LEVEL_MAX; ++value) {
            uint8_t data[12] = {0};
            uint32_t x = value + (1u << k), v = x;
            unsigned high = 0;
            while (v >>= 1) ++high;
            unsigned bit = 12 + high - k;
            data[1] = (uint8_t)(k << 4);
            for (unsigned i = 0; i <= high; ++i, ++bit)
                data[bit / 8] |= (uint8_t)(((x >> (high - i)) & 1u) << (7 - bit % 8));
            int length = (int)((bit + 7) / 8);
            int rc = dhc_blk_parse_freq(data, length, levels);
            if (value == DHC_LEVEL_MAX) CHECK(rc < 0);
            else CHECK(rc == 0 && levels[0] == value && levels[255] == 0);
            CHECK(dhc_blk_parse_freq(data, length - 1, levels) < 0);
            CHECK(dhc_blk_parse_freq(data, length + 1, levels) < 0);
        }
    }
}

/* The block API has no CRC. A damaged stream may decode to a different
 * valid block, but all reads and writes must stay within the given sizes. */
static void check_damaged_page(DhcCtx *dec, uint8_t *block, int length, uint8_t *dst, int n)
{
    int rejected = 0;
    for (int i = 1; i < length; ++i) {
        uint8_t *shortened = malloc(i);
        CHECK(shortened);
        memcpy(shortened, block, i);
        int rc = dhc_decompress_block(dec, shortened, i, dst, n);
        CHECK(rc <= n);
        rejected += rc < 0;
        free(shortened);
    }
    for (int i = 0; i < length; ++i) {
        uint8_t saved = block[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            block[i] = (uint8_t)(saved ^ (1u << bit));
            CHECK(dhc_decompress_block(dec, block, length, dst, n) <= n);
        }
        block[i] = saved;
    }
    CHECK(rejected > 0);
    CHECK(dhc_decompress_block(dec, block, length, dst, n) == n);
}

static int uses_page_table(const uint8_t *src, int len, int n, int B, int n_subs)
{
    int type;
    uint32_t size;
    int pos = dhc_blk_read_prefix(src, len, &type, &size);
    CHECK(pos > 0 && size == (uint32_t)n);
    if (type != DHC_BTYPE_MULTI) return 0;
    CHECK(pos + 3 <= len);
    int freq = src[pos++];
    if (freq == 255) {
        freq = src[pos] + 256 * src[pos + 1];
        pos += 2;
    }
    pos += freq;
    DhcAnsBlkHeader h;
    CHECK(pos < len && dhc_blk_parse_ans_stream(src + pos, len - pos, size, &h) == 0);
    return dhc_use_page_table(&h, B, n_subs);
}

/* Six occurrences are exactly 1.5 states at B=10. The bias applies only
 * to a full page with at least 128 symbols and no count above 1024. */
static void check_rounding(const DhcTables *tables)
{
    static const int cases[][4] = {
        {127, 1024, 4096, 3022}, {128, 1024, 4096, 3004},
        {128, 1025, 4096, 3073}, {128, 1024, 4095, 3075}
    };
    DhcCtx ctx = {0};
    ctx.B = 10;
    ctx.dhc_cache = tables;
    ctx.scratch.capacity = dhc_roundtrip_scratch(10, 4096);
    ctx.scratch.base = malloc(ctx.scratch.capacity);
    CHECK(ctx.scratch.base);
    uint8_t page[4096], packed[4096 + DHC_BLK_HDR_MAX_SIZE], out[4096];
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        int alphabet = cases[i][0], peak = cases[i][1], n = cases[i][2];
        memset(page, 0, (size_t)peak);
        for (int j = 0; j < 384; ++j) page[peak + j] = (uint8_t)(1 + j % 64);
        for (int j = 0; j < n - peak - 384; ++j)
            page[peak + 384 + j] = (uint8_t)(65 + j % (alphabet - 65));
        int len = dhc_compress_block(&ctx, page, n, packed, sizeof(packed));
        CHECK(len == cases[i][3]);
        CHECK(dhc_decompress_block(&ctx, packed, len, out, n) == n);
        CHECK(!memcmp(page, out, (size_t)n));
    }
    free(ctx.scratch.base);
}

int main(void)
{
    static const int lengths[] = {1, 2, 3, 4, 13, 63, 64, 65, 77, 127, 255, 509, 1023,
        2048, 3499, 3500, 4092, 4093, 4094, 4095, 4096, 4097, 8192, 16384, 32768,
        65536, 131071, 131072, 131073};
    static const unsigned alphabets[] = {1, 2, 4, 11, 12, 13, 16, 23, 24, 25, 64, 128, 255, 256};
    static const unsigned skew[] = {0, 50, 74, 75, 80, 95, 99};
    static const DhcTables *tables;
    int count = 0, direct = 0, damaged = 0;
#if DHC_DEFAULT_BLOCK_LOG2 == 12
    _Static_assert(DHC_WRITER_LIMIT == (32ULL << 30), "4 KiB pages support 32 GiB");
#else
    _Static_assert(DHC_WRITER_LIMIT == (1ULL << 40), "large-block writer supports 1 TiB");
#endif
    const size_t bytes = dhc_table_workspace(DHC_B_MAX);
    DhcWorkspace cache = {malloc(bytes), bytes};
    tables = dhc_tables_create(cache, DHC_B_MAX);
    CHECK(tables);
    check_rounding(tables);
    check_levels();
    DhcAnsBlkHeader probe = {0};
    probe.n_bytes = 4096;
    probe.stream_sizes[0] = 1024;
    CHECK(dhc_use_page_table(&probe, 10, 24));
    CHECK(!dhc_use_page_table(&probe, 10, 23));
    CHECK(!dhc_use_page_table(&probe, 14, 24));
    probe.stream_sizes[0] = 767;
    CHECK(!dhc_use_page_table(&probe, 10, 24));
    CHECK(dhc_sub_limit(10) == 548);
    CHECK(dhc_sub_limit(14) == 1095);
    CHECK(dhc_decode_scratch(10) < dhc_decode_scratch(14));
    CHECK(dhc_encode_scratch(10, 4096) < dhc_encode_scratch(14, 4096));
    for (int B = 10; B <= 14; B += 4) {
        DhcCtx enc = {0}, dec = {0};
        enc.B = dec.B = B;
        enc.dhc_cache = dec.dhc_cache = tables;
        dec.scratch.capacity = dhc_decode_scratch(B);
        dec.scratch.base = malloc(dec.scratch.capacity);
        CHECK(dec.scratch.base);
        for (size_t i = 0; i < sizeof(lengths) / sizeof(*lengths); ++i) {
            int n = lengths[i], cap = n + DHC_BLK_HDR_MAX_SIZE;
            uint8_t *src = malloc(n), *out = malloc(n), *packed = malloc(cap);
            CHECK(src && out && packed);
            enc.scratch.capacity = dhc_encode_scratch(B, (uint32_t)n);
            enc.scratch.base = malloc(enc.scratch.capacity);
            CHECK(enc.scratch.base);
            for (size_t a = 0; a < sizeof(alphabets) / sizeof(*alphabets); ++a) {
                for (size_t j = 0; j < sizeof(skew) / sizeof(*skew); ++j) {
                    for (int x = 0; x < n; ++x) {
                        unsigned z = draw() % 100 < skew[j] ? 0 : draw() % alphabets[a];
                        src[x] = (uint8_t)(z * 73 + 255);
                    }
                    int len = dhc_compress_block(&enc, src, n, packed, cap);
                    CHECK(len > 0 && len <= n + 5);
                    uint8_t *exact = malloc(len);
                    CHECK(exact);
                    memcpy(exact, packed, len);
                    memset(out, 0x5a, n);
                    CHECK(dhc_decompress_block(&dec, exact, len, out, n - 1) < 0);
                    CHECK(dhc_decompress_block(&dec, exact, len, out, n) == n);
                    CHECK(!memcmp(src, out, n));
                    if (uses_page_table(exact, len, n, B, dec.n_subs)) {
                        ++direct;
                        if (!damaged && n == 4096 && alphabets[a] >= 64) {
                            check_damaged_page(&dec, exact, len, out, n);
                            CHECK(!memcmp(src, out, n));
                            damaged = 1;
                        }
                    }
                    free(exact);
                    ++count;
                }
            }
            free(enc.scratch.base);
            free(src);
            free(out);
            free(packed);
        }
        free(dec.scratch.base);
    }
    CHECK(direct > 0 && damaged);
    printf("%d round trips, %d direct pages\n", count, direct);
    free(cache.base);
    return 0;
}
