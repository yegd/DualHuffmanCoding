/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_limits.h
 * @brief 平台要求及 v0 编解码参数范围。本机资源配置见 dhc_resource_limits.h。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#ifndef DHC_LIMITS_H
#define DHC_LIMITS_H

#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include "dhc.h"

_Static_assert(CHAR_BIT == 8 && INT_MAX == INT32_MAX, "DHC requires octets and 32-bit int");
_Static_assert((SIZE_MAX == UINT32_MAX || SIZE_MAX == UINT64_MAX) &&
               UINTPTR_MAX == SIZE_MAX && PTRDIFF_MAX == SIZE_MAX / 2,
               "DHC requires a 32-bit or 64-bit address space");

/** v0 支持的最小 ANS 状态位宽。 */
#define DHC_B_MIN 4
/** v0 允许的最大位宽，决定预计算表大小和构树层数。 */
#define DHC_B_MAX 15

#define DHC_BLOCK_LOG2_MIN  0
#define DHC_BLOCK_LOG2_MAX  29
_Static_assert(DHC_DEFAULT_B >= DHC_B_MIN && DHC_DEFAULT_B <= DHC_B_MAX,
               "unsupported default state width");

#endif /* DHC_LIMITS_H */
