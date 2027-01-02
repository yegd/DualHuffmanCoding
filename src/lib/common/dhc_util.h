/* SPDX-License-Identifier: MIT AND BSD-2-Clause AND BSD-3-Clause
 * DHC code is MIT. For the branch hints and 32-bit De Bruijn table see
 * FSE lib/compiler.h (third_party/zstd/LICENSE.FSE) and Zstandard
 * lib/common/bits.h (third_party/zstd/LICENSE), respectively.
 * Copyright (c) 2016-2020, Yann Collet, Facebook, Inc.
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * All rights reserved.
 */
/**
 * @file dhc_util.h
 * @brief 内存读写、位操作和 CRC32C 的内部接口。CRC32C 实现在 dhc_util.c。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_UTIL_H
#define DHC_UTIL_H

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#ifdef _MSC_VER
#  include <intrin.h>
#endif

/* 字节缓冲允许任意对齐。直接编译源码时也默认走 memcpy。 */
#ifndef MEM_FORCE_MEMORY_ACCESS
#  define MEM_FORCE_MEMORY_ACCESS 0
#endif
#include "../../../third_party/zstd/mem.h"

/* 只有工作区和直方图使用本机字序。格式字段必须显式指定字序。 */
static inline uint16_t dhc_read_native16(const void *p) { return MEM_read16(p); }
static inline uint64_t dhc_read_native64(const void *p) { return MEM_read64(p); }
static inline void dhc_write_native16(void *p, uint16_t v) { MEM_write16(p, v); }

static inline uint32_t dhc_read_le32(const void *p) { return MEM_readLE32(p); }
static inline uint64_t dhc_read_le64(const void *p) { return MEM_readLE64(p); }
static inline void dhc_write_le32(void *p, uint32_t v) { MEM_writeLE32(p, v); }
static inline void dhc_write_le64(void *p, uint64_t v) { MEM_writeLE64(p, v); }

static inline uint32_t dhc_read_be32(const void *p) { return MEM_readBE32(p); }
static inline uint64_t dhc_read_be64(const void *p) { return MEM_readBE64(p); }
static inline void dhc_write_be32(void *p, uint32_t v) { MEM_writeBE32(p, v); }
static inline void dhc_write_be64(void *p, uint64_t v) { MEM_writeBE64(p, v); }

#if defined(__GNUC__)
#  define DHC_LIKELY(x) (__builtin_expect((x), 1))
#  define DHC_UNLIKELY(x) (__builtin_expect((x), 0))
#else
#  define DHC_LIKELY(x) (x)
#  define DHC_UNLIKELY(x) (x)
#endif

/* 最高置位从 0 编号，只接受非零输入。clz 和 ctz 对零返回位宽。
 * 测试可定义 DHC_FORCE_PORTABLE_BITS 以覆盖纯 C 分支。 */
static inline unsigned dhc_highbit32(uint32_t x)
{
    assert(x != 0);
#if !defined(DHC_FORCE_PORTABLE_BITS) && defined(_MSC_VER)
    unsigned long bit;
    return _BitScanReverse(&bit, x) ? (unsigned)bit : 0;
#elif !defined(DHC_FORCE_PORTABLE_BITS) && defined(__GNUC__) && UINT_MAX == UINT32_MAX
    return 31u - (unsigned)__builtin_clz(x);
#else
    unsigned bit = 0;
    if (x >> 16) { bit += 16; x >>= 16; }
    if (x >> 8)  { bit += 8;  x >>= 8; }
    if (x >> 4)  { bit += 4;  x >>= 4; }
    if (x >> 2)  { bit += 2;  x >>= 2; }
    return bit + (x >> 1);
#endif
}

static inline unsigned dhc_clz32(uint32_t x)
{
    return x ? 31u - dhc_highbit32(x) : 32u;
}

static inline unsigned dhc_ctz32(uint32_t x)
{
#if !defined(DHC_FORCE_PORTABLE_BITS) && defined(_MSC_VER)
    unsigned long bit;
    return _BitScanForward(&bit, x) ? (unsigned)bit : 32;
#elif !defined(DHC_FORCE_PORTABLE_BITS) && defined(__GNUC__) && UINT_MAX == UINT32_MAX
    return x ? (unsigned)__builtin_ctz(x) : 32;
#else
    static const uint8_t DeBruijnCtz32[32] = {
         0,  1, 28,  2, 29, 14, 24,  3, 30, 22, 20, 15, 25, 17,  4,  8,
        31, 27, 13, 23, 21, 19, 16,  7, 26, 12, 18,  6, 11,  5, 10,  9
    };
    if (!x) return 32;
    const uint32_t key = (x & (0u - x)) * 0x077CB531u;
    return DeBruijnCtz32[key >> 27];
#endif
}

static inline unsigned dhc_clz64(uint64_t x)
{
#if !defined(DHC_FORCE_PORTABLE_BITS) && defined(_MSC_VER) && (defined(_M_X64) || defined(_M_ARM64))
    unsigned long bit;
    return _BitScanReverse64(&bit, x) ? 63u - (unsigned)bit : 64;
#elif !defined(DHC_FORCE_PORTABLE_BITS) && defined(__GNUC__) && ULLONG_MAX == UINT64_MAX
    return x ? (unsigned)__builtin_clzll(x) : 64;
#else
    const uint32_t hi = (uint32_t)(x >> 32);
    return hi ? dhc_clz32(hi) : 32u + dhc_clz32((uint32_t)x);
#endif
}

static inline unsigned dhc_ctz64(uint64_t x)
{
#if !defined(DHC_FORCE_PORTABLE_BITS) && defined(_MSC_VER) && (defined(_M_X64) || defined(_M_ARM64))
    unsigned long bit;
    return _BitScanForward64(&bit, x) ? (unsigned)bit : 64;
#elif !defined(DHC_FORCE_PORTABLE_BITS) && defined(__GNUC__) && ULLONG_MAX == UINT64_MAX
    return x ? (unsigned)__builtin_ctzll(x) : 64;
#else
    const uint32_t lo = (uint32_t)x;
    return lo ? dhc_ctz32(lo) : 32u + dhc_ctz32((uint32_t)(x >> 32));
#endif
}

/* ===== CRC32C (Castagnoli, 硬件优先) ===== */
/** 初始化当前线程的计算后端，返回新校验的初始值。 */
uint32_t dhc_crc32c_init(void);
/** 将 data 的 len 字节追加到未完成的 crc，返回新状态。须先调用 init。 */
uint32_t dhc_crc32c_update(uint32_t crc, const void *data, size_t len);
/** 完成最终异或，返回可用于存储和比较的 CRC32C。 */
uint32_t dhc_crc32c_final(uint32_t crc);

#endif /* DHC_UTIL_H */
