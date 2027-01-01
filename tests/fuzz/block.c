/* SPDX-License-Identifier: MIT */
/* A bounded, single-threaded differential test of the public decoder paths.
 * Never allocate from an input length field. Corruption can be undetectable. */
#include <dhc_block_model.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); abort(); \
} } while (0)
enum { LIMIT = 4096 };
static DhcBlockContext ctx;
static void *workspace, *table_mem, *fixed_mem;
static const DhcDTable *fixed;
static uint8_t out[LIMIT + 1], other[LIMIT + 1];

static void setup(void)
{
    const unsigned max = DHC_BLOCK_MAX_BITS;
    size_t bytes = dhc_block_context_size(max, LIMIT);
    workspace = malloc(bytes);
    CHECK(dhc_block_context_init(&ctx, workspace, bytes, max, LIMIT) == DHC_OK);
    size_t cap = 0;
    for (unsigned b = DHC_BLOCK_MIN_BITS; b <= max; ++b)
        if (dhc_dtable_size(b) > cap) cap = dhc_dtable_size(b);
    table_mem = malloc(cap);
    fixed_mem = malloc(dhc_dtable_size(10));
    uint32_t counts[256] = {3, 1};
    DhcFrequency f;
    CHECK(dhc_frequency_normalize(&f, ctx.tables, counts, 10) == DHC_OK);
    fixed = dhc_dtable_init(fixed_mem, dhc_dtable_size(10), &ctx, &f);
    CHECK(table_mem && fixed);
}

static const DhcDTable *build(const DhcFrequency *freq)
{
    const DhcDTable *dt = dhc_dtable_init(table_mem, dhc_dtable_size(freq->bits), &ctx, freq);
    CHECK(dt);
    return dt;
}

/* External entry point required by libFuzzer. */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (!fixed) setup();
    if (size > 2 * LIMIT) return 0;
    out[LIMIT] = other[LIMIT] = 0x5a;
    size_t hint = dhc_block_content_size(data, size);
    size_t a = dhc_block_decompress_using(&ctx, out, LIMIT, data, size);
    size_t b = dhc_block_decompress(other, LIMIT, data, size);
    CHECK(a == b);
    if (dhc_block_status(a) == DHC_OK)
        CHECK(a == hint && a <= LIMIT && !memcmp(out, other, a));
    DhcFrequency f;
    DhcStatus status = dhc_block_read_frequency(&f, ctx.tables, data, size);
    if (dhc_block_status(a) == DHC_OK) CHECK(status == DHC_OK);
    if (status == DHC_OK) {
        const DhcDTable *dt = f.bits ? build(&f) : fixed;
        memset(other, 0x5a, LIMIT);
        CHECK(dhc_block_decompress_dtable(dt, other, LIMIT, data, size) == a);
        if (dhc_block_status(a) == DHC_OK) CHECK(!memcmp(out, other, a));
    }
    if (dhc_frequency_read(&f, ctx.tables, data, size) == DHC_OK) (void)build(&f);
    size_t p = dhc_payload_decompress(fixed, other, LIMIT, data, size);
    CHECK(dhc_block_status(p) != DHC_OK || p == LIMIT);
    CHECK(out[LIMIT] == 0x5a && other[LIMIT] == 0x5a);
    return 0;
}

#ifdef DHC_MUTATION_TEST
static uint32_t next_word(void)
{
    static uint32_t state = 31791;
    state = state * 1664525u + 1013904223u;
    return state;
}

int main(void)
{
    uint8_t src[LIMIT], packed[LIMIT + 512], mutated[sizeof(packed)];
    setup();
    for (unsigned b = 4; b <= 15; ++b) {
        for (size_t i = 0; i < LIMIT; ++i) src[i] = (uint8_t)(i % 4 == 3);
        size_t n = dhc_block_compress_using(&ctx, packed, sizeof(packed), src, LIMIT, b);
        CHECK(n > 8 && n < LIMIT && (packed[0] >> 6) == 3);
        LLVMFuzzerTestOneInput(packed, n);
        for (size_t i = 0; i < n; ++i) {
            LLVMFuzzerTestOneInput(packed, i);
            memcpy(mutated, packed, n);
            mutated[i] ^= (uint8_t)(1u << (next_word() >> 29));
            LLVMFuzzerTestOneInput(mutated, n);
        }
        for (unsigned t = 0; t < 256; ++t) {
            packed[n] = (uint8_t)t;
            LLVMFuzzerTestOneInput(packed, n + 1);
            memcpy(mutated, packed, n);
            mutated[n - 1] = (uint8_t)t;
            LLVMFuzzerTestOneInput(mutated, n);
            size_t k = next_word() % 400;
            for (size_t i = 0; i < k; ++i) mutated[i] = (uint8_t)(next_word() >> 24);
            LLVMFuzzerTestOneInput(mutated, k);
        }
        CHECK(dhc_block_decompress_using(&ctx, out, LIMIT, packed, n) == LIMIT);
        CHECK(!memcmp(out, src, LIMIT));
    }
    free(fixed_mem);
    free(table_mem);
    free(workspace);
    return 0;
}
#endif
