/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_limits.h
 * @brief 模型、编码器和文件头校验共享的精度范围。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#ifndef DHC_LIMITS_H
#define DHC_LIMITS_H

#include <stdint.h>
#include <stddef.h>
#include "dhc.h"

#if UINTPTR_MAX != UINT64_MAX || SIZE_MAX != UINT64_MAX
#  error "DHC requires a 64-bit target"
#endif
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__)
#  if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#    error "DHC requires a little-endian target"
#  endif
#elif !defined(_WIN32)
#  error "DHC needs a compiler with a known little-endian byte order"
#endif

/** v0 支持的最小 ANS 状态位宽。 */
#define DHC_B_MIN 4
/** v0 允许的最大位宽，决定预计算表大小和构树层数。 */
#define DHC_B_MAX 15

/* 单文件原始大小上限: 1 TiB
 * 超过此上限的场景极少见, 且会显著增加位打包 / arena 分配的边界风险.
 * 若未来需要放宽, 修改此常量并升级 version. */
#define DHC_MAX_TOTAL_SIZE  (1ULL << 40)
/* v0 的索引上限按 128 KiB 基准块固定，不随本次构建的编码参数改变。 */
#define DHC_MAX_BLOCKS      (DHC_MAX_TOTAL_SIZE >> 17)
#define DHC_BLOCK_LOG2_MIN  0
#define DHC_BLOCK_LOG2_MAX  29
/* 保留 v0 索引上限，4 KiB 模式相应限制编码输入。读端仍按文件头校验。 */
#define DHC_WRITER_LIMIT ((DHC_MAX_TOTAL_SIZE >> DHC_DEFAULT_BLOCK_LOG2) > DHC_MAX_BLOCKS \
                          ? (DHC_MAX_BLOCKS << DHC_DEFAULT_BLOCK_LOG2) : DHC_MAX_TOTAL_SIZE)
_Static_assert((DHC_WRITER_LIMIT >> DHC_DEFAULT_BLOCK_LOG2) <= DHC_MAX_BLOCKS,
               "writer block count must fit the index");
_Static_assert(DHC_MAX_BLOCKS <= UINT32_MAX, "block count must fit the header");
_Static_assert(DHC_DEFAULT_B >= DHC_B_MIN && DHC_DEFAULT_B <= DHC_B_MAX,
               "unsupported default state width");

/* 预算包括工作区、读写缓冲和索引。默认容纳一个最大原始块、约两倍
 * 的压缩块、完整索引和 1 MiB 表及对齐余量。只按实际需要申请。 */
#define DHC_DEFAULT_MEMORY_BUDGET ((3ULL << DHC_BLOCK_LOG2_MAX) + \
                                   DHC_MAX_BLOCKS * sizeof(uint32_t) + (1ULL << 20))
#ifdef DHC_MEMORY_LIMIT_MIB
#  if DHC_MEMORY_LIMIT_MIB < 1 || DHC_MEMORY_LIMIT_MIB > (DHC_MAX_TOTAL_SIZE >> 20)
#    error "DHC_MEMORY_LIMIT_MIB exceeds the supported range"
#  endif
#  define DHC_MEMORY_BUDGET ((size_t)DHC_MEMORY_LIMIT_MIB << 20)
#else
#  define DHC_MEMORY_BUDGET DHC_DEFAULT_MEMORY_BUDGET
#endif

#endif /* DHC_LIMITS_H */
