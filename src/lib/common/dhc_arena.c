/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_arena.c
 * @brief 栈式内存分配器实现。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#include "dhc_arena.h"
#include <stdlib.h>

int dhc_arena_init(DhcArena *ar, size_t capacity) {
    if (!ar) return -1;
    ar->base = capacity && capacity <= PTRDIFF_MAX ? (uint8_t*)malloc(capacity) : NULL;
    ar->capacity = capacity;
    ar->top      = 0;
    if (!ar->base) {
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

void *dhc_arena_alloc(DhcArena *ar, size_t size)
{
    return dhc_arena_alloc_aligned(ar, size, 1);
}

void *dhc_arena_alloc_aligned(DhcArena *ar, size_t size, size_t align)
{
    if (!ar || !ar->base || ar->capacity > PTRDIFF_MAX || ar->top > ar->capacity) return NULL;
    DhcWorkspace remaining = {ar->base + ar->top, ar->capacity - ar->top};
    void *p = dhc_workspace_split(remaining, size, align, &remaining);
    if (p) ar->top = ar->capacity - remaining.capacity;
    return p;
}
