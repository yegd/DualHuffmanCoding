/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_probe.c
 * @brief 供交叉测试脚本使用的单线程块编解码适配器。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#include "dhc_workspace.h"
#include "dhc.h"
#include "dhc_block_format.h"
#include "dhc_compress.h"
#include "dhc_decompress.h"
#include "dhc_subchannel.h"
#include <string.h>

/* Single-thread test fixture. Each DLL owns an independent coding context. */
#ifdef _WIN32
#define DHC_PROBE_EXPORT __declspec(dllexport)
#else
#define DHC_PROBE_EXPORT
#endif
static DhcCtx ctx;
DHC_PROBE_EXPORT int init(void)
{
    if (dhc_arena_init(&ctx.ar, dhc_roundtrip_workspace(DHC_DEFAULT_B, 1u << DHC_DEFAULT_BLOCK_LOG2)) < 0) return -1;
    ctx.B = DHC_DEFAULT_B;
    ctx.dhc_cache = dhc_arena_alloc_aligned(&ctx.ar, sizeof(DhcTables), 8);
    if (!ctx.dhc_cache) return -1;
    dhc_tables_init(ctx.dhc_cache);
    return 0;
}
DHC_PROBE_EXPORT void finish(void)
{
    dhc_arena_free(&ctx.ar);
}
DHC_PROBE_EXPORT int encode(const uint8_t *src, int size, uint8_t *dst, int cap)
{
    return dhc_compress_block(&ctx, src, size, dst, cap);
}
DHC_PROBE_EXPORT int decode(const uint8_t *src, int size, uint8_t *dst, int cap)
{
    return dhc_decompress_block(&ctx, src, size, dst, cap);
}
