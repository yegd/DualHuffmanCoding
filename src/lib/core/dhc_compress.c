/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_compress.c
 * @brief 单块编码，按实际写入长度选择 ANS 或 RAW，单一符号直接用 RLE。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include "dhc_compress.h"
#include "dhc_encode_engine.h"
#include "dhc_subchannel.h"
#include "dhc_profile.h"
#include <string.h>
#include <limits.h>

/* 写入 varlen_u16
 *   返回写入字节数 (1 或 3), 缓冲不足返回 -1 */
static inline int dhc_write_varlen_u16(uint8_t *dst, int dst_cap, uint16_t v)
{
    if (dst_cap < 3) return -1;
    if (v < 255) {
        dst[0] = (uint8_t)v;
        return 1;
    }
    dst[0] = 0xFF;
    dst[1] = (uint8_t)(v & 0xFF);
    dst[2] = (uint8_t)(v >> 8);
    return 3;
}

/* dhc_blk_write_ans_head: 写 [prefix][freq_len varint][freq 段]
 *
 * 调用方 dhc_compress_block 在返回的偏移处写入四条码流，
 * 并在其尾部追加 stream_sizes trailer。
 *
 * freq 段先写到 varint 预留位 (3 字节) 之后, 若实际 varint 只占
 * 1 字节, memmove 前移填补 gap。
 *
 * 返回: 头部总字节数 (prefix + varint + freq), 失败返回 -1 */
static int dhc_blk_write_ans_head(uint8_t *dst, int dst_cap,
                                   uint32_t n_bytes,
                                   const uint16_t enc_freq_bytes[256],
                                   const DhcCTable *prepared)
{
    if (!dst || (!prepared && !enc_freq_bytes) || dst_cap < 0) return -1;

    int off = 0;

    /* 1. Prefix */
    int hdr_pfx = dhc_blk_write_prefix(dst, dst_cap, DHC_BTYPE_MULTI, n_bytes);
    if (hdr_pfx < 0) return -1;
    off += hdr_pfx;

    if (prepared) {
        int len = prepared->freq_size;
        int bytes = dhc_write_varlen_u16(dst + off, dst_cap - off, (uint16_t)len);
        if (bytes < 0 || len > dst_cap - off - bytes) return -1;
        memcpy(dst + off + bytes, prepared->freq, (size_t)len);
        return off + bytes + len;
    }

    /* 2. freq 段: 写到 varint 预留位之后 */
    const int VARINT_MAX = 3;
    if (dst_cap - off < VARINT_MAX) return -1;
    int freq_len = dhc_blk_write_freq(enc_freq_bytes,
                                       dst + off + VARINT_MAX,
                                       dst_cap - off - VARINT_MAX);
    if (freq_len < 0) return -1;

    int freq_len_size = dhc_write_varlen_u16(dst + off, dst_cap - off,
                                              (uint16_t)freq_len);
    /* 长度字段只允许 1 或 3 字节。 */
    if (freq_len_size != 1 && freq_len_size != 3) return -1;
    if (freq_len_size < VARINT_MAX) {
        memmove(dst + off + freq_len_size,
                dst + off + VARINT_MAX,
                freq_len);
    }
    return off + freq_len_size + freq_len;
}


int dhc_encode_payload(DhcCtx *ctx, const uint8_t *src, int src_size,
                       const uint16_t levels[256], const DhcCTable *prepared,
                       uint8_t *dst, int capacity)
{
    /* 先写码流，按实际尾部长度检查剩余容量。 */
    uint32_t sizes[DHC_NB_STREAMS];
    int streams = dhc_encode_ans_block(ctx, src, src_size, levels, prepared,
                                       dst, capacity, sizes);
    if (streams < 0) return -1;
    int trailer = dhc_blk_encode_stream_sizes(sizes, dst + streams, capacity - streams);
    return trailer < 0 ? -1 : streams + trailer;
}

int dhc_compress_with_model(DhcCtx *ctx, const uint8_t *src, int src_size,
                            uint8_t *dst, int dst_cap, const uint32_t counts[256],
                            const DhcCTable *prepared)
{
    if (!ctx) return -1;
    dhc_reset_block_model(ctx);
    if (prepared && (counts || prepared->B != ctx->B)) return -1;
    if (!dst || dst_cap < 0 || src_size < 0 || src_size > INT_MAX - 5 ||
        (src_size && (!src || (!prepared && !ctx->dhc_cache))) ||
        ctx->B < DHC_B_MIN || ctx->B > DHC_B_MAX) return -1;
    const int B = ctx->B;
    if (src_size && !prepared && !ctx->dhc_cache->n_levels_at_B[B]) return -1;

    /* 空块 → RAW */
    if (src_size == 0) return dhc_blk_write_raw(dst, dst_cap, src, 0);

    uint16_t levels[DHC_LEVEL_COUNT];
    if (!prepared) {
        DHC_PROFILE_TIME(tA);
        if (counts)
            dhc_normalize_counts(counts, ctx->dhc_cache, B, src_size, levels);
        else
            dhc_normalize_freq_quantized(src, ctx->dhc_cache, B, src_size, levels);
        int n_present = 0;
        for (int i = 0; i < DHC_LEVEL_COUNT; ++i)
            if (levels[i] && ++n_present > 1) break;
        DHC_PROFILE_ADD(enc_normalize, dhc_now_sec() - tA);
        if (n_present == 1)
            return dhc_blk_write_rle(dst, dst_cap, src[0], (uint32_t)src_size);
    }

    /* 频率段由本块量化产生或从复用表复制，码流直接写入最终位置。 */
    int hdr_len = dhc_blk_write_ans_head(dst, dst_cap, (uint32_t)src_size,
                                          prepared ? NULL : levels, prepared);
    if (hdr_len < 0) goto raw_fallback;

    int payload = dhc_encode_payload(ctx, src, src_size, prepared ? NULL : levels,
                                     prepared, dst + hdr_len, dst_cap - hdr_len);
    if (payload < 0) goto raw_fallback;
    int ans_total = hdr_len + payload;

    if (ans_total <= src_size) return ans_total;

    /* RAW 决策 (精确对比, 不变) */
    if (ans_total < src_size + 5) {
        uint8_t tmp_prefix[8];
        int raw_prefix = dhc_blk_write_prefix(tmp_prefix, sizeof(tmp_prefix),
                                            DHC_BTYPE_RAW, (uint32_t)src_size);
        if (raw_prefix < 0 || raw_prefix > 5) {
            dhc_reset_block_model(ctx);
            return -1;
        }
        if (ans_total < src_size + raw_prefix) return ans_total;
    }

raw_fallback:
    dhc_reset_block_model(ctx);
    return dhc_blk_write_raw(dst, dst_cap, src, src_size);
}

int dhc_compress_block(DhcCtx *ctx, const uint8_t *src, int src_size,
                       uint8_t *dst, int dst_cap)
{
    return dhc_compress_with_model(ctx, src, src_size, dst, dst_cap, NULL, NULL);
}
