/* SPDX-License-Identifier: MIT */
#include "dhc_block.h"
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
    return code <= INT_MAX ? (DhcStatus)-(int)code : DHC_INVALID_ARGUMENT;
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

static int overlaps(const void *a, size_t n, const void *b, size_t m)
{
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    return n && m && (x <= y ? y - x < n : x - y < m);
}

static int invalid_context(const DhcBlockContext *ctx,
                           void *dst, size_t cap, const void *src, size_t n)
{
    if (!ctx || !ctx->tables || !ctx->scratch || ctx->scratch_size > PTRDIFF_MAX) return 1;
    const size_t bytes = dhc_tables_bytes(ctx->tables);
    return overlaps(ctx->tables, bytes, ctx->scratch, ctx->scratch_size) ||
           overlaps(ctx->tables, bytes, dst, cap) ||
           overlaps(ctx->tables, bytes, src, n) ||
           overlaps(ctx->scratch, ctx->scratch_size, dst, cap) ||
           overlaps(ctx->scratch, ctx->scratch_size, src, n);
}

/* Only the one-shot API owns storage. A reusable context borrows both
 * regions and never retains the model, input or output of a previous call. */
static DhcStatus prepare(DhcCtx *job, const DhcBlockContext *ctx,
                         int bits, size_t scratch, void **owned)
{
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

static size_t compress(const DhcBlockContext *ctx, void *dst, size_t cap,
                       const void *src, size_t n, unsigned bits)
{
    if (bits < DHC_B_MIN || bits > DHC_B_MAX || (!src && n) || (!dst && cap))
        return (size_t)DHC_INVALID_ARGUMENT;
    size_t bound = dhc_block_compress_bound(n);
    if (!bound) return (size_t)DHC_SIZE_LIMIT;
    if (!cap) return (size_t)DHC_OUTPUT_TOO_SMALL;
    if (cap > bound) cap = bound;
    if (overlaps(src, n, dst, cap)) return (size_t)DHC_INVALID_ARGUMENT;

    DhcCtx job;
    void *owned = NULL;
    DhcStatus status = prepare(&job, ctx, (int)bits,
                               dhc_block_encode_scratch_size(bits, n), &owned);
    if (status != DHC_OK) return (size_t)status;
    int result = dhc_compress_block(&job, src, (int)n, dst, (int)cap);
    if (owned) free(owned);
    if (result < 0) return (size_t)(cap < bound ? DHC_OUTPUT_TOO_SMALL : DHC_ENCODE_ERROR);
    return (size_t)result;
}

size_t dhc_block_compress(void *dst, size_t cap, const void *src, size_t n)
{
    return compress(NULL, dst, cap, src, n, DHC_DEFAULT_B);
}

size_t dhc_block_compress_using(const DhcBlockContext *ctx, void *dst, size_t cap,
                                const void *src, size_t n, unsigned bits)
{
    if (invalid_context(ctx, dst, cap, src, n)) return (size_t)DHC_INVALID_ARGUMENT;
    return compress(ctx, dst, cap, src, n, bits);
}

static size_t read_prefix(const void *src, size_t n, int *type, int *prefix)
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
    return read_prefix(src, n, &type, &prefix);
}

static size_t decompress(const DhcBlockContext *ctx, void *dst, size_t cap,
                         const void *src, size_t n)
{
    int type, prefix;
    size_t size = read_prefix(src, n, &type, &prefix);
    if (dhc_block_status(size) != DHC_OK) return size;
    if (!dst && cap) return (size_t)DHC_INVALID_ARGUMENT;
    if (size > cap) return (size_t)DHC_OUTPUT_TOO_SMALL;
    if (overlaps(src, n, dst, size)) return (size_t)DHC_INVALID_ARGUMENT;
    if (!size) return 0;
    if (type != DHC_BTYPE_MULTI) {
        int rc = dhc_decompress_block(NULL, src, (uint32_t)n, dst, (uint32_t)size);
        return rc < 0 ? (size_t)DHC_INVALID_FORMAT : (size_t)rc;
    }

    uint16_t levels[256];
    DhcAnsBlkHeader streams;
    if (dhc_blk_parse_ans_header(src, (int)n, (uint32_t)size, prefix, levels, &streams) < 0)
        return (size_t)DHC_INVALID_FORMAT;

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
    return decompress(NULL, dst, cap, src, n);
}

size_t dhc_block_decompress_using(const DhcBlockContext *ctx, void *dst, size_t cap,
                                  const void *src, size_t n)
{
    if (invalid_context(ctx, dst, cap, src, n)) return (size_t)DHC_INVALID_ARGUMENT;
    return decompress(ctx, dst, cap, src, n);
}
