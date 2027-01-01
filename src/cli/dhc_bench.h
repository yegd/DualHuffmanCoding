/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_bench.h
 * @brief 仅供 CLI 使用的基准和自检。成功返回 0，失败返回非零值。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_BENCH_H
#define DHC_BENCH_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "dhc_resource_limits.h"

/* 默认与本机编码上限一致，构建时可单独降低生成预算。 */
#ifndef DHC_PROB_MAX_MIB
#define DHC_PROB_MAX_MIB (DHC_WRITER_LIMIT >> 20)
#endif
#if DHC_PROB_MAX_MIB < 1 || DHC_PROB_MAX_MIB > DHC_DEFAULT_MAX_MIB
#error "DHC_PROB_MAX_MIB exceeds the supported range"
#endif

/* 在创建合成文件前应用当前编译配置的块数上限。 */
#define DHC_PROB_LIMIT_MIB (DHC_PROB_MAX_MIB < (DHC_WRITER_LIMIT >> 20) \
                            ? DHC_PROB_MAX_MIB : (DHC_WRITER_LIMIT >> 20))

/** CLI 往返测量结果，大小按字节、时间按秒。 */
typedef struct {
    uint64_t in_size;
    uint64_t out_size;
    double enc_time;
    double dec_time;
} DhcBenchStats;

/** 对可定位的输入流执行往返验证，流由调用方关闭。report 非零时打印单文件报告。 */
int dhc_bench_stream(FILE *source, const char *name, DhcBenchStats *stats, int report);

/** 读取 path，报告一次压缩、解压和逐字节验证的结果。 */
int dhc_bench_one(const char *path);

/** 评测目录中的 12 个标准文件。仅 allow_partial 非零时允许跳过缺失文件。 */
int dhc_bench_silesia(const char *directory, int allow_partial);

/** 生成四组确定性输入，任何一组失败都返回非零值。 */
int dhc_bench_selftest(void);

/** 按几何分布生成 size 字节，p 在 (0, 1]，size 为 0 时使用 16 MiB。 */
int dhc_bench_prob(double p, uint64_t size);

#endif /* DHC_BENCH_H */
