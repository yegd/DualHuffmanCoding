/* SPDX-License-Identifier: MIT */
/* Exercise the installed surface only. No private format or model includes. */
#include <dhc_block.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)
#define STATUS(x, code) CHECK(dhc_block_status(x) == (code))

enum { N = 4096 };
static uint8_t input[N], decoded[N + 1], packed[2 * N];

static void simple(void)
{
    size_t bound = dhc_block_compress_bound(N);
    CHECK(bound >= N && bound < sizeof(packed));
    CHECK(!dhc_block_compress_bound(SIZE_MAX));
    CHECK(!dhc_block_compress_bound(DHC_BLOCK_MAX_SIZE + 1u));
    CHECK(dhc_block_compress_bound(DHC_BLOCK_MAX_SIZE) > DHC_BLOCK_MAX_SIZE);
    CHECK(!dhc_block_tables_size(3) && !dhc_block_tables_size(16));
    CHECK(!dhc_block_decode_scratch_size(3) && !dhc_block_decode_scratch_size(16));
    CHECK(!dhc_block_encode_scratch_size(16, N) && !dhc_block_encode_scratch_size(10, SIZE_MAX));
    CHECK(!dhc_block_tables_init(NULL, 0, 15));
    STATUS(dhc_block_compress(NULL, 0, input, N), DHC_OUTPUT_TOO_SMALL);
    STATUS(dhc_block_compress(NULL, bound, input, N), DHC_INVALID_ARGUMENT);
    STATUS(dhc_block_compress(packed, bound, NULL, N), DHC_INVALID_ARGUMENT);
    STATUS(dhc_block_compress(packed, bound, input, SIZE_MAX), DHC_SIZE_LIMIT);
    STATUS(dhc_block_compress(packed + 1, bound, packed, 32), DHC_INVALID_ARGUMENT);
    STATUS(dhc_block_compress_using(NULL, packed, bound, input, 10, 10), DHC_INVALID_ARGUMENT);
    STATUS(dhc_block_decompress_using(NULL, input, N, packed, 10), DHC_INVALID_ARGUMENT);
    STATUS(dhc_block_content_size(NULL, 0), DHC_INVALID_FORMAT);
    STATUS(dhc_block_content_size(NULL, 1), DHC_INVALID_ARGUMENT);
    STATUS(dhc_block_content_size(packed, SIZE_MAX), DHC_INVALID_FORMAT);
    static const uint8_t invalid[][2] = {
        {0x80,0}, {0x60,0}, {0x21,1}, {0x20,0}, {0xe0,0}, {0x22,1}
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i)
        STATUS(dhc_block_decompress(decoded, N, invalid[i], 2), DHC_INVALID_FORMAT);
    uint8_t huge[] = {0x5f, 0};
    STATUS(dhc_block_decompress(decoded, N, huge, sizeof(huge)), DHC_SIZE_LIMIT);

    size_t n = dhc_block_compress(packed, 1, NULL, 0);
    CHECK(n == 1 && packed[0] == 0x20);
    CHECK(dhc_block_content_size(packed, n) == 0);
    CHECK(dhc_block_decompress(NULL, 0, packed, n) == 0);
    memset(input, 17, N);
    n = dhc_block_compress(packed, 2, input, N);
    CHECK(n == 2 && packed[0] >> 6 == 1);
    STATUS(dhc_block_decompress(decoded, N - 1, packed, n), DHC_OUTPUT_TOO_SMALL);
    STATUS(dhc_block_decompress(NULL, 0, packed, n), DHC_OUTPUT_TOO_SMALL);
    STATUS(dhc_block_decompress(NULL, N, packed, n), DHC_INVALID_ARGUMENT);
    STATUS(dhc_block_decompress(packed, N, packed, n), DHC_INVALID_ARGUMENT);
    decoded[N] = 0xa5;
    CHECK(dhc_block_decompress(decoded, sizeof(decoded), packed, n) == N);
    CHECK(!memcmp(input, decoded, N) && decoded[N] == 0xa5);
    for (int i = 0; i < 32; ++i) input[i] = (uint8_t)i;
    STATUS(dhc_block_compress(packed, 32, input, 32), DHC_OUTPUT_TOO_SMALL);
    n = dhc_block_compress(packed, 33, input, 32);
    CHECK(n == 33 && packed[0] >> 6 == 0);
    decoded[32] = 0xa5;
    CHECK(dhc_block_decompress(decoded, N, packed, n) == 32);
    CHECK(!memcmp(input, decoded, 32) && decoded[32] == 0xa5);
    STATUS(dhc_block_decompress(decoded, N, packed, n + 1), DHC_INVALID_FORMAT);
    STATUS(dhc_block_decompress(decoded, N, packed, n - 1), DHC_INVALID_FORMAT);
}

static void golden(unsigned bits, const char *path, size_t offset)
{
    FILE *f = fopen(path, "rb");
    CHECK(f && !fseek(f, (long)offset, SEEK_SET));
    uint8_t ref[396];
    CHECK(fread(ref, 1, sizeof(ref), f) == 395 && feof(f));
    CHECK(!fclose(f));
    CHECK(dhc_block_content_size(ref, 395) == N);
    CHECK(dhc_block_decompress(decoded, N, ref, 395) == N && !memcmp(decoded, input, N));
    if (bits == DHC_DEFAULT_B) {
        size_t n = dhc_block_compress(packed, sizeof(packed), input, N);
        CHECK(n == 395 && !memcmp(packed, ref, n));
    }
    size_t t = dhc_block_tables_size(bits), e = dhc_block_encode_scratch_size(bits, N);
    size_t d = dhc_block_decode_scratch_size(bits), s = e > d ? e : d;
    uint8_t *storage = malloc(t + s + 3);
    CHECK(storage);
    memset(storage, 0xa5, t + s + 3);
    CHECK(!dhc_block_tables_init(storage + 1, t - 1, bits));
    DhcBlockContext ctx = {dhc_block_tables_init(storage + 1, t, bits), storage + t + 2, e};
    CHECK(ctx.tables);
    STATUS(dhc_block_compress_using(&ctx, packed, sizeof(packed), input, N, 16),
           DHC_INVALID_ARGUMENT);
    --ctx.scratch_size;
    STATUS(dhc_block_compress_using(&ctx, packed, sizeof(packed), input, N, bits),
           DHC_RESOURCE_ERROR);
    DhcBlockContext alias = {ctx.tables, storage + 1, e};
    STATUS(dhc_block_compress_using(&alias, packed, sizeof(packed), input, N, bits),
           DHC_INVALID_ARGUMENT);
    ctx.scratch_size = e;
    size_t n = dhc_block_compress_using(&ctx, packed, sizeof(packed), input, N, bits);
    CHECK(n == 395 && !memcmp(packed, ref, n));
    ctx.scratch_size = d - 1;
    STATUS(dhc_block_decompress_using(&ctx, decoded, N, packed, n), DHC_RESOURCE_ERROR);
    ctx.scratch_size = d;
    STATUS(dhc_block_decompress_using(&ctx, ctx.scratch, N, packed, n), DHC_INVALID_ARGUMENT);
    STATUS(dhc_block_decompress_using(&ctx, decoded, N - 1, packed, n), DHC_OUTPUT_TOO_SMALL);
    STATUS(dhc_block_decompress_using(&ctx, decoded, N, packed, n - 1), DHC_INVALID_FORMAT);
    packed[1] = 0;
    STATUS(dhc_block_decompress_using(&ctx, decoded, N, packed, n), DHC_INVALID_FORMAT);
    /* A well-formed frequency segment with only level 1 sums to one state. */
    const uint8_t bad_sum[] = {0xcc, 2, 0, 4, 0x02};
    STATUS(dhc_block_decompress_using(&ctx, decoded, N, bad_sum, sizeof(bad_sum)),
           DHC_INVALID_FORMAT);
    decoded[N] = 0xa5;
    CHECK(dhc_block_decompress_using(&ctx, decoded, sizeof(decoded), ref, n) == N);
    CHECK(decoded[N] == 0xa5 && !memcmp(decoded, input, N));
    CHECK(storage[0] == 0xa5 && storage[t+1] == 0xa5 && storage[t+s+2] == 0xa5);
    free(storage);
}

/* All streams have the same input. The decoder must not depend on the
 * previous block or the file encoder's configured default. */
static void mixed_precision(void)
{
    size_t t = dhc_block_tables_size(15), d = dhc_block_decode_scratch_size(15);
    uint8_t *storage = malloc(t + d);
    CHECK(storage);
    DhcBlockContext ctx = {dhc_block_tables_init(storage, t, 15), storage + t, d};
    CHECK(ctx.tables);
    size_t saved = 0;
    uint8_t copy[sizeof(packed)];
    for (unsigned b = 15; b >= 4; --b) {
        size_t n = dhc_block_compress_using(&ctx, packed, sizeof(packed), input, N, b);
        CHECK(n < N && n > 2 && packed[0] >> 6 == 3);
        if (b == 15) {
            saved = n;
            memcpy(copy, packed, n);
        }
        CHECK(dhc_block_decompress_using(&ctx, decoded, N, packed, n) == N);
        CHECK(!memcmp(input, decoded, N));
        CHECK(dhc_block_decompress(decoded, N, packed, n) == N && !memcmp(input, decoded, N));
    }
    ctx.tables = dhc_block_tables_init(storage, t, 10);
    CHECK(ctx.tables);
    STATUS(dhc_block_decompress_using(&ctx, decoded, N, copy, saved), DHC_RESOURCE_ERROR);
    STATUS(dhc_block_compress_using(&ctx, packed, sizeof(packed), input, N, 15),
           DHC_RESOURCE_ERROR);
    free(storage);
}

static void combined(void)
{
    const size_t n = dhc_block_context_size(15, N);
    uint8_t *base = malloc(n + 65);
    CHECK(n && base);
    CHECK(!dhc_block_context_size(0, N) && !dhc_block_context_size(16, N));
    CHECK(!dhc_block_context_size(10, SIZE_MAX));
    CHECK(dhc_block_context_size(15, DHC_BLOCK_MAX_SIZE) > n);
    STATUS((size_t)-127, DHC_INVALID_ARGUMENT);
    DhcBlockContext ctx;
    CHECK(dhc_block_context_init(NULL, base, n, 15, N) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_block_context_init(&ctx, NULL, n, 15, N) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_block_context_init(&ctx, base, SIZE_MAX, 15, N) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_block_context_init(&ctx, &ctx, n, 15, N) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_block_context_init(&ctx, base, n, 16, N) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_block_context_init(&ctx, base, n, 15, SIZE_MAX) == DHC_SIZE_LIMIT);
    CHECK(dhc_block_context_init(&ctx, base, n, 15, 0) == DHC_OK);
    CHECK(dhc_block_compress_using(&ctx, packed, 1, NULL, 0, 15) == 1);
    CHECK(dhc_block_decompress_using(&ctx, NULL, 0, packed, 1) == 0);
    STATUS(dhc_block_compress_using(&ctx, packed, N, input, SIZE_MAX, 14), DHC_SIZE_LIMIT);
    STATUS(dhc_block_decompress_using(&ctx, input, N, packed, SIZE_MAX), DHC_INVALID_FORMAT);
    for (unsigned max = 4; max <= 15; ++max) {
        size_t bytes = dhc_block_context_size(max, N);
        CHECK(bytes && bytes <= n);
        for (int offset = 1; offset <= 64; ++offset) {
            uint8_t *storage = base + offset;
            storage[-1] = storage[bytes] = 0xa5;
            CHECK(dhc_block_context_init(&ctx, storage, bytes, max, N) == DHC_OK);
            DhcBlockContext saved = ctx;
            CHECK(dhc_block_context_init(&ctx, storage, bytes - 1, max, N) == DHC_RESOURCE_ERROR);
            CHECK(ctx.tables == saved.tables && ctx.scratch == saved.scratch &&
                  ctx.scratch_size == saved.scratch_size);
            CHECK(ctx.scratch_size >= dhc_block_decode_scratch_size(max));
            for (unsigned b = 4; b <= max; ++b) {
                CHECK(ctx.scratch_size >= dhc_block_encode_scratch_size(b, N));
                if (offset != 1 && b != max) continue;
                size_t k = dhc_block_compress_using(&ctx, packed, sizeof(packed), input, N, b);
                CHECK(k < N && dhc_block_decompress_using(&ctx, decoded, N, packed, k) == N);
                CHECK(!memcmp(input, decoded, N));
            }
            CHECK(storage[-1] == 0xa5 && storage[bytes] == 0xa5);
        }
    }
    free(base);
}

int main(void)
{
    simple();
    for (int i = 0; i < N; ++i) input[i] = (uint8_t)(i % 4 == 3);
    golden(10, "vectors/page-multi.dhc", 34);
    golden(14, "vectors/multi.dhc", 35);
    mixed_precision();
    combined();
    return 0;
}
