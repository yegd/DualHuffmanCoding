/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_model.c
 * @brief 编码和解码共用的档位、子信道排序和构树规则。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include "dhc_model.h"
#include "dhc_profile.h"
#include "dhc_tree.h"

int dhc_build_model(DhcWorkspace scratch, const uint16_t levels[256], DhcCtx *ctx,
                    DhcSymbolTransform *transforms)
{
    DHC_PROFILE_TIME(start);
    int count = dhc_build_subs(levels, ctx->dhc_cache, ctx->B, ctx->all_subs,
                               transforms);
    if (count < 0) return -1;
    DHC_PROFILE_TIME(split);
    if (dhc_build_tree(scratch, ctx->all_subs, count, ctx->B) < 0) return -1;
    ctx->n_subs = count;

    DHC_PROFILE_ADD(bd_subchannels, split - start);
    DHC_PROFILE_ADD(bd_build_tree, dhc_now_sec() - split);
    dhc_prof_inc_bd_calls();
    return 0;
}
