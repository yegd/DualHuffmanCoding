/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_encode_engine.h
 * @brief ANS 块编码引擎。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 内部块编码入口 dhc_encode_ans_block 使用与解码器一致的状态树。
 *   输入量化频率表 + 原始数据, 输出编码后的 payload 码流。
 * 编码专用上下文 (DhcEncCtx)、建表与 4 流编码实现
 * 全部隐藏在 dhc_encode_engine.c 内部。
 */

#ifndef DHC_ENCODE_ENGINE_H
#define DHC_ENCODE_ENGINE_H

#include <stdint.h>
#include "dhc_common.h"
#include "dhc_block_format.h"     /* DhcCoreResult */

/* 文件层按 src_size + DHC_BLK_HDR_MAX_SIZE 提供输出。这里返回该条件下
 * 的临时空间上界，含最坏对齐填充，不含文件级量化表及 I/O 缓冲。 */
size_t dhc_encode_scratch(int B, uint32_t src_size);

/**
 * @brief 在同一棵状态树上建立编码表，逆向编码四个连续的输入段。
 * @param[in] ar 临时工作区副本。返回时不改变外层分配游标。
 * @param[in] src 原始块，与输出缓冲区不重叠。
 * @param[in] src_size 输入长度，单位为字节。
 * @param[in,out] ctx 已设置 B 和量化表，all_subs 只在这次调用内有效。
 * @param[in] enc_freq_bytes 由归一化生成的 256 个频率档位。
 * @param[out] payload 顺序拼接的码流，不含块头、频率表或流长尾部。
 * @param[in] payload_cap 可写容量，单位为字节。
 * @param[out] r 成功时填入各段的 stream_sizes。
 * @return 写入 payload 的总字节数，建表、编码或空间检查失败返回 -1。
 */
int dhc_encode_ans_block(DhcArena ar,
                         const uint8_t *src, int src_size, DhcCtx* ctx,
                         const uint16_t *enc_freq_bytes,
                         uint8_t *payload, int payload_cap,
                         DhcCoreResult *r);

#endif /* DHC_ENCODE_ENGINE_H */
