/* SPDX-License-Identifier: MIT */
/* Compare each lane with the scalar decoder across the exact handoff
 * boundary, including legal zero-width inputs and zero-width outputs. */
#include "dhc_decode_engine.c"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(c) do { \
    if (!(c)) { \
        fprintf(stderr, "case %u, line %d: %s\n", trial, __LINE__, #c); \
        exit(1); \
    } \
} while (0)

enum { MAX_ROUNDS = 13, N_IN = 8*MAX_ROUNDS+16, N_OUT = 20*MAX_ROUNDS+32 };
static unsigned trial;
static uint32_t rng = 1117;
static DhcDecCell table[1 << DHC_MAIN_BITS];

static uint32_t draw(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void reference(DecStreamCtx dc[4], unsigned rounds)
{
    for (unsigned r = 0; r < rounds; ++r) {
        for (unsigned j = 0; j < 20; ++j) {
            DecStreamCtx *d = dc + j % 4;
            DhcDecCell c = table[d->state];
            MEM_writeLE32(d->op, (uint32_t)c);
            d->op += CELL_OUTLEN(c);
            d->state = CELL_NEWBASE(c);
            if (CELL_NBBITS(c)) d->state += dhc_take_top(&d->bd, CELL_NBBITS(c));
            if (j % 5 == 4)
                CHECK(dhc_reloadDStream(&d->bd) == BIT_DStream_unfinished);
        }
    }
}

/* At the exact limits one round fits. Moving any one lane just past a
 * limit must leave all four streams and the destination untouched. */
static void check_limits(void)
{
    const uint8_t input[16] = {0};
    uint8_t output[4][21];
    table[0] = (4ULL << 56) | UINT32_C(0x01010101);
    for (trial = 0; trial <= 12; ++trial) {
        DecStreamCtx dc[4] = {0}, saved[4];
        memset(output, 0, sizeof(output));
        for (int i = 0; i < 4; ++i) {
            dc[i].op = output[i];
            dc[i].op_end = output[i] + 21;
            dc[i].op_lim = output[i] + 1;
            dc[i].bd.start = (const char *)input;
            dc[i].bd.ptr = dc[i].bd.limitPtr = dc[i].bd.start + 8;
            dc[i].bd.bitsConsumed = 7;
        }
        DecStreamCtx *d = &dc[trial % 4];
        switch (trial / 4) {
        case 0: --d->op_end; --d->op_lim; break;
        case 1: --d->bd.ptr; break;
        case 2: ++d->bd.bitsConsumed; break;
        }
        memcpy(saved, dc, sizeof(dc));
        dhc_decode_bulk_msvc(dc, table);
        if (trial < 12) CHECK(memcmp(dc, saved, sizeof(dc)) == 0);
        for (int i = 0; i < 4; ++i) {
            unsigned written = trial == 12 ? 20 : 0;
            CHECK(dc[i].op == output[i] + written);
            for (unsigned j = 0; j < 21; ++j)
                CHECK(output[i][j] == (j < written));
        }
    }
}

int main(void)
{
    if (!dhc_msvc_has_bmi2()) return 77;
    check_limits();
    uint8_t input[4][N_IN], expected[4][N_OUT], actual[4][N_OUT];
    DecStreamCtx a[4], b[4];
    for (trial = 0; trial < 4096; ++trial) {
        const unsigned rounds = 1 + draw() % MAX_ROUNDS;
        for (unsigned j = 0; j < 1u << DHC_MAIN_BITS; ++j) {
            const unsigned n = trial < 96 ? trial / 8 : draw() % 12;
            const unsigned width = (1u << DHC_MAIN_BITS) - (1u << n) + 1;
            const uint32_t symbols = draw();
            const uint64_t base = draw() % width;
            const uint64_t length = trial < 96 ? 4 : draw() % 5;
            table[j] = (length << 56) | ((uint64_t)n << 48) | (base << 32) | symbols;
        }

        memset(a, 0, sizeof(a));
        memset(expected, 0xa5, sizeof(expected));
        memset(actual, 0xa5, sizeof(actual));
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < N_IN; ++j)
                input[i][j] = (uint8_t)(i == 0 ? 0 : i == 1 ? 255 : draw());
            DhcBitReader *d = &a[i].bd;
            d->start = (const char *)input[i];
            d->limitPtr = d->start + 8;
            d->ptr = d->start + 8 * rounds + (draw() & 7u);
            d->bitContainer = MEM_readLE64(d->ptr);
            d->bitsConsumed = (trial + i) & 7u;
            a[i].state = draw() & ((1u << DHC_MAIN_BITS) - 1);
            a[i].op = expected[i] + 8;
            a[i].op_end = a[i].op + 20 * rounds + 1;
            a[i].op_lim = a[i].op_end - 20;
            b[i] = a[i];
            b[i].op = actual[i] + 8;
            b[i].op_end = b[i].op + 20 * rounds + 1;
            b[i].op_lim = b[i].op_end - 20;
        }
        reference(a, rounds);
        if (trial < 96) {
            /* All entries emit four bytes. Only one output byte remains. */
            dhc_decode_bulk_msvc(b, table);
        } else if (rounds > 1 && (trial & 1)) {
            /* The second call starts at four different refill phases. */
            dhc_decode_batch_msvc(b, table, 1);
            dhc_decode_batch_msvc(b, table, rounds - 1);
        } else {
            dhc_decode_batch_msvc(b, table, rounds);
        }
        CHECK(!memcmp(expected, actual, sizeof(expected)));
        for (int i = 0; i < 4; ++i) {
            CHECK(a[i].op - expected[i] == b[i].op - actual[i]);
            CHECK(a[i].state == b[i].state);
            CHECK(a[i].bd.bitsConsumed == b[i].bd.bitsConsumed);
            CHECK(a[i].bd.bitContainer == b[i].bd.bitContainer);
            CHECK(a[i].bd.ptr == b[i].bd.ptr);
            CHECK(a[i].bd.start == b[i].bd.start && a[i].bd.limitPtr == b[i].bd.limitPtr);
        }
    }
    puts("4096 four-stream batches agree with the scalar reference");
    return 0;
}
