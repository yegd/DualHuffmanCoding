/* SPDX-License-Identifier: MIT */
/* MSVC x64 四流批处理。此头文件在 DecStreamCtx 定义后引入。 */
#include <intrin.h>
#include <stddef.h>
#include "dhc_platform.h"

/* 与 dhc_decode_msvc.asm 的寻址常量同步。 */
_Static_assert(sizeof(DhcDecCell) == 8 && offsetof(DhcDecCell, syms) == 0 &&
               offsetof(DhcDecCell, newBase) == 4 &&
               offsetof(DhcDecCell, nbBits) == 6 && offsetof(DhcDecCell, outLen) == 7,
               "MSVC decoder cell layout");
_Static_assert(sizeof(DecStreamCtx) == 72 && offsetof(DecStreamCtx, bd) == 0 &&
               offsetof(DecStreamCtx, op) == 40 && offsetof(DecStreamCtx, state) == 64 &&
               offsetof(BIT_DStream_t, bitContainer) == 0 &&
               offsetof(BIT_DStream_t, bitsConsumed) == 8 && offsetof(BIT_DStream_t, ptr) == 16,
               "MSVC decoder stream layout");
_Static_assert(DHC_NB_STREAMS == 4 && DHC_MAIN_BITS == 11 &&
               DHC_B_MAX <= 15 && DHC_LOOKAHEAD_MAX_DEPTH == 4,
               "recheck MSVC bit and output bounds");

void dhc_decode_batch_msvc(DecStreamCtx dc[4], const DhcDecCell *cells, size_t rounds);

static int dhc_msvc_has_bmi2(void)
{
    static DHC_THREAD_LOCAL int cached;
    if (!cached) {
        int info[4];
        __cpuid(info, 0);
        if (info[0] >= 7) {
            __cpuidex(info, 7, 0);
            cached = (info[1] & (1 << 8)) ? 1 : -1;
        } else {
            cached = -1;
        }
    }
    return cached > 0;
}

/* 只从 init_stream_ctx 之后进入。每路首次补位前分别走 2、3、4、5 步，
 * 跨轮和跨批的两次补位之间恰为 5 步。合并后的 nbBits 仍不超过 11，
 * 故 7 + 5 * 11 = 62，窗口最低位可作计数标记。每次补位回退至多
 * 7 字节。按 8 字节预算保证每次读满一个窗口，且不抵达物理起点。
 * 每轮每路最多写 20 字节，至少保留一个字节给原有的收尾和终态校验。
 * 批处理结束时各路补位进度不同，必须由原有的同序四流循环接手。 */
static void dhc_decode_bulk_msvc(DecStreamCtx dc[4], const DhcDecCell *cells)
{
    if (!dhc_msvc_has_bmi2()) return;
    for (int i = 0; i < 4; ++i)
        if (dc[i].bd.bitsConsumed > 7) return;

    for (;;) {
        size_t rounds = SIZE_MAX;
        for (int i = 0; i < 4; ++i) {
            const size_t left = (size_t)(dc[i].op_end - dc[i].op);
            const size_t avail = (size_t)(dc[i].bd.ptr - dc[i].bd.start);
            if (left <= 20 || avail < 8) return;
            const size_t out = (left - 1) / 20;
            const size_t in = avail / 8;
            if (rounds > out) rounds = out;
            if (rounds > in) rounds = in;
        }
        dhc_decode_batch_msvc(dc, cells, rounds);
    }
}
