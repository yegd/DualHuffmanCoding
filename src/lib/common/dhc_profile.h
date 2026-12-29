/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_profile.h
 * @brief 当前调用线程的编解码耗时统计，时间参数及返回值均以秒计。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_PROFILE_H
#define DHC_PROFILE_H

#include <stdint.h>

/** 单调高精度计时器，只有两次采样的差值有意义。 */
double dhc_now_sec(void);
/* 块级总耗时始终可用。只有启用详细计时的构建才记录算法内部阶段。 */
#ifdef DHC_ENABLE_PROFILING
#define DHC_PROFILE_TIME(name) const double name = dhc_now_sec()
#define DHC_PROFILE_ADD(stage, seconds) dhc_prof_add_##stage(seconds)
/** 清空当前线程的统计值。 */
void dhc_prof_reset(void);
/** 向标准输出报告当前线程的统计值，label 指向本次报告标题。 */
void dhc_prof_print(const char *label);

/** 累加编码频率归一化时间。 */
void dhc_prof_add_enc_normalize(double dt);
/** 累加编码模型构建时间。 */
void dhc_prof_add_enc_build_dhc(double dt);
/** 累加编码状态表生成时间。 */
void dhc_prof_add_enc_table(double dt);
/** 累加编码位流写入时间。 */
void dhc_prof_add_enc_stream(double dt);
/** 累加解码模型重建时间。 */
void dhc_prof_add_dec_build_dhc(double dt);
/** 累加解码表生成时间。 */
void dhc_prof_add_dec_table(double dt);
/** 累加解码位流读取时间。 */
void dhc_prof_add_dec_stream(double dt);
/** 累加模型构建中的子信道分解时间。 */
void dhc_prof_add_bd_subchannels(double dt);
/** 累加模型构建中的构树时间。 */
void dhc_prof_add_bd_build_tree(double dt);
/** 记录一次成功的模型构建。 */
void dhc_prof_inc_bd_calls(void);

#else
#define DHC_PROFILE_TIME(name) ((void)0)
#define DHC_PROFILE_ADD(stage, seconds) ((void)0)
#define dhc_prof_inc_bd_calls() ((void)0)
#define dhc_prof_print(label) ((void)0)
#define dhc_prof_reset() ((void)0)
#endif

#endif /* DHC_PROFILE_H */
