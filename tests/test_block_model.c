/* SPDX-License-Identifier: MIT */
#include <dhc_block_model.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); \
} } while (0)
#define STATUS(x, code) CHECK(dhc_block_status(x) == (code))

enum { N = 16384, CAP = N + 1024 };
static uint8_t input[N], output[N], packed[CAP], ref[CAP];

static uint8_t *buffer(size_t n)
{
    uint8_t *p = malloc(n + 2);
    CHECK(n && p);
    memset(p, 0xa5, n + 2);
    return p + 1;
}

static void release(uint8_t *p, size_t n)
{
    CHECK(p[-1] == 0xa5 && p[n] == 0xa5);
    free(p - 1);
}

static int equal(const DhcFrequency *a, const DhcFrequency *b)
{
    return a->bits == b->bits && !memcmp(a->levels, b->levels, sizeof(a->levels));
}

static void exercise(unsigned b, unsigned alphabet)
{
    size_t t = dhc_block_tables_size(b), m = dhc_model_scratch_size(b);
    size_t c = dhc_ctable_size(b), d = dhc_dtable_size(b);
    size_t e = dhc_ctable_scratch_size(b, N), a = dhc_block_encode_scratch_size(b, N);
    uint8_t *tmp = buffer(t), *build = buffer(m), *cm = buffer(c), *dm = buffer(d);
    uint8_t *work = buffer(e), *ordinary = buffer(a);
    const DhcBlockTables *tables = dhc_block_tables_init(tmp, t, b);
    DhcBlockContext ctx = {tables, build, m};
    DhcBlockContext encoder = {tables, ordinary, a};
    CHECK(tables);
    for (size_t i = 0; i < N; ++i)
        input[i] = (uint8_t)((i & 3) == 3 ? (i >> 2) % alphabet : 0);
    uint32_t counts[256], expected[256] = {0};
    for (size_t i = 0; i < N; ++i) ++expected[input[i]];
    CHECK(dhc_histogram_count(counts, input, N) == DHC_OK);
    CHECK(!memcmp(counts, expected, sizeof(counts)));
    DhcFrequency freq, parsed;
    CHECK(dhc_frequency_normalize(&freq, tables, counts, b) == DHC_OK);
    CHECK(freq.bits == b);
    uint8_t bytes[DHC_FREQUENCY_MAX_SIZE + 1] = {0};
    size_t k = dhc_frequency_write(bytes, sizeof(bytes), tables, &freq);
    CHECK(k > 0 && k <= DHC_FREQUENCY_MAX_SIZE);
    STATUS(dhc_frequency_write(bytes, k - 1, tables, &freq), DHC_OUTPUT_TOO_SMALL);
    CHECK(dhc_frequency_write(bytes, k, tables, &freq) == k);
    CHECK(dhc_frequency_read(&parsed, tables, bytes, k) == DHC_OK && equal(&freq, &parsed));
    CHECK(dhc_frequency_read(&parsed, tables, bytes, k + 1) == DHC_INVALID_FORMAT);
    for (size_t i = 0; i < k; ++i)
        CHECK(dhc_frequency_read(&parsed, tables, bytes, i) == DHC_INVALID_FORMAT);

    size_t len = dhc_block_compress_using(&encoder, ref, CAP, input, N, b);
    /* A full 8-bit alphabet consumes all 256 states. Even a skewed
     * histogram then has no room to assign a shorter code. */
    int flat = (1u << b) == alphabet;
    CHECK(flat ? (len > N && len <= CAP && (ref[0] >> 6) == 0)
               : (len < N && (ref[0] >> 6) == 3));
    CHECK(dhc_block_compress_counted(&encoder, packed, CAP, input, N, b, counts) == len);
    CHECK(!memcmp(packed, ref, len));
    DhcFrequency from_block;
    CHECK(dhc_block_read_frequency(&from_block, tables, ref, len) == DHC_OK);
    CHECK(flat ? !from_block.bits : equal(&freq, &from_block));
    CHECK(dhc_block_read_frequency(&parsed, tables, NULL, 0) == DHC_INVALID_FORMAT);
    CHECK(!dhc_ctable_init(cm, c - 1, &ctx, &freq));
    CHECK(!dhc_dtable_init(dm, d - 1, &ctx, &freq));
    CHECK(!dhc_ctable_init(build, c, &ctx, &freq));
    CHECK(!dhc_dtable_init(tmp, d, &ctx, &freq));
    CHECK(!dhc_ctable_init(NULL, c, &ctx, &freq));
    CHECK(!dhc_dtable_init(dm, d, &ctx, NULL));
    --ctx.scratch_size;
    CHECK(!dhc_ctable_init(cm, c, &ctx, &freq));
    CHECK(!dhc_dtable_init(dm, d, &ctx, &freq));
    ++ctx.scratch_size;
    const DhcCTable *ct = NULL;
    const DhcDTable *dt = NULL;
    CHECK(dhc_ctable_build(NULL, cm, c, &ctx, &freq) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_dtable_build(&dt, dm, d, &ctx, NULL) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_ctable_build(&ct, cm, c - 1, &ctx, &freq) == DHC_RESOURCE_ERROR);
    CHECK(dhc_dtable_build(&dt, dm, d - 1, &ctx, &freq) == DHC_RESOURCE_ERROR);
    DhcFrequency invalid = freq;
    invalid.levels[0] = UINT16_MAX;
    CHECK(dhc_ctable_build(&ct, cm, c, &ctx, &invalid) == DHC_INVALID_FORMAT);
    CHECK(dhc_dtable_build(&dt, dm, d, &ctx, &invalid) == DHC_INVALID_FORMAT);
    CHECK(!ct && !dt);
    CHECK(dhc_ctable_build(&ct, cm, c, &ctx, &freq) == DHC_OK);
    CHECK(dhc_dtable_build(&dt, dm, d, &ctx, &parsed) == DHC_OK);
    CHECK(ct && dt);

    if (!flat) {
        size_t offset = 1 + (k >= 255 ? 3u : 1u) + k;
        CHECK(offset < len);
        size_t p = dhc_payload_compress(ct, packed, CAP, input, N, work, e);
        CHECK(p == len - offset && !memcmp(packed, ref + offset, p));
        CHECK(dhc_payload_decompress(dt, output, N, packed, p) == N);
        CHECK(!memcmp(output, input, N));
    }
    STATUS(dhc_payload_compress(ct, packed, CAP, input, N, work, e - 1), DHC_RESOURCE_ERROR);
    STATUS(dhc_payload_compress(ct, packed, CAP, NULL, 0, work, e), DHC_INVALID_ARGUMENT);
    STATUS(dhc_payload_compress(ct, packed, CAP, input, SIZE_MAX, work, e), DHC_SIZE_LIMIT);
    STATUS(dhc_payload_decompress(dt, output, SIZE_MAX, packed, 1), DHC_SIZE_LIMIT);
    STATUS(dhc_payload_decompress(dt, output, N, packed, SIZE_MAX), DHC_INVALID_FORMAT);
    STATUS(dhc_block_decompress_dtable(dt, output, N, packed, SIZE_MAX), DHC_INVALID_FORMAT);
    STATUS(dhc_payload_decompress(dt, output, N, NULL, 0), DHC_INVALID_FORMAT);
    STATUS(dhc_payload_decompress(dt, output, N, output, 1), DHC_INVALID_ARGUMENT);
    STATUS(dhc_payload_decompress(dt, output, 0, packed, 1), DHC_INVALID_ARGUMENT);

    /* Deliberately invalidate every input to both builders. */
    memset(&freq, 0xff, sizeof(freq));
    memset(&parsed, 0xff, sizeof(parsed));
    release(build, m);
    release(tmp, t);
    release(ordinary, a);
    uint8_t *copy = buffer(c + d);
    memcpy(copy, cm, c);
    memcpy(copy + c, dm, d);
    STATUS(dhc_block_compress_ctable(ct, packed, CAP, input, N, work, e - 1), DHC_RESOURCE_ERROR);
    STATUS(dhc_block_compress_ctable(ct, cm, c, input, N, work, e), DHC_INVALID_ARGUMENT);
    STATUS(dhc_block_compress_ctable(ct, packed, CAP, input, N, cm, c), DHC_INVALID_ARGUMENT);
    STATUS(dhc_block_compress_ctable(ct, packed, 1, input, N, work, e), DHC_OUTPUT_TOO_SMALL);
    STATUS(dhc_block_decompress_dtable(dt, dm, d, packed, len), DHC_INVALID_ARGUMENT);
    CHECK(dhc_block_compress_ctable(ct, packed, CAP, input, N, work, e) == len);
    CHECK(!memcmp(packed, ref, len));
    STATUS(dhc_block_decompress_dtable(dt, output, N - 1, packed, len), DHC_OUTPUT_TOO_SMALL);
    CHECK(dhc_block_decompress_dtable(dt, output, N, ref, len) == N && !memcmp(input, output, N));
    if (!flat) {
        STATUS(dhc_block_decompress_dtable(dt, output, N, ref, 2), DHC_INVALID_FORMAT);
        CHECK(dhc_block_decompress_dtable(dt, output, N, ref, len) == N);
    }
    if (alphabet < 256) {
        input[N - 1] = 255;
        STATUS(dhc_payload_compress(ct, packed, CAP, input, N, work, e), DHC_MODEL_MISMATCH);
        STATUS(dhc_block_compress_ctable(ct, packed, CAP, input, N, work, e), DHC_MODEL_MISMATCH);
    }

    static const size_t sizes[] = {0,1,2,3,4,7,31,63,64,127,511,1023,2049,4095,4096,4097,8193,N};
    for (size_t j = 0; j < sizeof(sizes) / sizeof(sizes[0]); ++j) {
        size_t n = sizes[j];
        for (size_t i = 0; i < n; ++i) input[i] = (uint8_t)(i % 3 ? 1 : 0);
        size_t z = dhc_ctable_scratch_size(b, n);
        CHECK(z <= e);
        if (n) {
            size_t bound = dhc_payload_compress_bound(b, n);
            uint8_t *payload = buffer(bound);
            size_t p = dhc_payload_compress(ct, payload, bound, input, n, work, z);
            CHECK(p && p <= bound);
            STATUS(dhc_payload_compress(ct, payload, p - 1, input, n, work, z), DHC_OUTPUT_TOO_SMALL);
            CHECK(dhc_payload_compress(ct, payload, p, input, n, work, z) == p);
            CHECK(dhc_payload_decompress(dt, output, n, payload, p) == n && !memcmp(input, output, n));
            release(payload, bound);
        }
        size_t size = dhc_block_compress_ctable(ct, packed, dhc_block_compress_bound(n),
                                                n ? input : NULL, n, work, z);
        CHECK(size && size <= dhc_block_compress_bound(n));
        memset(output, 0xbb, n);
        CHECK(dhc_block_decompress_dtable(dt, output, n, packed, size) == n);
        CHECK(!memcmp(output, input, n));
        memset(output, 0xbb, n);
        CHECK(dhc_block_decompress(output, n, packed, size) == n && !memcmp(input, output, n));
    }
    len = dhc_block_compress(packed, CAP, input, N);
    CHECK(len < N && (packed[0] >> 6) == 3);
    memset(output, 0xa5, N);
    STATUS(dhc_block_decompress_dtable(dt, output, N, packed, len), DHC_MODEL_MISMATCH);
    CHECK(output[0] == 0xa5);
    memset(input, 77, N);
    len = dhc_block_compress(packed, CAP, input, N);
    CHECK(len == 2 && dhc_block_decompress_dtable(dt, output, N, packed, len) == N);
    CHECK(!memcmp(output, input, N));
    CHECK(!memcmp(cm, copy, c) && !memcmp(dm, copy + c, d));
    release(copy, c + d);
    release(work, e);
    release(cm, c);
    release(dm, d);
}

/* The ten-byte MULTI example in docs/BLOCK_FORMAT.md. Inspection checks
 * the size trailer, but only decoding checks stream 0's terminal state. */
static void inspect_block(void)
{
    uint8_t block[] = {0xe1, 5, 3, 1, 0x3e, 0xe0, 0x12, 0x14, 0x14, 0xaa};
    const uint8_t plain[] = {0, 1, 1, 0, 1};
    DhcFrequency freq;
    DhcBlockContext ctx;
    size_t bytes = dhc_block_context_size(4, 0);
    uint8_t *mem = buffer(bytes);
    CHECK(dhc_block_context_init(&ctx, mem, bytes, 4, 0) == DHC_OK);

    block[9] = 0;
    CHECK(dhc_block_content_size(block, sizeof(block)) == sizeof(plain));
    CHECK(dhc_block_read_frequency(&freq, ctx.tables, block, sizeof(block)) == DHC_INVALID_FORMAT);
    block[9] = 0xaa;
    block[6] = 0x13;
    CHECK(dhc_block_content_size(block, sizeof(block)) == sizeof(plain));
    CHECK(dhc_block_read_frequency(&freq, ctx.tables, block, sizeof(block)) == DHC_OK);
    CHECK(freq.bits == 4 && freq.levels[0] == 6 && freq.levels[1] == 6);
    STATUS(dhc_block_decompress_using(&ctx, output, N, block, sizeof(block)), DHC_INVALID_FORMAT);

    block[6] = 0x12;
    CHECK(dhc_block_decompress_using(&ctx, output, N, block, sizeof(block)) == sizeof(plain));
    CHECK(!memcmp(output, plain, sizeof(plain)));

    /* Same precision and weights, different alphabet. A full block carries
     * enough information to reject the table before writing any output. */
    const DhcFrequency other = {4, {0, 0, 6, 6}};
    size_t size = dhc_dtable_size(4);
    uint8_t *storage = buffer(size);
    const DhcDTable *dt = dhc_dtable_init(storage, size, &ctx, &other);
    CHECK(dt);
    output[0] = 0xa5;
    STATUS(dhc_block_decompress_dtable(dt, output, N, block, sizeof(block)), DHC_MODEL_MISMATCH);
    CHECK(output[0] == 0xa5);
    release(storage, size);

    /* The standalone API requires two active symbols even at B = 4. */
    const uint8_t single[] = {0xc0, 3, 0, 0x4d, 0, 0x10, 0x0a};
    STATUS(dhc_block_decompress(output, N, single, sizeof(single)), DHC_INVALID_FORMAT);
    release(mem, bytes);
}

static void edges(void)
{
    uint32_t counts[256];
    DhcFrequency f, bad;
    size_t t = dhc_block_tables_size(15), a = dhc_block_encode_scratch_size(10, N);
    uint8_t *tmp = buffer(t), *scratch = buffer(a);
    const DhcBlockTables *tables = dhc_block_tables_init(tmp, t, 15);
    DhcBlockContext ctx = {tables, scratch, a};
    CHECK(tables && !dhc_model_scratch_size(3) && !dhc_ctable_size(16) && !dhc_dtable_size(0));
    CHECK(!dhc_payload_compress_bound(10, 0) && !dhc_payload_compress_bound(3, N));
    CHECK(!dhc_payload_compress_bound(16, N) && !dhc_payload_compress_bound(15, SIZE_MAX));
    /* At 15 bits the intermediate bit count exceeds UINT32_MAX. */
    for (unsigned b = 4; b <= 15; ++b) {
        uint64_t bits = (uint64_t)DHC_BLOCK_MAX_SIZE * b + 4 * (b + 8);
        CHECK(dhc_payload_compress_bound(b, DHC_BLOCK_MAX_SIZE) == bits / 8 + 13);
    }
    CHECK(!dhc_ctable_scratch_size(10, SIZE_MAX) && !dhc_ctable_scratch_size(16, 1));
    /* One nonzero level of 16 states. The sum alone would suggest B=4. */
    const uint8_t single[] = {0xcc, 3, 0, 0x01, 0x60, 0x02};
    CHECK(dhc_frequency_read(&f, tables, single + 2, 3) == DHC_INVALID_FORMAT);
    CHECK(dhc_block_read_frequency(&f, tables, single, sizeof(single)) == DHC_INVALID_FORMAT);
    STATUS(dhc_block_decompress_using(&ctx, output, N, single, sizeof(single)), DHC_INVALID_FORMAT);
    CHECK(dhc_histogram_count(NULL, input, N) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_histogram_count(counts, NULL, 1) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_histogram_count(counts, input, SIZE_MAX) == DHC_SIZE_LIMIT);
    CHECK(dhc_histogram_count(counts, NULL, 0) == DHC_OK);
    for (size_t i = 0; i < 256; ++i) CHECK(!counts[i]);
    CHECK(dhc_frequency_normalize(&f, tables, counts, 10) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_block_compress_counted(&ctx, packed, CAP, NULL, 0, 10, counts) == 1);
    CHECK(dhc_block_read_frequency(&f, tables, packed, 1) == DHC_OK && !f.bits);
    counts[0] = N;
    memset(input, 0, N);
    CHECK(dhc_frequency_normalize(&f, tables, counts, 10) == DHC_INVALID_ARGUMENT);
    CHECK(dhc_block_compress_counted(&ctx, packed, CAP, input, N, 10, counts) == 2);
    CHECK(dhc_block_read_frequency(&f, tables, packed, 2) == DHC_OK && !f.bits);
    input[N - 1] = 1;
    STATUS(dhc_block_compress_counted(&ctx, packed, CAP, input, N, 10, counts), DHC_MODEL_MISMATCH);
    counts[0] = UINT32_MAX;
    counts[1] = N + 1;
    STATUS(dhc_block_compress_counted(&ctx, packed, CAP, input, N, 10, counts), DHC_MODEL_MISMATCH);
    CHECK(dhc_frequency_normalize(&f, tables, counts, 10) == DHC_SIZE_LIMIT);
    counts[0] = counts[1] = N / 2;
    size_t k = dhc_block_compress_counted(&ctx, packed, CAP, input, N, 10, counts);
    CHECK(k < N && dhc_block_decompress(output, N, packed, k) == N && !memcmp(input, output, N));
    CHECK(dhc_frequency_normalize(&f, tables, counts, 10) == DHC_OK);
    bad = f;
    bad.bits = 9;
    STATUS(dhc_frequency_write(packed, CAP, tables, &bad), DHC_INVALID_FORMAT);
    bad = f;
    bad.levels[0] = UINT16_MAX;
    STATUS(dhc_frequency_write(packed, CAP, tables, &bad), DHC_INVALID_FORMAT);
    bad = f;
    bad.levels[0] = 0;
    STATUS(dhc_frequency_write(packed, CAP, tables, &bad), DHC_INVALID_FORMAT);
    k = dhc_frequency_write(packed, CAP, tables, &f);
    CHECK(k <= DHC_FREQUENCY_MAX_SIZE);
    size_t l = dhc_block_tables_size(4);
    uint8_t *mem = buffer(l);
    const DhcBlockTables *small = dhc_block_tables_init(mem, l, 4);
    CHECK(dhc_frequency_read(&bad, small, packed, k) == DHC_RESOURCE_ERROR);
    CHECK(dhc_frequency_normalize(&bad, small, counts, 10) == DHC_RESOURCE_ERROR);
    release(mem, l);
    for (size_t i = 0; i < N; ++i) input[i] = (uint8_t)i;
    CHECK(dhc_histogram_count(counts, input, N) == DHC_OK);
    CHECK(dhc_frequency_normalize(&f, tables, counts, 4) == DHC_INVALID_ARGUMENT);
    k = dhc_block_compress_counted(&ctx, packed, CAP, input, N, 4, counts);
    CHECK(k > N && k <= CAP && (packed[0] >> 6) == 0);
    CHECK(dhc_block_decompress(output, N, packed, k) == N && !memcmp(input, output, N));
    release(tmp, t);
    release(scratch, a);
}

static unsigned random_word(void)
{
    static uint32_t state = 36971;
    state = 1664525u * state + 1013904223u;
    return state;
}

/* Vary the input independently of the distribution, including very skewed
 * tables and tails that do not divide evenly into four streams. */
static void varied_models(unsigned b)
{
    size_t t = dhc_block_tables_size(15), m = dhc_model_scratch_size(b);
    size_t c = dhc_ctable_size(b), d = dhc_dtable_size(b);
    size_t e = dhc_ctable_scratch_size(b, N);
    uint8_t *tmp = buffer(t), *build = buffer(m), *cm = buffer(c), *dm = buffer(d);
    uint8_t *work = buffer(e);
    DhcBlockContext ctx = {dhc_block_tables_init(tmp, t, 15), build, m};
    CHECK(ctx.tables);
    unsigned limit = b >= 8 ? 256 : (1u << b);
    for (unsigned sample = 0; sample < 96; ++sample) {
        uint32_t counts[256] = {0};
        unsigned symbols = 2 + random_word() % (limit - 1);
        for (unsigned i = 0; i < symbols; ++i) counts[i] = 1 + random_word() % 256;
        if (sample % 3 == 0) counts[0] = 1u << 25;
        DhcFrequency f;
        CHECK(dhc_frequency_normalize(&f, ctx.tables, counts, b) == DHC_OK);
        const DhcCTable *ct = dhc_ctable_init(cm, c, &ctx, &f);
        const DhcDTable *dt = dhc_dtable_init(dm, d, &ctx, &f);
        CHECK(ct && dt);
        size_t n = 1 + random_word() % N;
        for (size_t i = 0; i < n; ++i) {
            uint32_t r = random_word();
            input[i] = (uint8_t)(sample % 2 && r >> 29 ? 0 : (r >> 8) % symbols);
        }
        size_t len = dhc_block_compress_ctable(ct, packed, dhc_block_compress_bound(n),
                                              input, n, work, e);
        CHECK(len && len <= CAP);
        CHECK(dhc_block_decompress_dtable(dt, output, N, packed, len) == n);
        CHECK(!memcmp(output, input, n));
        memset(output, 0x5a, n);
        CHECK(dhc_block_decompress(output, N, packed, len) == n && !memcmp(output, input, n));
        /* Corruption is not always detectable without a checksum. */
        packed[random_word() % len] ^= (uint8_t)(1u << (random_word() % 8));
        size_t result = dhc_block_decompress_dtable(dt, output, N, packed, len);
        CHECK(dhc_block_status(result) != DHC_OK || result <= N);
    }
    release(work, e);
    release(cm, c);
    release(dm, d);
    release(tmp, t);
    release(build, m);
}

int main(void)
{
    inspect_block();
    edges();
    for (unsigned b = DHC_BLOCK_MIN_BITS; b <= DHC_BLOCK_MAX_BITS; ++b) {
        varied_models(b);
        exercise(b, 2);
        if (b >= 8) exercise(b, 256);
        if (b >= 6) exercise(b, 37);
    }
    return 0;
}
