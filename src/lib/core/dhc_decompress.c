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

int dhc_blk_parse_ans_header(const uint8_t *src, int src_size,
                             uint32_t n_bytes, int prefix_size,
                             uint16_t levels[256], DhcAnsBlkHeader *h)
{
    /* NULL 检查 */
    if (!src || !h || src_size < 0 || prefix_size < 0) return -1;
    if (prefix_size > src_size) return -1;

    int off = prefix_size;

    /* 1. freq_len varint */
    uint16_t freq_len;
    int freq_len_size = dhc_read_varlen_u16(src + off, src_size - off, &freq_len);
    if (freq_len_size < 0) return -1;
    off += freq_len_size;

    if (src_size - off < (int)freq_len) return -1;

    /* 2. freq 段 (段长合法性由 parse_freq 内部校验) */
    if (dhc_blk_parse_freq(src + off, (int)freq_len, levels) < 0)
        return -1;
    off += freq_len;

    /* 3. 字节流段: 剩余全部字节 */
    return dhc_blk_parse_ans_stream(src + off, src_size - off, n_bytes, h);
}

int dhc_decode_multi(DhcCtx *ctx, const uint16_t levels[256],
                     const DhcAnsBlkHeader *streams, uint8_t *dst)
{
    DHC_PROFILE_TIME(start);
    /* 子信道跨阶段存活，构树和解码表依次使用其后的同一段空间。 */
    DhcWorkspace scratch;
    ctx->all_subs = dhc_workspace_split(ctx->scratch, sizeof(Sub) * dhc_sub_limit(ctx->B),
                                         sizeof(Sub), &scratch);
    if (!ctx->all_subs || dhc_build_model(scratch, levels, ctx, NULL) < 0)
        return -1;
    DHC_PROFILE_ADD(dec_build_dhc, dhc_now_sec() - start);
    return dhc_decode_ans_block(streams, ctx, dst, scratch);
}

int dhc_decompress_block(DhcCtx *ctx, const uint8_t *src, uint32_t src_size,
                         uint8_t *dst, uint32_t dst_cap)
{
    if (ctx) dhc_reset_block_model(ctx);
    int type;
    uint32_t size;
    int prefix = dhc_blk_read_prefix(src, src_size, &type, &size);
    if (!dst || prefix < 0 || size > dst_cap || size > INT_MAX) return -1;

    switch (type) {
        case DHC_BTYPE_RAW:
            return dhc_blk_read_raw(src, src_size, dst, size, (uint32_t)prefix);
        case DHC_BTYPE_RLE:
            return dhc_blk_read_rle(src, src_size, dst, size, (uint32_t)prefix);
        case DHC_BTYPE_MULTI: {
            if (!ctx || !ctx->dhc_cache || ctx->B < DHC_B_MIN || ctx->B > DHC_B_MAX ||
                !size || size > INT_MAX - 3 || src_size > INT_MAX) return -1;
            uint16_t levels[256];
            DhcAnsBlkHeader streams;
            if (dhc_blk_parse_ans_header(src, (int)src_size, size, prefix, levels, &streams) < 0)
                return -1;
            int written = dhc_decode_multi(ctx, levels, &streams, dst);
            ctx->all_subs = NULL;
            if (written < 0) ctx->n_subs = 0;
            return written;
        }
        default: /* 拒绝保留的块类型。 */
            return -1;
    }
}
