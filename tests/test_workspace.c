/* SPDX-License-Identifier: MIT */
/* Verify workspace bounds with deliberately misaligned start addresses. */
#include "dhc_workspace.h"
#include "dhc_arena.h"
#include "dhc_resource_limits.h"
#include "dhc_compress.h"
#include "dhc_decompress.h"
#include "dhc_subchannel.h"
#include "dhc_async_io.h"
#include "dhc_file_format.h"
#include "dhc_temp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

static void check_arena(void)
{
    DhcArena ar = {0};
    CHECK(dhc_arena_init(&ar, SIZE_MAX) < 0 && !ar.base && !ar.capacity);
    CHECK(!dhc_arena_alloc(&ar, 0));
    CHECK(!dhc_arena_alloc_aligned(&ar, 1, 8));
    CHECK(dhc_arena_init(&ar, 256) == 0);
    CHECK(dhc_arena_alloc(&ar, 1) == ar.base);
    CHECK(!dhc_arena_alloc_aligned(&ar, 1, 0));
    CHECK(!dhc_arena_alloc_aligned(&ar, 1, 3));
    CHECK(!dhc_arena_alloc_aligned(&ar, SIZE_MAX, 64));
    CHECK(!dhc_arena_alloc(&ar, SIZE_MAX) && ar.top == 1);
    DhcArena copy = ar;
    copy.top = copy.capacity + 1;
    CHECK(!dhc_arena_alloc(&copy, 1) && !dhc_arena_alloc_aligned(&copy, 1, 8));
    CHECK(copy.top == copy.capacity + 1);
    copy = ar;
    void *p = dhc_arena_alloc_aligned(&copy, 128, 64);
    CHECK(p && ((uintptr_t)p & 63) == 0 && ar.top == 1);
    CHECK(dhc_arena_alloc(&ar, 255) == ar.base + 1);
    CHECK(!dhc_arena_alloc(&ar, 1) && ar.top == 256);
    CHECK(!dhc_arena_alloc_aligned(&ar, 1, 64) && ar.top == 256);
    dhc_arena_free(&ar);
    CHECK(!ar.base && !ar.capacity && !ar.top);
    dhc_arena_free(&ar);
}

static void check_borrowed_storage(void)
{
    uint8_t data[192];
    DhcWorkspace space = {data + 1, sizeof(data) - 1};
    DhcWorkspace tail = space;
    CHECK(!dhc_workspace_split((DhcWorkspace){NULL, 64}, 1, 1, &tail));
    CHECK(!dhc_workspace_split((DhcWorkspace){data, SIZE_MAX}, 1, 1, &tail));
    CHECK(!dhc_workspace_split(space, 1, 0, &tail));
    CHECK(!dhc_workspace_split(space, 1, 3, &tail));
    CHECK(!dhc_workspace_split(space, SIZE_MAX, 64, &tail));
    CHECK(tail.base == space.base && tail.capacity == space.capacity);
    uint8_t *p = dhc_workspace_split(space, 64, 64, &tail);
    CHECK(p && !((uintptr_t)p & 63) && tail.base == p + 64);
    CHECK(tail.base + tail.capacity == data + sizeof(data));
    CHECK(dhc_workspace_split(tail, tail.capacity, 1, &tail) == p + 64);
    CHECK(!tail.capacity && !dhc_workspace_split(tail, 1, 1, NULL));

    enum { B = 10, N = 4096 };
    const size_t bytes = dhc_roundtrip_workspace(B, N);
    uint8_t *mem = malloc(bytes + 2);
    CHECK(mem);
    DhcWorkspace storage = {mem + 1, bytes};
    DhcCtx ctx = {0};
    memset(mem, 0xa5, bytes + 2);
    CHECK(dhc_init_context(NULL, B, storage) < 0);
    CHECK(dhc_init_context(&ctx, DHC_B_MAX + 1, storage) < 0);
    CHECK(dhc_init_context(&ctx, B, (DhcWorkspace){NULL, bytes}) < 0);
    CHECK(dhc_init_context(&ctx, B, (DhcWorkspace){mem, SIZE_MAX}) < 0);
    CHECK(dhc_init_context(&ctx, B, (DhcWorkspace){mem, dhc_table_workspace(B)}) < 0);
    for (size_t i = 0; i < bytes + 2; ++i) CHECK(mem[i] == 0xa5);
    CHECK(!dhc_init_context(&ctx, B, storage));
    CHECK(ctx.B == B && ctx.dhc_cache && !ctx.all_subs && !ctx.n_subs);
    CHECK(ctx.scratch.base == storage.base + dhc_table_workspace(B));
    CHECK(ctx.scratch.capacity == dhc_roundtrip_scratch(B, N));
    for (size_t i = 0; i < ctx.scratch.capacity; ++i) CHECK(ctx.scratch.base[i] == 0xa5);
    const DhcTables *cache = ctx.dhc_cache;
    CHECK(dhc_init_context(&ctx, B, (DhcWorkspace){NULL, bytes}) < 0);
    CHECK(ctx.dhc_cache == cache && ctx.scratch.base == storage.base + dhc_table_workspace(B));
    CHECK(mem[0] == 0xa5 && mem[bytes + 1] == 0xa5);
    free(mem);
}

/* The bound includes padding for any base address. Find the exact allocation
 * threshold for this address, then verify failure one byte below it. The
 * block wrapper may legally switch to RAW when the ANS workspace is short. */
static void check_threshold(DhcCtx *ctx, const uint8_t *src, int n,
                            uint8_t *packed, int cap, uint8_t *out, int decode)
{
    int size = dhc_compress_block(ctx, src, n, packed, cap);
    CHECK(size > 0 && (packed[0] >> 6) == DHC_BTYPE_MULTI);
    size_t lo = 0, hi = decode ? dhc_decode_scratch(ctx->B) : dhc_encode_scratch(ctx->B, (uint32_t)n);
    for (;;) {
        int last = hi == lo + 1;
        size_t limit = last ? lo : (hi + lo) / 2;
        ctx->scratch.capacity = limit;
        memset(ctx->scratch.base + limit, 0xa5, 32);
        int ok;
        if (decode) {
            int count = dhc_decompress_block(ctx, packed, (uint32_t)size, out, (uint32_t)n);
            ok = count == n;
            CHECK(ok ? !memcmp(src, out, (size_t)n) : count < 0);
        } else {
            int count = dhc_compress_block(ctx, src, n, packed, cap);
            CHECK(count > 0);
            ok = (packed[0] >> 6) == DHC_BTYPE_MULTI;
            CHECK(ok ? count == size : (packed[0] >> 6) == DHC_BTYPE_RAW);
        }
        CHECK(!ctx->all_subs && (ok ? ctx->n_subs > 0 : ctx->n_subs == 0));
        for (int i = 0; i < 32; ++i) CHECK(ctx->scratch.base[limit + i] == 0xa5);
        if (last) { CHECK(!ok); break; }
        if (ok) hi = limit;
        else lo = limit;
    }
    ctx->scratch.capacity = hi;
    if (decode) {
        CHECK(dhc_decompress_block(ctx, packed, (uint32_t)size, out, (uint32_t)n) == n);
        CHECK(!memcmp(src, out, (size_t)n));
    } else {
        CHECK(dhc_compress_block(ctx, src, n, packed, cap) == size);
        CHECK((packed[0] >> 6) == DHC_BTYPE_MULTI);
    }
}

static void check_tables(void)
{
    static const unsigned counts[] = {20, 30, 56, 82, 148, 214, 376, 538, 924, 1310, 2208, 3106};
    CHECK(!dhc_table_workspace(DHC_B_MIN - 1) && !dhc_table_workspace(DHC_B_MAX + 1));
    for (int B = DHC_B_MIN; B <= DHC_B_MAX; ++B) {
        size_t bytes = dhc_table_workspace(B);
        uint8_t *buf = malloc(bytes + 2);
        CHECK(buf);
        memset(buf, 0xa5, bytes + 2);
        DhcWorkspace storage = {buf + 1, bytes - 1}; /* seven bytes of padding */
        CHECK(!dhc_tables_create(storage, B));
        for (size_t i = 0; i < bytes + 2; ++i) CHECK(buf[i] == 0xa5);
        storage.capacity = bytes;
        const DhcTables *t = dhc_tables_create(storage, B);
        CHECK(t && t->sub_cache_used == counts[B - DHC_B_MIN]);
        if (B < DHC_B_MAX) {
            uint8_t src[] = {1, 2}, dst[16];
            DhcCtx wrong = {0};
            wrong.B = B + 1;
            wrong.dhc_cache = t;
            CHECK(dhc_compress_block(&wrong, src, 2, dst, sizeof(dst)) < 0);
        }
        CHECK(t->n_levels == t->n_levels_at_B[B] && t->cache[t->n_levels-1].F == (1u << B));
        CHECK(buf[0] == 0xa5 && buf[bytes + 1] == 0xa5);
        free(buf);
    }
}

static void check_scratch(void)
{
    enum { BLOCK = 1 << 17, CAP = BLOCK + DHC_BLK_HDR_MAX_SIZE };
    static const DhcTables *tables;
    static uint8_t src[BLOCK], packed[CAP], restored[BLOCK];
    DhcCtx ctx = {0};
    const size_t bytes = dhc_table_workspace(DHC_B_MAX);
    DhcWorkspace cache = {malloc(bytes), bytes};
    tables = dhc_tables_create(cache, DHC_B_MAX);
    CHECK(tables);
    ctx.dhc_cache = tables;
    CHECK(dhc_encode_scratch(DHC_B_MIN - 1, BLOCK) == 0);
    CHECK(dhc_decode_scratch(DHC_B_MAX + 1) == 0);
    for (int B = DHC_B_MIN; B <= DHC_B_MAX; ++B) {
        ctx.B = B;
        for (int i = 0; i < BLOCK; ++i) src[i] = (uint8_t)(i % 4 == 0);
        size_t enc = dhc_encode_scratch(B, BLOCK), dec = dhc_decode_scratch(B);
        CHECK(enc && dec && enc < (1u << 20) && dec < (1u << 20));
        uint8_t *mem = malloc((enc > dec ? enc : dec) + 96);
        CHECK(mem);
        for (int offset = 1; offset <= 64; ++offset) {
            mem[offset - 1] = 0xa5;
            ctx.scratch.base = mem + offset;
            ctx.scratch.capacity = enc;
            ctx.scratch.base[enc] = 0x55;
            int size = dhc_compress_block(&ctx, src, BLOCK, packed, CAP);
            CHECK(size > 0 && (packed[0] >> 6) == DHC_BTYPE_MULTI);
            CHECK(ctx.scratch.base == mem + offset && ctx.scratch.capacity == enc);
            CHECK(mem[offset - 1] == 0xa5 && ctx.scratch.base[enc] == 0x55);
            ctx.scratch.capacity = dec;
            ctx.scratch.base[dec] = 0x55;
            CHECK(dhc_decompress_block(&ctx, packed, (uint32_t)size, restored, BLOCK) == BLOCK);
            CHECK(!memcmp(src, restored, BLOCK));
            CHECK(ctx.scratch.base == mem + offset && ctx.scratch.capacity == dec);
            CHECK(mem[offset - 1] == 0xa5 && ctx.scratch.base[dec] == 0x55);
        }
        for (int decode = 0; decode <= 1; ++decode) {
            ctx.scratch.capacity = enc;
            check_threshold(&ctx, src, BLOCK - 3, packed, CAP, restored, decode);
        }
        /* Use the last nontrivial level for maximal splitting. Then mix
         * 255 rare symbols to exercise the secondary tables at high B. */
        for (int many = 0; many <= (B > DHC_MAIN_BITS); ++many) {
            const int L = 1 << B;
            const int tail = many ? 512 : L - tables->level_freq[tables->n_levels_at_B[B] - 2];
            for (int i = 0; i < BLOCK; ++i) {
                int x = (i * 73 + 17) & (L - 1);
                if (x >= tail) src[i] = 0;
                else if (!many) src[i] = 1;
                else if (x < 384) src[i] = (uint8_t)(1 + x / 3);
                else src[i] = (uint8_t)(x < 510 ? 129 + x - 384 : 255);
            }
            ctx.scratch.capacity = enc;
            int size = dhc_compress_block(&ctx, src, BLOCK, packed, CAP);
            CHECK(size > 0 && (packed[0] >> 6) == DHC_BTYPE_MULTI);
            ctx.scratch.capacity = dec;
            CHECK(dhc_decompress_block(&ctx, packed, (uint32_t)size, restored, BLOCK) == BLOCK);
            CHECK(!memcmp(src, restored, BLOCK));
        }
        free(mem);
    }
    free(cache.base);
}

/* Probe every writer size, including 512 MiB, without allocating the buffers. */
static void check_pipeline(void)
{
    const size_t index = DHC_DEFAULT_MAX_BLOCKS * sizeof(uint32_t);
    CHECK(index == (32u << 20));
    for (int log = 12; log <= DHC_BLOCK_LOG2_MAX; log = log == 12 ? 17 : log + 1) {
        const uint32_t raw = 1u << log;
        for (int B = DHC_B_MIN; B <= DHC_B_MAX; ++B) {
            for (int decode = 0; decode <= 1; ++decode) {
                size_t scratch = decode ? dhc_decode_scratch(B) : dhc_encode_scratch(B, raw);
                uint32_t packed = decode ? dhc_max_encoded_block(log) : raw + DHC_BLK_HDR_MAX_SIZE;
                size_t pair = (size_t)raw + packed + 2 * (DHC_BUFFER_ALIGNMENT - 1);
                size_t codec = dhc_codec_workspace(B, scratch);
                CHECK(codec == dhc_table_workspace(B) + scratch);
                size_t one = codec + pair;
                size_t two = one + pair;
                int sync = 0;
                CHECK(scratch && one + index <= DHC_DEFAULT_MEMORY_BUDGET);
                CHECK(!dhc_pipeline_capacity(codec, raw, packed, index, index + one - 1, &sync));
                CHECK(dhc_pipeline_capacity(codec, raw, packed, index, index + one, &sync) == one && sync);
                sync = 0;
                CHECK(dhc_pipeline_capacity(codec, raw, packed, index, index + two - 1, &sync) == one && sync);
                CHECK(dhc_pipeline_capacity(codec, raw, packed, index, index + two, &sync) == one && sync);
                sync = 0;
                size_t chosen = dhc_pipeline_capacity(codec, raw, packed, index, index + two, &sync);
                if (two > PTRDIFF_MAX) CHECK(chosen == one && sync);
                else CHECK(chosen == two && !sync);
            }
        }
    }
    int sync = 0;
    CHECK(!dhc_codec_workspace(DHC_B_MIN - 1, 1));
    CHECK(!dhc_codec_workspace(14, 0));
    CHECK(!dhc_codec_workspace(14, SIZE_MAX));
    CHECK(!dhc_pipeline_capacity(SIZE_MAX, 1, 1, 0, SIZE_MAX, &sync));
    CHECK(!dhc_pipeline_capacity(1, 1, 1, SIZE_MAX, 1024, &sync));
    CHECK(!dhc_pipeline_capacity(0, 1, 1, 0, SIZE_MAX, &sync));
    CHECK(!dhc_pipeline_capacity(PTRDIFF_MAX, 1, 1, 0, UINT64_MAX, &sync));
    CHECK(!dhc_pipeline_capacity(1, 1, 1, SIZE_MAX, UINT64_MAX, &sync));
#if SIZE_MAX == UINT32_MAX
    CHECK(!dhc_pipeline_capacity(1, UINT32_MAX, UINT32_MAX, 0, UINT64_MAX, &sync));
#endif
}

/* A reusable context keeps templates and its scratch range across calls. The leaf
 * array is temporary even when the block finishes successfully. */
static void check_block_lifetime(void)
{
    enum { N = 4096, CAP = N + DHC_BLK_HDR_MAX_SIZE };
    uint8_t input[N], out[N], packed[CAP], other[CAP];
    for (int i = 0; i < N; ++i) input[i] = (uint8_t)(i % 4 == 3);
    for (int B = DHC_B_MIN; B <= DHC_B_MAX; ++B) {
        DhcCtx ctx = {0};
        const size_t bytes = dhc_roundtrip_workspace(B, N);
        DhcWorkspace storage = {malloc(bytes), bytes};
        CHECK(!dhc_init_context(&ctx, B, storage));
        const DhcTables *tables = ctx.dhc_cache;
        DhcWorkspace saved = ctx.scratch;
        CHECK(saved.base == storage.base + dhc_table_workspace(B));
        CHECK(saved.capacity == dhc_roundtrip_scratch(B, N));
        int len = dhc_compress_block(&ctx, input, N, packed, CAP);
        CHECK(len > 0 && (packed[0] >> 6) == DHC_BTYPE_MULTI);
        const int subs = ctx.n_subs;
        CHECK(!ctx.all_subs && subs > 0);
        CHECK(dhc_decompress_block(&ctx, packed, len, out, N) == N);
        CHECK(!ctx.all_subs && ctx.n_subs == subs && !memcmp(input, out, N));

        memset(out, 'Z', N);
        int run = dhc_compress_block(&ctx, out, N, other, CAP);
        CHECK(run > 0 && (other[0] >> 6) == DHC_BTYPE_RLE);
        CHECK(!ctx.all_subs && !ctx.n_subs);
        CHECK(dhc_decompress_block(&ctx, packed, len, out, N) == N);
        CHECK(dhc_decompress_block(&ctx, other, run, out, N) == N);
        CHECK(!ctx.all_subs && !ctx.n_subs && out[0] == 'Z');

        for (int i = 0; i < 32; ++i) out[i] = (uint8_t)i;
        int raw = dhc_compress_block(&ctx, out, 32, other, CAP);
        CHECK(raw == 33 && (other[0] >> 6) == DHC_BTYPE_RAW);
        CHECK(!ctx.all_subs && !ctx.n_subs);
        CHECK(dhc_decompress_block(&ctx, packed, len, out, N) == N);
        CHECK(dhc_decompress_block(&ctx, other, raw, out, N) == 32);
        CHECK(!ctx.all_subs && !ctx.n_subs);
        for (int i = 0; i < 32; ++i) CHECK(out[i] == i);

        /* Early exits before modeling must drop the preceding MULTI count. */
        CHECK(dhc_decompress_block(&ctx, packed, len, out, N) == N);
        CHECK(dhc_decompress_block(&ctx, packed, len, out, N - 1) < 0);
        CHECK(!ctx.all_subs && !ctx.n_subs);
        CHECK(dhc_decompress_block(&ctx, packed, len, out, N) == N);
        int empty = dhc_compress_block(&ctx, NULL, 0, other, CAP);
        CHECK(empty > 0 && !ctx.all_subs && !ctx.n_subs);
        CHECK(dhc_decompress_block(&ctx, other, empty, out, N) == 0);
        CHECK(!ctx.all_subs && !ctx.n_subs);

        /* Force a failure after the leaf allocation. Then reuse the storage. */
        ctx.scratch.capacity = sizeof(Sub) * dhc_sub_limit(B) + sizeof(Sub);
        CHECK(dhc_decompress_block(&ctx, packed, len, out, N) < 0);
        CHECK(!ctx.all_subs && !ctx.n_subs);
        ctx.scratch.capacity = saved.capacity;
        CHECK(dhc_decompress_block(&ctx, packed, len, out, N) == N);
        CHECK(!ctx.all_subs && ctx.n_subs == subs && !memcmp(input, out, N));
        CHECK(dhc_compress_block(&ctx, input, N, other, 0) < 0);
        CHECK(!ctx.all_subs && !ctx.n_subs);
        CHECK(dhc_compress_block(&ctx, input, N, other, CAP) == len);
        CHECK(!ctx.all_subs && ctx.n_subs == subs && !memcmp(packed, other, len));
        CHECK(ctx.scratch.base == saved.base);
        CHECK(ctx.scratch.capacity == saved.capacity && ctx.dhc_cache == tables && ctx.B == B);
        free(storage.base);
    }
}

static void check_model_inputs(void)
{
    enum { B = 4 };
    const uint32_t counts[256] = {1};
    const DhcFrequency freq = {B, {6, 6}};
    DhcCtx ctx;
    const size_t bytes = dhc_roundtrip_workspace(B + 1, 1);
    DhcWorkspace storage = {malloc(bytes), bytes};
    CHECK(!dhc_init_context(&ctx, B + 1, storage));
    DhcBlockContext build = {ctx.dhc_cache, ctx.scratch.base, ctx.scratch.capacity};
    size_t size = dhc_ctable_size(B);
    void *mem = malloc(size);
    const DhcCTable *ct = dhc_ctable_init(mem, size, &build, &freq);
    CHECK(ct);
    uint8_t input = 0, dst[32] = {0};

    /* Reject ambiguous models before falling back to RAW or using a table. */
    CHECK(dhc_compress_with_model(&ctx, &input, 1, dst, sizeof(dst), NULL, ct) < 0);
    CHECK(dhc_encode_payload(&ctx, &input, 1, NULL, ct, dst, sizeof(dst)) < 0);
    ctx.B = B;
    CHECK(dhc_compress_with_model(&ctx, &input, 1, dst, sizeof(dst), counts, ct) < 0);
    CHECK(dhc_encode_payload(&ctx, &input, 1, freq.levels, ct, dst, sizeof(dst)) < 0);
    CHECK(dhc_encode_payload(&ctx, &input, 1, NULL, NULL, dst, sizeof(dst)) < 0);
    CHECK(dhc_encode_payload(&ctx, &input, 1, NULL, ct, dst, sizeof(dst)) > 0);
    free(mem);

    /* A v0 archive supplies B and can carry this legacy singleton MULTI. */
    const uint8_t single[] = {0xc0, 3, 0, 0x4d, 0, 0x10, 0x0a};
    dst[0] = 0xa5;
    CHECK(dhc_decompress_block(&ctx, single, sizeof(single), dst, sizeof(dst)) == 1);
    CHECK(dst[0] == 0);
    free(storage.base);
}

static void check_reader(void)
{
    uint8_t first[4] = {0}, second[4] = {0};
    AsyncReader reader;
    FILE *f = dhc_temp_stream();
    CHECK(f && fwrite("abcdefgh", 1, 8, f) == 8);
    rewind(f);
    CHECK(dhc_async_reader_init(&reader, f, 4, first, first) < 0);
    CHECK(dhc_async_reader_init(&reader, f, 3, first, first + 1) < 0);
    CHECK(dhc_async_reader_init(&reader, f, 4, first, second) == 0);
    size_t got;
    int error;
    dhc_async_reader_request(&reader, 4);
    CHECK(dhc_async_reader_wait(&reader, &got, &error) == first);
    CHECK(!error && got == 4 && !memcmp(first, "abcd", 4));
    dhc_async_reader_request(&reader, 5);
    CHECK(dhc_async_reader_wait(&reader, &got, &error) == second);
    CHECK(error && !got && !second[0]);
    CHECK(dhc_async_reader_close(&reader) < 0 && ftell(f) == 4);
    CHECK(fclose(f) == 0);
}

int main(void)
{
    check_arena();
    check_borrowed_storage();
    check_tables();
    check_scratch();
    check_block_lifetime();
    check_model_inputs();
    check_pipeline();
    check_reader();
    return 0;
}
