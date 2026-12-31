/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_tree.c
 * @brief 按子信道的状态份额分配全局前缀。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 覆盖 2^j 个状态的叶子深度为 k = B - j，排序键 m 只决定同层顺序。
 * 各层从深到浅连续存放。每个待合并层的长度均为偶数，所以整个数组
 * 的第 2i、2i+1 项就是一对孩子，约定其父编号为 n+i。叶子编号仍为
 * 原始下标。这样只需保留每层的排列，分配前缀时逆序读出相邻两项即可。
 */
#include "dhc_tree.h"

#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

enum {
    CUT = DHC_K_CUT < DHC_MAIN_BITS ? DHC_K_CUT : DHC_MAIN_BITS,
    BUCKETS = 1 << DHC_M_QBITS,
    SHIFT = 8 - DHC_M_QBITS
};

typedef struct { int start, count; } Level;
typedef struct { uint16_t id, m; } Folded;

/* 三个阶段依次使用。深度 CUT 上至多有 2^CUT 棵折叠子树。 */
typedef union {
    int bins[DHC_B_MAX + 1][BUCKETS];
    Folded sorted[1 << CUT];
    uint8_t depth[1 << CUT];
} TreeScratch;

/* n 片叶子共 2n-1 个节点。编号和键各占一列，归并后键列改存前缀。 */
static size_t columns_size(int n)
{
    return 2 * sizeof(uint16_t) * (2 * (size_t)n - 1);
}

size_t dhc_tree_scratch(int B)
{
    if (B < DHC_B_MIN || B > DHC_B_MAX) return 0;
    return DHC_ARENA_BYTES(sizeof(TreeScratch), alignof(TreeScratch)) +
           columns_size(dhc_sub_limit(B));
}

/* 将桶计数原地转换为写入起点，返回末端偏移。 */
static inline int bucket_offsets(int *bins, int start)
{
    for (int i = 0; i < BUCKETS; ++i) {
        int count = bins[i];
        bins[i] = start;
        start += count;
    }
    return start;
}

static inline int parent_key(const uint16_t *pair)
{
    return (pair[0] + pair[1] + 1) >> 1;
}

/* 从右向左归并。还剩 leaves 片原生叶子，当前父节点之前有 i 个父节点。
 * 比较完整的 8 位键。平局时先把叶子写到右边，父节点便排在它前面。 */
static inline int insert_parent(uint16_t *restrict ids, uint16_t *restrict keys,
                                int leaves, int i, int id, int key)
{
    while (leaves && keys[leaves - 1] >= key) {
        ids[i + leaves] = ids[leaves - 1];
        keys[i + leaves] = keys[leaves - 1];
        --leaves;
    }
    ids[i + leaves] = (uint16_t)id;
    keys[i + leaves] = (uint16_t)key;
    return leaves;
}

/* Merge one already sorted native-leaf row with its sorted parent keys.
 * Writing from the end makes this linear and preserves the historical order
 * where equal-key parents precede equal-key leaves. */
static void merge_level(uint16_t *restrict ids, uint16_t *restrict keys,
                        int dst, int src, int leaves, int count, int n)
{
    int leaf = leaves - 1;
    int parent = count - 1;
    int out = leaves + count - 1;
    int pkey = parent >= 0 ? parent_key(keys + src + 2 * parent) : 0;
    while (leaf >= 0 && parent >= 0) {
        if (keys[dst + leaf] >= pkey) {
            ids[dst + out] = ids[dst + leaf];
            keys[dst + out] = keys[dst + leaf];
            --leaf;
        } else {
            ids[dst + out] = (uint16_t)(n + src / 2 + parent);
            keys[dst + out] = (uint16_t)pkey;
            --parent;
            if (parent >= 0) pkey = parent_key(keys + src + 2 * parent);
        }
        --out;
    }
    while (leaf >= 0) {
        ids[dst + out] = ids[dst + leaf];
        keys[dst + out] = keys[dst + leaf];
        --leaf;
        --out;
    }
    while (parent >= 0) {
        ids[dst + out] = (uint16_t)(n + src / 2 + parent);
        keys[dst + out] = (uint16_t)pkey;
        --parent;
        if (parent >= 0) pkey = parent_key(keys + src + 2 * parent);
        --out;
    }
}

/* 深层保持父节点在前。仅当反转能严格缩短接缝两侧的键距时反转原生叶子。 */
static void fold_deep(uint16_t *restrict ids, uint16_t *restrict keys,
                      const Level *level, int deepest, int n, Folded *sorted)
{
    int pairs = 0;
    for (int k = deepest; k > CUT; --k) {
        const int start = level[k].start;
        const int size = level[k].count;
        uint16_t *row = keys + start;
        if (pairs && size - pairs > 1) {
            const int last = row[pairs - 1];
            if (abs(last - row[size - 1]) < abs(last - row[pairs])) {
                for (int a = pairs, b = size - 1; a < b; ++a, --b) {
                    uint16_t tmp = row[a];
                    row[a] = row[b];
                    row[b] = tmp;
                    tmp = ids[start + a];
                    ids[start + a] = ids[start + b];
                    ids[start + b] = tmp;
                }
            }
        }
        pairs = size / 2;
        if (k == CUT + 1) break;
        for (int i = 0; i < pairs; ++i) {
            ids[start + size + i] = (uint16_t)(n + start / 2 + i);
            keys[start + size + i] = (uint16_t)parent_key(row + 2*i);
        }
    }

    /* 到达 CUT 层时，折叠根按高位稳定分桶，再与本层叶子归并。 */
    const int src = level[CUT + 1].start;
    const int dst = level[CUT].start;
    const int base = n + src / 2;
    int leaves = level[CUT].count - pairs;
    if (pairs == 1) {
        insert_parent(ids + dst, keys + dst, leaves, 0, base, parent_key(keys + src));
        return;
    }
    uint16_t *roots = keys + dst + leaves;
    int bins[BUCKETS] = {0};
    for (int i = 0; i < pairs; ++i) {
        int m = parent_key(keys + src + 2*i);
        roots[i] = (uint16_t)m;
        ++bins[m >> SHIFT];
    }
    bucket_offsets(bins, 0);
    for (int i = 0; i < pairs; ++i) {
        Folded *p = &sorted[bins[roots[i] >> SHIFT]++];
        p->id = (uint16_t)(base + i);
        p->m = roots[i];
    }
    for (int i = pairs - 1; i >= 0; --i)
        leaves = insert_parent(ids + dst, keys + dst, leaves, i, sorted[i].id, sorted[i].m);
}

/* 深层配对保序且父节点始终在前。折叠根分桶前，深度 k 的节点只属于
 * 最前面的 ceil(count[k] / 2^(k-CUT)) 棵子树。由深到浅首次触及的就是
 * 该子树的最大深度。用折叠根的最终前缀索引，浅叶占用的位置保持 0。 */
static void record_depths(uint8_t *depth, const uint16_t *code, const Level *level,
                          int deepest, int n)
{
    const uint16_t *roots = code + n + level[CUT + 1].start / 2;
    memset(depth, 0, (size_t)1 << CUT);
    int filled = 0;
    for (int k = deepest; k > CUT; --k) {
        int bits = k - CUT;
        int end = (level[k].count + (1 << bits) - 1) >> bits;
        while (filled < end) depth[roots[filled++]] = (uint8_t)k;
    }
}

int dhc_build_tree(DhcArena ar, Sub *subs, int n, int B)
{
    if (!subs || B < DHC_B_MIN || B > DHC_B_MAX || n < 1 || n > dhc_sub_limit(B)) return -1;
    TreeScratch *tmp = dhc_arena_alloc_aligned(&ar, sizeof(*tmp), alignof(TreeScratch));
    uint16_t *ids = dhc_arena_alloc(&ar, columns_size(n));
    if (!tmp || !ids) return -1;
    uint16_t *keys = ids + (2*n - 1);

    int (*bins)[BUCKETS] = tmp->bins;
    memset(bins, 0, sizeof(tmp->bins));
    int min_j = B;
    for (int i = 0; i < n; ++i) {
        int j = subs[i].j;
        if (j > B) return -1;
        ++bins[j][(uint8_t)subs[i].code_c >> SHIFT];
        if (j < min_j) min_j = j;
    }

    /* 散布前验证每层都能配对。深层在行首预留父节点，浅层在行尾留空。
     * 最后一批叶子归并完时，整层必须恰好占满，之后无需再配对到根。 */
    Level level[DHC_B_MAX + 1];
    const int deepest = B - min_j;
    int start = 0, pairs = 0, left = n;
    int top = deepest;
    for (;; --top) {
        int first = start + (top > CUT ? pairs : 0);
        int leaves = bucket_offsets(bins[B - top], first) - first;
        int size = leaves + pairs;
        level[top] = (Level){start, size};
        start += size;
        left -= leaves;
        if (top <= CUT && !left) {
            if (size != (1 << top) || start > 2*n - 1) return -1;
            break;
        }
        if (top == 0 || (size & 1)) return -1;
        pairs = size / 2;
    }
    for (int i = 0; i < n; ++i) {
        uint8_t m = (uint8_t)subs[i].code_c;
        int pos = bins[subs[i].j][m >> SHIFT]++;
        ids[pos] = (uint16_t)i;
        keys[pos] = m;
    }

    if (deepest > CUT) fold_deep(ids, keys, level, deepest, n, tmp->sorted);
    for (int k = deepest > CUT ? CUT : deepest; k > top; --k) {
        int src = level[k].start;
        int dst = level[k - 1].start;
        int count = level[k].count / 2;
        int leaves = level[k - 1].count - count;
        merge_level(ids, keys, dst, src, leaves, count, n);
    }

    /* 满层的下标就是前缀。此后 code 按节点编号索引，ids 仍按位置索引。 */
    uint16_t *code = keys;
    for (int i = 0; i < level[top].count; ++i)
        code[ids[level[top].start + i]] = (uint16_t)i;
    for (int i = level[top].start / 2 - 1; i >= 0; --i) {
        int c = code[n + i] << 1;
        code[ids[2*i]] = (uint16_t)c;
        code[ids[2*i + 1]] = (uint16_t)(c + 1);
    }
    if (B > DHC_MAIN_BITS && deepest > CUT) {
        record_depths(tmp->depth, code, level, deepest, n);
        for (int i = 0; i < n; ++i) {
            subs[i].code_c = code[i];
            subs[i].deep = tmp->depth[(code[i] << subs[i].j) >> (B - CUT)];
        }
    } else {
        for (int i = 0; i < n; ++i) {
            subs[i].code_c = code[i];
            subs[i].deep = 0;
        }
    }
    return 2*n - 2;
}
