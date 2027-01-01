/* SPDX-License-Identifier: MIT */
/* Capacity must not affect the encoded representation. Exercise both the
 * parallel encoder and its low-space path through public interfaces only. */
#include <dhc_block_model.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); \
} } while (0)

enum { N = 131073, CAP = 2 * N + 32 };
static uint8_t src[N], decoded[N], reference[CAP], trial[CAP + 1];

static void compare(size_t expected, size_t actual)
{
    CHECK(expected && expected <= CAP && actual == expected);
    CHECK(!memcmp(reference, trial, expected) && trial[expected] == 0xa5);
}

static void check_capacity(const DhcBlockContext *ctx, unsigned b, size_t n)
{
    uint32_t counts[256];
    CHECK(dhc_histogram_count(counts, src, n) == DHC_OK);
    size_t k = dhc_block_compress_using(ctx, reference, dhc_block_compress_bound(n), src, n, b);
    CHECK(k && k <= CAP);
    trial[k - 1] = trial[k] = 0xa5;
    CHECK(dhc_block_status(dhc_block_compress_using(ctx, trial, k - 1, src, n, b))
          == DHC_OUTPUT_TOO_SMALL);
    CHECK(trial[k - 1] == 0xa5);
    compare(k, dhc_block_compress_using(ctx, trial, k, src, n, b));
    memset(trial, 0xa5, k);
    compare(k, dhc_block_compress_counted(ctx, trial, k, src, n, b, counts));
    if (b == DHC_DEFAULT_B) {
        memset(trial, 0xa5, k);
        compare(k, dhc_block_compress(trial, k, src, n));
    }
    CHECK(dhc_block_decompress_using(ctx, decoded, n, trial, k) == n);
    CHECK(!memcmp(src, decoded, n));
}

static void check_fixed(const DhcBlockContext *ctx, unsigned b)
{
    uint32_t counts[256] = {100000, 1, 1};
    DhcFrequency freq;
    CHECK(dhc_frequency_normalize(&freq, ctx->tables, counts, b) == DHC_OK);
    size_t c = dhc_ctable_size(b), d = dhc_dtable_size(b);
    void *cm = malloc(c), *dm = malloc(d);
    const DhcCTable *ct = dhc_ctable_init(cm, c, ctx, &freq);
    const DhcDTable *dt = dhc_dtable_init(dm, d, ctx, &freq);
    CHECK(ct && dt);
    for (unsigned mode = 0; mode < 3; ++mode) {
        for (size_t i = 0; i < N; ++i)
            src[i] = mode == 0 ? (uint8_t)(i % 101 == 0) :
                     mode == 1 ? (uint8_t)(i % 2 + 1) : (uint8_t)(i < N / 4 ? 2 : 0);
        size_t work = dhc_ctable_scratch_size(b, N);
        CHECK(work <= ctx->scratch_size);
        size_t k = dhc_block_compress_ctable(ct, reference, CAP, src, N, ctx->scratch, work);
        CHECK(k && k <= CAP);
        trial[k - 1] = trial[k] = 0xa5;
        CHECK(dhc_block_status(dhc_block_compress_ctable(ct, trial, k - 1, src, N, ctx->scratch, work))
              == DHC_OUTPUT_TOO_SMALL && trial[k - 1] == 0xa5);
        compare(k, dhc_block_compress_ctable(ct, trial, k, src, N, ctx->scratch, work));
        size_t bound = dhc_payload_compress_bound(b, N);
        CHECK(bound && bound <= CAP);
        k = dhc_payload_compress(ct, reference, bound, src, N, ctx->scratch, work);
        CHECK(k && k <= bound);
        if (mode == 1 && b >= 12) CHECK(k > N);
        trial[k - 1] = trial[k] = 0xa5;
        CHECK(dhc_block_status(dhc_payload_compress(ct, trial, k - 1, src, N, ctx->scratch, work))
              == DHC_OUTPUT_TOO_SMALL && trial[k - 1] == 0xa5);
        compare(k, dhc_payload_compress(ct, trial, k, src, N, ctx->scratch, work));
        CHECK(dhc_payload_decompress(dt, decoded, N, trial, k) == N && !memcmp(decoded, src, N));
        memset(trial, 0, k);
        CHECK(dhc_block_status(dhc_payload_decompress(dt, decoded, N, trial, k)) == DHC_INVALID_FORMAT);
    }
    free(dm);
    free(cm);
}

int main(void)
{
    const size_t lengths[] = {0, 1, 2, 3, 5, 7, 63, 64, 65, 127, 128, 255, 256, 257,
                              513, 1023, 1024, 1025, 2047, 2048, 2049, 4095, 4096, 4097,
                              8192, 16387, 65535, 65536, 65537, N - 1, N};
    for (unsigned b = 4; b <= 15; ++b) {
        size_t bytes = dhc_block_context_size(b, N);
        uint8_t *allocation = malloc(bytes + 1);
        DhcBlockContext ctx;
        CHECK(allocation && dhc_block_context_init(&ctx, allocation + 1, bytes, b, N) == DHC_OK);
        for (unsigned mode = 0; mode < 4; ++mode) {
            uint32_t state = 9876;
            for (size_t j = 0; j < N; ++j) {
                state = state * 1664525u + 1013904223u;
                src[j] = mode == 0 ? 42 : mode == 1 ? (uint8_t)(state >> 24) :
                         mode == 2 ? (uint8_t)((state >> 20) % 13) : (uint8_t)(j % 23 == 0);
            }
            for (size_t i = 0; i < sizeof(lengths) / sizeof(*lengths); ++i)
                check_capacity(&ctx, b, lengths[i]);
        }
        check_fixed(&ctx, b);
        free(allocation);
    }
    return 0;
}
