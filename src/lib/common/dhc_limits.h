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

#include <stdint.h>
#include <stddef.h>
#include "dhc.h"

#if UINTPTR_MAX != UINT64_MAX || SIZE_MAX != UINT64_MAX
#  error "DHC requires a 64-bit target"
#endif
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__)
#  if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#    error "DHC requires a little-endian target"
#  endif
#elif !defined(_WIN32)
#  error "DHC needs a compiler with a known little-endian byte order"
#endif

/** v0 支持的最小 ANS 状态位宽。 */
#define DHC_B_MIN 4
/** v0 允许的最大位宽，决定预计算表大小和构树层数。 */
#define DHC_B_MAX 15

#define DHC_BLOCK_LOG2_MIN  0
#define DHC_BLOCK_LOG2_MAX  29
_Static_assert(DHC_DEFAULT_B >= DHC_B_MIN && DHC_DEFAULT_B <= DHC_B_MAX,
               "unsupported default state width");

#endif /* DHC_LIMITS_H */
