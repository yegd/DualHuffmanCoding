/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_decompress.h
 * @brief 内部块解码器，解析 RAW、RLE 或 MULTI 块并检查输出边界。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_DECOMPRESS_H
#define DHC_DECOMPRESS_H

#include "dhc_common.h"
#include "dhc_block_format.h"

/* 解析一次，档位与码流分别交给模型和解码引擎。 */
int dhc_blk_parse_ans_header(const uint8_t *src, int src_size,
                             uint32_t n_bytes, int prefix_size,
                             uint16_t levels[256], DhcAnsBlkHeader *h);

/* 调用方已检查输出长度、模板和 B，负责清理本块模型。 */
int dhc_decode_multi(DhcCtx *ctx, const uint16_t levels[256],
                     const DhcAnsBlkHeader *streams, uint8_t *dst);

/**
 * @param[in,out] ctx 根据文件头初始化的模板、精度和临时工作区。
 *            仅 MULTI 成功时保留 n_subs。返回后 all_subs 为空。
 * @param[in] src 含前缀的单个压缩块，与 dst 不重叠。
 * @param[in] src_size 文件头中记录的该块字节数。
 * @param[out] dst 还原数据。
 * @param[in] dst_cap 输出容量，单位为字节。
 * @return 解出的字节数，非法块、容量不足或建表失败返回 -1。
 */
int dhc_decompress_block(DhcCtx *ctx, const uint8_t *src, uint32_t src_size,
                         uint8_t *dst, uint32_t dst_cap);

#endif /* DHC_DECOMPRESS_H */
