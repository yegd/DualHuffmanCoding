/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_arena.c
 * @brief 栈式内存分配器实现。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#include "dhc_arena.h"
#include <stdio.h>
#include <stdlib.h>
#include "dhc_util.h"

int dhc_arena_init(DhcArena *ar, size_t capacity) {
    if (!ar) return -1;
    ar->base = capacity && capacity <= PTRDIFF_MAX ? (uint8_t*)malloc(capacity) : NULL;
    ar->capacity = capacity;
    ar->top      = 0;
    if (!ar->base) {
        DHC_ERR("[arena] init failed: cannot malloc %zu bytes\n", capacity);
        ar->capacity = 0;
        return -1;
    }
    return 0;
}

void dhc_arena_free(DhcArena *ar) {
    if (!ar) return;
    free(ar->base);
    ar->base     = NULL;
    ar->capacity = 0;
    ar->top      = 0;
}

void *dhc_arena_alloc(DhcArena *ar, size_t size) {
    if (!ar || !ar->base || ar->top > ar->capacity || size > ar->capacity - ar->top) return NULL;
    void *p = ar->base + ar->top;
    ar->top += size;
    return p;
}

void *dhc_arena_alloc_aligned(DhcArena *ar, size_t size, size_t align)
{
    if (!ar || !ar->base || ar->top > ar->capacity || !align || (align & (align - 1))) return NULL;
    /* malloc 的首地址未必对齐到 cache line，需要对实际地址取整。 */
    uintptr_t address = (uintptr_t)(ar->base + ar->top);
    size_t padding = (size_t)(0 - address) & (align - 1);
    size_t available = ar->capacity - ar->top;
    if (padding > available || size > available - padding) return NULL;
    uint8_t *p = ar->base + ar->top + padding;
    ar->top += padding + size;
    return p;
}
