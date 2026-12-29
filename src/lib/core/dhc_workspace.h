/* SPDX-License-Identifier: MIT */
#ifndef DHC_WORKSPACE_H
#define DHC_WORKSPACE_H

#include "dhc_decode_engine.h"
#include "dhc_encode_engine.h"

#define DHC_CACHE_BYTES DHC_ARENA_BYTES(sizeof(DhcTables), 8)

/* 尺寸经文件头校验，两个 uint32_t 容量及对齐开销在 64 位上可直接相加。
 * 先扣除索引、表和一对必需的缓冲，再决定是否预读。返回值不含索引。 */
static inline size_t dhc_pipeline_capacity(size_t scratch, uint32_t src, uint32_t dst,
                                           size_t index, size_t budget, int *sync)
{
    const size_t pair = DHC_ARENA_BYTES(src, DHC_BUFFER_ALIGNMENT) +
                        DHC_ARENA_BYTES(dst, DHC_BUFFER_ALIGNMENT);
    if (!scratch || !src || !dst || index > budget) return 0;
    budget -= index;
    if (scratch > budget || DHC_CACHE_BYTES + pair > budget - scratch) return 0;
    size_t capacity = DHC_CACHE_BYTES + scratch + pair;
    if (pair > budget - capacity) *sync = 1;
    return *sync ? capacity : capacity + pair;
}

/* 块级往返测试在同一个上下文中先编码再解码，输入和输出由调用方持有。 */
static inline size_t dhc_roundtrip_workspace(int B, uint32_t src_size)
{
    size_t enc = dhc_encode_scratch(B, src_size);
    size_t dec = dhc_decode_scratch(B);
    if (!enc || !dec) return 0;
    return DHC_CACHE_BYTES + (enc > dec ? enc : dec);
}

#endif
