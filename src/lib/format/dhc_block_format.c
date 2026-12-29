/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_block_format.c
 * @brief 块前缀以及 RAW 和 RLE 载荷的读写。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include <string.h>
#include <stdint.h>
#include <limits.h>

#include "dhc_block_format.h"
#include "dhc_util.h"
#include <zstd/mem.h>
#include <zstd/bitstream.h>
#include <zstd/bits.h>

/* ============================================================
 * 块前缀
 * ============================================================ */

/* 线格式: 首字节 = btype(高2位) | has_extra(第5位) | field(低5位)
 *
 *   has_extra=0 : field = sizelog, n_bytes = 2^sizelog (0..31), 共 1 字节
 *   has_extra=1 : field = extra ∈ {0,1,2,3,4}
 *                   extra=0    → 空块 (n_bytes = 0), 共 1 字节
 *                   extra=1..4 → 后跟 extra 字节小端 n_bytes, 共 1+extra 字节
 *
 * 规范性约束 (读端强制校验, 保证编码唯一):
 *   - extra 编码的 n 不得为 0 或 2 的幂 (应走对应短路径)
 *   - extra 必须最短, 即最高扩展字节非零
 *
 * 全部 uint32_t 范围的 n_bytes 均可编码。 */

/* dhc_blk_write_prefix: 编码块前缀到 dst
 * 返回: 写入字节数 (1..5), 失败返回 -1。失败时不修改 dst。 */
int dhc_blk_write_prefix(uint8_t *dst, uint32_t dst_cap,
                         uint8_t btype, uint32_t n_bytes)
{
    if (!dst || dst_cap < 1 || btype > 3) return -1;
    uint8_t tag = (uint8_t)(btype << 6);

    /* 空块: has_extra=1, extra=0 */
    if (n_bytes == 0) {
        dst[0] = tag | 32;
        return 1;
    }

    /* 2 的幂: has_extra=0, field=sizelog (BIT_highbit32 恒返回 0..31) */
    if ((n_bytes & (n_bytes - 1)) == 0) {
        dst[0] = tag | (uint8_t)BIT_highbit32(n_bytes);
        return 1;
    }

    /* 一般情况: field=extra, 后跟最短小端表示 */
    uint32_t extra = (BIT_highbit32(n_bytes) >> 3) + 1;   /* 1..4 */
    if (dst_cap < 1 + extra) return -1;                /* 校验先于任何写入 */
    dst[0] = tag | 32 | (uint8_t)extra;
    for (uint32_t i = 0; i < extra; i++)
        dst[1 + i] = (uint8_t)(n_bytes >> (i * 8));
    return (int)(1 + extra);
}

/* dhc_blk_read_prefix: 解析块前缀, 拒绝一切非规范编码
 * 返回: 消耗字节数 (1..5), 失败返回 -1。失败时请忽略出参。 */
int dhc_blk_read_prefix(const uint8_t *src, uint32_t src_size,
                        int *out_btype, uint32_t *out_n_bytes)
{
    if (!src || !out_btype || !out_n_bytes || src_size < 1) return -1;

    uint8_t b0    = src[0];
    uint8_t btype = b0 >> 6;
    *out_btype    = btype;

    if (!(b0 & 32)) {
        /* has_extra=0: n = 2^sizelog, 5 bit 字段天然合法 */
        *out_n_bytes = 1u << (b0 & 0x1F);
        return 1;
    }

    uint32_t extra = b0 & 0x1F;
    if (extra > 4) return -1;

    if (extra == 0) {                        /* 空块 */
        *out_n_bytes = 0;
        return 1;
    }

    if (src_size < 1 + extra) return -1;
    uint32_t n = 0;
    for (uint32_t i = 0; i < extra; i++)
        n |= (uint32_t)src[1 + i] << (i * 8);

    /* 规范性: 0 和 pow2 应走短路径; 最高扩展字节非零保证 extra 最短 */
    if ((n & (n - 1)) == 0) return -1;
    if (src[extra] == 0) return -1;

    *out_n_bytes = n;
    return (int)(1 + extra);
}

/* ============================================================
 * 块类型: RAW
 * ============================================================ */

/* dhc_blk_write_raw: 写 RAW 块 [prefix][原文]
 *
 * 用途: 熵编码收益不足以覆盖头部开销时的兜底路径.
 *
 * 返回: 总写入字节数, 失败返回 -1 */
int dhc_blk_write_raw(uint8_t *dst, int dst_cap,
                       const uint8_t *src, int src_size)
{
    if (!dst || dst_cap < 0 || src_size < 0) return -1;
    if (src_size > 0 && !src) return -1;

    uint8_t prefix[5];
    int hdr = dhc_blk_write_prefix(prefix, sizeof(prefix), DHC_BTYPE_RAW,
                                     (uint32_t)src_size);
    if (hdr < 0) {
        DHC_ERR("[write_raw] prefix failed: dst_cap=%d src_size=%d",
                dst_cap, src_size);
        return -1;
    }
    /* 溢出安全的容量判断 (避免 hdr + src_size 相加溢出) */
    if (src_size > dst_cap - hdr) {
        DHC_ERR("[write_raw] no space: dst_cap=%d hdr=%d src_size=%d",
                dst_cap, hdr, src_size);
        return -1;
    }
    int total = hdr + src_size;
    if (src_size > 0) memmove(dst + hdr, src, (size_t)src_size);
    memcpy(dst, prefix, (size_t)hdr);
    return total;
}

/* dhc_blk_read_raw: 读 RAW 块, 前缀已由调用方解出
 *
 * 要求 src_size == prefix_size + dst_size, 严格校验防止长度不一致.
 *
 * 返回: 输出字节数 dst_size, 失败返回 -1 */
int dhc_blk_read_raw(const uint8_t *src, uint32_t src_size,
                      uint8_t *dst, uint32_t dst_size,
                      uint32_t prefix_size)
{
    if (!src || !dst || dst_size > INT_MAX || prefix_size > src_size ||
        src_size - prefix_size != dst_size) {
        DHC_ERR("[read_raw] format error\n");
        return -1;
    }
    if (dst_size > 0) memmove(dst, src + prefix_size, dst_size);
    return (int)dst_size;
}

/* ============================================================
 * 块类型: RLE
 * ============================================================ */

/* dhc_blk_write_rle: 写 RLE 块 [prefix][sym 1 字节]
 *
 * 适用于整块字节全相同的场景, 只需 1 字节 payload.
 *
 * 返回: 总写入字节数, 失败返回 -1 */
int dhc_blk_write_rle(uint8_t *dst, int dst_cap,
                       int rle_sym, uint32_t n_bytes)
{
    if (!dst || dst_cap < 0) return -1;
    if ((unsigned)rle_sym > 0xFF) return -1;    /* sym 必须是字节 */

    int hdr = dhc_blk_write_prefix(dst, dst_cap, DHC_BTYPE_RLE, n_bytes);
    if (hdr < 0) {
        DHC_ERR("[write_rle] prefix failed: dst_cap=%d n_bytes=%u",
                dst_cap, n_bytes);
        return -1;
    }
    if (dst_cap - hdr < 1) {
        DHC_ERR("[write_rle] no space for sym: dst_cap=%d hdr=%d",
                dst_cap, hdr);
        return -1;
    }
    dst[hdr] = (uint8_t)rle_sym;
    return hdr + 1;
}

/* dhc_blk_read_rle: 读 RLE 块, memset 填充 dst
 *
 * 严格要求 src_size == prefix_size + 1 (只允许 1 字节 payload).
 *
 * 返回: 输出字节数 dst_size, 失败返回 -1 */
int dhc_blk_read_rle(const uint8_t *src, uint32_t src_size,
                      uint8_t *dst, uint32_t dst_size,
                      uint32_t prefix_size)
{
    if (!src || !dst || dst_size > INT_MAX || prefix_size >= src_size ||
        src_size - prefix_size != 1) {
        DHC_ERR("[read_rle] format error\n");
        return -1;
    }
    uint8_t sym = src[prefix_size];
    if (dst_size > 0) memset(dst, sym, dst_size);
    return (int)dst_size;
}
