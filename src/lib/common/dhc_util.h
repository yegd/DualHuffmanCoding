/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_util.h
 * @brief 位操作、诊断宏和 CRC32C 的内部接口。CRC32C 实现在 dhc_util.c。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_UTIL_H
#define DHC_UTIL_H

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <zstd/mem.h>

#ifdef DHC_DEBUG
  #define DHC_ERR(...) \
    do { \
        fprintf(stderr, "[%s:%d] ", __func__, __LINE__); \
        fprintf(stderr, __VA_ARGS__); \
        fputc('\n', stderr); \
        fflush(stderr); \
    } while(0)
#else
  #define DHC_ERR(...) do { if (0) fprintf(stderr, __VA_ARGS__); } while (0)
#endif

#if defined(__GNUC__)
#define LIKELY(x) (__builtin_expect((x), 1))
#define UNLIKELY(x) (__builtin_expect((x), 0))
#else
#define LIKELY(x) (x)
#define UNLIKELY(x) (x)
#endif

/* ============================ ctz_u32 ============================ */
/* val == 0 时返回 32 */
MEM_STATIC unsigned ctz_u32(U32 val)
{
#   if defined(_MSC_VER)                              /* Visual */
    unsigned long r = 0;
    return _BitScanForward(&r, val) ? (unsigned)r : 32;
#   elif defined(__GNUC__) && (__GNUC__ >= 3)         /* GCC / Clang */
#     if defined(__has_builtin)
#       if __has_builtin(__builtin_ctzg)
    return (unsigned)__builtin_ctzg(val, 32);         /* 现代 GCC/Clang: 内建带默认值 */
#       else
    return val ? (unsigned)__builtin_ctz(val) : 32;
#       endif
#     else
    return val ? (unsigned)__builtin_ctz(val) : 32;
#     endif
#   elif defined(__ICCARM__)                          /* IAR ARM */
    return val ? (unsigned)(31 - __CLZ(val & (0U - val))) : 32;
#   else                                              /* Software: De Bruijn */
    if (val == 0) return 32;
    {
        static const unsigned DeBruijnCtz32[32] = {
             0,  1, 28,  2, 29, 14, 24,  3, 30, 22, 20, 15, 25, 17,  4,  8,
            31, 27, 13, 23, 21, 19, 16,  7, 26, 12, 18,  6, 11,  5, 10,  9
        };
        return DeBruijnCtz32[((U32)((val & (0U - val)) * 0x077CB531U)) >> 27];
    }
#   endif
}

/* ============================ ctz_u64 ============================ */
/* val == 0 时返回 64 */
MEM_STATIC unsigned ctz_u64(U64 val)
{
#   if defined(_MSC_VER)
#     if defined(_M_AMD64) || defined(_M_ARM64) || defined(_M_X64)   /* 64-bit MSVC */
    unsigned long r = 0;
    return _BitScanForward64(&r, val) ? (unsigned)r : 64;
#     else                                            /* 32-bit MSVC: 拆两半 */
    unsigned long r = 0;
    U32 lo = (U32)val;
    if (lo != 0)
        return _BitScanForward(&r, lo) ? (unsigned)r : 32;      /* lo 非 0 必命中 */
    return _BitScanForward(&r, (U32)(val >> 32)) ? (unsigned)r + 32 : 64;
#     endif
#   elif defined(__GNUC__) && (__GNUC__ >= 3)         /* GCC / Clang */
#     if defined(__has_builtin)
#       if __has_builtin(__builtin_ctzg)
    return (unsigned)__builtin_ctzg(val, 64);
#       else
    return val ? (unsigned)__builtin_ctzll(val) : 64;
#       endif
#     else
    return val ? (unsigned)__builtin_ctzll(val) : 64;
#     endif
#   elif defined(__ICCARM__)                          /* IAR ARM */
    {
        U32 lo = (U32)val;
        if (lo != 0)
            return (unsigned)(31 - __CLZ(lo & (0U - lo)));
        {
            U32 hi = (U32)(val >> 32);
            return hi ? (unsigned)(63 - __CLZ(hi & (0U - hi))) : 64;
        }
    }
#   else                                              /* Software: 64-bit De Bruijn */
    if (val == 0) return 64;
    {
        static const unsigned DeBruijnCtz64[64] = {
             0,  1,  2, 53,  3,  7, 54, 27,  4, 38, 41,  8, 34, 55, 48, 28,
            62,  5, 39, 46, 44, 42, 22,  9, 24, 35, 59, 56, 49, 18, 29, 11,
            63, 52,  6, 26, 37, 40, 33, 47, 61, 45, 43, 21, 23, 58, 17, 10,
            51, 25, 36, 32, 60, 20, 57, 16, 50, 31, 19, 15, 30, 14, 13, 12
        };
        return DeBruijnCtz64[((U64)((val & (0ULL - val)) * 0x022FDD63CC95386DULL)) >> 58];
    }
#   endif
}

/* ===== CRC32C (Castagnoli, 硬件优先) ===== */
/** 初始化当前线程的计算后端，返回新校验的初始值。 */
uint32_t dhc_crc32c_init(void);
/** 将 data 的 len 字节追加到未完成的 crc，返回新状态。须先调用 init。 */
uint32_t dhc_crc32c_update(uint32_t crc, const void *data, size_t len);
/** 完成最终异或，返回可用于存储和比较的 CRC32C。 */
uint32_t dhc_crc32c_final(uint32_t crc);

/* 查询当前 CRC32C 是否走硬件路径 (调试用) */
int dhc_crc32c_is_hw(void);

#endif /* DHC_UTIL_H */
