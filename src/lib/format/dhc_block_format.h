/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_block_format.h
 * @brief DHC 块级格式定义与编解码。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 定义块级别的所有数据结构和编解码函数, 包括:
 *   1. 块前缀 (btype + n_bytes)
 *   2. 频率表 (level 数组) 编解码 — 动态 EG-k
 *   3. 四流长度差的 ZigZag 编码与分档尾部
 *   4. RAW / RLE / MULTI 三种块类型的读写
 *
 * MULTI 顺序为前缀、频率表长度（1 或 3 字节）、频率表、四条流和流长尾部。
 *
 * 前缀格式 (首字节):
 *   [7:6] btype       块类型 (RAW/RLE/保留/MULTI)
 *   [5]   has_extra   低 5 位字段的含义选择
 *   [4:0] field       has_extra=0: sizelog (0..31)
 *                     has_extra=1: extra   (0..4, 扩展字节数)
 *
 * n_bytes 编码 (总长 1..5 字节, 覆盖全部 uint32 范围):
 *   n_bytes = 0   : has_extra=1, extra=0, 无扩展字节 (特殊标记)
 *   n_bytes = 2^k : has_extra=0, sizelog=k, 无扩展字节
 *   其他          : has_extra=1, extra=1..4,
 *                   后跟 extra 字节小端 n_bytes (最短表示)
 *
 * 规范性 (读端强制校验, 保证编码唯一):
 *   - extra 路径的 n_bytes 不得为 0 或 2 的幂 (应走短路径)
 *   - extra 必须最短, 即最高扩展字节非零
 */

#ifndef DHC_BLOCK_FORMAT_H
#define DHC_BLOCK_FORMAT_H

#include <stdint.h>

/* ==========================================================================
 * 常量
 * ========================================================================== */

/* 块类型 (2 bit, 存放在前缀 [7:6])
 *   - RAW    : 原文直存, 无熵编码
 *   - RLE    : 单字节重复, payload 只存重复符号
 *   - 保留   : 类型 2 不能写入，解码端必须拒绝
 *   - MULTI  : 4 流并行 ANS 编码 (需要 stream_sizes 段)
 */
#define DHC_BTYPE_RAW             0
#define DHC_BTYPE_RLE             1
#define DHC_BTYPE_RESERVED        2   /* 保留 */
#define DHC_BTYPE_MULTI           3

/* 流数量: MULTI 块固定切分为 4 条独立 ANS 流, 便于并行解码 */
#define DHC_NB_STREAMS            4

/* 最大尾部为 3 个 32 位差值和 1 字节标志。 */
#define DHC_STREAM_SIZES_MAX_BYTES 13

/* 允许的频率表长度上限。超过预算时编码器回退到 RAW。 */
#define DHC_ENC_FREQ_MAX_BYTES    256

/* level 数组的维度定义
 *   - LEVEL_COUNT:  一次编码的 level 数量上界 (数组下标)
 *   - LEVEL_MAX:    每个 level 的数值上界 (数值域)
 *   - LEVEL_BITS:   用于确定 EG-k 搜索范围的位宽
 *   - EG_K_MAX:     动态 EG-k 中 k 的上界
 */
#define DHC_LEVEL_COUNT           256
#define DHC_LEVEL_MAX             2048
#define DHC_LEVEL_BITS            15
#define DHC_EG_K_MAX              (DHC_LEVEL_BITS - 1)

/* 块头最大长度上限 (保守估算, 用于 buffer 分配)
 *   覆盖: 前缀首字节 1 + n_bytes 扩展最多 4 + 长度最多 3
 *   + freq 段最多 DHC_ENC_FREQ_MAX_BYTES + 流长尾部最多 13 */
#define DHC_BLK_HDR_MAX_SIZE      (1 + 4 + 3 + DHC_ENC_FREQ_MAX_BYTES + DHC_STREAM_SIZES_MAX_BYTES)

/* ==========================================================================
 * 类型定义
 * ========================================================================== */

/* ANS 块解析结果
 *
 * 字段语义:
 *   n_bytes             : 原始 (未压缩) 字节数, 用于解码输出缓冲边界校验
 *   enc_freq_bytes[]    : 解码后的 level 数组 (值域 [0, DHC_LEVEL_MAX)),
 *                         用于重建 ANS 解码器的频率表.
 *                         由 dhc_blk_parse_freq 在解析四条流之前填充
 *   payload             : ANS 编码数据起点 (指向 src 内部, 不拥有所有权)
 *   stream_sizes[]      : 4 条流各自的字节数
 */
typedef struct {
    uint32_t       n_bytes;
    uint16_t       enc_freq_bytes[DHC_LEVEL_COUNT];
    const uint8_t *payload;
    uint32_t       stream_sizes[DHC_NB_STREAMS];
} DhcAnsBlkHeader;

/* 由块压缩器填充频率表，编码引擎回填四条流各自的字节数。 */
typedef struct {
    uint16_t enc_freq_bytes[DHC_LEVEL_COUNT];
    uint32_t stream_sizes[DHC_NB_STREAMS];
} DhcCoreResult;

/* ==========================================================================
 * 块前缀编解码
 * ========================================================================== */

/* 编码前缀 (btype + n_bytes) 到 dst
 *
 * 参数:
 *   dst     : 输出缓冲, 至少需保证 5 字节可写空间
 *   dst_cap : dst 剩余容量, 不足则返回 -1
 *   btype   : 块类型 (DHC_BTYPE_RAW/RLE/MULTI)
 *   n_bytes : 原始字节数 (0 或任意 uint32)
 *
 * 返回: 写入字节数 (1..5), 失败返回 -1 */
int dhc_blk_write_prefix(uint8_t *dst, uint32_t dst_cap,
                          uint8_t btype, uint32_t n_bytes);

/* 解码前缀
 *
 * 参数:
 *   src          : 前缀起点
 *   src_size     : src 可读字节数
 *   out_btype    : 输出块类型 (0..3)
 *   out_n_bytes  : 输出原始字节数
 *
 * 返回: 读取字节数 (1..5), 失败返回 -1 */
int dhc_blk_read_prefix(const uint8_t *src, uint32_t src_size,
                         int *out_btype, uint32_t *out_n_bytes);

/* ==========================================================================
 * 块类型: RAW
 * ========================================================================== */

/* 写 RAW 块: [prefix][原文]
 *
 * 用途: 当熵编码收益不足以覆盖头部开销时, 直接透传原文
 *
 * 参数:
 *   dst      : 输出缓冲
 *   dst_cap  : 输出容量, 至少需 prefix + src_size
 *   src      : 原文数据
 *   src_size : 原文字节数
 *
 * 返回: 块总字节数 (prefix + src_size), 失败返回 -1 */
int dhc_blk_write_raw(uint8_t *dst, int dst_cap,
                       const uint8_t *src, int src_size);

/* 读 RAW 块 (prefix 已解, src 指向 prefix 起点, src_size 是块总大小)
 *
 * 参数:
 *   src         : 块起点 (含 prefix)
 *   src_size    : 块总字节数
 *   dst         : 解压输出缓冲
 *   dst_size    : dst 容量 (应 >= n_bytes)
 *   prefix_size : 已解出的前缀长度, 用于跳过头部定位原文
 *
 * 返回: 写入 dst 的字节数, 失败返回 -1 */
int dhc_blk_read_raw(const uint8_t *src, uint32_t src_size,
                      uint8_t *dst, uint32_t dst_size,
                      uint32_t prefix_size);

/* ==========================================================================
 * 块类型: RLE
 * ========================================================================== */

/* 写 RLE 块: [prefix][sym: 1 字节]
 *
 * 用途: 整块为同一字节重复时, 只需存一次符号即可
 *
 * 参数:
 *   dst     : 输出缓冲
 *   dst_cap : 输出容量, 至少需 prefix + 1
 *   rle_sym : 重复符号 (0..255)
 *   n_bytes : 重复次数 (写入前缀的 n_bytes 字段)
 *
 * 返回: 块总字节数, 失败返回 -1 */
int dhc_blk_write_rle(uint8_t *dst, int dst_cap,
                       int rle_sym, uint32_t n_bytes);

/* 读 RLE 块
 *
 * 参数:
 *   src         : 块起点 (含 prefix)
 *   src_size    : 块总字节数
 *   dst         : 输出缓冲, 将被填充 n_bytes 个 rle_sym
 *   dst_size    : dst 容量 (应 >= n_bytes)
 *   prefix_size : 已解出的前缀长度, 用于定位 rle_sym 字节
 *
 * 返回: 写入 dst 的字节数, 失败返回 -1 */
int dhc_blk_read_rle(const uint8_t *src, uint32_t src_size,
                      uint8_t *dst, uint32_t dst_size,
                      uint32_t prefix_size);

/* ==========================================================================
 * 分段封装: 频率表段 / 字节流段 (独立单元)
 * --------------------------------------------------------------------------
 * 块前缀后的变长整数给出频率表长度，流长信息从块尾逆向解析。
 * ========================================================================== */

/* 写频率表段: [enc_freq bytes]
 *
 * 参数:
 *   enc_freq_bytes : level 数组 (值域 [0, DHC_LEVEL_MAX))
 *   dst / dst_cap  : 输出缓冲及容量
 *
 * 返回: 写入字节数 (> 0, ≤ DHC_ENC_FREQ_MAX_BYTES), 失败返回 -1 */
int dhc_blk_write_freq(const uint16_t *enc_freq_bytes,
                        uint8_t *dst, int dst_cap);

/* 解析频率表段
 *
 * 参数:
 *   src / src_size : 段边界, src_size 由外部容器传入
 *   enc_freq_bytes : 输出 level 数组 (DHC_LEVEL_COUNT 个)
 *
 * 返回: 0 成功, -1 失败 */
int dhc_blk_parse_freq(const uint8_t *src, int src_size,
                        uint16_t *enc_freq_bytes);

/** 将四条流长度编码到最多 max 字节的 out，返回尾部字节数，失败返回 -1。 */
int dhc_blk_encode_stream_sizes(const uint32_t stream_sizes[4],
                                        uint8_t *out, int max);

/* 解析字节流段
 *
 * 只填充 h 的流视图部分 (n_bytes / stream_sizes / payload),
 * 不修改已解析的 enc_freq_bytes。
 *
 * 参数:
 *   src / src_size : 段边界, src_size 由外部容器传入
 *   n_bytes        : 原始字节数, 由外部容器传入
 *   h              : 输出流视图
 *
 * 返回: 0 成功, -1 失败 */
int dhc_blk_parse_ans_stream(const uint8_t *src, int src_size,
                              uint32_t n_bytes,
                              DhcAnsBlkHeader *h);

#endif /* DHC_BLOCK_FORMAT_H */
