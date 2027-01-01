/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_stream.c
 * @brief DHC v0 文件流。压缩和解压共用预读、双缓冲、后台写入与资源回收。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include "dhc_stream.h"
#include "dhc_arena.h"
#include "dhc_async_io.h"
#include "dhc_block_format.h"
#include "dhc_compress.h"
#include "dhc_decompress.h"
#include "dhc_file_format.h"
#include "dhc_platform.h"
#include "dhc_profile.h"
#include "dhc_resource_limits.h"
#include "dhc_subchannel.h"
#include "dhc_util.h"
#include "dhc_workspace.h"

#include <stdlib.h>

typedef enum { ENCODE, DECODE } Direction;

typedef struct {
    Direction direction;
    DhcFileHeader header;
    uint32_t single_size;       /* 单块直接内嵌，避免单独分配索引。 */
    uint32_t *sizes;             /* 每块的压缩长度。编码时逐块填写，解码时预读。 */
    uint32_t block_size;
    uint32_t compressed_cap;
    uint32_t output_cap;
    DhcArena arena;              /* 持有模板、逐块临时区和所有 I/O 缓冲。 */
    DhcCtx ctx;
    uint8_t *buffers[2];         /* writer 仍在使用上一块时，主线程填充下一块。 */
    uint64_t compressed_bytes;   /* 含文件头。 */
    double codec_seconds;
} FileJob;

static DhcStatus prepare_header(FileJob *job, FILE *input, FILE *output)
{
    DhcFileHeader *h = &job->header;
    if (dhc_fseek64(input, 0, SEEK_END) != 0) return DHC_IO_ERROR;
    int64_t length = dhc_ftell64(input);
    if (length < 0 || dhc_fseek64(input, 0, SEEK_SET) != 0) return DHC_IO_ERROR;
    if (job->direction == ENCODE) {
        if ((uint64_t)length > DHC_WRITER_LIMIT) return DHC_SIZE_LIMIT;

        dhc_hdr_init_defaults(h);
        h->total_size = (uint64_t)length;
        h->B = DHC_DEFAULT_B;
        h->block_log2 = DHC_DEFAULT_BLOCK_LOG2;
        h->block_sizes_bits = h->block_log2 + 1;
        h->has_param[DHC_PARAM_B] = 1;
        h->has_param[DHC_PARAM_BLOCK_LOG2] = 1;
        h->has_param[DHC_PARAM_BLK_SIZES_BITS] = 1;
        h->has_param[DHC_PARAM_CRC32C_D] = 1;
        uint32_t block_size = 1u << h->block_log2;
        h->n_blocks = (uint32_t)((h->total_size + block_size - 1) / block_size);
    } else {
        int rc = dhc_hdr_read_meta(input, h);
        if (rc != DHC_OK) return ferror(input) ? DHC_IO_ERROR : DHC_INVALID_FORMAT;

        /* 本地预算在分配索引、启动工作线程或写出原文之前生效。 */
        if (h->total_size > DHC_DECODE_MAX_BYTES || h->n_blocks > DHC_DECODE_MAX_BLOCKS)
            return DHC_SIZE_LIMIT;
#if DHC_DECODE_MAX_RATIO > 0
        /* total_size > length * ratio，改用除法避免大文件乘法溢出。 */
        if (h->total_size && (h->total_size - 1) / DHC_DECODE_MAX_RATIO >= (uint64_t)length)
            return DHC_SIZE_LIMIT;
#endif
    }

    /* 每个非空块至少需要一个前缀字节和一个载荷字节。
     * 在分配索引前先核对实际文件长度。 */
    job->compressed_bytes = dhc_hdr_calc_size(h);
    if (job->direction == DECODE &&
        job->compressed_bytes + 2ULL * h->n_blocks > (uint64_t)length)
        return DHC_INVALID_FORMAT;
    if (h->n_blocks == 1) {
        job->sizes = &job->single_size;
    } else if (h->n_blocks) {
        const uint64_t bytes = (uint64_t)h->n_blocks * sizeof(*job->sizes);
        if (bytes > PTRDIFF_MAX || bytes > DHC_MEMORY_BUDGET) return DHC_RESOURCE_ERROR;
        job->sizes = malloc((size_t)bytes);
        if (!job->sizes) return DHC_RESOURCE_ERROR;
    }
    job->block_size = 1u << h->block_log2;

    if (job->direction == ENCODE) {
        /* 最终写出的块不会长于 RAW。另留完整头部空间供试编码和尾部预留。 */
        if (h->total_size < job->block_size) job->block_size = (uint32_t)h->total_size;
        job->compressed_cap = job->block_size + DHC_BLK_HDR_MAX_SIZE;
        /* 块长和校验值在处理完最后一块后才能回填。 */
        if (dhc_fseek64(output, (int64_t)job->compressed_bytes, SEEK_SET) != 0)
            return DHC_IO_ERROR;
    } else {
        int rc = dhc_hdr_read_block_sizes(input, h, job->sizes, h->n_blocks);
        if (rc != DHC_OK) return ferror(input) ? DHC_IO_ERROR : DHC_INVALID_FORMAT;
        uint64_t expected = job->compressed_bytes;
        uint32_t largest = 0;
        const uint32_t limit = dhc_max_encoded_block(h->block_log2);
        for (uint32_t i = 0; i < h->n_blocks; ++i) {
            uint32_t size = job->sizes[i];
            if (size < 2 || size > limit) return DHC_INVALID_FORMAT;
            if (largest < size) largest = size;
            expected += size;
        }
        if (expected != (uint64_t)length) return DHC_INVALID_FORMAT;
        job->compressed_cap = largest;
        if (h->n_blocks) {
            uint64_t max_output = h->total_size - (h->n_blocks - 1);
            if (job->block_size > max_output) job->block_size = (uint32_t)max_output;
        }
    }
    return DHC_OK;
}

static DhcStatus write_header(const FileJob *job, FILE *output)
{
    if (dhc_fseek64(output, 0, SEEK_SET) != 0) return DHC_IO_ERROR;
    return dhc_hdr_write(output, &job->header, job->sizes);
}

static size_t read_size(const FileJob *job, uint32_t index)
{
    if (job->direction == DECODE) return job->sizes[index];
    uint64_t left = job->header.total_size - (uint64_t)index * job->block_size;
    return left < job->block_size ? (size_t)left : job->block_size;
}

/* 小块直接读写，避免为每个块唤醒两次后台线程。 */
static DhcStatus transfer_blocks(FileJob *job, FILE *input, FILE *output,
                                 AsyncReader *reader, AsyncWriter *writer,
                                 uint8_t *sync_buffer, uint32_t *crc)
{
    const DhcFileHeader *h = &job->header;
    uint64_t remaining = h->total_size;
    if (reader) dhc_async_reader_request(reader, read_size(job, 0));

    for (uint32_t i = 0; i < h->n_blocks; ++i) {
        size_t wanted = read_size(job, i), got;
        uint8_t *src;
        if (reader) {
            int io_error;
            src = dhc_async_reader_wait(reader, &got, &io_error);
            if (io_error) return DHC_IO_ERROR;
            if (i + 1 < h->n_blocks) dhc_async_reader_request(reader, read_size(job, i + 1));
        } else {
            src = sync_buffer;
            got = fread(src, 1, wanted, input);
            if (ferror(input)) return DHC_IO_ERROR;
        }
        if (got != wanted)
            return job->direction == ENCODE ? DHC_IO_ERROR : DHC_INVALID_FORMAT;
        uint8_t *dst = job->buffers[writer ? i & 1u : 0];
        int written;
        if (job->direction == ENCODE) {
            *crc = dhc_crc32c_update(*crc, src, got);
            double start = dhc_now_sec();
            written = dhc_compress_block(&job->ctx, src, (int)got, dst, (int)job->compressed_cap);
            job->codec_seconds += dhc_now_sec() - start;
            if (written <= 0 || (uint32_t)written >= (1u << h->block_sizes_bits))
                return DHC_ENCODE_ERROR;
            job->sizes[i] = (uint32_t)written;
            remaining -= got;
        } else {
            /* 每个后续块至少还需输出一个字节。 */
            const uint64_t later = h->n_blocks - i - 1;
            if (remaining <= later) return DHC_INVALID_FORMAT;
            uint64_t limit = remaining - later;
            uint32_t cap = limit < job->block_size ? (uint32_t)limit : job->block_size;
            if (cap > job->output_cap) {
                int type;
                uint32_t actual;
                if (dhc_blk_read_prefix(src, (uint32_t)got, &type, &actual) < 0 ||
                    !actual || actual > cap || type == DHC_BTYPE_RESERVED)
                    return DHC_INVALID_FORMAT;
                if (actual > job->output_cap) return DHC_RESOURCE_ERROR;
                cap = job->output_cap;
            }
            double start = dhc_now_sec();
            written = dhc_decompress_block(&job->ctx, src, (uint32_t)got, dst, cap);
            job->codec_seconds += dhc_now_sec() - start;
            if (written <= 0 || (uint64_t)written > remaining) return DHC_INVALID_FORMAT;
            if (h->has_param[DHC_PARAM_CRC32C_D])
                *crc = dhc_crc32c_update(*crc, dst, (size_t)written);
            remaining -= (uint32_t)written;
        }
        if (writer) {
            if (dhc_async_writer_submit(writer, dst, (size_t)written) != 0) return DHC_IO_ERROR;
        } else if (fwrite(dst, 1, (size_t)written, output) != (size_t)written) {
            return DHC_IO_ERROR;
        }
        job->compressed_bytes += job->sizes[i];
    }
    return remaining == 0 ? DHC_OK : DHC_INVALID_FORMAT;
}

static DhcStatus run_pipeline(FileJob *job, FILE *input, FILE *output, uint32_t *crc)
{
    DhcArena *arena = &job->arena;
    const DhcFileHeader *h = &job->header;
    int sync = h->n_blocks == 1 || h->block_log2 <= 12 ||
               (job->direction == DECODE && h->total_size < 4096ULL * h->n_blocks);
    const int encode = job->direction == ENCODE;
    const uint32_t src_cap = encode ? job->block_size : job->compressed_cap;
    uint32_t dst_cap = encode ? job->compressed_cap : job->block_size;
    const size_t scratch = encode ? dhc_encode_scratch(h->B, src_cap)
                                  : dhc_decode_scratch(h->B);
    const size_t codec_bytes = dhc_codec_workspace(h->B, scratch);
    const size_t index = h->n_blocks > 1 ? (size_t)h->n_blocks * sizeof(*job->sizes) : 0;
    size_t capacity = dhc_pipeline_capacity(codec_bytes, src_cap, dst_cap, index,
                                             DHC_MEMORY_BUDGET, &sync);
    /* 声明上限不一定实际用到。扣除索引、表、输入和对齐后，将剩余
     * 空间交给同步输出缓冲。读到每块前缀时再核实实际长度。 */
    if (!capacity && !encode && h->n_blocks > 1) {
        sync = 1;
        const size_t floor = dhc_pipeline_capacity(codec_bytes, src_cap, 1, index,
                                                   DHC_MEMORY_BUDGET, &sync);
        if (!floor) return DHC_RESOURCE_ERROR;
        const uint64_t available = DHC_MEMORY_BUDGET - index - floor + 1;
        if (available < dst_cap) dst_cap = (uint32_t)available;
        capacity = dhc_pipeline_capacity(codec_bytes, src_cap, dst_cap, index,
                                         DHC_MEMORY_BUDGET, &sync);
    }
    job->output_cap = dst_cap;
    if (!capacity || dhc_arena_init(arena, capacity) < 0) return DHC_RESOURCE_ERROR;

    /* 只借出查询所得的字节数。对齐余量和后台读写的缓冲均留在文件层。 */
    DhcWorkspace codec = {dhc_arena_alloc(arena, codec_bytes), codec_bytes};
    if (dhc_init_context(&job->ctx, h->B, codec) < 0) return DHC_RESOURCE_ERROR;

    const size_t buffers = sync ? 1u : 2u;
    uint8_t *inputs[2];
    for (size_t i = 0; i < buffers; ++i) {
        job->buffers[i] = dhc_arena_alloc_aligned(arena, dst_cap, DHC_BUFFER_ALIGNMENT);
        inputs[i] = dhc_arena_alloc_aligned(arena, src_cap, DHC_BUFFER_ALIGNMENT);
        if (!job->buffers[i] || !inputs[i]) return DHC_RESOURCE_ERROR;
    }
    if (sync)
        return transfer_blocks(job, input, output, NULL, NULL, inputs[0], crc);

    AsyncReader reader;
    AsyncWriter writer;
    if (dhc_async_reader_init(&reader, input, src_cap, inputs[0], inputs[1]) < 0)
        return DHC_RESOURCE_ERROR;
    if (dhc_async_writer_init(&writer, output) < 0) {
        dhc_async_reader_close(&reader);
        return DHC_RESOURCE_ERROR;
    }
    DhcStatus result = transfer_blocks(job, input, output, &reader, &writer, NULL, crc);
    /* 两个线程都要停止后，主线程才能重新访问流或释放缓冲。 */
    int read_error = dhc_async_reader_close(&reader);
    int write_error = dhc_async_writer_close(&writer);
    return read_error || write_error ? DHC_IO_ERROR : result;
}

static DhcStatus process_stream(FILE *input, FILE *output, Direction direction, DhcStats *stats)
{
    FileJob job = {0};
    job.direction = direction;
    uint32_t crc = dhc_crc32c_init();
    DhcStatus status = prepare_header(&job, input, output);
    if (status == DHC_OK && job.header.n_blocks)
        status = run_pipeline(&job, input, output, &crc);
    dhc_arena_free(&job.arena);

    /* 包括空文件。异步读线程退出后才能再次访问输入流。 */
    if (status == DHC_OK && direction == DECODE) {
        if (fgetc(input) != EOF) status = DHC_INVALID_FORMAT;
        if (ferror(input)) status = DHC_IO_ERROR;
    }

    if (status == DHC_OK) {
        crc = dhc_crc32c_final(crc);
        if (direction == ENCODE) {
            job.header.crc32c_d = crc;
            status = write_header(&job, output);
        } else if (job.header.has_param[DHC_PARAM_CRC32C_D] && job.header.crc32c_d != crc) {
            status = DHC_CHECKSUM_MISMATCH;
        }
    }
    if (job.sizes != &job.single_size) free(job.sizes);
    if (status == DHC_OK) {
        stats->input_bytes = direction == ENCODE ? job.header.total_size : job.compressed_bytes;
        stats->output_bytes = direction == ENCODE ? job.compressed_bytes : job.header.total_size;
        stats->block_count = job.header.n_blocks;
        stats->precision_bits = job.header.B;
        stats->block_log2 = job.header.block_log2;
        stats->codec_seconds = job.codec_seconds;
    }
    return status;
}

DhcStatus dhc_encode_stream(FILE *input, FILE *output, DhcStats *stats)
{
    return process_stream(input, output, ENCODE, stats);
}

DhcStatus dhc_decode_stream(FILE *input, FILE *output, DhcStats *stats)
{
    return process_stream(input, output, DECODE, stats);
}
