/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_model.h
 * @brief 编码和解码共享的块模型，统一子信道顺序和码字分配。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_MODEL_H
#define DHC_MODEL_H

#include "dhc_subchannel.h"

/**
 * @brief 根据量化档位重建子信道并分配前缀。
 * @param[in] scratch 借用的构树临时区，返回后可复用。
 * @param[in] levels 每个符号对应的档位，0 表示未出现。
 * @param[in,out] ctx 已设置精度、查找表和 all_subs 缓冲的块上下文。
 * @param[out] transforms 编码时传入 256 项符号变换表，解码时传 NULL。
 * @return 成功返回 0 并设置 ctx->n_subs，档位无效、频率总和不符或构树失败时返回 -1。
 */
int dhc_build_model(DhcWorkspace scratch, const uint16_t levels[256], DhcCtx *ctx,
                    DhcSymbolTransform *transforms);

#endif /* DHC_MODEL_H */
