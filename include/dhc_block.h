/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_block.h
 * @brief Independent DHC v0 blocks in caller-owned byte buffers. Experimental.
 *
 * For external histograms and reusable code tables see dhc_block_model.h.
 * Save the exact compressed size. The prefix carries the original size.
 * RAW and RLE are complete blocks. MULTI carries the quantized distribution
 * from which the decoder recovers the precision. There is no file header,
 * checksum, or dependency on a previous block.
 *
 * Compression, decompression and content_size return a byte count or an
 * encoded error. Call dhc_block_status before using a result as a length.
 * Discard the contents of dst on failure. src and dst must be disjoint.
 * NULL is allowed for an empty input or a zero-capacity destination.
 * Size queries for allocation return zero for unsupported parameters.
 */
#ifndef DHC_BLOCK_H
#define DHC_BLOCK_H

#include "dhc.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DHC_BLOCK_MAX_SIZE (1u << 29)
#define DHC_BLOCK_MIN_BITS 4
#define DHC_BLOCK_MAX_BITS 15

/** Recommended capacity including trial space. With less space the same
 * bytes are returned if they fit, otherwise DHC_OUTPUT_TOO_SMALL. */
size_t dhc_block_compress_bound(size_t src_size);

/** DHC_OK for a length, including zero, or a status for dhc_error_string(). */
DhcStatus dhc_block_status(size_t result);

/** One block, at the library's default precision. No caller setup. */
size_t dhc_block_compress(void *dst, size_t dst_capacity,
                          const void *src, size_t src_size);

/** src_size is the exact compressed length. dst_capacity is an upper bound. */
size_t dhc_block_decompress(void *dst, size_t dst_capacity,
                            const void *src, size_t src_size);

/** Untrusted size hint from the prefix. Limit it before allocating.
 * This does not validate the MULTI model or payload. */
size_t dhc_block_content_size(const void *src, size_t src_size);

/* Reusable, allocation-free calls. Tables may be shared by readers.
 * Use separate scratch memory for simultaneous calls. All storage is
 * owned by the caller and must be disjoint from the input and output.
 * Workspace sizes are in bytes and include padding for any base address. */
typedef struct DhcBlockTables DhcBlockTables;
typedef struct {
    const DhcBlockTables *tables;
    void *scratch;
    size_t scratch_size;
} DhcBlockContext;

/** One allocation for serial encoding and decoding. Covers every precision
 * in [4,max_bits] and every input up to max_src_size (zero is valid).
 * max_src_size sizes encoder scratch. Enforce application limits separately.
 * This scratch also covers building and using prepared tables in that range.
 * Pass a separate context object and a fixed-address, caller-owned buffer.
 * init uses exactly the queried bytes, with no alignment requirement.
 * On failure ctx is unchanged. Short storage gives DHC_RESOURCE_ERROR. */
size_t dhc_block_context_size(unsigned max_bits, size_t max_src_size);
DhcStatus dhc_block_context_init(DhcBlockContext *ctx, void *storage, size_t capacity,
                                 unsigned max_bits, size_t max_src_size);

/** max_bits is in [4,15]. Use 15 to accept every v0 precision. */
size_t dhc_block_tables_size(unsigned max_bits);
/** The result borrows storage. Do not move or overwrite it until last use.
 * Returns NULL on invalid parameters or insufficient storage. */
const DhcBlockTables *dhc_block_tables_init(void *storage, size_t capacity,
                                            unsigned max_bits);

/** Excludes the read-only tables, input and output. */
size_t dhc_block_encode_scratch_size(unsigned bits, size_t max_src_size);
size_t dhc_block_decode_scratch_size(unsigned max_bits);

/** bits is the actual precision for this block, at most the template limit.
 * The recommended bound allows four parallel streams even with minimal
 * scratch. Smaller output buffers may use a slower path. */
size_t dhc_block_compress_using(const DhcBlockContext *ctx,
                                void *dst, size_t dst_capacity,
                                const void *src, size_t src_size, unsigned bits);

/** A MULTI block that exceeds the context's tables or scratch budget
 * requires a larger context. Reuse after failure needs no reset. */
size_t dhc_block_decompress_using(const DhcBlockContext *ctx,
                                  void *dst, size_t dst_capacity,
                                  const void *src, size_t src_size);

#ifdef __cplusplus
}
#endif
#endif /* DHC_BLOCK_H */
