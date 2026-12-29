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
#include "dhc_util.h"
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
                                   const uint16_t enc_freq_bytes[256])
{
    if (!dst || !enc_freq_bytes || dst_cap < 0) return -1;

    int off = 0;

    /* 1. Prefix */
    int hdr_pfx = dhc_blk_write_prefix(dst, dst_cap, DHC_BTYPE_MULTI, n_bytes);
    if (hdr_pfx < 0) {
        DHC_ERR("[write_ans_head] prefix failed: dst_cap=%d n_bytes=%u",
                dst_cap, n_bytes);
        return -1;
    }
    off += hdr_pfx;

    /* 2. freq 段: 写到 varint 预留位之后 */
    const int VARINT_MAX = 3;
    if (dst_cap - off < VARINT_MAX) {
        DHC_ERR("[write_ans_head] no space for varint reserve");
        return -1;
    }
    int freq_len = dhc_blk_write_freq(enc_freq_bytes,
                                       dst + off + VARINT_MAX,
                                       dst_cap - off - VARINT_MAX);
    if (freq_len < 0) return -1;

    int freq_len_size = dhc_write_varlen_u16(dst + off, dst_cap - off,
                                              (uint16_t)freq_len);
    if (freq_len_size < 0) {
        DHC_ERR("[write_ans_head] write_varlen failed");
        return -1;
    }
    /* ★ varint 契约: 只允许 1 或 3 字节 */
    if (freq_len_size != 1 && freq_len_size != 3) {
        DHC_ERR("[write_ans_head] unexpected varlen size=%d", freq_len_size);
        return -1;
    }
    if (freq_len_size < VARINT_MAX) {
        memmove(dst + off + freq_len_size,
                dst + off + VARINT_MAX,
                freq_len);
    }
    return off + freq_len_size + freq_len;
}


int dhc_compress_block(DhcCtx *ctx,
                   const uint8_t *src, int src_size,
                   uint8_t *dst, int dst_cap)
{
    if (!ctx || !dst || dst_cap < 0 || src_size < 0 || src_size > INT_MAX - 5 ||
        (src_size && (!src || !ctx->dhc_cache)) ||
        ctx->B < DHC_B_MIN || ctx->B > DHC_B_MAX) return -1;
    DhcArena ar = ctx->ar;
    int B = ctx->B;

    /* 空块 → RAW */
    if (src_size == 0) {
        int r = dhc_blk_write_raw(dst, dst_cap, src, 0);
        if (r < 0) {
            DHC_ERR("[dhc_compress_block] empty block write_raw failed: dst_cap=%d\n",
                    dst_cap);
        }
        return r;
    }

    /* 1. Normalize + RLE 检测 */
    DHC_PROFILE_TIME(tA);
    DhcCoreResult r = {0};
    dhc_normalize_freq_quantized(src, ctx->dhc_cache, B, src_size, r.enc_freq_bytes);

    int n_present = 0;
    for (int i = 0; i < 256; i++) {
        if (r.enc_freq_bytes[i] > 0) {
            if (++n_present > 1) break;
        }
    }
    if (n_present == 1) {
        DHC_PROFILE_ADD(enc_normalize, dhc_now_sec() - tA);
        int rle_sym = (int)src[0];
        int rr = dhc_blk_write_rle(dst, dst_cap, rle_sym, (uint32_t)src_size);
        if (rr < 0) {
            DHC_ERR("[dhc_compress_block] RLE write failed: "
                            "src_size=%d dst_cap=%d rle_sym=%d\n",
                    src_size, dst_cap, rle_sym);
        }
        return rr;
    }
    DHC_PROFILE_ADD(enc_normalize, dhc_now_sec() - tA);

    /* 2. 先写块头 (prefix + freq), 确定流段起始偏移.
     *    prefix 只依赖 n_bytes, freq 已由 normalize 产出,
     *    因此编码前即可落盘, payload 得以直接写入最终位置. */
    int hdr_len = dhc_blk_write_ans_head(dst, dst_cap,
                                          (uint32_t)src_size,
                                          r.enc_freq_bytes);
    if (hdr_len < 0) {
        DHC_ERR("[dhc_compress_block] write_ans_head failed: "
                        "src_size=%d dst_cap=%d\n", src_size, dst_cap);
        goto raw_fallback;
    }

    /* 3. ANS 编码直接写入 dst + hdr_len, 尾部预留 trailer 空间 */
    int stream_cap = dst_cap - hdr_len - DHC_STREAM_SIZES_MAX_BYTES;
    if (stream_cap < 0) goto raw_fallback;

    int total_written = dhc_encode_ans_block(ar, src, src_size, ctx,
                                             r.enc_freq_bytes,
                                             dst + hdr_len, stream_cap,
                                             &r);
    if (total_written < 0) {
        DHC_ERR("[dhc_compress_block] dhc_encode_ans_block failed: "
                        "src_size=%d B=%d stream_cap=%d\n",
                src_size, B, stream_cap);
        goto raw_fallback;
    }

    /* 4. 原地追加 sizes trailer */
    int ss_bytes = dhc_blk_encode_stream_sizes(
            r.stream_sizes,
            dst + hdr_len + total_written,
            dst_cap - hdr_len - total_written);
    if (ss_bytes < 0) {
        DHC_ERR("[dhc_compress_block] encode_stream_sizes failed\n");
        goto raw_fallback;
    }
    int ans_total = hdr_len + total_written + ss_bytes;

    if (ans_total <= src_size) return ans_total;

    /* 5. RAW 决策 (精确对比, 不变) */
    if (ans_total < src_size + 5) {
        uint8_t tmp_prefix[8];
        int raw_prefix = dhc_blk_write_prefix(tmp_prefix, sizeof(tmp_prefix),
                                            DHC_BTYPE_RAW, (uint32_t)src_size);
        if (raw_prefix < 0 || raw_prefix > 5) {
            DHC_ERR("[dhc_compress_block] compute raw_prefix failed: "
                            "src_size=%d\n", src_size);
            return -1;
        }
        if (ans_total < src_size + raw_prefix) return ans_total;
    }

raw_fallback:
    {
        int rraw = dhc_blk_write_raw(dst, dst_cap, src, src_size);
        if (rraw < 0) {
            DHC_ERR("[dhc_compress_block] RAW write failed: "
                            "src_size=%d dst_cap=%d\n", src_size, dst_cap);
        }
        return rraw;
    }
}
