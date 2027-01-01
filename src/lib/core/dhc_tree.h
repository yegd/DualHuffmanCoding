/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_tree.h
 * @brief 按子信道的状态份额构造可复现的不等深前缀树。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_TREE_H
#define DHC_TREE_H

#include "dhc_common.h"

/* 归并和提取码字共用临时空间，返回包含最坏对齐填充的上界。 */
size_t dhc_tree_scratch(int B);

/**
 * @param[in] scratch 构树临时区，返回后可复用。
 * @param[in,out] all_subs 每项覆盖 2^j 个状态，前缀长 B - j。各项的 code_c 从排序键改写为前缀，需要二级表时填充 deep，否则置零。
 * @param[in] n_subs 有效子信道数，须大于 0。
 * @param[in] B 状态位宽。
 * @return 非负根节点编号，失败返回 -1。
 */
int dhc_build_tree(DhcWorkspace scratch, Sub *all_subs, int n_subs, int B);

#endif /* DHC_TREE_H */
