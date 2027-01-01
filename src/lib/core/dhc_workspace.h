/* SPDX-License-Identifier: MIT */
#ifndef DHC_WORKSPACE_H
#define DHC_WORKSPACE_H

#include "dhc_decode_engine.h"
#include "dhc_encode_engine.h"
#include "dhc_subchannel.h"

/* 将只读模板与临时区合并为文件层需要预留的总字节数。 */
static inline size_t dhc_codec_workspace(int B, size_t scratch)
{
    const size_t tables = dhc_table_workspace(B);
    if (!tables || !scratch || scratch > PTRDIFF_MAX - tables) return 0;
    return tables + scratch;
}

/* 文件层只需知道编解码器所需的总字节数。先扣除索引、编解码区和一对
 * 必需的缓冲，再决定是否预读。索引和 Arena 分别分配，单个对象不得超过 PTRDIFF_MAX。 */
static inline size_t dhc_pipeline_capacity(size_t codec, uint32_t src, uint32_t dst,
                                          size_t index, uint64_t budget, int *sync)
{
    const uint64_t pair = (uint64_t)src + dst + 2 * (DHC_BUFFER_ALIGNMENT - 1);
    if (!codec || !src || !dst || index > PTRDIFF_MAX || index > budget) return 0;
    budget -= index;
    if (budget > PTRDIFF_MAX) budget = PTRDIFF_MAX;
    if (codec > budget || pair > budget - codec) return 0;
    const uint64_t capacity = codec + pair;
    if (pair > budget - capacity) *sync = 1;
    return (size_t)(*sync ? capacity : capacity + pair);
}

/* 块级往返测试在同一个上下文中先编码再解码，输入和输出由调用方持有。 */
static inline size_t dhc_roundtrip_scratch(int B, uint32_t src_size)
{
    size_t enc = dhc_encode_scratch(B, src_size);
    size_t dec = dhc_decode_scratch(B);
    if (!enc || !dec) return 0;
    return enc > dec ? enc : dec;
}

/* 自带模板的顺序往返。已有共享模板时只需 dhc_roundtrip_scratch。 */
static inline size_t dhc_roundtrip_workspace(int B, uint32_t src_size)
{
    return dhc_codec_workspace(B, dhc_roundtrip_scratch(B, src_size));
}

/* 一段连续存储依次容纳模板和逐块临时区。模板占用固定上界，避免
 * 把对齐余量算进临时区。各块按实际需要检查剩余容量。 */
static inline int dhc_init_context(DhcCtx *ctx, int B, DhcWorkspace storage)
{
    const size_t bytes = dhc_table_workspace(B);
    if (!ctx || !bytes || storage.capacity <= bytes) return -1;
    DhcWorkspace scratch;
    DhcWorkspace tables = {dhc_workspace_split(storage, bytes, 1, &scratch), bytes};
    if (!tables.base) return -1;
    const DhcTables *cache = dhc_tables_create(tables, B);
    if (!cache) return -1;
    *ctx = (DhcCtx){.B = B, .scratch = scratch, .dhc_cache = cache};
    return 0;
}

#endif
