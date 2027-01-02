/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_compress.h
 * @brief 内部块编码器，负责在 RAW、RLE、四流 ANS 之间选择。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_COMPRESS_H
#define DHC_COMPRESS_H

#include "dhc_common.h"
#include "dhc_prepared.h"

/**
 * @param[in,out] ctx 已初始化模板、精度和临时工作区。返回时 all_subs 为空，
 *            仅 MULTI 成功时保留 n_subs。
 * @param[in] src 原始块，与 dst 不重叠。
 * @param[in] src_size 原始长度，单位为字节。
 * @param[out] dst 完整块，含前缀及可能的频率表和流尾部。
 * @param[in] dst_cap 输出容量。与文件编码器一致时预留 src_size + DHC_BLK_HDR_MAX_SIZE。
 *            较小的缓冲区可能触发串行编码。
 * @return 写入字节数，失败返回 -1。
 */
int dhc_compress_block(DhcCtx *ctx, const uint8_t *src, int src_size,
                       uint8_t *dst, int dst_cap);

/* 仅写四条码流和实际长度的尾部，省略前缀与频率段。
 * levels 和 prepared 必须且只能传一项。复用表的精度须与 ctx 一致。 */
int dhc_encode_payload(DhcCtx *ctx, const uint8_t *src, int src_size,
                       const uint16_t levels[256], const DhcCTable *prepared,
                       uint8_t *dst, int capacity);

/* counts 和 prepared 至多传一项。两者均为 NULL 时在块内统计。
 * 复用表的精度须与 ctx 一致。上层检查计数总量和符号覆盖。 */
int dhc_compress_with_model(DhcCtx *ctx, const uint8_t *src, int src_size,
                            uint8_t *dst, int dst_cap, const uint32_t counts[256],
                            const DhcCTable *prepared);

#endif /* DHC_COMPRESS_H */
