/* SPDX-License-Identifier: MIT */
#ifndef DHC_MEMORY_H
#define DHC_MEMORY_H

#include <stddef.h>
#include <stdint.h>

/* 借用的连续存储，容量以字节计。调用方负责生命周期。 */
typedef struct {
    uint8_t *base;
    size_t capacity;
} DhcWorkspace;

#define DHC_BUFFER_ALIGNMENT 64u

/* 用于已知有界的布局。任意起始地址最多需要 alignment - 1 字节填充。 */
#define DHC_ALIGNED_BYTES(bytes, alignment) ((size_t)(bytes) + ((alignment) - 1u))

/* 从给定范围取出对齐的前段。需要继续划分时，tail 接收余下范围。
 * 先检查填充和长度，再做指针运算。失败返回 NULL，保持 tail 原值。 */
static inline void *dhc_workspace_split(DhcWorkspace space, size_t bytes,
                                        size_t alignment, DhcWorkspace *tail)
{
    if (!space.base || space.capacity > PTRDIFF_MAX ||
        !alignment || (alignment & (alignment - 1))) return NULL;
    const size_t pad = (size_t)(0 - (uintptr_t)space.base) & (alignment - 1);
    if (pad > space.capacity || bytes > space.capacity - pad) return NULL;
    uint8_t *start = space.base + pad;
    if (tail) {
        tail->base = start + bytes;
        tail->capacity = space.capacity - pad - bytes;
    }
    return start;
}

#endif /* DHC_MEMORY_H */
