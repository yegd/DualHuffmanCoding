/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_block_model.h
 * @brief Optional, allocation-free extensions to dhc_block.h. Experimental.
 *
 * All sizes are bytes. The block functions use complete v0 blocks. The
 * payload functions omit framing and have their own bound. Check returned
 * byte counts with dhc_block_status(). Status functions give DhcStatus
 * directly. Keep inputs, outputs, workspaces and live table storage
 * disjoint. Discard destination data on error.
 *
 * Build one read-only table per distribution and direction. Builders
 * borrow the context and frequency data only during initialization.
 * Keep the finished table at a fixed address until its last use. Transfer
 * the serialized distribution between machines and rebuild tables locally.
 */
#ifndef DHC_BLOCK_MODEL_H
#define DHC_BLOCK_MODEL_H

#include "dhc_block.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Count byte values in one input.
 * @param[out] counts All 256 counters, zeroed for an empty input.
 * @param[in] src Original data.
 * @param src_size Original length, at most DHC_BLOCK_MAX_SIZE.
 * @return DHC_OK, DHC_INVALID_ARGUMENT or DHC_SIZE_LIMIT.
 */
DhcStatus dhc_histogram_count(uint32_t counts[256], const void *src, size_t src_size);

/** @brief Reuse a histogram with the usual RAW, RLE and MULTI selection.
 * @param[in] ctx Initialized context with exclusive use of its scratch.
 * @param[out] dst Complete block buffer.
 * @param dst_capacity Writable bytes.
 * @param[in] src Original data.
 * @param src_size Original length.
 * @param bits Actual encoding precision within the template range.
 * @param[in] counts Byte counts summing to src_size and covering every input
 * symbol. Relative counts are hints. Use exact counts to reproduce the adaptive encoder.
 * @return Compressed length or an encoded error. A wrong total or missing
 * symbol gives DHC_MODEL_MISMATCH through dhc_block_status().
 */
size_t dhc_block_compress_counted(const DhcBlockContext *ctx,
                                  void *dst, size_t dst_capacity,
                                  const void *src, size_t src_size, unsigned bits,
                                  const uint32_t counts[256]);

/** Quantized MULTI distribution. Use dhc_frequency_write() for persistence. */
typedef struct {
    unsigned bits;        /**< ANS precision, or zero when a block carries no model. */
    uint16_t levels[256]; /**< Quantizer index per byte value. Zero means absent. */
} DhcFrequency;

/** Maximum byte length of the bare v0 frequency segment. */
#define DHC_FREQUENCY_MAX_SIZE 256u

/** @brief Quantize counts from one or more blocks.
 * @param[out] out Distribution on success.
 * @param[in] tables Precision templates covering bits.
 * @param[in] counts Pooled counts totaling at most DHC_BLOCK_MAX_SIZE,
 * with at least two and at most min(256, 2^bits) nonzero entries.
 * @param bits Desired precision from 4 to 15.
 * @return DHC_OK or an error status. Insufficient templates give DHC_RESOURCE_ERROR.
 */
DhcStatus dhc_frequency_normalize(DhcFrequency *out, const DhcBlockTables *tables,
                                  const uint32_t counts[256], unsigned bits);

/** @brief Write a frequency segment without the block prefix or length field.
 * @param[out] dst Segment buffer.
 * @param dst_capacity Writable bytes. DHC_FREQUENCY_MAX_SIZE covers the format limit.
 * @param[in] tables Precision templates for validation.
 * @param[in] freq Distribution with matching levels and precision.
 * @return Segment length or an encoded error. Check dhc_block_status().
 */
size_t dhc_frequency_write(void *dst, size_t dst_capacity,
                           const DhcBlockTables *tables, const DhcFrequency *freq);

/** @brief Recover a distribution and its precision from a bare frequency segment.
 * @param[out] out Distribution on success.
 * @param[in] tables Precision templates covering the distribution.
 * @param[in] src Segment from dhc_frequency_write().
 * @param src_size Exact segment length.
 * @return DHC_OK or an error status.
 */
DhcStatus dhc_frequency_read(DhcFrequency *out, const DhcBlockTables *tables,
                             const void *src, size_t src_size);

/** @brief Inspect a complete block without decoding or verifying its payload.
 * For MULTI this also checks the size trailer. Only a full decode checks stream
 * contents and terminal states.
 * @param[out] out Distribution for MULTI, all zeros for RAW or RLE.
 * @param[in] tables Precision templates for model recovery.
 * @param[in] src Complete block.
 * @param src_size Exact compressed length.
 * @return DHC_OK or an error status.
 */
DhcStatus dhc_block_read_frequency(DhcFrequency *out, const DhcBlockTables *tables,
                                   const void *src, size_t src_size);

/** Read-only encoder table for one distribution. */
typedef struct DhcCTable DhcCTable;
/** Read-only decoder table for one distribution. */
typedef struct DhcDTable DhcDTable;

/** @brief Size the temporary workspace for building either table.
 * @param bits Distribution precision.
 * @return Scratch bytes reusable across sequential builds, or zero for invalid precision.
 */
size_t dhc_model_scratch_size(unsigned bits);

/** @brief Size a finished encoder table.
 * @param bits Distribution precision.
 * @return Storage bytes including alignment padding, or zero for invalid precision.
 */
size_t dhc_ctable_size(unsigned bits);

/** @brief Size a finished decoder table.
 * @param bits Distribution precision.
 * @return Storage bytes including alignment padding, or zero for invalid precision.
 */
size_t dhc_dtable_size(unsigned bits);

/** @brief Build a table as in dhc_ctable_build(), without a diagnostic status.
 * @param[out] storage Fresh or retired table storage owned by the caller.
 * @param capacity Available bytes from storage.
 * @param[in] ctx Templates and exclusive build scratch.
 * @param[in] freq Distribution for encoding.
 * @return Pointer into storage on success, NULL on failure.
 */
const DhcCTable *dhc_ctable_init(void *storage, size_t capacity,
                                 const DhcBlockContext *ctx, const DhcFrequency *freq);

/** @brief Build a table as in dhc_dtable_build(), without a diagnostic status.
 * @param[out] storage Fresh or retired table storage owned by the caller.
 * @param capacity Available bytes from storage.
 * @param[in] ctx Templates and exclusive build scratch.
 * @param[in] freq Distribution for decoding.
 * @return Pointer into storage on success, NULL on failure.
 */
const DhcDTable *dhc_dtable_init(void *storage, size_t capacity,
                                 const DhcBlockContext *ctx, const DhcFrequency *freq);

/** @brief Prepare a shareable encoder table and report build errors.
 * @param[out] out Separate pointer set only on success. It points into storage.
 * @param[out] storage Fresh or retired table storage owned by the caller.
 * @param capacity Available bytes, at least dhc_ctable_size() for this precision.
 * @param[in] ctx Templates and exclusive build scratch.
 * @param[in] freq Distribution for encoding.
 * @return DHC_OK or an error status. Short resources give DHC_RESOURCE_ERROR,
 * inconsistent levels give DHC_INVALID_FORMAT and a model exceeding the
 * v0 header budget gives DHC_ENCODE_ERROR.
 */
DhcStatus dhc_ctable_build(const DhcCTable **out, void *storage, size_t capacity,
                           const DhcBlockContext *ctx, const DhcFrequency *freq);

/** @brief Prepare a shareable decoder table and report build errors.
 * @param[out] out Separate pointer set only on success. It points into storage.
 * @param[out] storage Fresh or retired table storage owned by the caller.
 * @param capacity Available bytes, at least dhc_dtable_size() for this precision.
 * @param[in] ctx Templates and exclusive build scratch.
 * @param[in] freq Distribution for decoding.
 * @return DHC_OK or an error status. Short resources give DHC_RESOURCE_ERROR
 * and inconsistent levels give DHC_INVALID_FORMAT.
 */
DhcStatus dhc_dtable_build(const DhcDTable **out, void *storage, size_t capacity,
                           const DhcBlockContext *ctx, const DhcFrequency *freq);

/** @brief Size per-call scratch for encoding complete blocks or payloads.
 * @param bits Encoder table precision.
 * @param max_src_size Largest input to encode.
 * @return Scratch bytes or zero for invalid parameters.
 */
size_t dhc_ctable_scratch_size(unsigned bits, size_t max_src_size);

/** @brief Use a prepared model without building a histogram or tree.
 * A poor fit can fall back to RAW. This path skips RLE detection.
 * @param[in] table Prepared encoder table.
 * @param[out] dst Complete block buffer.
 * @param dst_capacity Writable bytes.
 * @param[in] src Original data.
 * @param src_size Original length.
 * @param[out] scratch Exclusive per-call temporary buffer.
 * @param scratch_size Available bytes from dhc_ctable_scratch_size().
 * @return Compressed length or an encoded error. A missing symbol gives
 * DHC_MODEL_MISMATCH through dhc_block_status().
 */
size_t dhc_block_compress_ctable(const DhcCTable *table,
                                 void *dst, size_t dst_capacity,
                                 const void *src, size_t src_size,
                                 void *scratch, size_t scratch_size);

/** @brief Decode a complete block without extra scratch.
 * RAW and RLE decode independently of the supplied distribution.
 * @param[in] table Required even for RAW and RLE. All MULTI levels must match.
 * @param[out] dst Output buffer.
 * @param dst_capacity Maximum allowed decoded length that fits in dst.
 * @param[in] src Complete block.
 * @param src_size Exact compressed length.
 * @return Decoded length or an encoded error. A different MULTI distribution
 * gives DHC_MODEL_MISMATCH through dhc_block_status().
 */
size_t dhc_block_decompress_dtable(const DhcDTable *table,
                                   void *dst, size_t dst_capacity,
                                   const void *src, size_t src_size);

/** @brief Size an unframed payload, which can exceed the input length.
 * @param bits Encoder table precision.
 * @param src_size Nonzero original length.
 * @return Maximum payload bytes, or zero for invalid parameters.
 */
size_t dhc_payload_compress_bound(unsigned bits, size_t src_size);

/** @brief Write four streams and their size trailer without RAW or RLE fallback.
 * Save both exact lengths, the model identity and an integrity check separately.
 * @param[in] table Prepared encoder table.
 * @param[out] dst Payload buffer.
 * @param dst_capacity Writable bytes, preferably from dhc_payload_compress_bound().
 * @param[in] src Original data.
 * @param src_size Nonzero original length.
 * @param[out] scratch Exclusive per-call temporary buffer.
 * @param scratch_size Available bytes from dhc_ctable_scratch_size().
 * @return Payload length or an encoded error. Check dhc_block_status().
 */
size_t dhc_payload_compress(const DhcCTable *table, void *dst, size_t dst_capacity,
                            const void *src, size_t src_size,
                            void *scratch, size_t scratch_size);

/** @brief Decode an unframed payload without extra scratch.
 * @warning A wrong model or decoded length can silently produce incorrect data.
 * Verify model identity, output limits and integrity in the container.
 * @param[in] table Decoder table matching the encoder distribution.
 * @param[out] dst Buffer large enough for the entire decoded payload.
 * @param dst_size Exact nonzero original length in bytes.
 * @param[in] src Payload from dhc_payload_compress().
 * @param src_size Exact payload length.
 * @return dst_size or an encoded error. Check dhc_block_status().
 */
size_t dhc_payload_decompress(const DhcDTable *table, void *dst, size_t dst_size,
                              const void *src, size_t src_size);

#ifdef __cplusplus
}
#endif
#endif /* DHC_BLOCK_MODEL_H */
