/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_arena.h
 * @brief 文件层的线性分配器。由同一所有者初始化、划分并释放。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifndef DHC_ARENA_H
#define DHC_ARENA_H

#include "dhc_memory.h"

typedef struct {
    uint8_t *base;   /**< 底层分配的首地址。 */
    size_t capacity; /**< 容量，单位为字节。 */
    size_t top;      /**< 下次分配的起始偏移。 */
} DhcArena;

/** 分配 capacity 字节，成功返回 0，分配失败返回 -1。 */
int dhc_arena_init(DhcArena *ar, size_t capacity);
/** 释放原始工作区并清空字段，允许传入全零结构体的地址。 */
void dhc_arena_free(DhcArena *ar);
/** 紧凑分配 size 字节，容量不足时返回 NULL，不改变游标。 */
void *dhc_arena_alloc(DhcArena *ar, size_t size);
/** 按 align 字节对齐分配，align 必须为 2 的幂，失败返回 NULL。 */
void *dhc_arena_alloc_aligned(DhcArena *ar, size_t size, size_t align);

#endif /* DHC_ARENA_H */
