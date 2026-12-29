/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_arena.h
 * @brief 线性工作区。副本共享底层存储，各自推进游标。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 仅所有者负责释放。按值传入的副本用于临时分配，调用者再次分配时
 * 可能覆盖先前副本的内容，副本返回的指针不能跨越该时点。
 */
#ifndef DHC_ARENA_H
#define DHC_ARENA_H

#include <stddef.h>
#include <stdint.h>
#include "dhc.h"

/* 流缓冲及热表的对齐粒度。 */
#define DHC_BUFFER_ALIGNMENT 64u

/* 任意起始地址最多需要 alignment - 1 字节填充。 */
#define DHC_ARENA_BYTES(bytes, alignment) ((size_t)(bytes) + ((alignment) - 1u))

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
