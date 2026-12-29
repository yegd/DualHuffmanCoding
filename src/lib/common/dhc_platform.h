/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_platform.h
 * @brief 跨平台工具宏。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#ifndef DHC_PLATFORM_H
#define DHC_PLATFORM_H

#include <stdio.h>
#include <stdint.h>

/* 每次调用的缓存与计时值由发起调用的线程独立持有。 */
#ifdef _MSC_VER
  #define DHC_THREAD_LOCAL __declspec(thread)
#else
  #define DHC_THREAD_LOCAL _Thread_local
#endif

#ifdef _WIN32
  /* Windows: MSVC 提供 _fseeki64 / _ftelli64 */
  #define dhc_fseek64(f, off, whence)  _fseeki64((f), (__int64)(off), (whence))
  #define dhc_ftell64(f)               ((int64_t)_ftelli64(f))
#else
  /* POSIX: _FILE_OFFSET_BITS=64 在构建系统中统一设置。 */
  #include <sys/types.h>
  #define dhc_fseek64(f, off, whence)  fseeko((f), (off_t)(off), (whence))
  #define dhc_ftell64(f)               ((int64_t)ftello(f))
#endif

#endif /* DHC_PLATFORM_H */
