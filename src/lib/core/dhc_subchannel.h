/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_subchannel.h
 * @brief 量化频率与子信道分解。档位为 uint16_t，0 表示符号未出现。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 编解码双方必须使用相同的 DHC_QDENS_LOG2。每个 MULTI 块的还原频率
 * 之和为 2^B。DhcTables 由调用方持有，建好后按只读方式复用。
 */
#ifndef DHC_SUBCHANNEL_H
#define DHC_SUBCHANNEL_H

#include "dhc_common.h"

/** 单个符号在编码状态表中的偏移和输出位数的定点修正量。 */
typedef struct {
    int32_t deltaFindState;
    uint32_t deltaNbBits;
} DhcSymbolTransform;

/** 含最坏对齐开销。实际分配与容量计算共用同一份布局。 */
size_t dhc_table_workspace(int B);
/** 在调用方提供的存储中预计算精度不超过 B 的模板。返回值借用该存储，
 * 建好后按只读方式复用。精度无效或空间不足时返回 NULL。 */
const DhcTables *dhc_tables_create(DhcWorkspace storage, int B);
/** 模板对象及其紧随的两张表实际占用的字节数，不含前置对齐。 */
size_t dhc_tables_bytes(const DhcTables *T);
/** 由独立 MULTI 块的档位恢复精度，模板不足时返回 DHC_RESOURCE_ERROR。 */
DhcStatus dhc_precision_from_levels(const DhcTables *T, const uint16_t levels[256], int *B);

/**
 * 统计 block 的 n_bytes 个字节并归一化到 B 位精度。
 * 要求 n_bytes > 0，T 已初始化。enc_bytes 接收每个符号的量化档位。
 */
void dhc_normalize_freq_quantized(const uint8_t *block, const DhcTables *T,
                                   int B, int n_bytes, uint16_t enc_bytes[256]);

/* 调用方已核对直方图总量、精度及输入范围。 */
void dhc_count_raw(const uint8_t *block, int n_bytes, uint32_t raw[256]);
void dhc_normalize_counts(const uint32_t raw[256], const DhcTables *T, int B,
                          int n_bytes, uint16_t levels[256]);

/**
 * 根据 256 个档位填充 all_subs（容量至少 dhc_sub_limit(B)）。
 * 所有子信道均参与构树，高频符号可按块拆成比缓存模板更多的子信道。
 * transforms 非空时填充 256 项编码变换表，解码时传 NULL。
 * 返回子信道总数，非法档位、频率和不匹配或空间不足时返回 -1。
 */
int dhc_build_subs(const uint16_t enc_bytes[256], const DhcTables *T, int B,
                   Sub *all_subs, DhcSymbolTransform *transforms);

#endif /* DHC_SUBCHANNEL_H */
