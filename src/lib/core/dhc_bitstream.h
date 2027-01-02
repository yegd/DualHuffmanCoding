/* SPDX-License-Identifier: MIT AND BSD-2-Clause
 * DHC code is MIT. Bit stream layout and operations adapted from FSE lib/bitstream.h.
 * Copyright (c) 2013-2020, Yann Collet, Facebook, Inc.
 * See third_party/zstd/LICENSE.FSE for the BSD terms.
 */
#ifndef DHC_BITSTREAM_H
#define DHC_BITSTREAM_H

#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <zstd/bitstream.h>  /* BIT_highbit32, BIT_DStream_status */
#include "dhc_limits.h"

/* v0 的窗口宽度与指针宽度无关。每次刷新后最多保留 7 位。
 * 编码器一次追加两个符号，B 较小时可追加四个。解码器一次走五步。 */
_Static_assert(2 * DHC_B_MAX + 7 < 64, "encoder batch exceeds bit window");

typedef struct {
    uint64_t bitContainer;
    unsigned bitPos;
    char *startPtr, *ptr, *endPtr;
} DhcBitWriter;

MEM_STATIC int dhc_writer_init(DhcBitWriter *w, void *dst, size_t cap)
{
    if (cap <= sizeof(uint64_t)) return -1;
    w->bitContainer = 0;
    w->bitPos = 0;
    w->ptr = w->startPtr = (char *)dst;
    w->endPtr = w->ptr + (cap - sizeof(uint64_t));
    return 0;
}

/* value 已截断到低 bits 位。stream_capacity 为整字写入预留空间。 */
MEM_STATIC void dhc_put_bits(DhcBitWriter *w, uint32_t value, unsigned bits)
{
    assert(bits <= DHC_B_MAX && !(value >> bits));
    assert(w->bitPos + bits < 64);
    w->bitContainer |= (uint64_t)value << w->bitPos;
    w->bitPos += bits;
}

MEM_STATIC void dhc_flush_bits(DhcBitWriter *w)
{
    const unsigned bytes = w->bitPos >> 3;
    assert(w->ptr <= w->endPtr && w->bitPos < 64);
    MEM_writeLE64(w->ptr, w->bitContainer);
    w->ptr += bytes;
    w->bitContainer >>= 8 * bytes;
    w->bitPos &= 7;
}

MEM_STATIC size_t dhc_writer_finish(DhcBitWriter *w, uint32_t state, unsigned bits)
{
    dhc_put_bits(w, state & ((1u << bits) - 1), bits);
    dhc_put_bits(w, 1, 1);
    dhc_flush_bits(w);
    if (w->ptr >= w->endPtr) return 0;
    return (size_t)(w->ptr - w->startPtr) + (w->bitPos != 0);
}

/* 从结束标记向前读取。布局也由 x64 汇编入口检查。 */
typedef struct {
    uint64_t bitContainer;
    unsigned bitsConsumed;
    const char *ptr, *start, *limitPtr;
} DhcBitReader;

MEM_STATIC int dhc_reader_init(DhcBitReader *r, const uint8_t *src, size_t size)
{
    if (!size || !src[size - 1]) return -1;
    r->start = (const char *)src;
    r->bitsConsumed = 8 - BIT_highbit32(src[size - 1]);
    if (size >= sizeof(uint64_t)) {
        r->limitPtr = r->start + sizeof(uint64_t);
        r->ptr = r->start + (size - sizeof(uint64_t));
        r->bitContainer = MEM_readLE64(r->ptr);
    } else {
        /* 短流仅接触实际字节，limitPtr 也保持在对象范围内。 */
        uint8_t tail[8] = {0};
        memcpy(tail, src, size);
        r->limitPtr = r->start + size;
        r->ptr = r->start;
        r->bitContainer = MEM_readLE64(tail);
        r->bitsConsumed += (unsigned)(8 - size) * 8;
    }
    return 0;
}

MEM_STATIC uint32_t dhc_take_top(DhcBitReader *r, unsigned bits)
{
    assert(bits && bits <= DHC_B_MAX && r->bitsConsumed + bits <= 64);
    const uint64_t window = r->bitContainer << r->bitsConsumed;
    r->bitsConsumed += bits;
    return (uint32_t)(window >> (64 - bits));
}

#endif
