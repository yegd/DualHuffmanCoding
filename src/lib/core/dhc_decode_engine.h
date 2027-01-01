/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_decode_engine.h
 * @brief 由不等深状态前缀生成多符号解码表，再交错执行四条独立码流。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_DECODE_ENGINE_H
#define DHC_DECODE_ENGINE_H

#include <stdint.h>
#include "dhc_block_format.h"   /* for DhcAnsBlkHeader */
#include "dhc_common.h"
#include "dhc_arena.h"

/* 临时空间上界，含最坏对齐填充，不含文件级量化表及 I/O 缓冲。 */
size_t dhc_decode_scratch(int B);

/* 解析器已校验各路长度。先拓宽再求和，供两种建表策略估计偏斜。 */
static inline uint64_t dhc_payload_bytes(const DhcAnsBlkHeader *h)
{
    return (uint64_t)h->stream_sizes[0] + h->stream_sizes[1]
         + h->stream_sizes[2] + h->stream_sizes[3];
}

/* 页模式只影响查表策略。少量子信道或很短的码流适合多符号前瞻。
 * 以四路码流的平均位数估计偏斜，省去再扫一遍档位的开销。
 * ARM64 的单符号表项只有 4 字节，实测前瞻收益分界较低。 */
static inline int dhc_use_page_table(const DhcAnsBlkHeader *h, int B, int n_subs)
{
    if (B != 10 || h->n_bytes < 64 || h->n_bytes > 4096 || n_subs < 24) return 0;
    const uint64_t payload = dhc_payload_bytes(h);
#if defined(__aarch64__) || defined(_M_ARM64)
    return payload * 16 >= h->n_bytes * 3;  /* 至少 1.5 bit/byte */
#else
    return payload * 4 >= h->n_bytes;       /* 至少 2 bit/byte */
#endif
}

/**
 * @brief 解压一个 MULTI 块。同一条流的一次查表可输出 0 至 4 个字节。
 * @param[in] h 已解析的块头，包含各段码流地址和长度信息。
 * @param[in] ctx 由 dhc_build_model 重建的子信道及状态前缀。
 * @param[in] B 与 ctx->B 一致的状态位宽。
 * @param[out] dst 输出缓冲区，容量至少为 h->n_bytes，与码流不重叠。
 * @param[in,out] ar 用于主表、二级表和临时副本的工作区，调用后可回收。
 * @return 成功返回 h->n_bytes，建表或解码失败返回 -1。
 */
int dhc_decode_ans_block(const DhcAnsBlkHeader *h,
                         const DhcCtx          *ctx,
                         int                    B,
                         uint8_t               *dst,
                         DhcArena              *ar);

#ifdef DHC_COUNT_LOOKUPS
#include "dhc_platform.h"
/** 下标为实际输出字节数。仅用于独立计数构建，不属于公共 API。 */
extern DHC_THREAD_LOCAL uint64_t dhc_lookup_histogram[5];
#endif

#endif /* DHC_DECODE_ENGINE_H */
