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

/**
 * @param[in,out] ctx 已初始化的表、精度和临时工作区，调用后可复用。
 * @param[in] src 原始块，与 dst 不重叠。
 * @param[in] src_size 原始长度，单位为字节。
 * @param[out] dst 完整块，含前缀及可能的频率表和流尾部。
 * @param[in] dst_cap 输出容量，单位为字节。
 * @return 写入字节数，失败返回 -1。
 */
int dhc_compress_block(DhcCtx *ctx, const uint8_t *src, int src_size,
                       uint8_t *dst, int dst_cap);

#endif /* DHC_COMPRESS_H */
