/* SPDX-License-Identifier: MIT */
/* Local registration for one application. Assign an unused ID and register
 * the same mapping before reading. Do not share one scratch area across workers. */
#include <blosc2.h>
#include <dhc_block.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CODE = 231, BLOCK = 32768, N = 4 * BLOCK + 897 };

static int encode(const uint8_t *src, int32_t n, uint8_t *dst, int32_t cap,
                  uint8_t meta, blosc2_cparams *params, const void *chunk)
{
    (void)chunk;
    if (n <= 0 || cap < 0 || !params || params->nthreads != 1 || !params->codec_params)
        return BLOSC2_ERROR_CODEC_PARAM;
    if ((size_t)n > DHC_BLOCK_MAX_SIZE) return 0;
    const DhcBlockContext *ctx = params->codec_params;
    size_t k = dhc_block_compress_using(ctx, dst, (size_t)cap, src, (size_t)n, meta);
    DhcStatus rc = dhc_block_status(k);
    /* Blosc2 copies the source itself when the codec returns zero. */
    if (rc == DHC_OUTPUT_TOO_SMALL) return 0;
    if (rc != DHC_OK) return BLOSC2_ERROR_DATA;
    return k < (size_t)n ? (int)k : 0;
}

static int decode(const uint8_t *src, int32_t n, uint8_t *dst, int32_t size,
                  uint8_t meta, blosc2_dparams *params, const void *chunk)
{
    (void)meta;
    (void)params;
    (void)chunk;
    if (n <= 0 || size <= 0) return BLOSC2_ERROR_DATA;
    size_t k = dhc_block_decompress(dst, (size_t)size, src, (size_t)n);
    return k == (size_t)size ? size : BLOSC2_ERROR_DATA;
}

static int roundtrip(blosc2_context *encoder, blosc2_context *decoder, int noisy)
{
    static uint8_t src[N], dst[N], packed[N + BLOSC2_MAX_OVERHEAD];
    uint32_t x = 473;
    for (size_t i = 0; i < N; ++i) {
        x = x * 1664525u + 1013904223u;
        src[i] = noisy ? (uint8_t)(x >> 24) : (uint8_t)(x >> 30);
    }
    int k = blosc2_compress_ctx(encoder, src, N, packed, (int32_t)sizeof(packed));
    if (k <= 0 || (!noisy && k >= N) || (noisy && k < N)) return 1;
    if (blosc2_decompress_ctx(decoder, packed, k, dst, N) != N || memcmp(src, dst, N))
        return 1;
    printf("%s: %d -> %d -> %d bytes\n", noisy ? "raw" : "DHC", N, k, N);
    return 0;
}

int main(void)
{
    blosc2_codec codec = {0};
    codec.compcode = CODE;
    codec.complib = CODE;
    codec.compname = "dhc_v0";
    codec.version = 1;
    codec.encoder = encode;
    codec.decoder = decode;
    blosc2_init();
    int failed = 1;
    blosc2_context *encoder = NULL, *decoder = NULL;
    DhcBlockContext ctx;
    size_t bytes = dhc_block_context_size(DHC_DEFAULT_B, BLOCK);
    void *storage = malloc(bytes);
    blosc2_cparams c = BLOSC2_CPARAMS_DEFAULTS;
    blosc2_dparams d = BLOSC2_DPARAMS_DEFAULTS;
    if (blosc2_register_codec(&codec) < 0 ||
        dhc_block_context_init(&ctx, storage, bytes, DHC_DEFAULT_B, BLOCK) != DHC_OK) goto done;
    memset(c.filters, 0, sizeof(c.filters));
    c.typesize = 1;
    c.nthreads = 1;
    c.compcode = CODE;
    c.compcode_meta = DHC_DEFAULT_B;
    c.codec_params = &ctx;
    c.blocksize = BLOCK;
    c.splitmode = BLOSC_NEVER_SPLIT;
    encoder = blosc2_create_cctx(c);
    decoder = blosc2_create_dctx(d);
    if (encoder && decoder)
        failed = roundtrip(encoder, decoder, 0) || roundtrip(encoder, decoder, 1);
done:
    if (decoder) blosc2_free_ctx(decoder);
    if (encoder) blosc2_free_ctx(encoder);
    free(storage);
    blosc2_destroy();
    return failed;
}
