/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_frequency.c
 * @brief 量化档位表的动态 Exp-Golomb 编码与解析。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include <string.h>
#include <stdint.h>

#include "dhc_block_format.h"
#include <zstd/mem.h>
#include <zstd/bitstream.h>
#include <zstd/bits.h>

/* ============================================================
 * 底层位工具
 * ============================================================ */

/* ============================================================
 * 位流打包工具
 *
 * 编码侧语义: 将 nbits 位的 code 追加到 bitbuf 高位, 溢出时批量 flush.
 * 前置条件:
 *   - nbits ∈ [1, 56]  (调用方保证, 单次不超过 56 便于批量 flush)
 *   - code 有效位在低 nbits 位
 *
 * 性能: flush 使用 MEM_writeBE64/32, 单指令批量写入
 * ============================================================ */

/* bitbuf_push: 向位流缓冲追加 nbits 位, 并按需 flush 到 out
 *
 * 参数:
 *   pbitbuf : 位缓冲 (64 位, 高位存已写数据)
 *   pn_buf  : 缓冲内有效位数
 *   out     : 输出字节缓冲
 *   ppos    : out 的当前写入位置
 *   max     : out 容量
 *   code    : 待写入的位段 (低 nbits 位有效)
 *   nbits   : 位数, 必须 ∈ [1, 56]
 *
 * 返回: 0 成功, -1 失败 (nbits 越界或 out 溢出) */
static inline int bitbuf_push(uint64_t *pbitbuf, int *pn_buf,
                               uint8_t *out, int *ppos, int max,
                               uint64_t code, int nbits)
{
    uint64_t bitbuf = *pbitbuf;
    int      n_buf  = *pn_buf;
    int      pos    = *ppos;

    /* 防御: nbits 越界 */
    if (nbits <= 0 || nbits > 56) return -1;

    /* 预 flush, 保证 n_buf + nbits <= 64, 避免左移负数 UB.
     * 进入函数时 n_buf ∈ [0, 63], nbits ∈ [1, 56], 和可达 119;
     * 若 n_buf + nbits > 64, 先 flush 32 位腾出空间. */
    if (n_buf + nbits > 64) {
        if (pos + 4 > max) return -1;
        MEM_writeBE32(out + pos, (uint32_t)(bitbuf >> 32));
        pos    += 4;
        bitbuf <<= 32;
        n_buf  -= 32;
    }

    /* 追加到高位 (此时 n_buf + nbits ≤ 64, 左移量 ≥ 0) */
    bitbuf |= (code & (((uint64_t)1 << nbits) - 1)) << (64 - n_buf - nbits);
    n_buf  += nbits;

    /* 快速路径: 一次 flush 8 字节 (MEM_writeBE64 → 单条 movbe) */
    if (n_buf >= 64) {
        if (pos + 8 > max) return -1;
        MEM_writeBE64(out + pos, bitbuf);
        pos    += 8;
        bitbuf  = 0;
        n_buf  -= 64;
    }

    /* 慢速路径: 剩余 32 位再 flush 一次 (最多一次, 因为进入时 n_buf < 64) */
    if (n_buf >= 32) {
        if (pos + 4 > max) return -1;
        MEM_writeBE32(out + pos, (uint32_t)(bitbuf >> 32));
        pos    += 4;
        bitbuf <<= 32;
        n_buf  -= 32;
    }

    *pbitbuf = bitbuf;
    *pn_buf  = n_buf;
    *ppos    = pos;
    return 0;
}

/* bitbuf_flush_tail: Flush 尾部剩余 (n_buf ∈ [0, 31]) 到字节
 *
 * 编码结束时调用, 将不足 32 位的残留数据逐字节写出.
 * 最后一个字节可能包含填充零, 解码方根据总位数忽略.
 *
 * 返回: 0 成功, -1 输出缓冲不足 */
static inline int bitbuf_flush_tail(uint64_t bitbuf, int n_buf,
                                     uint8_t *out, int *ppos, int max)
{
    int pos = *ppos;
    while (n_buf > 0) {
        if (pos >= max) return -1;
        out[pos++] = (uint8_t)(bitbuf >> 56);
        bitbuf <<= 8;
        n_buf -= 8;
    }
    *ppos = pos;
    return 0;
}

/* bitbuf_refill: 解码侧统一的补数据函数
 *
 * 语义: 从 in[pos..] 读取字节填充 bitbuf 高位, 直到 n_buf 接近 64.
 *
 * 快速路径: n_buf == 0 且剩余 ≥ 8 字节时, 一次读 8 字节 (MEM_readBE64).
 * 慢速路径: 逐字节填充直到 n_buf > 56 或数据耗尽. */
static inline void bitbuf_refill(uint64_t *pbitbuf, int *pn_buf,
                                  const uint8_t *in, int *ppos, int in_size)
{
    uint64_t bitbuf = *pbitbuf;
    int      n_buf  = *pn_buf;
    int      pos    = *ppos;

    /* 快速路径: 起始空缓冲 + 至少 8 字节可读, 一条指令读满 64 位 */
    if (n_buf == 0 && pos + 8 <= in_size) {
        bitbuf = MEM_readBE64(in + pos);
        pos   += 8;
        n_buf  = 64;
    } else {
        /* 慢速路径: 逐字节补, 每次填 8 位到当前空位的最高处 */
        while (n_buf <= 56 && pos < in_size) {
            bitbuf |= ((uint64_t)in[pos++]) << (56 - n_buf);
            n_buf  += 8;
        }
    }

    *pbitbuf = bitbuf;
    *pn_buf  = n_buf;
    *ppos    = pos;
}

/* ============================================================
 * Exp-Golomb-k 编解码
 *
 * 编码 v: 令 x = v + 2^k, l = floor(log2(x)),
 *   码字 = (l-k) 个前导 0 + x 的 (l+1) 位二进制
 *   总位数 = 2l - k + 1
 * 特点: 小值编码短, k 越大对大值越友好
 * ============================================================ */

/* eg_k_encode: 将 v 用 EG-k 编码后 push 到位流
 *
 * 位宽上界: v < 2048, k ∈ [0,14] → nbits ≤ 23,
 * 远低于 bitbuf_push 的上限 56, 防御性校验仅作兜底.
 *
 * 返回: 0 成功, -1 失败 (位宽异常或输出溢出) */
static inline int eg_k_encode(uint64_t *pbitbuf, int *pn_buf,
                               uint8_t *out, int *ppos, int max,
                               uint32_t v, int k)
{
    uint64_t x = (uint64_t)v + ((uint64_t)1 << k);
    int l     = (int)BIT_highbit32((uint32_t)x);
    int nbits = 2 * l - k + 1;

    if (nbits <= 0 || nbits > 56) return -1;

    return bitbuf_push(pbitbuf, pn_buf, out, ppos, max, x, nbits);
}

/* ============================================================
 * Level 数组 (动态 EG-k)
 * ============================================================ */

/* 五个 12 位计数器并行累计 floor(log2(v+2^k))。前 512 档覆盖 B<=15
 * 的所有规范输入。每列最多 9*256，不会进位到相邻列。 */
_Static_assert(DHC_LEVEL_MAX == 2048 && DHC_LEVEL_COUNT == 256 && DHC_EG_K_MAX >= 4,
               "recheck packed level costs");
#define LOG2_FLOOR(x) ((x)>=512?9:(x)>=256?8:(x)>=128?7:(x)>=64?6: \
                       (x)>=32?5:(x)>=16?4:(x)>=8?3:(x)>=4?2:(x)>=2)
#define COST(v,k) ((uint64_t)LOG2_FLOOR((v)+(1u<<(k))) << (12*(k)))
#define COST1(v) (COST(v,0) | COST(v,1) | COST(v,2) | COST(v,3) | COST(v,4))
#define COST4(v) COST1(v), COST1(v+1), COST1(v+2), COST1(v+3)
#define COST16(v) COST4(v), COST4(v+4), COST4(v+8), COST4(v+12)
#define COST64(v) COST16(v), COST16(v+16), COST16(v+32), COST16(v+48)
static const uint64_t level_cost[512] = {
    COST64(0), COST64(64), COST64(128), COST64(192),
    COST64(256), COST64(320), COST64(384), COST64(448)
};
#undef COST64
#undef COST16
#undef COST4
#undef COST1
#undef COST
#undef LOG2_FLOOR

/* dhc_encode_levels_to_stream: 编码 level[0..LEVEL_COUNT-1] 数组
 *
 * 输出格式:
 *   [1 字节 last_nz] [4 bit k] [n_syms 个 EG-k 码字] [位流尾部填零]
 *
 * 流程:
 *   1. 尾部截断: 找到最后一个非零 level (省掉尾部 0)
 *   2. 校验值域: level[i] < LEVEL_MAX
 *   3. 枚举 k=0..EG_K_MAX 选最优 (总位数最小)
 *   4. 写头 + 位流
 *
 * 返回: 0 成功 (字节数经 out_n_bytes 输出), -1 失败 */
static int dhc_encode_levels_to_stream(const uint16_t level[DHC_LEVEL_COUNT],
                                        uint8_t *out, int max,
                                        int *out_n_bytes)
{
    /* 1. 尾部截断 */
    int last_nz = DHC_LEVEL_COUNT - 1;
    while (last_nz > 0 && level[last_nz] == 0) last_nz--;
    if (last_nz == 0 && level[0] == 0) return -1;
    int n_syms = last_nz + 1;

    uint64_t sum = 0;
    unsigned high = 0;
    for (int i = 0; i < n_syms; ++i) {
        high |= level[i];
        sum += level_cost[level[i] & 511];
    }
    if (high >= DHC_LEVEL_MAX) return -1;
    int best_k = 0, best_bits = INT32_MAX;
    int k = 0;
    if (high < 512) {
        for (; k < 5; ++k, sum >>= 12) {
            int bits = 2 * (int)(sum & 4095) + n_syms * (1 - k);
            if (bits < best_bits) {
                best_bits = bits;
                best_k = k;
            }
        }
    }
    /* 扩展档位与更大的 k 走通用路径。代价相同时保留较小的 k。 */
    for (; k <= DHC_EG_K_MAX && n_syms * (k + 1) < best_bits; ++k) {
        int bits = 0;
        for (int i = 0; i < n_syms; ++i)
            bits += 2 * (int)BIT_highbit32(level[i] + (1u << k)) - k + 1;
        if (bits < best_bits) {
            best_bits = bits;
            best_k = k;
        }
    }
    k = best_k;

    /* 4. 写 header: last_nz (1 字节) */
    if (max < 1) return -1;
    out[0] = (uint8_t)last_nz;
    int pos = 1;

    /* 5. 初始化位流, 首先写 4 bit k (占 bitbuf 最高 4 位) */
    uint64_t bitbuf = ((uint64_t)k & 0xF) << 60;
    int      n_buf  = 4;

    /* 6. 用 EG-k 编码每个 level */
    for (int i = 0; i < n_syms; i++) {
        if (eg_k_encode(&bitbuf, &n_buf, out, &pos, max,
                         (uint32_t)level[i], k) < 0) return -1;
    }

    /* 7. Flush 尾部 */
    if (bitbuf_flush_tail(bitbuf, n_buf, out, &pos, max) < 0) return -1;

    *out_n_bytes = pos;
    return 0;
}

/* dhc_decode_levels_from_stream: 从位流恢复 level 数组
 *
 * 严格校验:
 *   - last_nz 必须 < LEVEL_COUNT
 *   - k 必须 ≤ EG_K_MAX
 *   - 每个 level < LEVEL_MAX
 *   - 尾部符号非零 (证明截断彻底, 防止编码方漏截)
 *
 * 返回: 0 成功, -1 失败 */
static int dhc_decode_levels_from_stream(const uint8_t *in, int n_bytes,
                                          uint16_t level[DHC_LEVEL_COUNT])
{
    if (n_bytes < 2) return -1;   /* 至少 1 字节 last_nz + 4 bit k */

    /* 1. 读 last_nz */
    int last_nz = in[0];
    if (last_nz >= DHC_LEVEL_COUNT) return -1;
    int n_syms  = last_nz + 1;
    int pos     = 1;

    /* 2. 初始化位流并读 k */
    uint64_t bitbuf = 0;
    int      n_buf  = 0;
    bitbuf_refill(&bitbuf, &n_buf, in, &pos, n_bytes);
    if (n_buf < 4) return -1;

    int k = (int)(bitbuf >> 60);
    bitbuf <<= 4;
    n_buf   -= 4;

    if (k > DHC_EG_K_MAX) return -1;

    /* k <= 11 时，x = v + 2^k < 4096，码字至多 23 位。
     * k > 11 时前导零数为 0，码字仅 k + 1 位。一次补 32 位足够。
     * 取出整个码字时，前导零不影响 x 的数值。 */
    _Static_assert(DHC_LEVEL_MAX <= 2048 && DHC_EG_K_MAX <= 14,
                   "recheck Exp-Golomb length bound");
    for (int i = 0; i < n_syms; ++i) {
        if (n_buf < 32) {
            if (n_bytes - pos >= 4) {
                bitbuf |= (uint64_t)MEM_readBE32(in + pos) << (32 - n_buf);
                n_buf += 32;
                pos += 4;
            } else {
                bitbuf_refill(&bitbuf, &n_buf, in, &pos, n_bytes);
            }
        }
        const int zeros = (int)ZSTD_countLeadingZeros64(bitbuf | 1ULL);
        const int bits = 2 * zeros + k + 1;
        if (bits > 23 || bits > n_buf) return -1;
        const uint32_t v = (uint32_t)(bitbuf >> (64 - bits)) - (1u << k);
        if (v >= DHC_LEVEL_MAX) return -1;
        bitbuf <<= bits;
        n_buf -= bits;
        level[i] = (uint16_t)v;
    }

    /* 末字节只能有不足 8 位的零填充，禁止额外的完整字节。 */
    if (pos != n_bytes || n_buf >= 8 || bitbuf != 0) return -1;

    /* 4. 尾部符号填 0 */
    for (int i = n_syms; i < DHC_LEVEL_COUNT; i++) level[i] = 0;

    /* 一致性: 尾部符号本身必须非零 (否则截断不彻底) */
    if (level[last_nz] == 0) return -1;

    return 0;
}

/* -------------------- 频率表段 -------------------- */

/* dhc_blk_write_freq: 序列化量化频率表 (level 数组) 到 dst
 *
 * 本段不含任何长度前缀, 长度由调用方 (外部容器) 自行记录.
 *
 * 返回: 写入字节数 (>0), 失败返回 -1 */
int dhc_blk_write_freq(const uint16_t *enc_freq_bytes,
                        uint8_t *dst, int dst_cap)
{
    if (!enc_freq_bytes || !dst || dst_cap < 0) return -1;

    int freq_len = 0;
    if (dhc_encode_levels_to_stream(enc_freq_bytes, dst, dst_cap,
                                     &freq_len) < 0) {
        return -1;
    }
    if (freq_len <= 0 || freq_len > DHC_ENC_FREQ_MAX_BYTES) return -1;
    return freq_len;
}

/* dhc_blk_parse_freq: 从 src 解析频率表, 段长 src_size 由外部传入
 *
 * 返回: 0 成功, -1 失败 */
int dhc_blk_parse_freq(const uint8_t *src, int src_size,
                        uint16_t *enc_freq_bytes)
{
    if (!src || !enc_freq_bytes) return -1;
    if (src_size <= 0 || src_size > DHC_ENC_FREQ_MAX_BYTES) return -1;
    if (dhc_decode_levels_from_stream(src, src_size, enc_freq_bytes) < 0) return -1;
    return 0;
}
