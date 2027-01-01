/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_block_model.h
 * @brief Optional, allocation-free extensions to dhc_block.h. Experimental.
 *
 * All sizes are bytes. dhc_block_* uses complete v0 blocks. dhc_payload_*
 * omits framing and has its own bound. Both use dhc_block_status() to check
 * byte counts. Status-returning functions give DhcStatus directly. Inputs, outputs,
 * workspaces and live table storage must be disjoint. Discard outputs on error.
 */
#ifndef DHC_BLOCK_MODEL_H
#define DHC_BLOCK_MODEL_H

#include "dhc_block.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Fill all 256 counters. An empty source gives an all-zero histogram. */
DhcStatus dhc_histogram_count(uint32_t counts[256], const void *src, size_t src_size);

/** Reuse an existing histogram with the normal RAW / RLE / MULTI decision.
 * The sum must equal src_size. Every input symbol must be covered. The
 * relative counts are hints, so exact counts are needed for identical bytes
 * but are not re-counted. A missing symbol returns DHC_MODEL_MISMATCH. */
size_t dhc_block_compress_counted(const DhcBlockContext *ctx,
                                  void *dst, size_t dst_capacity,
                                  const void *src, size_t src_size, unsigned bits,
                                  const uint32_t counts[256]);

/** MULTI distribution. A level is a quantizer index, zero means absent.
 * Use the functions below for persistence. The struct itself is not wire data. */
typedef struct {
    unsigned bits;
    uint16_t levels[256];
} DhcFrequency;

#define DHC_FREQUENCY_MAX_SIZE 256u

/** Counts may be pooled across blocks. Require 2..min(256, 2^bits) nonzero
 * counts and a total no larger than DHC_BLOCK_MAX_SIZE. */
DhcStatus dhc_frequency_normalize(DhcFrequency *out, const DhcBlockTables *tables,
                                  const uint32_t counts[256], unsigned bits);

/** Bare v0 frequency segment, without the block prefix or length field.
 * Write returns bytes or an encoded error. Read needs the exact segment size.
 * Read recovers bits. Write and table initialization verify it. */
size_t dhc_frequency_write(void *dst, size_t dst_capacity,
                           const DhcBlockTables *tables, const DhcFrequency *freq);
DhcStatus dhc_frequency_read(DhcFrequency *out, const DhcBlockTables *tables,
                             const void *src, size_t src_size);

/** Extract a distribution from a complete block. RAW and RLE give DHC_OK
 * with a zeroed result (bits == 0). Does not decode or verify the payload. */
DhcStatus dhc_block_read_frequency(DhcFrequency *out, const DhcBlockTables *tables,
                                   const void *src, size_t src_size);

/** Final, read-only tables for one distribution. Storage includes alignment
 * padding and must stay at a fixed address until last use. Both builders
 * borrow ctx and freq for initialization only. They return NULL on invalid
 * input or insufficient storage. Reuse the same build scratch sequentially. */
typedef struct DhcCTable DhcCTable;
typedef struct DhcDTable DhcDTable;
size_t dhc_model_scratch_size(unsigned bits);
size_t dhc_ctable_size(unsigned bits);
size_t dhc_dtable_size(unsigned bits);
const DhcCTable *dhc_ctable_init(void *storage, size_t capacity,
                                 const DhcBlockContext *ctx, const DhcFrequency *freq);
const DhcDTable *dhc_dtable_init(void *storage, size_t capacity,
                                 const DhcBlockContext *ctx, const DhcFrequency *freq);

/** Diagnostic variants. Set *out only on success. Keep the output pointer
 * separate from all buffers and the context. Use fresh or retired storage.
 * DHC_RESOURCE_ERROR indicates short storage, scratch or template coverage.
 * DHC_INVALID_FORMAT indicates invalid levels or a precision mismatch.
 * DHC_ENCODE_ERROR includes distributions exceeding the v0 header budget. */
DhcStatus dhc_ctable_build(const DhcCTable **out, void *storage, size_t capacity,
                           const DhcBlockContext *ctx, const DhcFrequency *freq);
DhcStatus dhc_dtable_build(const DhcDTable **out, void *storage, size_t capacity,
                           const DhcBlockContext *ctx, const DhcFrequency *freq);

/** Each concurrent encoder needs its own scratch. No histogram or tree is
 * built. Symbols outside the model return DHC_MODEL_MISMATCH. A poor fit
 * can fall back to RAW. No RLE detection for a supplied MULTI model. */
size_t dhc_ctable_scratch_size(unsigned bits, size_t max_src_size);
size_t dhc_block_compress_ctable(const DhcCTable *table,
                                 void *dst, size_t dst_capacity,
                                 const void *src, size_t src_size,
                                 void *scratch, size_t scratch_size);

/** No scratch required. Compares all MULTI levels before decoding. A
 * different distribution returns DHC_MODEL_MISMATCH. RAW and RLE pass
 * through the normal decoder independently of the supplied distribution. */
size_t dhc_block_decompress_dtable(const DhcDTable *table,
                                   void *dst, size_t dst_capacity,
                                   const void *src, size_t src_size);

/** Optional unframed payload for containers sharing a fixed distribution.
 * Only the four streams and their size trailer are stored. No RAW or RLE
 * fallback. Use nonempty inputs, matching tables and the same scratch as
 * dhc_block_compress_ctable. The payload can be larger than the source.
 * The caller must supply both exact lengths, identify the model and verify
 * integrity. A wrong model or decoded length can silently produce bad data.
 * dst_size on decode is the exact original size and must fit the buffer. */
size_t dhc_payload_compress_bound(unsigned bits, size_t src_size);
size_t dhc_payload_compress(const DhcCTable *table, void *dst, size_t dst_capacity,
                            const void *src, size_t src_size,
                            void *scratch, size_t scratch_size);
size_t dhc_payload_decompress(const DhcDTable *table, void *dst, size_t dst_size,
                              const void *src, size_t src_size);

#ifdef __cplusplus
}
#endif
#endif /* DHC_BLOCK_MODEL_H */
