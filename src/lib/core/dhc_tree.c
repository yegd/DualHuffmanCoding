/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_tree.c
 * @brief 按预先确定的叶深构造不等深的状态前缀树。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 把 2^B 个 tANS 状态位置看作一棵深 B 的满二叉树。一个子信道占
 * 2^j 个位置，因此可以用深度 k = B - j 的一个叶子表示。这里的
 * k 是状态前缀的长度。它既不是每个符号固定的位数，也不等于
 * 运行时要补读的位数。同一个符号可以对应多个子信道。
 *
 * s_build_tree_core 从深层到浅层成对合并。叶深由状态份额决定，
 * 排序键只影响相同深度的配对顺序，编解码两端必须完全一致。
 * code_c 在构树前临时存储 8 位排序键，构树后保存实际前缀。
 * 深层以 k_cut = min(DHC_K_CUT, DHC_MAIN_BITS) 折叠，
 * 把子树最大深度沿节点下推，供解码器分配二级表使用。
 * 解码主表的实际位宽另取 min(B, DHC_MAIN_BITS)。
 *
 * 叶子编号 [0, n_leaves)，内部节点 id 映射到 nodes[id - n_leaves]。
 * 父节点编号总是大于孩子，故 s_extract_codewords 可逆序传播前缀。
 */

#include "dhc_tree.h"
#include "dhc_util.h"
#include "dhc_profile.h"
#include "dhc.h"

#include <stdio.h>    /* DHC_ERR 展开依赖 fprintf */
#include <string.h>   /* memset */
#ifdef DHC_ENABLE_X86_OPT
#include <immintrin.h>
#endif

/* =====================================================================
 * 常量与类型
 * ===================================================================== */

/* 层数上限 (对应 k 的取值范围 [0, DHC_B_MAX]);
 * 同时限定最大码长, 须满足 MAX_LAYERS <= 32 以保证 uint32_t 码字不溢出 */
#define MAX_LAYERS (DHC_B_MAX + 1)

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(MAX_LAYERS <= 32, "MAX_LAYERS must fit uint32_t codewords");
#endif

/* 分桶参数 (仅用于计数排序分桶, MNode::m 恒为全精度 8-bit qm) */
#define M_QSHIFT   (8 - DHC_M_QBITS)
#define M_QBUCKETS (1 << DHC_M_QBITS)

/* 内部节点: 仅存左右孩子 id, 叶子不占节点存储 */
typedef struct Node {
    uint16_t left;    /* 左孩子节点 id */
    uint16_t right;   /* 右孩子节点 id */
} Node;

/* 归并过程中使用的临时节点 (4 字节, 填充字节改存 kmax) */
typedef struct {
    uint16_t node_id;  /* 对应节点 id (叶子 < n_leaves, 内部 >= n_leaves) */
    uint8_t  m;        /* 全精度排序键: 叶子为 qm, 内部节点为孩子均值 (向上取整) */
    uint8_t  kmax;     /* 子树最深码长 (深层折叠期间维护, 浅层归并不使用) */
} MNode;

/* 与下方各分配共用长度公式。归并和码字提取先后借用同一段内存。 */
#define FLAT_BYTES(n) (sizeof(MNode) * (2 * (size_t)(n) + (size_t)(n) / 2))
#define CTRL_BYTES (sizeof(int) * (size_t)(M_QBUCKETS + 2) * MAX_LAYERS)

size_t dhc_tree_scratch(int B)
{
    if (B < DHC_B_MIN || B > DHC_B_MAX) return 0;
    const size_t n = (size_t)dhc_sub_limit(B);
    const size_t live = DHC_ARENA_BYTES(sizeof(Node) * n, sizeof(Node)) +
                        (B > DHC_MAIN_BITS ? 2 * n : 0);
    const size_t merge = DHC_ARENA_BYTES(FLAT_BYTES(n), sizeof(MNode)) +
                         DHC_ARENA_BYTES(CTRL_BYTES, sizeof(int));
    const size_t codes = DHC_ARENA_BYTES(sizeof(uint32_t) * 2 * n, sizeof(uint32_t));
    return live + (merge > codes ? merge : codes);
}

#ifdef DHC_ENABLE_X86_OPT
/* 主表覆盖全部状态时无需维护槽深。每次把连续 16 个孩子配成 8 对，
 * 子节点编号和排序键都保持原有次序，父节点编号与标量循环一致。 */
static inline int s_fold_pairs(const MNode *src, MNode *dst, Node *nodes,
                               int first_id, int pairs)
{
    _Static_assert(sizeof(Node) == 4 && offsetof(Node, right) == 2 &&
                   sizeof(MNode) == 4 && offsetof(MNode, m) == 2,
                   "unexpected node layout");
    const __m256i seq = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
    const __m256i mask = _mm256_set1_epi32(0xffff);
    int i = 0;
    for (; i + 8 <= pairs; i += 8) {
        const __m256i a = _mm256_loadu_si256((const __m256i *)(src + 2*i));
        const __m256i b = _mm256_loadu_si256((const __m256i *)(src + 2*i + 8));
        /* 低 16 位是编号，高 16 位是 m 和 kmax。pack 分半区进行，
         * 交换中间两个 64 位组即可还原原来的相邻关系。 */
        __m256i ids = _mm256_packus_epi32(_mm256_and_si256(a, mask),
                                          _mm256_and_si256(b, mask));
        __m256i keys = _mm256_packus_epi32(_mm256_srli_epi32(a, 16),
                                           _mm256_srli_epi32(b, 16));
        ids = _mm256_permute4x64_epi64(ids, 0xd8);
        keys = _mm256_permute4x64_epi64(keys, 0xd8);
        /* avg_epu8 的向上取整等价于 (m0 + m1 + 1) >> 1。 */
        const __m256i avg = _mm256_avg_epu8(keys, _mm256_srli_epi32(keys, 16));
        const __m256i parent = _mm256_add_epi32(_mm256_set1_epi32(first_id + i), seq);
        _mm256_storeu_si256((__m256i *)(nodes + i), ids);
        _mm256_storeu_si256((__m256i *)(dst + i),
                            _mm256_blend_epi16(parent, _mm256_slli_epi32(avg, 16), 0xaa));
    }
    return i;
}
#endif

/* =====================================================================
 * s_build_tree_core — 共享构树核心
 *
 *   浅层 (k <= k_cut): 计数排序 (4-bit 桶) + 反向原地归并 (全精度 m 比较);
 *   深层 (k > k_cut): [pairs | natives] 深度前置布局 + 蛇形接缝 +
 *   相邻配对级联折叠, 产物按 m 归并入 k_cut 层
 *
 *   ar       : arena (按值传入, 核内分配随返回回收)
 *   all_subs : Sub 数组, 读取前 n_leaves 个元素的 .j 和 .code_c，层号 k = B - j
 *              (构树前 .code_c 低 8 位为量化 m 键 qm)
 *   n_leaves : 叶子数 (须 > 0)
 *   nodes    : [out] 内部节点数组, 容量 >= n_leaves - 1, 调用方分配
 *   slotmax  : [out] 无二级表时为 NULL。否则按节点 id 索引, 调用方清零，仅对例外槽根
 *              (落于 k_cut 层的折叠产物) 写入槽内最深码长, 其余保持 0
 *
 *   返回: 根节点 id; 失败返回 -1
 * ===================================================================== */
static int s_build_tree_core(DhcArena ar, Sub *all_subs,
                             int n_leaves, Node *nodes,
                             uint8_t *slotmax, int B)
{
    if (n_leaves <= 0) return -1;

    const int k_cut = DHC_K_CUT > DHC_MAIN_BITS ? DHC_MAIN_BITS : DHC_K_CUT;

    /* 一棵完整二叉树含 2*n-1 个节点。仅折叠产物同时出现在深、浅区，
     * 每个产物至少含两个叶子，故额外空间不超过 n/2。散布前校验实际布局。 */
    MNode *flat = (MNode*)dhc_arena_alloc_aligned(
        &ar, FLAT_BYTES(n_leaves),
        sizeof(MNode));

    /* 控制数组单笔分配后切片: 桶写游标 / 各层元素数 / 各层扁平偏移
     * (共 (M_QBUCKETS+2)*MAX_LAYERS 个 int, 随 core 返回一并回收) */
    int *ctrl = (int*)dhc_arena_alloc_aligned(
        &ar, CTRL_BYTES,
        sizeof(int));
    if (!flat || !ctrl) {
        DHC_ERR("dhc_build_tree: arena exhausted (core)\n");
        return -1;
    }
    int (*bkt)[M_QBUCKETS] = (int(*)[M_QBUCKETS])ctrl;
    int *layer_sz  = ctrl + M_QBUCKETS * MAX_LAYERS;
    int *layer_off = layer_sz + MAX_LAYERS;

    /* bkt 作直方图须清零; layer_sz 累加前须清零;
     * layer_off 在定容段对 [0, k_hi] 全量写入, 无需初始化 */
    memset(ctrl, 0, sizeof(int) * (M_QBUCKETS + 1) * MAX_LAYERS);

    int   n_nodes = n_leaves;

    /* ---- Pass 1: (k, v) 二维直方图 (无分支流式) ---- */
    int k_max = 0;
    for (int i = 0; i < n_leaves; i++) {
        const int     k = B - all_subs[i].j;
        const uint8_t m = (uint8_t)all_subs[i].code_c;
        if ((unsigned)k >= MAX_LAYERS) {
            DHC_ERR("dhc_build_tree: sub %d k=%d out of range\n", i, k);
            return -1;
        }
        bkt[k][m >> M_QSHIFT]++;
        if (k > k_max) k_max = k;
    }

    /* 深层计数 + 折叠产物数 (carry 级联纯算术推出, 奇偶校验前置) */
    int deep_cnt[MAX_LAYERS];   /* 各深层原生叶子数               */
    int lst_off[MAX_LAYERS];    /* 各深层列表起点 (深区相对)      */
    int lst_len[MAX_LAYERS];    /* 各深层元素总数 (pairs+natives) */
    int p_cut = 0;
    if (k_max > k_cut) {
        int off = 0, carry = 0;
        for (int k = k_max; k > k_cut; k--) {
            int cnt_k = 0;
            for (int v = 0; v < M_QBUCKETS; v++) cnt_k += bkt[k][v];
            deep_cnt[k] = cnt_k;
            const int tot = cnt_k + carry;
            if (tot & 1) {
                DHC_ERR("dhc_build_tree: k=%d odd (%d)\n", k, tot);
                return -1;
            }
            lst_off[k] = off;
            lst_len[k] = tot;
            off  += tot;
            carry = tot >> 1;
        }
        lst_off[k_cut] = off;   /* 折叠产物段起点 */
        p_cut = carry;
    }

    /* 浅层定容 + 前缀和: cap_above 预置 2*p_cut, 使 k_hi 层容量
     * 额外获得 p_cut 个折叠产物的归并空间;
     * 桶计数前缀和 → 层内写游标 (绝对偏移) */
    const int k_hi = (k_max < k_cut) ? k_max : k_cut;
    int shal_end;
    {
        int off = 0, cap_above = 2 * p_cut;
        for (int k = k_hi; k >= 0; k--) {
            int cnt_k = 0;
            for (int v = 0; v < M_QBUCKETS; v++) {
                const int c = bkt[k][v];
                bkt[k][v] = off + cnt_k;
                cnt_k += c;
            }
            layer_off[k] = off;
            layer_sz[k]  = cnt_k;          /* ← 新增: 定容期一次写定 */
            const int cap_k = cnt_k + ((cap_above + 1) >> 1);
            off      += cap_k;
            cap_above = cap_k;
        }
        shal_end = off;
    }

    /* 深层桶游标: 指向深区各层 natives 段 (pairs 段之前留空),
     * 与浅层游标同属 bkt, 使 Pass 2 保持无分支 */
    const int deep_len = k_max > k_cut ? lst_off[k_cut] + p_cut : 0;
    if ((size_t)(shal_end + deep_len) > FLAT_BYTES(n_leaves) / sizeof(MNode)) return -1;
    MNode *deep = flat + shal_end;
    if (k_max > k_cut) {
        for (int k = k_max; k > k_cut; k--) {
            const int nat_base = shal_end + lst_off[k]
                               + (lst_len[k] - deep_cnt[k]);
            int cum = 0;
            for (int v = 0; v < M_QBUCKETS; v++) {
                const int c = bkt[k][v];
                bkt[k][v] = nat_base + cum;
                cum += c;
            }
        }
    }

    /* ---- Pass 2: 单趟无分支散布 (浅/深经 bkt 游标统一编址);
     * MNode 存全精度 qm, 层内按高 4 位近似升序 (桶内乱序容忍) ---- */
    for (int i = 0; i < n_leaves; i++) {
        const int     k = B - all_subs[i].j;
        const uint8_t m = (uint8_t)all_subs[i].code_c;
        MNode *slot = &flat[bkt[k][m >> M_QSHIFT]++];
        slot->m       = m;
        slot->node_id = (uint16_t)i;
        slot->kmax    = (uint8_t)k;
    }

    /* ---- 深层级联折叠 (仅触碰深层元素) ---- */
    if (k_max > k_cut) {
        for (int k = k_max; k > k_cut; k--) {
            MNode *lst = deep + lst_off[k];
            const int n   = lst_len[k];        /* 偶数已校验 */
            const int nat = deep_cnt[k];
            const int np  = n - nat;           /* pair 段长度 (前置) */

            /* 蛇形接缝: natives 近似升序, 若反转后与 pair 段尾的 m
             * 更连续则原地反转 (同深度重排, 深度单调性不受影响) */
            if (np > 0 && nat > 1) {
                int d0 = lst[np - 1].m - lst[np].m;
                int d1 = lst[np - 1].m - lst[n - 1].m;
                if (d0 < 0) d0 = -d0;
                if (d1 < 0) d1 = -d1;
                if (d1 < d0) {
                    for (int a = np, b = n - 1; a < b; a++, b--) {
                        const MNode t = lst[a];
                        lst[a] = lst[b];
                        lst[b] = t;
                    }
                }
            }

            /* 相邻配对, pair 保序写入下层列表首部 (深内容持续前置);
             * m 携带全精度均值 (向上取整), kmax 携带子树最深码长 */
            const int p = n >> 1;
            MNode *dst = deep + lst_off[k - 1];   /* k-1==k_cut 时即产物段 */
            int i = 0;
#ifdef DHC_ENABLE_X86_OPT
            if (!slotmax) {
                i = s_fold_pairs(lst, dst, nodes + (n_nodes - n_leaves), n_nodes, p);
                n_nodes += i;
            }
#endif
            for (; i < p; i++) {
                Node *nd = &nodes[n_nodes - n_leaves];
                nd->left  = lst[i * 2    ].node_id;
                nd->right = lst[i * 2 + 1].node_id;
                dst[i].m    = (uint8_t)((lst[i*2].m + lst[i*2+1].m + 1) >> 1);
                if (slotmax)
                    dst[i].kmax = (lst[i*2].kmax >= lst[i*2+1].kmax)
                                ?  lst[i*2].kmax : lst[i*2+1].kmax;
                else
                    dst[i].kmax = 0;
                dst[i].node_id = (uint16_t)n_nodes++;
            }
        }

        /* 折叠产物即例外槽根 (最终深度恰为 k_cut): 登记槽内最深码长,
         * 供 extract 阶段沿树下推至各叶子的 .deep */
        MNode *coll = deep + lst_off[k_cut];
        if (slotmax) {
            for (int i = 0; i < p_cut; i++)
                slotmax[coll[i].node_id] = coll[i].kmax;
        }

        /* 产物按高 4 位迷你计数排序到 deep[0..p_cut)
         * (深区高层已死, lst_off[k_cut] >= 2*p_cut, 无重叠) */
        MNode *sorted = deep;
        int h[M_QBUCKETS];
        memset(h, 0, sizeof(h));
        for (int i = 0; i < p_cut; i++) h[coll[i].m >> M_QSHIFT]++;
        for (int s = 0, v = 0; v < M_QBUCKETS; v++) {
            const int c = h[v]; h[v] = s; s += c;
        }
        for (int i = 0; i < p_cut; i++)
            sorted[h[coll[i].m >> M_QSHIFT]++] = coll[i];

        /* 反向原地归并入 k_cut 层 (全精度 m 比较, 单元素代替 pair) */
        MNode *lo = flat + layer_off[k_cut];
        const int n_old = layer_sz[k_cut];
        int ia = p_cut - 1;
        int ib = n_old - 1;
        int iw = n_old + p_cut - 1;
        while (ia >= 0) {
            const int mp = sorted[ia].m;
            while (ib >= 0 && lo[ib].m >= mp) {
                lo[iw--] = lo[ib--];
            }
            lo[iw--] = sorted[ia--];
        }
        layer_sz[k_cut] = n_old + p_cut;
    }

    /* ---- 浅层归并: 逐层配对 + 反向原地归并 (全精度 m 比较;
     * kmax 字段在浅层不维护, 槽信息已全部登记于 slotmax) ---- */
    for (int k = k_hi; k > 0; k--) {
        const int n = layer_sz[k];
        if (n == 0) continue;
        if (n & 1) {
            DHC_ERR("dhc_build_tree: k=%d odd (%d)\n", k, n);
            return -1;
        }

        MNode *cur = flat + layer_off[k];       /* 本层: 待成对合并 */
        MNode *lo  = flat + layer_off[k - 1];   /* 下层: 归并目标 */

        const int n_old   = layer_sz[k - 1];
        const int n_pairs = n / 2;
        int ia = n_pairs - 1;             /* pair 读指针 (自大端) */
        int ib = n_old  - 1;              /* 旧元素读指针 (自大端) */
        int iw = n_old + n_pairs - 1;     /* 写指针 (自大端) */

        while (ia >= 0) {
            const int idx_lo = ia * 2;
            /* 孩子均值向上取整: 实现 "lo >= k+0.5 ⟺ lo >= k+1" 语义;
             * uint8_t 参与运算前提升为 int, 无溢出风险 */
            const int mp = (cur[idx_lo].m + cur[idx_lo + 1].m + 1) >> 1;

            /* 平局 (>=) 时旧元素先落高位, 保持与正向归并等价 */
            while (ib >= 0 && lo[ib].m >= mp) {
                lo[iw--] = lo[ib--];
            }

            /* 生成内部节点: 相邻两元素配对, 子 id 恒小于父 id */
            Node *nd = &nodes[n_nodes - n_leaves];
            nd->left  = cur[idx_lo    ].node_id;
            nd->right = cur[idx_lo + 1].node_id;

            lo[iw].m       = (uint8_t)mp;
            lo[iw].node_id = (uint16_t)n_nodes++;
            iw--;
            ia--;
        }
        /* ia 耗尽后, 剩余旧元素 (ib >= 0) 已在最终位置, 无需搬移 */

        layer_sz[k - 1] = n_old + n_pairs;
    }

    if (layer_sz[0] != 1) {
        DHC_ERR("dhc_build_tree: root layer has %d roots\n",
                layer_sz[0]);
        return -1;
    }
    return flat[layer_off[0]].node_id;
}

/* =====================================================================
 * s_extract_codewords — 码字提取 + 例外槽深度下推
 *
 *   利用 "子 id 恒小于父 id" 的构树不变量, 自根向叶单趟反向扫描即可
 *   完成全部码字下推 (处理任一节点时其码字必已由父节点写入);
 *   slotmax 同趟传播 (槽根以上恒 0, 槽根以下无嵌套槽, 故 |= 传播
 *   无分支且不覆盖预置值); 叶子 id 与 Sub 下标恒等, 第二趟直接
 *   顺序回写 .code_c 与 .deep (深叶 = 槽内最深码长, 浅叶 = 0)
 *
 *   码长上界为 MAX_LAYERS (<= 32), uint32_t 码字不溢出
 *
 *   返回: 0 成功; -1 失败 (arena 耗尽)
 * ===================================================================== */
static int s_extract_codewords(DhcArena ar, const Node *nodes, int root,
                               Sub *all_subs, int n_leaves,
                               uint8_t *slotmax)
{
    uint32_t *codes = (uint32_t*)dhc_arena_alloc_aligned(
        &ar, sizeof(uint32_t) * ((size_t)root + 1), sizeof(uint32_t));
    if (!codes) {
        DHC_ERR("dhc_build_tree: arena exhausted (codes)\n");
        return -1;
    }

    codes[root] = 0;
    /* B 不超过主表位宽时没有二级表，省去每条边的槽深传播。 */
    if (!slotmax) {
        for (int id = root; id >= n_leaves; --id) {
            const Node nd = nodes[id - n_leaves];
            const uint32_t code = codes[id] << 1;
            codes[nd.left] = code;
            codes[nd.right] = code + 1;
        }
        for (int id = 0; id < n_leaves; ++id) {
            all_subs[id].code_c = (uint16_t)codes[id];
            all_subs[id].deep = 0;
        }
        return 0;
    }
    for (int id = root; id >= n_leaves; id--) {
        const int l = nodes[id - n_leaves].left, r = nodes[id - n_leaves].right;
        codes[l] = (codes[id] << 1);
        codes[r] = (codes[id] << 1) | 1;
        slotmax[l] |= slotmax[id];
        slotmax[r] |= slotmax[id];
    }
    for (int id = 0; id < n_leaves; id++) {
        all_subs[id].code_c = (uint16_t)codes[id];
        all_subs[id].deep   = slotmax[id];
    }
    return 0;
}

/* =====================================================================
 * dhc_build_tree — 公共入口
 *
 *   ar       : arena (按值传入, 内部分配随调用结束回收)
 *   all_subs : Sub 数组; 构树前各 .code_c 低 8 位为量化 m 键 qm
 *              (uint8_t ∈ [0,255], 对应 m ∈ [1,2) 的定点表示),
 *              成功返回后被码字覆盖, .deep 同时写入例外槽深度
 *   n_subs   : Sub 总数
 *
 *   返回: root 节点 id，失败返回 -1。
 * ===================================================================== */
int dhc_build_tree(DhcArena ar, Sub *all_subs, int n_subs, int B)
{
    if (n_subs <= 0 || n_subs > DHC_MAX_TOTAL_SUBS || B < DHC_B_MIN || B > DHC_B_MAX) return -1;

    /* nodes 与 slotmax 需跨越 core→extract 存活, 在此层分配;
     * n_subs == 1 时 nodes 仍分配 1 个哨兵, 避免对 NULL 做指针运算 */
    Node *nodes = (Node*)dhc_arena_alloc_aligned(
        &ar, sizeof(Node) * (size_t)(n_subs > 1 ? n_subs - 1 : 1),
        sizeof(Node));
    if (!nodes) return -1;
    uint8_t *slotmax = NULL;
    if (B > DHC_MAIN_BITS) {
        slotmax = dhc_arena_alloc(&ar, 2 * (size_t)n_subs);
        if (!slotmax) return -1;
        memset(slotmax, 0, 2 * (size_t)n_subs);
    }

    const int root = s_build_tree_core(ar, all_subs,
                                       n_subs, nodes, slotmax, B);
    if (root < 0) return -1;

    if (s_extract_codewords(ar, nodes, root, all_subs, n_subs, slotmax) < 0)
        return -1;
    return root;
}
