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
#include <stdlib.h>

/* Single-thread test fixture. Each DLL owns an independent coding context. */
#ifdef _WIN32
#define DHC_PROBE_EXPORT __declspec(dllexport)
#else
#define DHC_PROBE_EXPORT
#endif
static DhcCtx ctx;
static uint8_t *storage;
DHC_PROBE_EXPORT int init(void)
{
    const size_t bytes = dhc_roundtrip_workspace(DHC_DEFAULT_B, 1u << DHC_DEFAULT_BLOCK_LOG2);
    if (storage || !bytes) return -1;
    uint8_t *mem = malloc(bytes);
    if (dhc_init_context(&ctx, DHC_DEFAULT_B, (DhcWorkspace){mem, bytes}) < 0) {
        free(mem);
        return -1;
    }
    storage = mem;
    return 0;
}
DHC_PROBE_EXPORT void finish(void)
{
    ctx = (DhcCtx){0};
    free(storage);
    storage = NULL;
}
DHC_PROBE_EXPORT int encode(const uint8_t *src, int size, uint8_t *dst, int cap)
{
    return dhc_compress_block(&ctx, src, size, dst, cap);
}
DHC_PROBE_EXPORT int decode(const uint8_t *src, int size, uint8_t *dst, int cap)
{
    return dhc_decompress_block(&ctx, src, size, dst, cap);
}
