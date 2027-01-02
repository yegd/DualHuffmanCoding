/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_util.c
 * @brief CRC32C 软件与硬件实现。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#include "dhc_util.h"
#include "dhc_platform.h"
#include <string.h>

/* ============================================================
 * 编译器 / 架构探测
 * ============================================================ */
#if defined(_MSC_VER) && defined(_M_X64)
  #include <intrin.h>
  #define DHC_HAS_SSE42_INTRIN 1
#elif defined(__GNUC__) || defined(__clang__)
  #if defined(__x86_64__)
    #include <cpuid.h>
    #include <nmmintrin.h>
    #define DHC_HAS_SSE42_INTRIN 1
  #else
    #define DHC_HAS_SSE42_INTRIN 0
  #endif
#else
  #define DHC_HAS_SSE42_INTRIN 0
#endif

/* ============================================================
 * 运行时 CPUID 检测 (仅 x86/x64)
 * ============================================================ */
#if DHC_HAS_SSE42_INTRIN
static int s_detect_sse42(void) {
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int info[4];
    __cpuid(info, 1);
    return (info[2] & (1 << 20)) ? 1 : 0;   /* ECX bit 20 = SSE4.2 */
#elif (defined(__GNUC__) || defined(__clang__)) && \
      (defined(__x86_64__))
    unsigned eax, ebx, ecx, edx;
    if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx)) return 0;
    return (ecx & (1u << 20)) ? 1 : 0;
#else
    return 0;
#endif
}
#endif

/* ============================================================
 * CRC32C (Castagnoli, 多项式 0x1EDC6F41)
 *
 * 提供:
 *   - 硬件版 (x86-64 SSE4.2 或 Linux ARM64 CRC 指令)
 *   - SW 版 (slice-by-8, 需要 8 张 256 项的表)
 * 运行时分发到 s_crc32c_update_impl.
 * ============================================================ */

/* --- slice-by-8 表 --- */
static DHC_THREAD_LOCAL uint32_t s_crc32c_tab[8][256];
static DHC_THREAD_LOCAL int      s_crc32c_tab_ready = 0;

/* 生成 Castagnoli 反射多项式的 slice-by-8 表 */
static void s_init_crc32c_table(void) {
    const uint32_t poly = 0x82F63B78u;   /* CRC32C reflected */
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (poly & (0u - (c & 1u)));
        s_crc32c_tab[0][i] = c;
    }
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = s_crc32c_tab[0][i];
        for (int t = 1; t < 8; t++) {
            c = s_crc32c_tab[0][c & 0xFF] ^ (c >> 8);
            s_crc32c_tab[t][i] = c;
        }
    }
    s_crc32c_tab_ready = 1;
}

/* --- 软件 slice-by-8 实现 --- */
static uint32_t s_crc32c_sw(uint32_t crc, const void *data, size_t len) {
    if (!s_crc32c_tab_ready) s_init_crc32c_table();
    const uint8_t *p = (const uint8_t*)data;

    /* 对齐到 8 字节 */
    while (len && ((uintptr_t)p & 7)) {
        crc = s_crc32c_tab[0][(crc ^ *p++) & 0xFF] ^ (crc >> 8);
        len--;
    }

    /* 主循环: 一次 8 字节 */
    while (len >= 8) {
        const uint64_t v = dhc_read_le64(p);
        crc ^= (uint32_t)v;
        uint32_t high = (uint32_t)(v >> 32);
        crc = s_crc32c_tab[7][crc         & 0xFF] ^
              s_crc32c_tab[6][(crc >>  8) & 0xFF] ^
              s_crc32c_tab[5][(crc >> 16) & 0xFF] ^
              s_crc32c_tab[4][(crc >> 24) & 0xFF] ^
              s_crc32c_tab[3][high        & 0xFF] ^
              s_crc32c_tab[2][(high >>  8) & 0xFF] ^
              s_crc32c_tab[1][(high >> 16) & 0xFF] ^
              s_crc32c_tab[0][(high >> 24) & 0xFF];
        p += 8;
        len -= 8;
    }

    /* 尾部 */
    while (len--) {
        crc = s_crc32c_tab[0][(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    }
    return crc;
}

/* --- 硬件 SSE4.2 实现 --- */
#if DHC_HAS_SSE42_INTRIN
/* 新版 Clang 和 GCC 可单独关闭 CRC32 指令。仅在 CPUID 检查后的函数内启用。 */
#if defined(__clang__) && __clang_major__ < 14
__attribute__((target("sse4.2")))
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((target("sse4.2,crc32")))
#endif
static uint32_t s_crc32c_hw(uint32_t crc, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t*)data;
    uint64_t c = crc;

    /* 对齐到 8 字节 */
    while (len && ((uintptr_t)p & 7)) {
        c = _mm_crc32_u8((uint32_t)c, *p);
        p++; len--;
    }

    /* 主循环: 一次 8 字节 */
    while (len >= 8) {
        const uint64_t v = dhc_read_le64(p);
        c = _mm_crc32_u64(c, v);
        p += 8;
        len -= 8;
    }

    /* 4 字节尾 */
    if (len >= 4) {
        uint32_t v;
        memcpy(&v, p, 4);
        c = _mm_crc32_u32((uint32_t)c, v);
        p += 4;
        len -= 4;
    }

    /* 最后 0-3 字节 */
    while (len) {
        c = _mm_crc32_u8((uint32_t)c, *p);
        p++; len--;
    }

    return (uint32_t)c;
}
#endif

/* 仅此函数要求 ARM CRC 扩展，通用构建仍能在没有该扩展的机器上运行。 */
#if defined(__linux__) && defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
#include <arm_acle.h>
#include <asm/hwcap.h>
#include <sys/auxv.h>
#define DHC_HAS_ARM_CRC 1
#if defined(__clang__)
__attribute__((target("crc")))
#else
__attribute__((target("+crc")))
#endif
static uint32_t s_crc32c_arm(uint32_t crc, const void *data, size_t len)
{
    const uint8_t *p = data;
    while (len >= 8) {
        const uint64_t word = dhc_read_le64(p);
        crc = __crc32cd(crc, word);
        p += 8;
        len -= 8;
    }
    while (len--) crc = __crc32cb(crc, *p++);
    return crc;
}
#endif

/* --- 分发函数指针 --- */
typedef uint32_t (*crc32c_fn)(uint32_t, const void*, size_t);
static DHC_THREAD_LOCAL crc32c_fn s_crc32c_update_impl = NULL;

static void s_init_crc32c_dispatch(void) {
    if (s_crc32c_update_impl) return;

#if DHC_HAS_SSE42_INTRIN
    if (s_detect_sse42()) {
        s_crc32c_update_impl = s_crc32c_hw;
        return;
    }
#endif
#ifdef DHC_HAS_ARM_CRC
    if (getauxval(AT_HWCAP) & HWCAP_CRC32) {
        s_crc32c_update_impl = s_crc32c_arm;
        return;
    }
#endif
    /* fallback: 预热软件表 */
    if (!s_crc32c_tab_ready) s_init_crc32c_table();
    s_crc32c_update_impl = s_crc32c_sw;
}

/* --- 对外 API --- */
uint32_t dhc_crc32c_init(void) {
    if (!s_crc32c_update_impl) s_init_crc32c_dispatch();
    return 0xFFFFFFFFu;
}

uint32_t dhc_crc32c_update(uint32_t crc, const void *data, size_t len) {
    return s_crc32c_update_impl(crc, data, len);
}

uint32_t dhc_crc32c_final(uint32_t crc) {
    return crc ^ 0xFFFFFFFFu;
}
