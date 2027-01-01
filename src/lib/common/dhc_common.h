/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_common.h
 * @brief 编解码共享的内部常量、子信道和每个文件独有的工作区。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_COMMON_H
#define DHC_COMMON_H

#include "dhc_memory.h"
#include "dhc_limits.h"

/* ===================================================================
 * 公共宏 & 常量
 * =================================================================== */
#define DHC_QDENS_LOG2            2  /* 量化档位密度，影响码流兼容性 */
#define DHC_MAIN_BITS             11 /* 解码主表索引位数 */
#define DHC_K_CUT                 8  /* 构树时的深层折叠阈值 */
#define DHC_M_QBITS               4  /* 排序桶的键宽 */
#define DHC_MAX_SYMBOLS           256

/* 非幂次 F = 2^s + r。M = 2^s - r，H = 2r，两段的置位数之和
 * 为 s + 1 - ctz(r)。档位步长为 2^floor(s/2)，故模板最多
 * ceil(s/2) + 1 项。幂次档最多两项。只有一个符号可能额外展开，
 * L - F 至少为最后一档的步长，H / 2^j 最多为 2^(B-floor((B-1)/2))-2。 */
_Static_assert(DHC_QDENS_LOG2 == 2 && DHC_B_MAX <= 15, "recheck level and split bounds");
#define DHC_MAX_SUBS_PER_SYM      (1 + DHC_B_MAX / 2)
#define DHC_MAX_EXPANSION         ((1 << (DHC_B_MAX - (DHC_B_MAX - 1) / 2)) - 2)
#define DHC_MAX_TOTAL_SUBS        (DHC_MAX_SYMBOLS * DHC_MAX_SUBS_PER_SYM + DHC_MAX_EXPANSION)
_Static_assert(2 * DHC_MAX_TOTAL_SUBS <= UINT16_MAX, "tree node ids must fit");

/* 普通模板至少有 k 项时，k=1..8 对应的最小 F 依次是
 * 1,3,10,36,136,528,2080,8256。连接相邻点得到 2k<=F+1、
 * 7k<=F+11、26k<=F+68、100k<=F+364。对至多 256 个符号
 * 求和后按 B 选最紧的一条。若有展开，其他符号共占至多 L/4，
 * 按更低两位的界计算再加展开项也不超过下列上界。
 * test_skew 逐档验证普通项和每一种展开。调用处已校验 B。 */
static inline int dhc_sub_limit(int B)
{
    const int states = 1 << B;
    if (B <= 8) return states;
    if (B == 9) return (states + DHC_MAX_SYMBOLS) / 2;
    if (B <= 11) return (states + 11 * DHC_MAX_SYMBOLS) / 7;
    if (B <= 13) return (states + 68 * DHC_MAX_SYMBOLS) / 26;
    return (states + 364 * DHC_MAX_SYMBOLS) / 100;
}

/* 量化档位与子信道模板的容量上界。 */
#define DHC_N_LEVELS_MAX   ((257 << ((DHC_QDENS_LOG2 + 1) >> 1)) + 8)

/* 每个子信道覆盖 2^j 个状态，对应树中一个深 B - j 的前缀。
 * sigma 与 ell 描述符号侧变换，不能把状态前缀长度当作实际补读位数。 */
typedef struct {
    uint16_t sigma;       /* 符号侧前缀 */
    uint16_t code_c;      /* 构树前为排序键，构树后为状态前缀 */
    uint8_t  symbol;      /* 原始符号 */
    uint8_t  ell;         /* 符号侧前缀位数 */
    uint8_t  j;           /* 覆盖的状态数的二进制对数 */
    uint8_t  deep;        /* 该折叠子树中最深叶子的深度 */
} Sub;

typedef struct {
    Sub     *subs;        /* 指向 DhcTables.sub_cache 内的紧凑段 */
    uint16_t n_subs;      /* 当前档位的子信道数 */
    uint16_t F;           /* 当前档位对应的总频率 */
} SubCache;

typedef struct DhcBlockTables {
    uint32_t sub_cache_used;                      /* 已生成的模板项数 */
    uint16_t n_levels;                            /* 有效档位数 */
    uint16_t n_levels_at_B[DHC_B_MAX + 1];
    uint16_t level_freq[DHC_N_LEVELS_MAX];        /* level → 代表频率 */
    uint16_t lvl_base  [DHC_B_MAX + 1];
    uint8_t  lvl_kshift[DHC_B_MAX + 1];
    SubCache *cache;                              /* level → Sub 模板 */
    Sub      *sub_cache;                          /* 紧凑 Sub 池 */
} DhcTables;

/* 同一上下文可以顺序编解码。并发调用可共享只读模板，各用独立的可写工作区。 */
typedef struct {
    int              B;          /* 实际精度，不超过模板建表上限 */
    int              n_subs;     /* 块返回后仅成功的 MULTI 保留计数 */
    DhcWorkspace     scratch;    /* 借用的逐块临时区，与模板和输入输出分离 */
    const DhcTables *dhc_cache;  /* 跨块复用的档位和子信道模板 */
    Sub             *all_subs;   /* 仅供当前块建模和建表，块返回时为空 */
} DhcCtx;

static inline void dhc_reset_block_model(DhcCtx *ctx)
{
    ctx->all_subs = NULL;
    ctx->n_subs = 0;
}

#endif
