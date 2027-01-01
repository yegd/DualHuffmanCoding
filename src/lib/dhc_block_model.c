/* SPDX-License-Identifier: MIT */
#include "dhc_block_internal.h"
#include "dhc_decompress.h"
#include "dhc_model.h"
#include <string.h>

_Static_assert(DHC_FREQUENCY_MAX_SIZE == DHC_ENC_FREQ_MAX_BYTES &&
               DHC_LEVEL_COUNT == 256, "v0 frequency segment limits");

DhcStatus dhc_histogram_count(uint32_t counts[256], const void *src, size_t n)
{
    if (!counts || (!src && n)) return DHC_INVALID_ARGUMENT;
    if (n > DHC_BLOCK_MAX_SIZE) return DHC_SIZE_LIMIT;
    if (dhc_overlaps(counts, 256 * sizeof(*counts), src, n)) return DHC_INVALID_ARGUMENT;
    if (n) dhc_count_raw(src, (int)n, counts);
    else memset(counts, 0, 256 * sizeof(*counts));
    return DHC_OK;
}

uint64_t dhc_count_sum(const uint32_t counts[256])
{
    uint64_t total = 0;
    for (int i = 0; i < 256; ++i) total += counts[i];
    return total;
}

static int valid_bits(unsigned bits)
{
    return bits >= DHC_B_MIN && bits <= DHC_B_MAX;
}

/* MULTI 至少需要两个符号。先核对档位范围，再验证代表频率的总和。 */
static DhcStatus recover(const DhcTables *tables, const uint16_t levels[256], unsigned *bits)
{
    int precision;
    DhcStatus status = dhc_precision_from_levels(tables, levels, &precision);
    if (status == DHC_OK) *bits = (unsigned)precision;
    return status;
}

static DhcStatus validate(const DhcTables *tables, const DhcFrequency *freq)
{
    if (!tables || !freq || !valid_bits(freq->bits)) return DHC_INVALID_ARGUMENT;
    if (!tables->n_levels_at_B[freq->bits]) return DHC_RESOURCE_ERROR;
    /* The declared precision is covered. Anything above it is inconsistent
     * with this model, even if a larger template could resolve the levels. */
    unsigned bits;
    return recover(tables, freq->levels, &bits) == DHC_OK && bits == freq->bits
        ? DHC_OK : DHC_INVALID_FORMAT;
}

static int invalid_output(DhcFrequency *out, const DhcTables *tables,
                          const void *input, size_t n)
{
    return !out || !tables || (!input && n) ||
           dhc_overlaps(out, sizeof(*out), tables, dhc_tables_bytes(tables)) ||
           dhc_overlaps(out, sizeof(*out), input, n);
}

DhcStatus dhc_frequency_normalize(DhcFrequency *out, const DhcTables *tables,
                                  const uint32_t counts[256], unsigned bits)
{
    if (!valid_bits(bits) || invalid_output(out, tables, counts, 256 * sizeof(*counts)))
        return DHC_INVALID_ARGUMENT;
    if (!tables->n_levels_at_B[bits]) return DHC_RESOURCE_ERROR;
    uint64_t n = dhc_count_sum(counts);
    if (n > DHC_BLOCK_MAX_SIZE) return DHC_SIZE_LIMIT;
    unsigned symbols = 0;
    for (int i = 0; i < 256; ++i) symbols += counts[i] != 0;
    if (symbols < 2 || symbols > (1u << bits)) return DHC_INVALID_ARGUMENT;

    DhcFrequency tmp;
    dhc_normalize_counts(counts, tables, (int)bits, (int)n, tmp.levels);
    if (recover(tables, tmp.levels, &tmp.bits) != DHC_OK || tmp.bits != bits) return DHC_ENCODE_ERROR;
    *out = tmp;
    return DHC_OK;
}

size_t dhc_frequency_write(void *dst, size_t capacity,
                           const DhcTables *tables, const DhcFrequency *freq)
{
    if (!dst && capacity) return (size_t)DHC_INVALID_ARGUMENT;
    DhcStatus status = validate(tables, freq);
    if (status != DHC_OK) return (size_t)status;
    if (dhc_overlaps(dst, capacity, tables, dhc_tables_bytes(tables)) ||
        dhc_overlaps(dst, capacity, freq, sizeof(*freq))) return (size_t)DHC_INVALID_ARGUMENT;
    uint8_t bytes[DHC_ENC_FREQ_MAX_BYTES];
    int length = dhc_blk_write_freq(freq->levels, bytes, sizeof(bytes));
    if (length < 0) return (size_t)DHC_ENCODE_ERROR;
    if (capacity < (size_t)length) return (size_t)DHC_OUTPUT_TOO_SMALL;
    memcpy(dst, bytes, (size_t)length);
    return (size_t)length;
}

DhcStatus dhc_frequency_read(DhcFrequency *out, const DhcTables *tables,
                             const void *src, size_t n)
{
    if (n > DHC_ENC_FREQ_MAX_BYTES) return DHC_INVALID_FORMAT;
    if (invalid_output(out, tables, src, n)) return DHC_INVALID_ARGUMENT;
    DhcFrequency tmp;
    if (dhc_blk_parse_freq(src, (int)n, tmp.levels) < 0) return DHC_INVALID_FORMAT;
    DhcStatus status = recover(tables, tmp.levels, &tmp.bits);
    if (status == DHC_OK) *out = tmp;
    return status;
}

DhcStatus dhc_block_read_frequency(DhcFrequency *out, const DhcTables *tables,
                                   const void *src, size_t n)
{
    int type, prefix;
    size_t size = dhc_read_block_prefix(src, n, &type, &prefix);
    if (dhc_block_status(size) != DHC_OK) return dhc_block_status(size);
    if (invalid_output(out, tables, src, n)) return DHC_INVALID_ARGUMENT;
    DhcFrequency tmp = {0};
    if (type == DHC_BTYPE_MULTI) {
        DhcAnsBlkHeader streams;
        if (dhc_blk_parse_ans_header(src, (int)n, (uint32_t)size, prefix, tmp.levels, &streams) < 0)
            return DHC_INVALID_FORMAT;
        DhcStatus status = recover(tables, tmp.levels, &tmp.bits);
        if (status != DHC_OK) return status;
    }
    *out = tmp;
    return DHC_OK;
}

size_t dhc_ctable_size(unsigned bits)
{
    if (!valid_bits(bits)) return 0;
    return DHC_ALIGNED_BYTES(sizeof(DhcCTable), _Alignof(DhcCTable)) +
           DHC_ALIGNED_BYTES(sizeof(uint16_t) << bits, _Alignof(uint16_t));
}

size_t dhc_dtable_size(unsigned bits)
{
    if (!valid_bits(bits)) return 0;
    return DHC_ALIGNED_BYTES(sizeof(DhcDTable), _Alignof(DhcDTable)) +
           DHC_ALIGNED_BYTES(dhc_decoder_storage((int)bits), DHC_BUFFER_ALIGNMENT);
}

static DhcStatus start_model(DhcCtx *job, const void *out, size_t out_size,
                             void *storage, size_t capacity, size_t need,
                             const DhcBlockContext *ctx, const DhcFrequency *freq)
{
    if (!out || !storage || !need || capacity > PTRDIFF_MAX ||
        dhc_invalid_context(ctx, storage, capacity, freq, sizeof(*freq)) ||
        dhc_overlaps(storage, capacity, freq, sizeof(*freq)) ||
        dhc_overlaps(out, out_size, storage, capacity) ||
        dhc_overlaps(out, out_size, freq, sizeof(*freq)) ||
        dhc_overlaps(out, out_size, ctx, sizeof(*ctx)) ||
        dhc_overlaps(out, out_size, ctx->scratch, ctx->scratch_size) ||
        dhc_overlaps(out, out_size, ctx->tables, dhc_tables_bytes(ctx->tables)))
        return DHC_INVALID_ARGUMENT;
    if (capacity < need || ctx->scratch_size < dhc_model_scratch_size(freq->bits))
        return DHC_RESOURCE_ERROR;
    DhcStatus status = validate(ctx->tables, freq);
    if (status != DHC_OK) return status;
    *job = (DhcCtx){ .B = (int)freq->bits, .dhc_cache = ctx->tables,
                     .scratch = {ctx->scratch, ctx->scratch_size} };
    return DHC_OK;
}

DhcStatus dhc_ctable_build(const DhcCTable **out, void *storage, size_t capacity,
                           const DhcBlockContext *ctx, const DhcFrequency *freq)
{
    DhcCtx job;
    size_t need = freq ? dhc_ctable_size(freq->bits) : 0;
    DhcStatus rc = start_model(&job, out, sizeof(*out), storage, capacity, need, ctx, freq);
    if (rc != DHC_OK) return rc;
    DhcWorkspace tail;
    DhcCTable *ct = dhc_workspace_split((DhcWorkspace){storage, need}, sizeof(*ct),
                                        _Alignof(DhcCTable), &tail);
    if (!ct) return DHC_RESOURCE_ERROR;
    ct->span = sizeof(*ct) + tail.capacity;
    ct->B = job.B;
    ct->all_present = 1;
    for (int i = 0; i < 256; ++i) {
        ct->present[i] = freq->levels[i] != 0;
        ct->all_present &= ct->present[i];
    }
    ct->freq_size = dhc_blk_write_freq(freq->levels, ct->freq, sizeof(ct->freq));
    if (ct->freq_size < 0) return DHC_ENCODE_ERROR;
    ct->enc.stateTable_fse = dhc_workspace_split(tail, sizeof(uint16_t) << job.B,
                                                  _Alignof(uint16_t), NULL);
    if (!ct->enc.stateTable_fse) return DHC_RESOURCE_ERROR;
    if (dhc_prepare_encoder(&job, job.scratch, freq->levels, &ct->enc) < 0)
        return DHC_ENCODE_ERROR;
    *out = ct;
    return DHC_OK;
}

DhcStatus dhc_dtable_build(const DhcDTable **out, void *storage, size_t capacity,
                           const DhcBlockContext *ctx, const DhcFrequency *freq)
{
    DhcCtx job;
    size_t need = freq ? dhc_dtable_size(freq->bits) : 0;
    DhcStatus rc = start_model(&job, out, sizeof(*out), storage, capacity, need, ctx, freq);
    if (rc != DHC_OK) return rc;
    DhcWorkspace tail, aux;
    DhcDTable *dt = dhc_workspace_split((DhcWorkspace){storage, need}, sizeof(*dt),
                                        _Alignof(DhcDTable), &tail);
    if (!dt) return DHC_RESOURCE_ERROR;
    dt->span = sizeof(*dt) + tail.capacity;
    memcpy(dt->levels, freq->levels, sizeof(dt->levels));
    job.all_subs = dhc_workspace_split(job.scratch, sizeof(Sub) * dhc_sub_limit(job.B),
                                        sizeof(Sub), &aux);
    if (!job.all_subs) return DHC_RESOURCE_ERROR;
    if (dhc_build_model(aux, dt->levels, &job, NULL) < 0 ||
        dhc_prepare_decoder(dt, &job, tail, aux) < 0) return DHC_INVALID_FORMAT;
    *out = dt;
    return DHC_OK;
}

const DhcCTable *dhc_ctable_init(void *storage, size_t capacity,
                                 const DhcBlockContext *ctx, const DhcFrequency *freq)
{
    const DhcCTable *ct;
    return dhc_ctable_build(&ct, storage, capacity, ctx, freq) == DHC_OK ? ct : NULL;
}

const DhcDTable *dhc_dtable_init(void *storage, size_t capacity,
                                 const DhcBlockContext *ctx, const DhcFrequency *freq)
{
    const DhcDTable *dt;
    return dhc_dtable_build(&dt, storage, capacity, ctx, freq) == DHC_OK ? dt : NULL;
}
