/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_block.h
 * @brief Independent DHC v0 blocks in caller-owned byte buffers. Experimental.
 *
 * Save the exact compressed size. The prefix carries the original size.
 * RAW and RLE are complete blocks. MULTI carries the distribution from
 * which the decoder recovers the precision. There is no file header,
 * checksum or dependency on a previous block. See dhc_block_model.h for
 * external histograms and reusable code tables.
 *
 * Check byte counts with dhc_block_status() before use. Allocation queries
 * return zero for unsupported parameters. All sizes are bytes. Keep input,
 * output and workspace disjoint. A zero length or capacity permits a null
 * pointer for that input or output. Discard destination data on failure.
 */
#ifndef DHC_BLOCK_H
#define DHC_BLOCK_H

#include "dhc.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Largest uncompressed block in bytes. */
#define DHC_BLOCK_MAX_SIZE (1u << 29)
/** Minimum ANS precision in bits. */
#define DHC_BLOCK_MIN_BITS 4
/** Maximum ANS precision in bits. */
#define DHC_BLOCK_MAX_BITS 15

/** @brief Plan output space for a complete block, including trial encoding.
 * @param src_size Uncompressed length, possibly zero.
 * @return Recommended capacity, or zero above DHC_BLOCK_MAX_SIZE.
 * A smaller buffer gives identical bytes if they fit, otherwise DHC_OUTPUT_TOO_SMALL.
 */
size_t dhc_block_compress_bound(size_t src_size);

/** @brief Distinguish a successful byte count from an encoded error.
 * @param result Result of a codec operation or dhc_block_content_size().
 * @return DHC_OK for a length, including zero, or a status for dhc_error_string().
 */
DhcStatus dhc_block_status(size_t result);

/** @brief Compress at the library's default precision with temporary storage.
 * @param[out] dst Complete block buffer.
 * @param dst_capacity Writable bytes, preferably dhc_block_compress_bound(src_size).
 * @param[in] src Original data.
 * @param src_size Original length, possibly zero.
 * @return Compressed length or an encoded error. Check dhc_block_status().
 */
size_t dhc_block_compress(void *dst, size_t dst_capacity,
                          const void *src, size_t src_size);

/** @brief Restore one complete block, allocating workspace as needed.
 * @param[out] dst Output buffer.
 * @param dst_capacity Maximum allowed decoded length that fits in dst.
 * @param[in] src Complete block.
 * @param src_size Exact compressed length.
 * @return Decoded length or an encoded error. Check dhc_block_status().
 */
size_t dhc_block_decompress(void *dst, size_t dst_capacity,
                            const void *src, size_t src_size);

/** @brief Read an untrusted size hint without validating the MULTI model or payload.
 * @param[in] src Complete block.
 * @param src_size Exact compressed length.
 * @return Declared original length or an encoded error. Check dhc_block_status()
 * and apply an application limit before allocating.
 */
size_t dhc_block_content_size(const void *src, size_t src_size);

/** Read-only precision templates. Readers may share the same fixed storage. */
typedef struct DhcBlockTables DhcBlockTables;

/** Borrowed workspace for allocation-free operations. Copies share the
 * same scratch buffer. Give each concurrent operation its own scratch. */
typedef struct {
    const DhcBlockTables *tables; /**< Initialized precision templates. */
    void *scratch;               /**< Writable temporary storage. */
    size_t scratch_size;         /**< Available scratch bytes. */
} DhcBlockContext;

/** @brief Size one buffer for serial encoding, decoding and prepared table work.
 * @param max_bits Highest precision to support, from 4 to 15 inclusive.
 * @param max_src_size Input length for scratch planning, possibly zero. The context
 * stores no input length limit. Enforce application limits separately.
 * @return Bytes including templates, scratch and alignment padding, or zero
 * for invalid parameters. Allocate final prepared tables separately.
 */
size_t dhc_block_context_size(unsigned max_bits, size_t max_src_size);

/** @brief Initialize a context once for repeated operations.
 * @param[out] ctx Separate context object, unchanged on failure.
 * @param[out] storage Caller-owned memory at any alignment. Keep the address
 * and contents valid until last use. The context borrows the queried bytes.
 * @param capacity Available bytes from storage.
 * @param max_bits Highest precision passed to dhc_block_context_size().
 * @param max_src_size Input size used for the same query.
 * @return DHC_OK on success, DHC_RESOURCE_ERROR for short storage,
 * DHC_SIZE_LIMIT for an oversized block or DHC_INVALID_ARGUMENT for invalid arguments.
 */
DhcStatus dhc_block_context_init(DhcBlockContext *ctx, void *storage, size_t capacity,
                                 unsigned max_bits, size_t max_src_size);

/** @brief Size templates independently of scratch.
 * @param max_bits Highest precision from 4 to 15. Use 15 for all v0 precisions.
 * @return Storage bytes including alignment padding, or zero for invalid precision.
 */
size_t dhc_block_tables_size(unsigned max_bits);

/** @brief Initialize shareable precision templates.
 * @param[out] storage Caller-owned memory. Keep it fixed and intact until last use.
 * @param capacity Available bytes, at least dhc_block_tables_size(max_bits).
 * @param max_bits Highest supported precision.
 * @return Pointer into storage, or NULL for invalid parameters or short storage.
 */
const DhcBlockTables *dhc_block_tables_init(void *storage, size_t capacity,
                                            unsigned max_bits);

/** @brief Size encoder scratch for one precision, excluding templates and I/O.
 * @param bits Actual encoding precision from 4 to 15.
 * @param max_src_size Largest input to encode, possibly zero.
 * @return Scratch bytes including alignment padding, or zero for invalid parameters.
 */
size_t dhc_block_encode_scratch_size(unsigned bits, size_t max_src_size);

/** @brief Size decoder scratch for a range of precisions, excluding templates and I/O.
 * @param max_bits Highest supported precision from 4 to 15.
 * @return Scratch bytes covering 4 through max_bits, or zero for invalid precision.
 */
size_t dhc_block_decode_scratch_size(unsigned max_bits);

/** @brief Compress a block with reusable workspace and an adaptive model.
 * @param[in] ctx Initialized context with exclusive use of its scratch.
 * @param[out] dst Complete block buffer.
 * @param dst_capacity Writable bytes. The recommended bound allows parallel
 * streams even with minimal scratch. Smaller buffers may use a slower path.
 * @param[in] src Original data.
 * @param src_size Original length, possibly zero.
 * @param bits Actual precision for this block, within the template range.
 * @return Compressed length or an encoded error. Check dhc_block_status().
 */
size_t dhc_block_compress_using(const DhcBlockContext *ctx,
                                void *dst, size_t dst_capacity,
                                const void *src, size_t src_size, unsigned bits);

/** @brief Decode with reusable workspace. Reuse after failure needs no reset.
 * @param[in] ctx Initialized context with exclusive use of its scratch.
 * @param[out] dst Output buffer.
 * @param dst_capacity Maximum allowed decoded length that fits in dst.
 * @param[in] src Complete block.
 * @param src_size Exact compressed length.
 * @return Decoded length or an encoded error. Check dhc_block_status().
 * A MULTI block outside the context's template or scratch budget needs a larger context.
 */
size_t dhc_block_decompress_using(const DhcBlockContext *ctx,
                                  void *dst, size_t dst_capacity,
                                  const void *src, size_t src_size);

#ifdef __cplusplus
}
#endif
#endif /* DHC_BLOCK_H */
