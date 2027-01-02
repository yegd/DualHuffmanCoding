/* SPDX-License-Identifier: MIT */
/**
 * @file test_lookup.c
 * @brief 固定 docs/ALGORITHM.md 的 AAAB 模型，验证前缀覆盖、表项输出和下一状态。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
/* A dedicated test translation unit gives access to the private table builder.
 * Do not export packed table cells through the library API. */
#include "dhc_decode_engine.c"
#include "dhc_model.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { \
    if (!(test)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test); \
        return 1; \
    } \
} while (0)

/* Build a complete set of dyadic frequencies including two singletons.
 * Compare both builders, then check each original long-code transition
 * against its subchannel, independently of the packed backup layout. */
static int check_secondary(DhcCtx *ctx)
{
    enum { MAIN = 1 << DHC_MAIN_BITS };
    static uint8_t input[1 << DHC_B_MAX];
    for (int B = DHC_MAIN_BITS + 1; B <= DHC_B_MAX; ++B) {
        const size_t bytes = table_bytes(table_slots(B, DHC_MAIN_BITS), DHC_MAIN_BITS);
        uint64_t *a = malloc(bytes), *b = malloc(bytes);
        CHECK(a && b);
        ctx->B = B;
        uint16_t levels[256];
        input[0] = 0;
        for (int i = 0; i < B; ++i)
            memset(input + ((size_t)1 << i), i + 1, (size_t)1 << i);
        dhc_normalize_freq_quantized(input, ctx->dhc_cache, B, 1 << B, levels);
        CHECK(!dhc_build_model(ctx->scratch, levels, ctx, NULL));
        DhcDecBuilder model = {ctx->all_subs, ctx->n_subs, B, DHC_MAIN_BITS, NULL, 0};
        CHECK(!build_dec_tables(&model, a, ctx->scratch));
        model.linear = 1;
        CHECK(!build_dec_tables(&model, b, ctx->scratch));
        CHECK(!memcmp(a, b, MAIN * sizeof(*a)));
        unsigned seen = 0;
        for (int i = 0; i < ctx->n_subs; ++i) {
            const Sub s = ctx->all_subs[i];
            const int bits = B - s.j - DHC_MAIN_BITS;
            if (bits <= 0) continue;
            const uint64_t jump = b[s.code_c >> bits];
            const int extra = CELL_NBBITS(jump);
            CHECK(!CELL_OUTLEN(jump) && extra >= bits && extra <= B - DHC_MAIN_BITS);
            const unsigned width = 1u << (extra - bits);
            const unsigned start = CELL_NEWBASE(jump) + (s.code_c % (1u << bits)) * width;
            CHECK(start >= MAIN && start + width <= table_slots(B, DHC_MAIN_BITS));
            const int read = B - s.j - extra - s.ell;
            CHECK(read >= 0 && read <= DHC_MAIN_BITS);
            for (unsigned j = 0; j < width; ++j) {
                const uint64_t step = original_step(model.original, start + j);
                CHECK(CELL_OUTLEN(step) == 1 && CELL_NBBITS(step) == read);
                CHECK(CELL_NEWBASE(step) == ((s.sigma * width + j) << read));
                CHECK(a[start + j] == b[start + j]);
                ++seen;
            }
        }
        CHECK(seen >= 2);
        free(b);
        free(a);
    }
    return 0;
}

/* No padding beyond the physical stream. After its marker and payload,
 * reads must yield zero, even when the initial window was incomplete. */
static int check_windows(void)
{
    for (unsigned size = 1; size <= 17; ++size) {
        uint8_t *p = malloc(size);
        CHECK(p);
        for (unsigned i = 0; i < size; ++i) p[i] = (uint8_t)(i * 157 + 19);
        DhcBitReader r;
        p[size - 1] = 0;
        CHECK(dhc_reader_init(&r, p, size) < 0);
        for (unsigned bit = 0; bit < 8; ++bit) {
            p[size - 1] = (uint8_t)((2u << bit) - 1);
            CHECK(!dhc_reader_init(&r, p, size));
            if (bit) CHECK(dhc_reader_reload(&r) == DHC_READER_ACTIVE);
            for (unsigned left = (size - 1) * 8 + bit; left; --left) {
                const unsigned i = left - 1;
                CHECK(dhc_take_top(&r, 1) == ((p[i / 8] >> (i % 8)) & 1u));
                dhc_reader_reload(&r);
            }
            CHECK(dhc_reader_reload(&r) == DHC_READER_ZERO_TAIL);
            CHECK(dhc_take_top(&r, 11) == 0);
            CHECK(dhc_reader_reload(&r) == DHC_READER_ZERO_TAIL);
            r.bitsConsumed = 65;
            CHECK(dhc_reader_reload(&r) == DHC_READER_OVERFLOW);
        }
        free(p);
    }
    return 0;
}

int main(void)
{
    CHECK(!check_windows());
    enum { EXAMPLE_B = 14 };  /* docs/ALGORITHM.md 中的固定状态图。 */
    static const DhcTables *tables;
    static Sub subs[DHC_MAX_TOTAL_SUBS];
    static uint64_t cells[(2u << EXAMPLE_B) + (2u << DHC_MAIN_BITS)];
    uint8_t input[4096];
    uint16_t levels[256];
    DhcCtx ctx = {0};
    ctx.B = EXAMPLE_B;
    ctx.all_subs = subs;
    ctx.scratch.capacity = dhc_decode_scratch(DHC_B_MAX);
    ctx.scratch.base = malloc(ctx.scratch.capacity);
    CHECK(ctx.scratch.base);
    const size_t bytes = dhc_table_workspace(DHC_B_MAX);
    DhcWorkspace cache = {malloc(bytes), bytes};
    tables = dhc_tables_create(cache, DHC_B_MAX);
    CHECK(tables);
    ctx.dhc_cache = tables;
    for (size_t i = 0; i < sizeof(input); i++) input[i] = "AAAB"[i % 4];
    dhc_normalize_freq_quantized(input, tables, ctx.B, sizeof(input), levels);
    CHECK(tables->level_freq[levels['A']] == 12288);
    CHECK(tables->level_freq[levels['B']] == 4096);
    CHECK(dhc_build_model(ctx.scratch, levels, &ctx, NULL) == 0);
    CHECK(ctx.n_subs == 5);

    /* The five prefixes partition 2^14 slots, independently of leaf order. */
    unsigned covered = 0;
    for (int i = 0; i < ctx.n_subs; ++i) {
        const Sub s = subs[i];
        int k = ctx.B - s.j;
        if (s.symbol == 'A' && k == 2 && s.code_c == 2) covered |= 1;
        if (s.symbol == 'A' && k == 2 && s.code_c == 3) covered |= 16;
        if (s.symbol == 'A' && k == 2 && s.code_c == 0) covered |= 2;
        if (s.symbol == 'B' && k == 3 && s.code_c == 2) covered |= 4;
        if (s.symbol == 'B' && k == 3 && s.code_c == 3) covered |= 8;
    }
    CHECK(covered == 31);
    DhcDecBuilder model = {subs, ctx.n_subs, ctx.B, DHC_MAIN_BITS, NULL, 0};
    CHECK(build_dec_tables(&model, cells, ctx.scratch) == 0);
#ifdef DHC_BENCH_SINGLE_SYMBOL
    /* Enumerate all three-bit suffixes. Every path emits AAAB and consumes
     * exactly those three bits, so the final state equals the suffix. */
    static const unsigned widths[] = {0, 1, 0, 2};
    for (unsigned suffix = 0; suffix < 8; ++suffix) {
        unsigned state = 1280, remaining = 3;
        for (unsigned i = 0; i < 4; ++i) {
            CHECK(state < (1u << DHC_MAIN_BITS));
            const uint64_t cell = cells[state];
            CHECK(CELL_OUTLEN(cell) == 1 && (uint8_t)cell == (uint8_t)"AAAB"[i]);
            CHECK(CELL_NBBITS(cell) == widths[i]);
            remaining -= widths[i];
            state = CELL_NEWBASE(cell) + ((suffix >> remaining) & ((1u << widths[i]) - 1));
        }
        CHECK(remaining == 0 && state == suffix);
    }
#else
    const uint64_t hit = cells[1280];
    CHECK(CELL_OUTLEN(hit) == 4 && CELL_NBBITS(hit) == 3 && CELL_NEWBASE(hit) == 0);
    CHECK((uint32_t)hit == UINT32_C(0x42414141));
#endif
    /* A one-symbol stream can omit all symbol bits, but never its B-bit state.
     * Exercise the final transition independently of file-level CRC. */
    uint8_t payload[8] = {0, 0x40};
    uint8_t decoded[4] = {0};
    DecStreamCtx stream;
    CHECK(init_stream_ctx(&stream, payload, 2, decoded, decoded, DHC_MAIN_BITS, ctx.B) < 0);
    payload[1] = 0x20;
    CHECK(init_stream_ctx(&stream, payload, 2, decoded, decoded + 1, DHC_MAIN_BITS, ctx.B) < 0);
    payload[1] = 0x40;
    DhcAnsBlkHeader h = {0};
    h.n_bytes = 1;
    h.payload = payload;
    h.stream_sizes[0] = 2;
    DhcDecCell basic[2] = {(1ULL << 56) | 'A', (1ULL << 56) | 'B'};
    uint64_t original[2];
    memcpy(original, basic, sizeof(original));
    CHECK(decompress_multi_streams(&h, basic, decoded, DHC_MAIN_BITS, ctx.B, original) == 0);
    CHECK(decoded[0] == 'A');
    basic[0] |= 1ULL << 32;
    memcpy(original, basic, sizeof(original));
    CHECK(decompress_multi_streams(&h, basic, decoded, DHC_MAIN_BITS, ctx.B, original) < 0);
    CHECK(!check_secondary(&ctx));
    free(ctx.scratch.base);
    free(cache.base);
    return 0;
}
