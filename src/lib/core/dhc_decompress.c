/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_decompress.c
 * @brief 单块解码，文件级校验在 dhc_stream.c 中进行。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include <limits.h>
#include "dhc_decompress.h"
#include "dhc_decode_engine.h"
#include "dhc_model.h"
#include "dhc_profile.h"
#include "dhc_util.h"

static inline int dhc_read_varlen_u16(const uint8_t *src, int src_size,
                                        uint16_t *out)
{
    if (src_size < 1) return -1;
    if (src[0] != 0xFF) {
        *out = src[0];
        return 1;
    }
    if (src_size < 3) return -1;
    *out = (uint16_t)src[1] | ((uint16_t)src[2] << 8);
    return *out >= 255 ? 3 : -1;
}

static int dhc_blk_parse_ans_header(const uint8_t *src, int src_size,
                              uint32_t n_bytes, int prefix_size,
                              DhcAnsBlkHeader *h)
{
    /* NULL 检查 */
    if (!src || !h || src_size < 0 || prefix_size < 0) return -1;
    if (prefix_size > src_size) return -1;

    int off = prefix_size;

    /* 1. freq_len varint */
    uint16_t freq_len;
    int freq_len_size = dhc_read_varlen_u16(src + off, src_size - off, &freq_len);
    if (freq_len_size < 0) {
        DHC_ERR("[parse_ans_header] read_varlen failed: remain=%d",
                src_size - off);
        return -1;
    }
    off += freq_len_size;

    if (src_size - off < (int)freq_len) {
        DHC_ERR("[parse_ans_header] freq data short: remain=%d need=%u",
                src_size - off, freq_len);
        return -1;
    }

    /* 2. freq 段 (段长合法性由 parse_freq 内部校验) */
    if (dhc_blk_parse_freq(src + off, (int)freq_len, h->enc_freq_bytes) < 0)
        return -1;
    off += freq_len;

    /* 3. 字节流段: 剩余全部字节 */
    return dhc_blk_parse_ans_stream(src + off, src_size - off, n_bytes, h);
}


static int decompress_ans_block(DhcCtx *ctx, const uint8_t *src, int src_size,
                                uint8_t *dst, uint32_t size, int prefix_size)
{
    DhcAnsBlkHeader header;
    if (dhc_blk_parse_ans_header(src, src_size, size, prefix_size, &header) < 0)
        return -1;

    DHC_PROFILE_TIME(start);
    DhcArena ar = ctx->ar;
    ctx->all_subs = dhc_arena_alloc_aligned(&ar, sizeof(Sub) * dhc_sub_limit(ctx->B), sizeof(Sub));
    if (!ctx->all_subs || dhc_build_model(ar, header.enc_freq_bytes, ctx, NULL) < 0)
        return -1;
    DHC_PROFILE_ADD(dec_build_dhc, dhc_now_sec() - start);
    return dhc_decode_ans_block(&header, ctx, ctx->B, dst, &ar);
}

int dhc_decompress_block(DhcCtx *ctx, const uint8_t *src, uint32_t src_size,
                         uint8_t *dst, uint32_t dst_cap)
{
    int type;
    uint32_t size;
    int prefix = dhc_blk_read_prefix(src, src_size, &type, &size);
    if (!dst || prefix < 0 || size > dst_cap || size > INT_MAX) return -1;

    switch (type) {
        case DHC_BTYPE_RAW:
            return dhc_blk_read_raw(src, src_size, dst, size, (uint32_t)prefix);
        case DHC_BTYPE_RLE:
            return dhc_blk_read_rle(src, src_size, dst, size, (uint32_t)prefix);
        case DHC_BTYPE_MULTI:
            if (!ctx || !ctx->dhc_cache || ctx->B < DHC_B_MIN || ctx->B > DHC_B_MAX ||
                !size || size > INT_MAX - 3 || src_size > INT_MAX) return -1;
            return decompress_ans_block(ctx, src, (int)src_size, dst, size, prefix);
        default: /* 拒绝保留的块类型。 */
            return -1;
    }
}
