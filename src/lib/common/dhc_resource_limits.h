/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_resource_limits.h
 * @brief 本地文件处理预算。所有限制均在构建时确定，不写入文件头。
 */
#ifndef DHC_RESOURCE_LIMITS_H
#define DHC_RESOURCE_LIMITS_H

#include "dhc_limits.h"

/* 默认处理 1 TiB 原文和一份按 128 KiB 块计算的索引。 */
#define DHC_DEFAULT_MAX_BYTES  (1ULL << 40)
#define DHC_DEFAULT_MAX_MIB    (DHC_DEFAULT_MAX_BYTES >> 20)
#define DHC_DEFAULT_MAX_BLOCKS (DHC_DEFAULT_MAX_BYTES >> 17)

/* 编码器按原文和索引两者中更紧的限制确定输入上限。
 * 解码端单独调低预算时，编码参数和输出字节保持不变。 */
#define DHC_WRITER_INDEX_CAP (DHC_DEFAULT_MAX_BLOCKS << DHC_DEFAULT_BLOCK_LOG2)
#define DHC_WRITER_LIMIT (DHC_WRITER_INDEX_CAP < DHC_DEFAULT_MAX_BYTES \
                          ? DHC_WRITER_INDEX_CAP : DHC_DEFAULT_MAX_BYTES)
_Static_assert(DHC_DEFAULT_MAX_BLOCKS <= UINT32_MAX, "block count must fit the header");

/* 解码器在分配索引前检查原文大小、块数和可选的整文件膨胀倍率。
 * 默认允许高压缩率 RLE 块。调整某一项不会自动提高其他预算。 */
#ifndef DHC_DECODE_MAX_OUTPUT_MIB
#  define DHC_DECODE_MAX_OUTPUT_MIB DHC_DEFAULT_MAX_MIB
#endif
#ifndef DHC_DECODE_MAX_BLOCKS
#  define DHC_DECODE_MAX_BLOCKS DHC_DEFAULT_MAX_BLOCKS
#endif
#ifndef DHC_DECODE_MAX_RATIO
#  define DHC_DECODE_MAX_RATIO 0
#endif
#if DHC_DECODE_MAX_OUTPUT_MIB < 1 || \
    DHC_DECODE_MAX_OUTPUT_MIB > (UINT32_MAX * ((1ULL << DHC_BLOCK_LOG2_MAX) >> 20))
#  error "DHC_DECODE_MAX_OUTPUT_MIB exceeds the supported range"
#endif
#if DHC_DECODE_MAX_BLOCKS < 1 || DHC_DECODE_MAX_BLOCKS > UINT32_MAX
#  error "DHC_DECODE_MAX_BLOCKS exceeds the supported range"
#endif
#if DHC_DECODE_MAX_RATIO < 0 || DHC_DECODE_MAX_RATIO > (1ULL << (DHC_BLOCK_LOG2_MAX - 1))
#  error "DHC_DECODE_MAX_RATIO exceeds the supported range"
#endif
#define DHC_DECODE_MAX_BYTES ((uint64_t)DHC_DECODE_MAX_OUTPUT_MIB << 20)

/* 单次编解码的堆预算。默认容纳一个最大原始块、约两倍大小的压缩块、
 * 默认索引和 1 MiB 表及对齐余量。增大块数上限不会扩大内存预算。 */
#define DHC_DEFAULT_MEMORY_BUDGET ((3ULL << DHC_BLOCK_LOG2_MAX) + \
                                   DHC_DEFAULT_MAX_BLOCKS * sizeof(uint32_t) + (1ULL << 20))
#ifdef DHC_MEMORY_LIMIT_MIB
#  if DHC_MEMORY_LIMIT_MIB < 1 || DHC_MEMORY_LIMIT_MIB > (1ULL << 20)
#    error "DHC_MEMORY_LIMIT_MIB exceeds the supported range"
#  endif
#  define DHC_MEMORY_BUDGET ((uint64_t)DHC_MEMORY_LIMIT_MIB << 20)
#else
#  define DHC_MEMORY_BUDGET DHC_DEFAULT_MEMORY_BUDGET
#endif

#endif /* DHC_RESOURCE_LIMITS_H */
