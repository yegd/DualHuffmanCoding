/* SPDX-License-Identifier: MIT */
#ifndef DHC_BLOCK_INTERNAL_H
#define DHC_BLOCK_INTERNAL_H

#include "dhc_prepared.h"

static inline int dhc_overlaps(const void *a, size_t n, const void *b, size_t m)
{
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    return n && m && (x <= y ? y - x < n : x - y < m);
}

static inline int dhc_invalid_context(const DhcBlockContext *ctx,
                                      void *dst, size_t cap, const void *src, size_t n)
{
    if (!ctx || !ctx->tables || !ctx->scratch || ctx->scratch_size > PTRDIFF_MAX) return 1;
    const size_t bytes = dhc_tables_bytes(ctx->tables);
    return dhc_overlaps(ctx, sizeof(*ctx), ctx->scratch, ctx->scratch_size) ||
           dhc_overlaps(ctx, sizeof(*ctx), dst, cap) ||
           dhc_overlaps(ctx, sizeof(*ctx), src, n) ||
           dhc_overlaps(ctx->tables, bytes, ctx->scratch, ctx->scratch_size) ||
           dhc_overlaps(ctx->tables, bytes, dst, cap) ||
           dhc_overlaps(ctx->tables, bytes, src, n) ||
           dhc_overlaps(ctx->scratch, ctx->scratch_size, dst, cap) ||
           dhc_overlaps(ctx->scratch, ctx->scratch_size, src, n);
}

size_t dhc_read_block_prefix(const void *src, size_t n, int *type, int *prefix);
uint64_t dhc_count_sum(const uint32_t counts[256]);

#endif
