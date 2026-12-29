/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_stream_sizes.c
 * @brief 四流 ANS 长度差尾部的编码与解析。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include <string.h>
#include <stdint.h>

#include "dhc_block_format.h"
#include "dhc_util.h"
#include <zstd/mem.h>
#include <zstd/bitstream.h>
#include <zstd/bits.h>

/* ============================================================
 * Stream sizes 尾部编码 (ctz-tag + 3 等宽字段, 字节对齐)
 *
 * 段格式: [payload][sizes trailer], trailer 的最后 1 字节为 tag,
 * 从段末尾向前读取, trailer 总长由 tag 完全确定.
 *
 * tag & 0x7F != 0 (常规档): t = ctz(tag), trailer 长/字段位宽查表:
 *
 *   t | 总字节 | w (bits/delta) | 位数校验 (t+1 + 3w ≡ 0 mod 8)
 *   --+--------+----------------+------------------------------
 *   1 |   1    |       2        |  2 +  6 =  8
 *   0 |   2    |       5        |  1 + 15 = 16
 *   2 |   3    |       7        |  3 + 21 = 24
 *   4 |   4    |       9        |  5 + 27 = 32
 *   3 |   5    |      12        |  4 + 36 = 40
 *   5 |   6    |      14        |  6 + 42 = 48
 *   6 |   8    |      19        |  7 + 57 = 64
 *
 *   逻辑值 v (u64): 低位起为 marker (t 个 0 + 终止 1), 其后 3 个 w 位
 *   字段. 落盘时 LSB 写在 trailer 最后一字节 (即 tag), 向前递增.
 *
 * tag & 0x7F == 0 (escape 档): e = tag >> 7:
 *
 *   e | 总字节 | 每字段字节
 *   --+--------+-----------
 *   0 |  10    |  3 (24 bit)
 *   1 |  13    |  4 (32 bit)
 *
 *   3 个字段按小端字节序依次排列, tag 在最后.
 * ============================================================ */

/* zigzag 编码: 将有符号整数映射到无符号 (小绝对值 → 小无符号数)
 *   0 → 0, -1 → 1, 1 → 2, -2 → 3, 2 → 4, ... */
static inline uint32_t dhc_zigzag_enc(int32_t v) {
    /* 用无符号掩码表示符号，避免依赖负数右移的实现。 */
    return ((uint32_t)v << 1) ^ (0u - (uint32_t)(v < 0));
}

/* zigzag 解码: 无符号 → 有符号, 与 dhc_zigzag_enc 互逆 */
static inline int32_t dhc_zigzag_dec(uint32_t v) {
    int32_t half = (int32_t)(v >> 1);
    return (v & 1u) ? -1 - half : half;
}

/* dhc_ss_bits: zigzag 值需要的最少位数 (0 → 0 位) */
static inline int dhc_ss_bits(uint32_t zz) {
    return zz == 0 ? 0 : (int)BIT_highbit32(zz) + 1;
}

/* dhc_blk_encode_stream_sizes: 将 4 条流大小编码为 trailer, 写到 out
 *
 * 只存前 3 条流相对 base = total/4 的 zigzag(delta),
 * 第 4 条由解码方从段总长反推.
 *
 * 返回: trailer 字节数, 失败返回 -1 */
int dhc_blk_encode_stream_sizes(const uint32_t stream_sizes[4],
                                        uint8_t *out, int max)
{
    /* 常规档参数表, 按 w 升序排列, 编码时线性选首个足够宽的档 */
    const struct { uint8_t w, total, t; } cls[7] = {
        {  2, 1, 1 }, {  5, 2, 0 }, {  7, 3, 2 }, {  9, 4, 4 },
        { 12, 5, 3 }, { 14, 6, 5 }, { 19, 8, 6 },
    };

    uint32_t total = stream_sizes[0] + stream_sizes[1]
                   + stream_sizes[2] + stream_sizes[3];
    uint32_t base  = total / 4;

    uint32_t zz[3];
    int      need = 0; /* 3 个字段中最大位宽需求 */
    for (int s = 0; s < 3; s++) {
        int32_t delta = (int32_t)stream_sizes[s] - (int32_t)base;
        zz[s] = dhc_zigzag_enc(delta);
        int b = dhc_ss_bits(zz[s]);
        if (b > need) need = b;
    }

    /* ---- 常规档: need ≤ 19, 拼 u64 后 LSB 朝尾写出 ---- */
    if (need <= 19) {
        int c = 0;
        while (cls[c].w < need) c++; /* cls[6].w=19 兜底, 不会越界 */

        int t     = cls[c].t;
        int w     = cls[c].w;
        int nbyte = cls[c].total;
        if (nbyte > max) return -1;

        uint64_t v = (uint64_t)1 << t; /* marker: t 个 0 + 终止 1 */
        for (int s = 0; s < 3; s++)
            v |= (uint64_t)zz[s] << (t + 1 + s * w);

        /* LSB (含 tag) 落在最后一字节, 向前递增 */
        for (int i = 0; i < nbyte; i++)
            out[nbyte - 1 - i] = (uint8_t)(v >> (8 * i));
        return nbyte;
    }

    /* ---- escape 档: 3 个字段小端依次排列, tag 在最后 ---- */
    {
        int e     = (need <= 24) ? 0 : 1;
        int per   = 3 + e;
        int nbyte = 1 + 3 * per;
        if (nbyte > max) return -1;

        for (int s = 0; s < 3; s++)
            for (int i = 0; i < per; i++)
                out[s * per + i] = (uint8_t)(zz[s] >> (8 * i));
        out[nbyte - 1] = (uint8_t)(e << 7); /* 0x00 或 0x80 */
        return nbyte;
    }
}

/* dhc_blk_decode_stream_sizes: 从段末尾读 trailer, 解出 4 条流大小
 *
 * 参数:
 *   in / in_size : 整个字节流段 [payload][trailer], 必须是精确边界
 *   sizes_out    : 输出 4 条流大小, 与 encode 入参对称
 *
 * 返回: trailer 字节数 (payload = in[0 .. in_size - 返回值)), 失败 -1 */
static int dhc_blk_decode_stream_sizes(const uint8_t *in, int in_size,
                                        uint32_t sizes_out[4])
{
    /* 常规档查表: 下标 = t = ctz(tag & 0x7F) */
    const uint8_t bytes_tab[7] = { 2, 1, 3, 5, 4, 6, 8 };
    const uint8_t width_tab[7] = { 5, 2, 7, 12, 9, 14, 19 };

    if (in_size < 1) return -1;
    uint8_t tag = in[in_size - 1];

    int32_t d_raw[3];
    int     nbyte;

    if (tag & 0x7F) {
        /* ---- 常规档: 从尾向前拼 u64, 尾字节为 LSB ---- */
        int t = ZSTD_countTrailingZeros64(tag & 0x7Fu);
        int w = width_tab[t];
        nbyte = bytes_tab[t];
        if (nbyte > in_size) return -1;

        uint64_t v = 0;
        for (int i = 0; i < nbyte; i++)
            v |= (uint64_t)in[in_size - 1 - i] << (8 * i);
        v >>= t + 1; /* 跳过 marker (t 个 0 + 终止 1) */

        uint64_t mask = ((uint64_t)1 << w) - 1;
        for (int s = 0; s < 3; s++)
            d_raw[s] = dhc_zigzag_dec((uint32_t)((v >> (s * w)) & mask));
    } else {
        /* ---- escape 档: 字段区在 trailer 头部, 小端直读 ---- */
        int e   = tag >> 7;
        int per = 3 + e;
        nbyte = 1 + 3 * per;
        if (nbyte > in_size) return -1;

        const uint8_t *f = in + in_size - nbyte; /* 字段区起点 */
        for (int s = 0; s < 3; s++) {
            uint32_t zz = 0;
            for (int i = 0; i < per; i++)
                zz |= (uint32_t)f[s * per + i] << (8 * i);
            d_raw[s] = dhc_zigzag_dec(zz);
        }
    }

    /* ---- 反推 4 条流大小 ----
     * 编码约定: total = Σ sizes = 4*base + r, sizes[s] = base + delta[s],
     * 故 Σ delta[s] = r → delta[3] = r - (delta[0]+delta[1]+delta[2]).
     * 用 int64 中转, 防止 int32 累加溢出 */
    uint32_t total = (uint32_t)(in_size - nbyte);
    uint32_t base  = total / 4;
    int32_t  r     = (int32_t)(total % 4);

    int64_t sum_d = (int64_t)d_raw[0] + d_raw[1] + d_raw[2];
    int64_t deltas[4] = { d_raw[0], d_raw[1], d_raw[2], (int64_t)r - sum_d };

    /* 校验: 每个 stream_size ∈ [0, total] 且总和 = total */
    int64_t sum_check = 0;
    for (int s = 0; s < 4; s++) {
        int64_t sv = (int64_t)base + deltas[s];
        if (sv < 0 || sv > (int64_t)total) return -1;
        sizes_out[s] = (uint32_t)sv;
        sum_check += sv;
    }
    if (sum_check != (int64_t)total) return -1;

    return nbyte;
}

/* -------------------- 字节流段 -------------------- */

/* dhc_blk_parse_ans_stream: 解析字节流段, 填充 h 的流视图部分
 *
 * 返回: 0 成功, -1 失败 */
int dhc_blk_parse_ans_stream(const uint8_t *src, int src_size,
                              uint32_t n_bytes,
                              DhcAnsBlkHeader *h)
{
    if (!src || !h || src_size < 0) return -1;
    if (n_bytes == 0) {
        DHC_ERR("[parse_ans_stream] refuse n_bytes=0 for ANS block");
        return -1;
    }

    h->n_bytes = n_bytes;

    int ss_bytes = dhc_blk_decode_stream_sizes(src, src_size,
                                                h->stream_sizes);
    if (ss_bytes < 0) {
        DHC_ERR("[parse_ans_stream] decode_stream_sizes failed");
        return -1;
    }

    /* payload = src[0 .. src_size - ss_bytes), 指向 src 内部 */
    h->payload = src;
    return 0;
}
