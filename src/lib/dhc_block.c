/* SPDX-License-Identifier: MIT */
#include "dhc_block_internal.h"
#include <string.h>
#include "dhc_compress.h"
#include "dhc_decompress.h"
#include "dhc_resource_limits.h"
#include "dhc_workspace.h"
#include <limits.h>
#include <stdlib.h>

_Static_assert(DHC_BLOCK_MIN_BITS == DHC_B_MIN && DHC_BLOCK_MAX_BITS == DHC_B_MAX &&
               DHC_BLOCK_MAX_SIZE == (1u << DHC_BLOCK_LOG2_MAX) &&
               DHC_BLOCK_MAX_SIZE + DHC_BLK_HDR_MAX_SIZE < INT_MAX,
               "check the public block limits and the internal int conversions");

DhcStatus dhc_block_status(size_t result)
{
    /* All codec lengths fit int. Undo the unsigned conversion without
     * converting an out-of-range size_t directly to a signed type. */
    if (result <= INT_MAX) return DHC_OK;
    size_t code = (size_t)0 - result;
    return code <= (size_t)(-DHC_MODEL_MISMATCH) ? (DhcStatus)-(int)code : DHC_INVALID_ARGUMENT;
}

size_t dhc_block_compress_bound(size_t src_size)
{
    return src_size <= DHC_BLOCK_MAX_SIZE ? src_size + DHC_BLK_HDR_MAX_SIZE : 0;
}

size_t dhc_block_tables_size(unsigned bits)
{
    return bits <= DHC_B_MAX ? dhc_table_workspace((int)bits) : 0;
}

const DhcBlockTables *dhc_block_tables_init(void *storage, size_t capacity, unsigned bits)
{
    size_t required = dhc_block_tables_size(bits);
    if (!required || capacity < required) return NULL;
    return dhc_tables_create((DhcWorkspace){storage, capacity}, (int)bits);
}

size_t dhc_block_encode_scratch_size(unsigned bits, size_t max_src_size)
{
    if (bits > DHC_B_MAX || max_src_size > DHC_BLOCK_MAX_SIZE) return 0;
    return dhc_encode_scratch((int)bits, (uint32_t)max_src_size);
}

size_t dhc_block_decode_scratch_size(unsigned max_bits)
{
    if (max_bits > DHC_B_MAX) return 0;
    size_t max = 0;
    for (unsigned b = DHC_B_MIN; b <= max_bits; ++b) {
        size_t size = dhc_decode_scratch((int)b);
        if (size > max) max = size;
    }
    return max;
}

size_t dhc_block_context_size(unsigned max_bits, size_t max_src_size)
{
    if (max_bits < DHC_B_MIN || max_bits > DHC_B_MAX ||
        max_src_size > DHC_BLOCK_MAX_SIZE) return 0;
    size_t scratch = 0;
    for (unsigned b = DHC_B_MIN; b <= max_bits; ++b) {
        size_t bytes = dhc_roundtrip_scratch((int)b, (uint32_t)max_src_size);
        if (!bytes) return 0;
        if (bytes > scratch) scratch = bytes;
    }
    return dhc_codec_workspace((int)max_bits, scratch);
}

DhcStatus dhc_block_context_init(DhcBlockContext *ctx, void *storage, size_t capacity,
                                 unsigned max_bits, size_t max_src_size)
{
    if (!ctx || !storage || capacity > PTRDIFF_MAX ||
        max_bits < DHC_B_MIN || max_bits > DHC_B_MAX ||
        dhc_overlaps(ctx, sizeof(*ctx), storage, capacity)) return DHC_INVALID_ARGUMENT;
    if (max_src_size > DHC_BLOCK_MAX_SIZE) return DHC_SIZE_LIMIT;
    size_t bytes = dhc_block_context_size(max_bits, max_src_size);
    DhcCtx job;
    if (!bytes || capacity < bytes ||
        dhc_init_context(&job, (int)max_bits, (DhcWorkspace){storage, bytes}) < 0)
        return DHC_RESOURCE_ERROR;
    *ctx = (DhcBlockContext){job.dhc_cache, job.scratch.base, job.scratch.capacity};
    return DHC_OK;
}

/* Only the one-shot API owns storage. A reusable context borrows both
 * regions and never retains the model, input or output of a previous call. */
static DhcStatus prepare(DhcCtx *job, const DhcBlockContext *ctx,
                         int bits, size_t scratch, void **owned)
{
    if (bits < DHC_B_MIN || bits > DHC_B_MAX || !scratch) return DHC_INVALID_ARGUMENT;
    if (ctx) {
        if (!ctx->tables->n_levels_at_B[bits] || ctx->scratch_size < scratch)
            return DHC_RESOURCE_ERROR;
        *job = (DhcCtx){ .B = bits, .dhc_cache = ctx->tables,
                         .scratch = {ctx->scratch, ctx->scratch_size} };
        return DHC_OK;
    }
    size_t bytes = dhc_codec_workspace(bits, scratch);
    if (!bytes || bytes > DHC_MEMORY_BUDGET) return DHC_RESOURCE_ERROR;
    *owned = malloc(bytes);
    if (!*owned || dhc_init_context(job, bits, (DhcWorkspace){*owned, bytes}) < 0) {
        free(*owned);
        return DHC_RESOURCE_ERROR;
    }
    return DHC_OK;
}

/* 检查覆盖，无须重建直方图。全字母表时跳过输入扫描。 */
static int covers(const uint8_t present[256], const uint8_t *src, size_t n)
{
    unsigned ok = 1;
    for (size_t i = 0; i < n; ++i) ok &= present[src[i]];
    return (int)ok;
}

static DhcStatus check_encode(void *dst, size_t cap, const void *src, size_t n, unsigned bits)
{
    if (bits < DHC_B_MIN || bits > DHC_B_MAX || (!src && n) || (!dst && cap))
        return DHC_INVALID_ARGUMENT;
    if (n > DHC_BLOCK_MAX_SIZE) return DHC_SIZE_LIMIT;
    if (!cap) return DHC_OUTPUT_TOO_SMALL;
    if (dhc_overlaps(src, n, dst, cap)) return DHC_INVALID_ARGUMENT;
    return DHC_OK;
}

static size_t compress(const DhcBlockContext *ctx, void *dst, size_t cap,
                       const void *src, size_t n, unsigned bits,
                       const uint32_t *counts)
{
    DhcStatus status = check_encode(dst, cap, src, n, bits);
    if (status != DHC_OK) return (size_t)status;
    if (ctx && dhc_invalid_context(ctx, dst, cap, src, n)) return (size_t)DHC_INVALID_ARGUMENT;
    size_t bound = dhc_block_compress_bound(n);
    if (counts) {
        size_t bytes = 256 * sizeof(*counts);
        if (dhc_overlaps(counts, bytes, ctx, sizeof(*ctx)) ||
            dhc_overlaps(counts, bytes, ctx->scratch, ctx->scratch_size) ||
            dhc_overlaps(counts, bytes, ctx->tables, dhc_tables_bytes(ctx->tables)) ||
            dhc_overlaps(counts, bytes, dst, cap) || dhc_overlaps(counts, bytes, src, n))
            return (size_t)DHC_INVALID_ARGUMENT;
        if (dhc_count_sum(counts) != n) return (size_t)DHC_MODEL_MISMATCH;
        uint8_t present[256];
        int all = 1;
        for (int i = 0; i < 256; ++i) {
            present[i] = counts[i] != 0;
            all &= present[i];
        }
        if (!all && !covers(present, src, n)) return (size_t)DHC_MODEL_MISMATCH;
    }
    DhcCtx job;
    void *owned = NULL;
    status = prepare(&job, ctx, (int)bits, dhc_block_encode_scratch_size(bits, n), &owned);
    if (status != DHC_OK) return (size_t)status;
    if (cap > bound) cap = bound;
    int result = dhc_compress_with_model(&job, src, (int)n, dst, (int)cap, counts, NULL);
    if (owned) free(owned);
    if (result < 0) return (size_t)(cap < bound ? DHC_OUTPUT_TOO_SMALL : DHC_ENCODE_ERROR);
    return (size_t)result;
}

size_t dhc_block_compress(void *dst, size_t cap, const void *src, size_t n)
{
    return compress(NULL, dst, cap, src, n, DHC_DEFAULT_B, NULL);
}

size_t dhc_block_compress_using(const DhcBlockContext *ctx, void *dst, size_t cap,
                                const void *src, size_t n, unsigned bits)
{
    if (!ctx) return (size_t)DHC_INVALID_ARGUMENT;
    return compress(ctx, dst, cap, src, n, bits, NULL);
}

size_t dhc_block_compress_counted(const DhcBlockContext *ctx, void *dst, size_t cap,
                                  const void *src, size_t n, unsigned bits,
                                  const uint32_t counts[256])
{
    if (!ctx || !counts) return (size_t)DHC_INVALID_ARGUMENT;
    return compress(ctx, dst, cap, src, n, bits, counts);
}

size_t dhc_payload_compress_bound(unsigned bits, size_t n)
{
    if (bits < DHC_B_MIN || bits > DHC_B_MAX || !n || n > DHC_BLOCK_MAX_SIZE) return 0;
    /* At most B bits per symbol. Each stream adds a B-bit final state,
     * one stop bit and at most seven bits of byte padding. */
    const uint64_t total = (uint64_t)n * bits + DHC_NB_STREAMS * (bits + 8u);
    return (size_t)(total / 8) + DHC_STREAM_SIZES_MAX_BYTES;
}

static size_t compress_prepared(const DhcCTable *ct, void *dst, size_t cap,
                                const void *src, size_t n, void *scratch, size_t bytes,
                                int payload_only)
{
    if (!ct || !scratch || (payload_only && !n)) return (size_t)DHC_INVALID_ARGUMENT;
    unsigned bits = (unsigned)ct->B;
    DhcStatus status = check_encode(dst, cap, src, n, bits);
    if (status != DHC_OK) return (size_t)status;
    if (bytes > PTRDIFF_MAX ||
        dhc_overlaps(ct, ct->span, scratch, bytes) ||
        dhc_overlaps(ct, ct->span, dst, cap) || dhc_overlaps(ct, ct->span, src, n) ||
        dhc_overlaps(scratch, bytes, dst, cap) || dhc_overlaps(scratch, bytes, src, n))
        return (size_t)DHC_INVALID_ARGUMENT;
    if (bytes < dhc_ctable_scratch_size(bits, n)) return (size_t)DHC_RESOURCE_ERROR;
    if (!ct->all_present && !covers(ct->present, src, n)) return (size_t)DHC_MODEL_MISMATCH;
    DhcCtx job = { .B = ct->B, .scratch = {scratch, bytes} };
    size_t bound = payload_only ? dhc_payload_compress_bound(bits, n) : dhc_block_compress_bound(n);
    if (cap > bound) cap = bound;
    int result = payload_only
        ? dhc_encode_payload(&job, src, (int)n, NULL, ct, dst, (int)cap)
        : dhc_compress_with_model(&job, src, (int)n, dst, (int)cap, NULL, ct);
    if (result < 0) return (size_t)(cap < bound ? DHC_OUTPUT_TOO_SMALL : DHC_ENCODE_ERROR);
    return (size_t)result;
}

size_t dhc_block_compress_ctable(const DhcCTable *ct, void *dst, size_t cap,
                                 const void *src, size_t n, void *scratch, size_t bytes)
{
    return compress_prepared(ct, dst, cap, src, n, scratch, bytes, 0);
}

size_t dhc_payload_compress(const DhcCTable *ct, void *dst, size_t cap,
                            const void *src, size_t n, void *scratch, size_t bytes)
{
    return compress_prepared(ct, dst, cap, src, n, scratch, bytes, 1);
}

size_t dhc_payload_decompress(const DhcDTable *dt, void *dst, size_t size,
                              const void *src, size_t n)
{
    if (!dt || !size || !dst || (!src && n)) return (size_t)DHC_INVALID_ARGUMENT;
    if (size > DHC_BLOCK_MAX_SIZE) return (size_t)DHC_SIZE_LIMIT;
    if (!n || n > dhc_payload_compress_bound((unsigned)dt->B, size))
        return (size_t)DHC_INVALID_FORMAT;
    if (dhc_overlaps(dt, dt->span, dst, size) || dhc_overlaps(dt, dt->span, src, n) ||
        dhc_overlaps(src, n, dst, size)) return (size_t)DHC_INVALID_ARGUMENT;
    DhcAnsBlkHeader streams;
    if (dhc_blk_parse_ans_stream(src, (int)n, (uint32_t)size, &streams) < 0 ||
        dhc_decode_prepared(dt, &streams, dst) < 0) return (size_t)DHC_INVALID_FORMAT;
    return size;
}

size_t dhc_read_block_prefix(const void *src, size_t n, int *type, int *prefix)
{
    if (!src && n) return (size_t)DHC_INVALID_ARGUMENT;
    if (!n || n > INT_MAX) return (size_t)DHC_INVALID_FORMAT;
    uint32_t size;
    *prefix = dhc_blk_read_prefix(src, (uint32_t)n, type, &size);
    if (*prefix < 0 || *type == DHC_BTYPE_RESERVED) return (size_t)DHC_INVALID_FORMAT;
    if (size > DHC_BLOCK_MAX_SIZE) return (size_t)DHC_SIZE_LIMIT;
    size_t body = n - (size_t)*prefix;
    if ((*type == DHC_BTYPE_RAW && body != size) ||
        (*type == DHC_BTYPE_RLE && (!size || body != 1)) ||
        (*type == DHC_BTYPE_MULTI && (!size || !body)))
        return (size_t)DHC_INVALID_FORMAT;
    return size;
}

size_t dhc_block_content_size(const void *src, size_t n)
{
    int type, prefix;
    return dhc_read_block_prefix(src, n, &type, &prefix);
}

static size_t decompress(const DhcBlockContext *ctx, const DhcDTable *dt,
                         void *dst, size_t cap,
                         const void *src, size_t n)
{
    int type, prefix;
    size_t size = dhc_read_block_prefix(src, n, &type, &prefix);
    if (dhc_block_status(size) != DHC_OK) return size;
    if ((!dst && cap) || dhc_overlaps(src, n, dst, cap) ||
        (ctx && dhc_invalid_context(ctx, dst, cap, src, n)) ||
        (dt && (dhc_overlaps(dt, dt->span, dst, cap) || dhc_overlaps(dt, dt->span, src, n))))
        return (size_t)DHC_INVALID_ARGUMENT;
    if (size > cap) return (size_t)DHC_OUTPUT_TOO_SMALL;
    if (!size) return 0;
    if (type != DHC_BTYPE_MULTI) {
        int rc = dhc_decompress_block(NULL, src, (uint32_t)n, dst, (uint32_t)size);
        return rc < 0 ? (size_t)DHC_INVALID_FORMAT : (size_t)rc;
    }

    uint16_t levels[256];
    DhcAnsBlkHeader streams;
    if (dhc_blk_parse_ans_header(src, (int)n, (uint32_t)size, prefix, levels, &streams) < 0)
        return (size_t)DHC_INVALID_FORMAT;

    if (dt) {
        if (memcmp(levels, dt->levels, sizeof(levels))) return (size_t)DHC_MODEL_MISMATCH;
        return dhc_decode_prepared(dt, &streams, dst) < 0 ? (size_t)DHC_INVALID_FORMAT : size;
    }

    DhcCtx job;
    void *owned = NULL;
    if (ctx) {
        job = (DhcCtx){ .dhc_cache = ctx->tables, .scratch = {ctx->scratch, ctx->scratch_size} };
    } else {
        DhcStatus rc = prepare(&job, NULL, DHC_B_MAX,
                               dhc_block_decode_scratch_size(DHC_B_MAX), &owned);
        if (rc != DHC_OK) return (size_t)rc;
    }
    DhcStatus status = dhc_precision_from_levels(job.dhc_cache, levels, &job.B);
    if (status == DHC_OK && job.scratch.capacity < dhc_decode_scratch(job.B))
        status = DHC_RESOURCE_ERROR;
    if (status == DHC_OK && dhc_decode_multi(&job, levels, &streams, dst) < 0)
        status = DHC_INVALID_FORMAT;
    if (owned) free(owned);
    return status == DHC_OK ? size : (size_t)status;
}

size_t dhc_block_decompress(void *dst, size_t cap, const void *src, size_t n)
{
    return decompress(NULL, NULL, dst, cap, src, n);
}

size_t dhc_block_decompress_using(const DhcBlockContext *ctx, void *dst, size_t cap,
                                  const void *src, size_t n)
{
    if (!ctx) return (size_t)DHC_INVALID_ARGUMENT;
    return decompress(ctx, NULL, dst, cap, src, n);
}

size_t dhc_block_decompress_dtable(const DhcDTable *dt, void *dst, size_t cap,
                                   const void *src, size_t n)
{
    if (!dt) return (size_t)DHC_INVALID_ARGUMENT;
    return decompress(NULL, dt, dst, cap, src, n);
}
