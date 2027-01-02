/* SPDX-License-Identifier: MIT AND BSD-2-Clause
 * DHC code is MIT. dhc_reader_reload adapted from FSE lib/bitstream.h.
 * Copyright (c) 2013-2020, Yann Collet, Facebook, Inc.
 * See third_party/zstd/LICENSE.FSE for the BSD terms.
 */
/**
 * @file dhc_decode_engine.c
 * @brief 从不等深状态前缀构造多符号解码表。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 深 B 的等长状态索引可以看作满二叉树的路径。DHC 把覆盖 2^j 个
 * 状态的子信道表示成 B-j 位前缀。短前缀留下已知的后缀位，可能
 * 足以确定后续符号。建表时提前合成确定的转移，解码时直接取出
 * syms 中的有效字节，不需要运行时逐位走树。
 *
 * 表项合并发生在同一条流内。四流交错则是同时推进四条独立状态链，
 * 两种优化相互独立。详见 docs/ALGORITHM.md。
 */

#include <string.h>
#include <stdint.h>

#include "dhc_decode_engine.h"
#include "dhc_prepared.h"
#include "dhc_tree.h"
#include "dhc_util.h"
#include "dhc_bitstream.h"
#include "dhc_profile.h"

/* AVX2 填充相邻表项。启用优化且编译目标支持 AVX-512F 时，批量判断合并条件。 */
#if defined(__AVX2__)
  #include <immintrin.h>
  #define DHC_HAS_AVX2 1
#endif

/* ===================================================================
 * DhcDecCell: 解码器指令字 (8 字节, 对齐友好)
 *
 * 按 uint64_t 数值存取，不依赖宿主结构布局, 位段布局 (LSB → MSB):
 *   [31: 0] syms     打包的输出字节: 字节0 | 字节1<<8 | ... (低字节先出)
 *   [47:32] newBase  后继区间的起点，加上新读出的位值得到下一索引
 *   [55:48] nbBits   这步要从 bit 流读多少位
 *   [63:56] outLen   这步前进多少输出字节
 *
 * 基础表中，短前缀直接输出一个符号。长前缀的主表入口只跳转到二级表。
 * 合并后表项可输出 0 至 4 字节，输出长度与补读位数相互独立。
 * =================================================================== */
typedef uint64_t DhcDecCell;
_Static_assert(5 * DHC_MAIN_BITS + 7 < 64, "decoder batch exceeds bit window");

static inline size_t table_slots(int B, int main_bits)
{
    const int d = B - main_bits;
    const size_t main = (size_t)1 << main_bits;
    if (!d) return main;
    /* 长码的状态数可直接限制二级表容量。每个跳转占满 W 个状态，
     * 对应二级表最多 W 项。对 F=2^s+r，若 s<d 或 F 是幂次，
     * 长码总宽至多 W。否则令 t=r mod W，长码宽度为
     * (-t mod W)+(2t mod W)。只有 0<t<W/2 时超过 W，为 W+t。
     * t 是 2^floor(d/2) 的倍数。高频拆分不会产生新的长码。 */
    _Static_assert(DHC_MAIN_BITS >= DHC_B_MAX - (DHC_B_MAX - 1) / 2,
                   "dominant expansion must fit the main table");
    const size_t width = (size_t)1 << d;
    const size_t step = (size_t)1 << (d / 2);
    return main + DHC_MAX_SYMBOLS * (width + width / 2 - step);
}

/* 前瞻只从主表取下一项。二级表可以作为合并起点，但原始转移
 * 只在流尾重放时需要，每项固定输出一个字节并回到主表。 */
_Static_assert(DHC_MAIN_BITS <= 12, "secondary base and bit count must fit in 16 bits");
static inline size_t table_bytes(size_t slots, int main_bits)
{
    const size_t main_size = (size_t)1 << main_bits;
    return sizeof(DhcDecCell) * slots + sizeof(uint64_t) * main_size
         + sizeof(uint16_t) * (slots - main_size);
}

size_t dhc_decoder_storage(int B)
{
    const int main_bits = B < DHC_MAIN_BITS ? B : DHC_MAIN_BITS;
    return table_bytes(table_slots(B, main_bits), main_bits);
}

static size_t dhc_decoder_aux(int B)
{
    return DHC_ALIGNED_BYTES(table_slots(B, B < DHC_MAIN_BITS ? B : DHC_MAIN_BITS), 8);
}

static size_t decoder_scratch(int B, int prepared)
{
    if (B < DHC_B_MIN || B > DHC_B_MAX) return 0;
    size_t live = DHC_ALIGNED_BYTES(sizeof(Sub) * dhc_sub_limit(B), sizeof(Sub));
    size_t tree = dhc_tree_scratch(B);
    size_t tables = dhc_decoder_aux(B);
    if (!prepared) tables += DHC_ALIGNED_BYTES(dhc_decoder_storage(B), DHC_BUFFER_ALIGNMENT);
    return live + (tree > tables ? tree : tables);
}

size_t dhc_decode_scratch(int B)
{
    return decoder_scratch(B, 0);
}

size_t dhc_model_scratch_size(unsigned bits)
{
    return bits <= DHC_B_MAX ? decoder_scratch((int)bits, 1) : 0;
}

/* 从 uint64_t 视图提取各位段 (布局见 DhcDecCell 注释) */
#define CELL_NEWBASE(c)  ((uint32_t)((c) << 16 >> 48))
#define CELL_NBBITS(c)   ((uint8_t) ((c) << 8 >> 56))
#define CELL_OUTLEN(c)   ((uint8_t) ((c) >> 56))

/* 合成转移时，保留已打包的字节、累计位数和输出数，仅替换 newBase。
 * 单符号表的高 32 位提供新的基址和本步需要累加的两个计数。 */
#define CELL_CLEAR_BASE_MASK  0xFFFF0000FFFFFFFFULL
#define CELL_HIGH32_MASK 0xFFFFFFFF00000000ULL

/* ===================================================================
 * 建表内部上下文
 * =================================================================== */
typedef struct {
    const Sub *all_subs;    /* 每项对应一个有确定前缀的状态区间 */
    int        n_subs;
    int        B;           /* 归一化状态空间大小为 2^B */
    int        main_bits;   /* 主表索引位宽 */
    const uint64_t *original; /* 单步主表，后接二级表的 16 位转移 */
    int linear;               /* 短区间较多时逐项合并 */
} DhcDecBuilder;

/* 二级表只在 B > DHC_MAIN_BITS 时存在。低位存主表基址，高位存补读位数。
 * 单符号对照构建和单符号页直接使用活动表。 */
static inline uint64_t original_step(const uint64_t *original, uint32_t state)
{
#ifndef DHC_BENCH_SINGLE_SYMBOL
    const size_t main_size = (size_t)1 << DHC_MAIN_BITS;
    if (state >= main_size) {
        const uint8_t *p = (const uint8_t *)(original + main_size);
        const uint16_t v = dhc_read_native16(p + (state - main_size) * sizeof(uint16_t));
        return (1ULL << 56) | ((uint64_t)(v >> DHC_MAIN_BITS) << 48)
             | ((uint64_t)(v & (main_size - 1)) << 32);
    }
#endif
    return original[state];
}

#define DHC_LOOKAHEAD_MAX_DEPTH   4              /* syms 可容纳的符号数上限 */
#define DHC_SUB_RUN_PLACEHOLDER  (uint8_t)(-1)   /* sub_run[] 未占用标记 */

#ifndef DHC_BENCH_SINGLE_SYMBOL
/* 逐项前瞻和区间前瞻的合并条件相同。发生零输出跳转时，
 * 基址落在二级表，下一轮立即停止，所以此前的深度就是输出长度。 */
static inline void merge_cells(uint64_t *cells, const uint64_t *orig,
                               const uint8_t *sub_run, int main_size, int mi, int end)
{
    for (; mi < end; ++mi) {
        uint64_t out = cells[mi];
        for (int depth = 1; depth < DHC_LOOKAHEAD_MAX_DEPTH; ++depth) {
            uint32_t nb = CELL_NEWBASE(out);
            if (nb >= (unsigned)main_size || sub_run[nb] < CELL_NBBITS(out)) break;
            uint64_t nx = orig[nb];
            out = (out & CELL_CLEAR_BASE_MASK) + (nx & CELL_HIGH32_MASK)
                + ((nx & 255ULL) << (8 * depth));
        }
        cells[mi] = out;
    }
}
#endif

/* 建表分两步。
 * 1. 将短前缀展开到主表。长前缀需要二级表，主表入口 outLen 为 0。
 * 2. 对尚需补读 b 位的表项，下一状态可能是 [base, base + 2^b)。
 *    若整个对齐区间落入同一子信道，所有候选都给出相同符号和
 *    相同的补读位数，基址只按固定步长递增。于是可以先把这个
 *    符号追加到 syms，累计 nbBits，并延迟到运行时一次补齐所有位。
 *
 * sub_run[base] 记录 base 所在的同一子信道连续区间宽度的 log2。
 * 区间和候选集都按各自宽度对齐，故 sub_run[base] >= b 即可判定包含。
 * 若 b 为 0，唯一后继也可能是二级表入口。合并这个跳转只改基址和
 * 补读位数，不追加符号。最多合成四步，下一基址指向二级表即停止。
 */
static inline int build_dec_tables(DhcDecBuilder *bld,
                                uint64_t      *dec_cells,
                                DhcWorkspace   scratch)
{
    /* ---------- 共享配置与派生常量 ---------- */
    const int code_bits = bld->B;
    const int main_bits = bld->main_bits;
    const int main_size = 1 << main_bits;

    const Sub *const all_subs = bld->all_subs;
    const int        n_subs   = bld->n_subs;

    const int slot_cap = (int)table_slots(code_bits, main_bits);
    int exc_ptr = main_size;   /* 例外区分配指针 (紧跟主表之后线性增长) */

    /* sub_run[slot] = log2(该 slot 所属等价块大小)，供 Phase 2 look-ahead 判定:
     * run >= nbBits 意味着"下一步无论读到什么位, 都落在同一等价块内",
     * 即行为一致, 可安全继续前瞻。 */
    uint8_t *sub_run = dhc_workspace_split(scratch, (size_t)slot_cap, 8, NULL);
    if (!sub_run) return -1;
    /* 只有长码需要判别跳转入口是否已分配。单层表的前缀恰好覆盖所有槽。 */
    if (code_bits > main_bits)
        memset(sub_run, DHC_SUB_RUN_PLACEHOLDER, (size_t)main_size);

    /* ========================================================
     * Phase 1: 基础解码单元填充
     * --------------------------------------------------------
     * 各二级表的位宽由折叠子树中的最大叶深 s.deep 决定
     * (slot_bits = deep - main_bits)。s.deep 从折叠根沿子树下推，
     * 同一主表入口下的 Sub 取值一致，首次遇到时即可分配。
     *
     * 位打包不变量: read_len + cell_shift == main_bits - ell,
     * 保证 syms/state 的位对齐在主表与例外区中语义统一,
     * Phase 2 与解码端无需区分两种区域。
     * -------------------------------------------------------- */
    for (int i = 0; i < n_subs; i++) {
        const Sub     s            = all_subs[i];
        const int     is_long_code = (code_bits - s.j > main_bits);
        const int     slot_bits    = is_long_code ? (s.deep - main_bits) : 0;
        const uint8_t k            = (uint8_t)(code_bits - s.j - slot_bits);
        const uint8_t cell_shift   = (uint8_t)(main_bits - k);  /* log2(填充范围) */
        const uint8_t read_len     = (uint8_t)(k - s.ell);      /* 本步消费位数 */

        uint32_t mi_base = (uint32_t)s.code_c << cell_shift;

        /* 组装基准 cell: outLen=1, nbBits=read_len,
         * newBase 由 sigma 移位得到, syms 低字节即输出符号 */
        const uint64_t cell =
              (1ULL << 56)
            | ((uint64_t)read_len << 48)
            | ((uint64_t)s.sigma  << (read_len + cell_shift + 32))
            |  (uint64_t)s.symbol;

        /* 长码: 主表插入"跳转到例外区"占位 cell (outLen=0, nbBits=槽宽),
         * 随后把 mi_base 重定向到例外区内的实际位置 */
        if (is_long_code) {
            const uint32_t slot_mask = (1u << slot_bits) - 1u;
            const int mi = (int)(mi_base >> slot_bits);
            if (sub_run[mi] == DHC_SUB_RUN_PLACEHOLDER) {
                /* 该槽首次出现: 分配二级表空间 (16 bit newBase 上限保护) */
                if (exc_ptr + (1 << slot_bits) > slot_cap) return -1;
                sub_run[mi]   = 0;
                dec_cells[mi] = ((uint64_t)exc_ptr << 32)
                              | ((uint64_t)slot_bits << 48);
                mi_base  = (uint32_t)exc_ptr + (mi_base & slot_mask);
                exc_ptr += 1 << slot_bits;
            } else {
                /* 槽已存在: 复用占位 cell 里记录的例外区基址 */
                mi_base = CELL_NEWBASE(dec_cells[mi]) + (mi_base & slot_mask);
            }
        }

        /* ---------- 复制填充 2^cell_shift 个连续 slot ----------
         * 相邻表项只有 newBase 递增 (低位来自将要读入的位),
         * 因此每个 slot = 基准 cell + j * step, step 落在 newBase 位段。 */
        {
            const uint64_t step = 1ULL << (read_len + 32);
            uint64_t *dst = dec_cells + mi_base;

            if (cell_shift <= 2) {
                /* range = 1, 2, 4: 完全展开, 无循环 */
                dst[0] = cell;
                if (cell_shift == 1) {
                    dst[1] = cell + step;
                    memset(sub_run + mi_base, 1, 2);
                } else if (cell_shift == 2) {
                    dst[1] = cell + step;
                    dst[2] = cell + (step << 1);
                    dst[3] = cell + step * 3;
                    memset(sub_run + mi_base, 2, 4);
                } else {
                    memset(sub_run + mi_base, 0, 1);
                }
            } else {
                /* range >= 8: 展开填充 */
                const size_t range = (size_t)1 << cell_shift;

        #if defined(DHC_HAS_AVX2)
                /* AVX2 4x 展开: 16 slots/iter, 4 条独立依赖链 */
                const __m256i vstep4  = _mm256_set1_epi64x((long long)(step << 2));
                const __m256i vstep16 = _mm256_set1_epi64x((long long)(step << 4));

                __m256i v0 = _mm256_set_epi64x(
                    (long long)(cell + step * 3),
                    (long long)(cell + (step << 1)),
                    (long long)(cell +  step),
                    (long long) cell);
                __m256i v1 = _mm256_add_epi64(v0, vstep4);
                __m256i v2 = _mm256_add_epi64(v1, vstep4);
                __m256i v3 = _mm256_add_epi64(v2, vstep4);

                if (cell_shift >= 4) {
                    __m256i *p   = (__m256i *)dst;
                    __m256i *end = (__m256i *)(dst + range);
                    do {
                        _mm256_storeu_si256(p + 0, v0);
                        _mm256_storeu_si256(p + 1, v1);
                        _mm256_storeu_si256(p + 2, v2);
                        _mm256_storeu_si256(p + 3, v3);
                        v0 = _mm256_add_epi64(v0, vstep16);
                        v1 = _mm256_add_epi64(v1, vstep16);
                        v2 = _mm256_add_epi64(v2, vstep16);
                        v3 = _mm256_add_epi64(v3, vstep16);
                        p += 4;
                    } while (p < end);
                } else {
                    /* range == 8: 两个向量一次写完 */
                    _mm256_storeu_si256((__m256i *)(dst + 0), v0);
                    _mm256_storeu_si256((__m256i *)(dst + 4), v1);
                }
        #else
                /* 相邻表项的基址按固定步长递增。 */
                for (size_t j = 0; j < range; ++j)
                    dst[j] = cell + j * step;
        #endif
                memset(sub_run + mi_base, cell_shift, range);
            }
        }
    }

    /* 基准对照构建保留相同的树、位流和解码循环，仅跳过后续的表项合并。 */
#ifdef DHC_BENCH_SINGLE_SYMBOL
    bld->original = dec_cells;
#else
    /* 按实际表长放置副本，完整主表后紧跟二级表单步转移。 */
    uint64_t *const orig = dec_cells + exc_ptr;
    bld->original = orig;
    uint8_t *const secondary = (uint8_t *)(orig + main_size);
    for (int j = main_size; j < exc_ptr; ++j) {
        const uint64_t cell = dec_cells[j];
        const uint16_t v = (uint16_t)(CELL_NEWBASE(cell) | (CELL_NBBITS(cell) << DHC_MAIN_BITS));
        dhc_write_native16(secondary + (size_t)(j - main_size) * sizeof(v), v);
    }

#if defined(DHC_ENABLE_X86_OPT) && defined(__AVX512F__)
    /* 在主表副本中用次低字节保存 sub_run，减少一次 gather。 */
    for (int j = 0; j < main_size; ++j)
        orig[j] = dec_cells[j] | ((uint64_t)sub_run[j] << 8);

    const __m512i base_mask = _mm512_set1_epi64(65535);
    const __m512i byte_mask = _mm512_set1_epi64(255);
    const __m512i bound = _mm512_set1_epi64(main_size);
    const __m512i high = _mm512_set1_epi64(CELL_HIGH32_MASK);
    const __m512i keep = _mm512_set1_epi64(CELL_CLEAR_BASE_MASK);
    int mi = 0;
    for (; mi + 8 <= exc_ptr; mi += 8) {
        __m512i out = _mm512_loadu_si512(dec_cells + mi);
        __mmask8 active = 255, changed = 0;
        for (int depth = 1; depth < DHC_LOOKAHEAD_MAX_DEPTH; ++depth) {
            __m512i nb = _mm512_and_si512(_mm512_srli_epi64(out, 32), base_mask);
            __m512i bits = _mm512_and_si512(_mm512_srli_epi64(out, 48), byte_mask);
            active &= _mm512_cmplt_epu64_mask(nb, bound);
            __m512i nx = _mm512_mask_i64gather_epi64(_mm512_setzero_si512(),
                                                     active, nb, orig, 8);
            __m512i run = _mm512_and_si512(_mm512_srli_epi64(nx, 8), byte_mask);
            active &= _mm512_cmpge_epu64_mask(run, bits);
            if (!active) break;
            changed |= active;
            __m512i syms = _mm512_slli_epi64(_mm512_and_si512(nx, byte_mask), 8 * depth);
            __m512i next = _mm512_or_si512(_mm512_and_si512(nx, high), syms);
            out = _mm512_mask_add_epi64(out, active, _mm512_and_si512(out, keep), next);
        }
        if (changed) _mm512_storeu_si512(dec_cells + mi, out);
    }
    merge_cells(dec_cells, orig, sub_run, main_size, mi, exc_ptr);
#else
    memcpy(orig, dec_cells, sizeof(*orig) * (size_t)main_size);
    if (bld->linear) {
        merge_cells(dec_cells, orig, sub_run, main_size, 0, exc_ptr);
        return 0;
    }
    typedef struct {
        uint64_t out;      /* (outLen<<56)|(nbBits<<48)|(nb<<32)|syms */
        int32_t  end;
    } DhcLayerFrame;

    /* 通用路径按对齐区间批量继承合并结果。栈保存上一层的下一基址和
     * 右边界，四符号上限只需要保存三个回退点。 */
    DhcLayerFrame stack[DHC_LOOKAHEAD_MAX_DEPTH - 1];

    int mi = 0;
    int sp = 0;
    while (mi < exc_ptr) {
        uint64_t out    = dec_cells[mi];
        uint32_t nb     = CELL_NEWBASE(out);
        uint8_t  nbBits = CELL_NBBITS(out);
        int      end    = mi + (1 << sub_run[mi]);   /* 当前等价块右边界 */
        uint32_t step   = 1u << nbBits;              /* 相邻 slot 的 nb 增量 */
        int run = nb < (uint32_t)main_size ? sub_run[nb] : -1;

        /* Layer 0 热路径: 下一步行为不一致 (run < nbBits) 时直接跳过, 不前瞻 */
        while (mi < end) {
            if (run < nbBits) {
                nb += step;
                run = nb < (uint32_t)main_size ? sub_run[nb] : -1;
                mi++;
                continue;
            }

            out = (out & CELL_CLEAR_BASE_MASK) | ((uint64_t)nb << 32);

            /* ============ Layer 1+ 状态机: 进 → 消费 → 退 ============ */
            for (;;) {
                /* ---- 能进则进: 下一步行为一致, 把下一符号并入 out ---- */
                if (run >= nbBits) {
                    /* 回退后跳过已经处理的 2^run 个候选状态。 */
                    stack[sp].out = out + (1ULL << (run + 32));
                    stack[sp].end = end;
                    sp++;

                    /* 收缩右边界到"下一层继承仍然成立"的范围 */
                    const int nxEnd = mi + (1 << (run - nbBits));
                    if (nxEnd < end) end = nxEnd;

                    /* 从原始表读下一步 cell, 合成到 out:
                     * - 高 32 位换成下一步的控制字段
                     * - 下一步的符号追加到 syms 的 outLen 字节处 */
                    const uint64_t nx = orig[nb];
                    nb     = CELL_NEWBASE(nx);
                    out    = (out & CELL_CLEAR_BASE_MASK)
                           + (nx  & CELL_HIGH32_MASK)
                           + ((nx & 255ULL) << (CELL_OUTLEN(out) << 3));
                    nbBits = CELL_NBBITS(out);
                    step   = 1u << nbBits;
                    run = nb < (uint32_t)main_size ? sub_run[nb] : -1;
                }

                /* ---- 消费当前层: 把合并结果写回连续 slot ---- */
                const uint64_t out_step = (uint64_t)step << 32;
                if (sp < DHC_LOOKAHEAD_MAX_DEPTH - 1) {
                    /* 未达最大深度: 写到"行为不一致"或右边界为止 */
                    while (mi < end && run < nbBits) {
                        nb += step;
                        dec_cells[mi++] = out;
                        out += out_step;
                        run = nb < (uint32_t)main_size ? sub_run[nb] : -1;
                    }
                    if (mi < end) continue;   /* 仍在块内且行为一致 → 再进一层 */
                } else {
                    /* 已达最大深度 (syms 满 4 字节): 无条件写满本块 */
                    while (mi < end) {
                        dec_cells[mi++] = out;
                        out += out_step;
                    }
                }

                /* ---- 不进则退: 弹栈到还有剩余工作的那一层 ---- */
                while (--sp > 0 && mi >= stack[sp].end) { }

                out    = stack[sp].out;
                end    = stack[sp].end;
                nb     = CELL_NEWBASE(out);
                nbBits = CELL_NBBITS(out);
                step   = 1u << nbBits;
                run = nb < (uint32_t)main_size ? sub_run[nb] : -1;
                if (sp == 0) break;   /* 回到 Layer 0 */
            }
        }
    }
#endif
#endif
    return 0;
}

/* ===================================================================
 * 解码热路径
 * =================================================================== */

/* 单个解码流的运行状态 */
typedef struct {
    DhcBitReader  bd;       /* 位流读取器 */
    uint8_t       *op;       /* 当前输出位置 */
    uint8_t       *op_end;   /* 输出段真实末尾 */
    uint8_t       *op_lim;   /* 主循环安全边界，最早钳到段起点 */
    uint32_t       state;    /* 当前解码表索引 */
    int32_t        active;   /* 该流是否有数据 */
} DecStreamCtx;

typedef enum {
    DHC_READER_ACTIVE,
    DHC_READER_ZERO_TAIL,
    DHC_READER_OVERFLOW
} DhcReaderStatus;

/* dhc_skipzero 省略了物理起点之前的连续零位。到达起点且窗口全零时，
 * DHC_READER_ZERO_TAIL 表示仍可补读零位。输出是否完成由各段的 op_end 决定。 */
static inline DhcReaderStatus dhc_reader_reload(DhcBitReader *bitD)
{
    /* 真溢出 (如流已越界): 提前返回 */
    if (DHC_UNLIKELY(bitD->bitsConsumed > 64))
        return DHC_READER_OVERFLOW;

    /* 快速路径: 流仍充裕, 常规回退 */
    if (DHC_LIKELY(bitD->ptr >= bitD->limitPtr)) {
        bitD->ptr -= bitD->bitsConsumed >> 3;
        bitD->bitsConsumed &= 7;
        bitD->bitContainer = dhc_read_le64(bitD->ptr);
        return DHC_READER_ACTIVE;
    }

    /* 常规回退区: start < ptr < limitPtr */
    if (bitD->ptr > bitD->start) {
        uint32_t nbBytes = bitD->bitsConsumed >> 3;

        if ((size_t)(bitD->ptr - bitD->start) <= nbBytes) {
            /* 触底: 回退会抵达或越过物理起点, 钳到 start,
             * bitsConsumed 只扣实际回退的字节, 落入下方"消化残余 + 判完成" */
            nbBytes = (uint32_t)(bitD->ptr - bitD->start);
            bitD->ptr           = bitD->start;
            bitD->bitsConsumed -= nbBytes * 8;
            bitD->bitContainer  = dhc_read_le64(bitD->start);
        } else {
            /* 未触底: 正常回退, 直接返回 */
            bitD->ptr          -= nbBytes;
            bitD->bitsConsumed -= nbBytes * 8;
            bitD->bitContainer  = dhc_read_le64(bitD->ptr);
            return DHC_READER_ACTIVE;
        }
    }

    /* 触底后: 把已消费位移出, 剩余有效位对齐到高位 */
    if (bitD->bitContainer != 0) {
        bitD->bitContainer = bitD->bitsConsumed == sizeof(bitD->bitContainer) * 8 ? 0 :
            bitD->bitContainer << bitD->bitsConsumed;
        bitD->bitsConsumed   = 0;
    }

    /* 剩余窗口全零，后续补读也只会得到零。 */
    if (bitD->bitContainer == 0) {
        bitD->bitsConsumed = 0;
        return DHC_READER_ZERO_TAIL;
    }
    return DHC_READER_ACTIVE;
}

/* 独立计数构建只记录实际输出指针增量。零输出转移也计一次，
 * 尾部只计最终保留的符号数。正式计时构建完全移除这两个宏。 */
#ifdef DHC_COUNT_LOOKUPS
#include "dhc_platform.h"
DHC_THREAD_LOCAL uint64_t dhc_lookup_histogram[5];
#define DHC_TRACE_BEGIN(op) const uint8_t *const dhc_start_op = (op)
#define DHC_TRACE_END(op) (++dhc_lookup_histogram[(op) - dhc_start_op])
#else
#define DHC_TRACE_BEGIN(op) ((void)0)
#define DHC_TRACE_END(op) ((void)0)
#endif

/* 通用 STEP 宏: 解码单个 cell
 *   st    : uint32_t state (会被更新)
 *   op_p  : uint8_t*  输出指针 (会被推进)
 *   pbd   : DhcBitReader* 位流指针
 *   cells : const DhcDecCell* 解码表
 *
 * dhc_write_le32 固定写 4 字节，只有前 outLen 个字节有效。后续转移覆盖多写部分，
 * 调用侧必须保证 op 之后至少有 4 字节可写空间。
 */
#if defined(__aarch64__) || defined(_M_ARM64)
/* ARM64 一次读出整项。按 1 和 63-n 两步右移提取最高 n 位，
 * n 为零时结果也为零，避免移位 64 位及零位转移的条件分支。 */
#define DHC_DEC_STEP(st, op_p, pbd, cells) do {                          \
    DHC_TRACE_BEGIN(op_p);                                               \
    const uint64_t packed_cell = (cells)[st];                            \
    dhc_write_le32((op_p), (uint32_t)packed_cell);                       \
    (op_p) += CELL_OUTLEN(packed_cell);                                  \
    DHC_TRACE_END(op_p);                                                 \
    (st) = CELL_NEWBASE(packed_cell);                                    \
    const uint64_t top = (pbd)->bitContainer << ((pbd)->bitsConsumed & 63u); \
    (st) += (uint32_t)((top >> 1) >> (63u - CELL_NBBITS(packed_cell)));  \
    (pbd)->bitsConsumed += CELL_NBBITS(packed_cell);                     \
} while (0)
#else
#define DHC_DEC_STEP(st, op_p, pbd, cells) do {                          \
    DHC_TRACE_BEGIN(op_p);                                               \
    const DhcDecCell _c = (cells)[st];                                   \
    dhc_write_le32((op_p), (uint32_t)_c);                                \
    (op_p) += CELL_OUTLEN(_c);                                           \
    DHC_TRACE_END(op_p);                                                 \
    (st) = CELL_NEWBASE(_c);                                             \
    if (CELL_NBBITS(_c)) {                                               \
        (st) += dhc_take_top((pbd), CELL_NBBITS(_c));                    \
    }                                                                    \
} while(0)
#endif

/* -------------------------------------------------------------------
 * 流 tail: 从主循环退出后, 处理剩余字节到 op_end
 * 前提: op ≤ op_end, 剩余字节数不定
 * 后置: op == op_end
 * ------------------------------------------------------------------- */
/* GCC x86 的四流循环单独编译，收尾也保留独立函数，避免把
 * 单流补零和原始转移重放一起内联进块解码器。 */
#if defined(DHC_ENABLE_X86_OPT)
static __attribute__((noinline))
#else
static inline
#endif
void decode_stream_tail(uint8_t **p_op, uint8_t *op_end,
                        uint32_t *p_state, DhcBitReader *pbd,
                        const DhcDecCell *cells, const uint64_t *original)
{
    uint8_t  *op    = *p_op;
    uint32_t  state = *p_state;

    /* 阶段 1: 仍有 20 字节安全空间 (5 步 x 最多 4 字节), 每轮 5 步快速走 */
    while (op_end - op >= 20) {
        dhc_reader_reload(pbd);
        for (uint32_t i = 0; i < 5; i++) {
            DHC_DEC_STEP(state, op, pbd, cells);
        }
    }

    /* 阶段 2: 逐 cell 处理; 距末尾不足 4 字节时降级为逐字节写,
     * 避免 dhc_write_le32 越界 */
    while (op < op_end) {
        dhc_reader_reload(pbd);
        for (uint32_t i = 0; i < 5; i++) {
            DHC_TRACE_BEGIN(op);
            uint8_t *begin = op;
            const DhcDecCell c = cells[state];
            if (op_end - op >= 4) {
                dhc_write_le32(op, (uint32_t)c);
                op += CELL_OUTLEN(c);
            } else if (op < op_end) {
                uint32_t syms   = (uint32_t)c;
                uint32_t outLen = CELL_OUTLEN(c);
                while (outLen--) {
                    *op++ = (uint8_t)syms;
                    syms >>= 8;
                    if (op >= op_end) break;
                }
            }
            DHC_TRACE_END(op);
            if (op == op_end) {
                /* 合并项可能多解了符号或提前跳进二级表。只重走最后一项
                 * 实际保留的转移，恢复编码起点对应的主表状态。 */
                size_t count = (size_t)(op - begin);
                while (count) {
                    uint64_t step = original_step(original, state);
                    unsigned bits = CELL_NBBITS(step);
                    state = CELL_NEWBASE(step);
                    if (bits) state += dhc_take_top(pbd, bits);
                    count -= CELL_OUTLEN(step);
                }
                break;
            }
            state = CELL_NEWBASE(c);
            if (CELL_NBBITS(c) > 0) {
                state += dhc_take_top(pbd, CELL_NBBITS(c));
            }
            if (op >= op_end) break;
        }
    }

    *p_op    = op;
    *p_state = state;
}

/* ----------------- 多流交织的局部镜像宏 -----------------
 * 把 DecStreamCtx 的字段镜像到局部变量, 让编译器把
 * state/op 放进寄存器; 循环结束后再写回。 */

/* 值拷贝版: bd 整体拷入局部 (2s/3s 降级循环用) */
#define DHC_DECL_STREAM(x, p)                          \
    uint32_t      st##x  = (p)->state;                 \
    uint8_t      *op##x  = (p)->op;                    \
    uint8_t      *lim##x = (p)->op_lim;                \
    DhcBitReader bd##x  = (p)->bd

#define DHC_SAVE_STREAM(x, p) do {                     \
    (p)->state = st##x;                                \
    (p)->op    = op##x;                                \
    (p)->bd    = bd##x;                                \
} while (0)

#define DHC_STEP1(x, cells)  DHC_DEC_STEP(st##x, op##x, &bd##x, cells)

/* 指针版: bd 用 restrict 指针别名, 不拷贝结构 (4s 热路径用,
 * 减少 4 份 DhcBitReader 的栈拷贝开销) */
#define DHC_DECL_STREAM_P(x, p)                        \
    uint32_t       st##x  = (p)->state;                \
    uint8_t       *op##x  = (p)->op;                   \
    uint8_t       *lim##x = (p)->op_lim;               \
    DhcBitReader * __restrict pbd##x = &(p)->bd

#define DHC_SAVE_STREAM_P(x, p) do {                   \
    (p)->state = st##x;                                \
    (p)->op    = op##x;                                \
} while (0)     /* bd 通过指针原地更新, 无需回写 */

#if defined(_MSC_VER) && defined(_M_X64) && !defined(__clang__) && !defined(_M_ARM64EC)
/* MSVC x64 四流循环先读补位数，缩短到下一状态的依赖链。
 * 零位转移只更新基址和输出，不调用 dhc_take_top。 */
#define DHC_STEP1_P(x, cells) do {                                      \
    DHC_TRACE_BEGIN(op##x);                                              \
    const DhcDecCell cell = (cells)[st##x];                              \
    const unsigned bits = CELL_NBBITS(cell);                             \
    dhc_write_le32(op##x, (uint32_t)cell);                               \
    op##x += CELL_OUTLEN(cell);                                          \
    DHC_TRACE_END(op##x);                                                \
    st##x = CELL_NEWBASE(cell);                                          \
    if (bits) {                                                         \
        st##x += dhc_take_top(pbd##x, bits);                             \
    }                                                                   \
} while (0)
#else
#define DHC_STEP1_P(x, cells) DHC_DEC_STEP(st##x, op##x, pbd##x, cells)
#endif

/* 双流循环每轮各执行五次表转移，穿插补充位窗口。 */
static inline void run_2s(DecStreamCtx *a, DecStreamCtx *b,
                       const DhcDecCell *restrict cells)
{
    DHC_DECL_STREAM(A, a); DHC_DECL_STREAM(B, b);
    dhc_reader_reload(&bdA); dhc_reader_reload(&bdB);

    while (opA < limA && opB < limB) {
        DHC_STEP1(A, cells); DHC_STEP1(B, cells); DHC_STEP1(A, cells);
        DHC_STEP1(B, cells); DHC_STEP1(A, cells); dhc_reader_reload(&bdA);
        DHC_STEP1(B, cells); DHC_STEP1(A, cells); DHC_STEP1(B, cells);
        DHC_STEP1(A, cells); DHC_STEP1(B, cells); dhc_reader_reload(&bdB);
    }
    DHC_SAVE_STREAM(A, a); DHC_SAVE_STREAM(B, b);
}

/* 3 流降级循环: 同上, 每流每轮 5 步 */
static inline void run_3s(DecStreamCtx *a, DecStreamCtx *b, DecStreamCtx *c,
                       const DhcDecCell *restrict cells)
{
    DHC_DECL_STREAM(A, a); DHC_DECL_STREAM(B, b); DHC_DECL_STREAM(C, c);
    dhc_reader_reload(&bdA); dhc_reader_reload(&bdB); dhc_reader_reload(&bdC);

    while (opA < limA && opB < limB && opC < limC) {
        DHC_STEP1(A, cells); DHC_STEP1(B, cells); DHC_STEP1(C, cells);
        DHC_STEP1(A, cells); DHC_STEP1(B, cells); dhc_reader_reload(&bdB);
        DHC_STEP1(C, cells); DHC_STEP1(A, cells); DHC_STEP1(B, cells);
        DHC_STEP1(C, cells); DHC_STEP1(A, cells); dhc_reader_reload(&bdA);
        DHC_STEP1(B, cells); DHC_STEP1(C, cells); DHC_STEP1(A, cells);
        DHC_STEP1(B, cells); DHC_STEP1(C, cells); dhc_reader_reload(&bdC);
    }
    DHC_SAVE_STREAM(A, a); DHC_SAVE_STREAM(B, b); DHC_SAVE_STREAM(C, c);
}

#if defined(DHC_ENABLE_X86_OPT)
#include <stddef.h>
#include "dhc_decode_x86.h"
#elif defined(DHC_ENABLE_MSVC_BMI2) && !defined(DHC_COUNT_LOOKUPS)
#include "dhc_decode_msvc.h"
#endif

/* 4 流并行主循环: 每流每轮 5 步, 4 条独立依赖链填满乱序窗口 */
static inline void decode_main_loop_4s(DecStreamCtx dc[4],
                                    const DhcDecCell *restrict cells)
{
    DHC_DECL_STREAM_P(0, &dc[0]); DHC_DECL_STREAM_P(1, &dc[1]);
    DHC_DECL_STREAM_P(2, &dc[2]); DHC_DECL_STREAM_P(3, &dc[3]);

    while (op0 < lim0 && op1 < lim1 && op2 < lim2 && op3 < lim3) {
        DHC_STEP1_P(0,cells); DHC_STEP1_P(1,cells); DHC_STEP1_P(2,cells);
        DHC_STEP1_P(3,cells); DHC_STEP1_P(0,cells); dhc_reader_reload(pbd0);
        DHC_STEP1_P(1,cells); DHC_STEP1_P(2,cells); DHC_STEP1_P(3,cells);
        DHC_STEP1_P(0,cells); DHC_STEP1_P(1,cells); dhc_reader_reload(pbd1);
        DHC_STEP1_P(2,cells); DHC_STEP1_P(3,cells); DHC_STEP1_P(0,cells);
        DHC_STEP1_P(1,cells); DHC_STEP1_P(2,cells); dhc_reader_reload(pbd2);
        DHC_STEP1_P(3,cells); DHC_STEP1_P(0,cells); DHC_STEP1_P(1,cells);
        DHC_STEP1_P(2,cells); DHC_STEP1_P(3,cells); dhc_reader_reload(pbd3);
    }

    DHC_SAVE_STREAM_P(0, &dc[0]); DHC_SAVE_STREAM_P(1, &dc[1]);
    DHC_SAVE_STREAM_P(2, &dc[2]); DHC_SAVE_STREAM_P(3, &dc[3]);
}

/* 选择距 op_lim 严格大于 16 字节的活动流，最多返回 K 条。 */
static inline int select_eligible(const DecStreamCtx dc[], int total,
                               int idx[], int K)
{
    int n = 0;
    for (int s = 0; s < total && n < K; s++) {
        if (!dc[s].active) continue;
        if (dc[s].op_lim - dc[s].op <= 16) continue;
        idx[n++] = s;
    }
    return n;
}

/* 初始化单个流: 建立位流读取器, 读入初始 state */
static inline int init_stream_ctx(DecStreamCtx *dc,
                               const uint8_t *seg_ptr, size_t seg_size,
                               uint8_t *op_start, uint8_t *op_end,
                               int main_bits, int B)
{
    /* op_lim 预留 20 字节 (5 步 x 4 字节写宽), 供主循环无检查写入 */
    dc->op     = op_start;
    dc->op_end = op_end;
    dc->op_lim = (op_end - op_start > 20) ? (op_end - 20) : op_start;
    dc->state  = 0;
    dc->active = 0;

    if (!seg_size || op_start == op_end)
        return !seg_size && op_start == op_end ? 0 : -1;
    if (dhc_reader_init(&dc->bd, seg_ptr, seg_size) < 0)
        return -1;

    /* 编码器总会写满 B 位状态。仅在此前的符号位中省略连续零，
     * 故有额外数据时，物理起点的最低位必须为 1。 */
    unsigned available = 64u - dc->bd.bitsConsumed;
    if (available < (unsigned)B || (available > (unsigned)B && !(seg_ptr[0] & 1u)))
        return -1;
    dc->state  = dhc_take_top(&dc->bd, main_bits);
    dhc_reader_reload(&dc->bd);
    dc->active = 1;
    return 0;
}

/* -------------------------------------------------------------------
 * 多流解压核心调度:
 *   阶段 1: 4 流并行主循环 (任一流逼近 op_lim 即退出)
 *   阶段 2-3: 剩余合格流降级为 3 流 → 2 流继续并行
 *   阶段 4: 每流独立 tail, 精确写到 op_end
 *   阶段 5: 校验每条流的位流恰好耗尽 (completed)
 * ------------------------------------------------------------------- */
static inline int decompress_multi_streams(const DhcAnsBlkHeader *h,
                               const DhcDecCell *dec_cells,
                               uint8_t *dst, int main_bits, int B,
                               const uint64_t *original)
{
    DecStreamCtx dc[DHC_NB_STREAMS];
    uint32_t     n_bytes  = h->n_bytes;
    int          seg_size = ((int)n_bytes + DHC_NB_STREAMS - 1) / DHC_NB_STREAMS;
    int          offset   = 0;

    /* 初始化: 输出按均分切段, 输入按 header 记录的各流字节数切段 */
    for (int s = 0; s < DHC_NB_STREAMS; s++) {
        int start = s * seg_size, end = (s + 1) * seg_size;
        if (start > (int)n_bytes) start = (int)n_bytes;
        if (end   > (int)n_bytes) end   = (int)n_bytes;

        const uint8_t *seg_ptr = h->payload + offset;
        offset += (int)h->stream_sizes[s];

        if (init_stream_ctx(&dc[s], seg_ptr, h->stream_sizes[s],
                            dst + start, dst + end, main_bits, B) < 0) {
            return -1;
        }
    }

    /* 阶段 1: 4 流主循环 (要求全部流都有并行余量) */
    {
        int all_ready = 1;
        for (int s = 0; s < DHC_NB_STREAMS; s++) {
            if (!dc[s].active || dc[s].op >= dc[s].op_lim) {
                all_ready = 0;
                break;
            }
        }
        if (all_ready) {
#if defined(DHC_ENABLE_X86_OPT)
            dhc_decode_bulk_x86(dc, dec_cells);
#elif defined(DHC_ENABLE_MSVC_BMI2) && !defined(DHC_COUNT_LOOKUPS)
            dhc_decode_bulk_msvc(dc, dec_cells);
#endif
            decode_main_loop_4s(dc, dec_cells);
        }
    }

    /* 阶段 2-3: 降级到 3 流 → 2 流 */
    {
        int idx[3];
        int n = select_eligible(dc, DHC_NB_STREAMS, idx, 3);
        if (n == 3) {
            run_3s(&dc[idx[0]], &dc[idx[1]], &dc[idx[2]], dec_cells);
            n = select_eligible(dc, DHC_NB_STREAMS, idx, 2);
        }
        if (n == 2) {
            run_2s(&dc[idx[0]], &dc[idx[1]], dec_cells);
        }
    }

    /* 阶段 4: 每流独立 tail */
    for (int s = 0; s < DHC_NB_STREAMS; s++) {
        if (!dc[s].active) continue;
        if (dc[s].op >= dc[s].op_end) continue;
        decode_stream_tail(&dc[s].op, dc[s].op_end,
                           &dc[s].state, &dc[s].bd, dec_cells, original);
    }

    /* 阶段 5: sanity check — 位流必须恰好解完 */
    for (int s = 0; s < DHC_NB_STREAMS; s++) {
        if (dc[s].active) {
            const DhcReaderStatus tag = dhc_reader_reload(&dc[s].bd);
            if (dc[s].state != 0 || tag != DHC_READER_ZERO_TAIL) return -1;
        }
    }

    return 0;
}

#if defined(__aarch64__) || defined(_M_ARM64)
/* 一张表覆盖整个状态空间。每次查表固定输出一个字节。
 * [31:16] base, [15:8] nbBits, [7:0] symbol。 */
static void build_page_table(uint32_t *cells, const DhcCtx *ctx, int B)
{
    for (int i = 0; i < ctx->n_subs; ++i) {
        const Sub s = ctx->all_subs[i];
        const unsigned bits = B - s.j - s.ell;
        const uint32_t first = ((uint32_t)s.sigma << (16 + bits + s.j))
                             | (bits << 8) | s.symbol;
        const uint32_t step = 1u << (16 + bits);
        uint32_t *p = cells + ((unsigned)s.code_c << s.j);
        /* 先写首尾。单项区间两次写入相同值，其余区间长度为偶数，
         * 中间恰好可以成对填充，无需单独判断单项和双项。 */
        const unsigned last = (1u << s.j) - 1;
        p[0] = first;
        p[last] = first + last * step;
        for (unsigned x = 1; x < last; x += 2) {
            p[x] = first + x * step;
            p[x + 1] = first + (x + 1) * step;
        }
    }
}

static inline uint32_t page_step(uint32_t v, uint8_t *op, DhcBitReader *bd)
{
    const unsigned bits = (uint8_t)(v >> 8);
    const uint64_t window = bd->bitContainer << bd->bitsConsumed;
    bd->bitsConsumed += bits;
    *op = (uint8_t)v;
    return (v >> 16) + (uint32_t)((window >> 1) >> (63u - bits));
}

static int decode_page(const DhcAnsBlkHeader *h, const uint32_t *cells,
                       uint8_t *dst, int B)
{
    DecStreamCtx dc[4];
    const unsigned size = h->n_bytes, seg = (size + 3) / 4;
    const uint8_t *src = h->payload;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned end = (i + 1) * seg;
        if (end > size) end = size;
        if (init_stream_ctx(&dc[i], src, h->stream_sizes[i], dst + i * seg,
                            dst + end, B, B) < 0) return -1;
        src += h->stream_sizes[i];
    }

    /* 每次补充窗口后至多已用 7 位，5 * 11 + 7 < 64。
     * 前三路等长，第四路短 0..3 字节。所有 4 路都能写 5 字节才进批处理。 */
    _Static_assert(DHC_NB_STREAMS == 4 && 5 * DHC_MAIN_BITS + 7 < 64,
                   "page decode batch exceeds bit window");
    unsigned j = 0;
#define PAGE_STEP(i) dc[i].state = page_step(cells[dc[i].state], dst + (i) * seg + j, &dc[i].bd)
#define PAGE_FOUR() do { PAGE_STEP(0); PAGE_STEP(1); PAGE_STEP(2); PAGE_STEP(3); ++j; } while (0)
    for (; j + 5 <= size - 3 * seg; ) {
        PAGE_FOUR();
        PAGE_FOUR();
        PAGE_FOUR();
        PAGE_FOUR();
        PAGE_FOUR();
        dhc_reader_reload(&dc[0].bd);
        dhc_reader_reload(&dc[1].bd);
        dhc_reader_reload(&dc[2].bd);
        dhc_reader_reload(&dc[3].bd);
    }
#undef PAGE_FOUR
#undef PAGE_STEP
    for (unsigned i = 0; i < 4; ++i) {
        DecStreamCtx *d = dc + i;
        for (d->op += j; d->op < d->op_end; ++d->op) {
            d->state = page_step(cells[d->state], d->op, &d->bd);
            dhc_reader_reload(&d->bd);
        }
        if (d->state || dhc_reader_reload(&d->bd) != DHC_READER_ZERO_TAIL) return -1;
    }
#ifdef DHC_COUNT_LOOKUPS
    dhc_lookup_histogram[1] += size;
#endif
    return 0;
}
#else
/* 保留现有四路解码循环。无二级表且不做前瞻时，每个槽只输出一个符号，
 * 同一张表也能用于最后一次状态校验。 */
static void build_page_table(uint64_t *cells, const DhcCtx *ctx, int B)
{
    for (int i = 0; i < ctx->n_subs; ++i) {
        const Sub s = ctx->all_subs[i];
        const unsigned bits = B - s.j - s.ell;
        const uint64_t first = (1ULL << 56) | ((uint64_t)bits << 48)
                             | ((uint64_t)s.sigma << (32 + bits + s.j)) | s.symbol;
        const uint64_t step = 1ULL << (32 + bits);
        uint64_t *p = cells + ((unsigned)s.code_c << s.j);
        /* 先写首尾。单项区间两次写入相同值，其余区间长度为偶数，
         * 中间恰好可以成对填充，无需单独判断单项和双项。 */
        const unsigned last = (1u << s.j) - 1;
        p[0] = first;
        p[last] = first + last * step;
        for (unsigned x = 1; x < last; x += 2) {
            p[x] = first + x * step;
            p[x + 1] = first + (x + 1) * step;
        }
    }
}
#endif

/* ===================================================================
 * 顶层 API: dhc_decode_ans_block
 *   建表 → 解压 → 记录 profile, 返回解出的字节数
 * =================================================================== */
int dhc_decode_ans_block(const DhcAnsBlkHeader *h,
                         const DhcCtx          *ctx,
                         uint8_t               *dst,
                         DhcWorkspace           scratch)
{
    const int B = ctx->B;
    const int main_bits = B < DHC_MAIN_BITS ? B : DHC_MAIN_BITS;

    const int page = dhc_use_page_table(h, B, ctx->n_subs);
    _Static_assert(DHC_MAIN_BITS >= 10, "page table must cover all states");
#if defined(__aarch64__) || defined(_M_ARM64)
    if (page) {
        uint32_t *cells = dhc_workspace_split(scratch, sizeof(*cells) << B, DHC_BUFFER_ALIGNMENT, NULL);
        if (!cells) return -1;
        DHC_PROFILE_TIME(start);
        build_page_table(cells, ctx, B);
        DHC_PROFILE_TIME(split);
        if (decode_page(h, cells, dst, B) < 0) return -1;
        DHC_PROFILE_ADD(dec_table, split - start);
        DHC_PROFILE_ADD(dec_stream, dhc_now_sec() - split);
        return (int)h->n_bytes;
    }
#endif
    const size_t slots = table_slots(B, main_bits);
    const size_t bytes = page ? sizeof(DhcDecCell) * slots : table_bytes(slots, main_bits);
    DhcWorkspace aux;
    DhcDecCell *dec_cells = dhc_workspace_split(scratch, bytes, DHC_BUFFER_ALIGNMENT, &aux);
    if (!dec_cells) return -1;

    /* 建表 (计时) */
    DHC_PROFILE_TIME(t0);

    /* 估计每个原始字节的码流位数。短区间多时逐项检查省去回退栈，
     * 高度偏斜的模型仍能从整段批量合并中受益。两条路径生成同一张表。 */
    DhcDecBuilder bld = {
        .all_subs   = ctx->all_subs,
        .n_subs     = ctx->n_subs,
        .B          = B,
        .main_bits  = main_bits,
        .linear     = ctx->n_subs > 64 && 8 * dhc_payload_bytes(h) >= 3ULL * h->n_bytes,
    };
#if !defined(__aarch64__) && !defined(_M_ARM64)
    if (page) {
        build_page_table(dec_cells, ctx, B);
        bld.original = dec_cells;
    } else
#endif
    if (build_dec_tables(&bld, dec_cells, aux) < 0) return -1;

    /* 解压 (计时) */
    DHC_PROFILE_TIME(t1);

    int rc = decompress_multi_streams(h, dec_cells, dst, main_bits, B, bld.original);
    if (rc < 0) return -1;

    DHC_PROFILE_TIME(t2);

    /* 记录 profile */
    DHC_PROFILE_ADD(dec_table, t1 - t0);
    DHC_PROFILE_ADD(dec_stream, t2 - t1);

    return (int)h->n_bytes;
}

/* 复用表不依赖某块原长和载荷长度。采用通用多符号表，保留流尾
 * 重放所需的单步转移。建表后不保留子信道、模板和 sub_run。 */
int dhc_prepare_decoder(DhcDTable *dt, const DhcCtx *ctx, DhcWorkspace cells,
                        DhcWorkspace aux)
{
    const int B = ctx->B;
    DhcDecCell *data = dhc_workspace_split(cells, dhc_decoder_storage(B),
                                           DHC_BUFFER_ALIGNMENT, NULL);
    if (!data) return -1;
    DhcDecBuilder bld = {
        .all_subs = ctx->all_subs, .n_subs = ctx->n_subs, .B = B,
        .main_bits = B < DHC_MAIN_BITS ? B : DHC_MAIN_BITS,
        .linear = ctx->n_subs > 64
    };
    if (build_dec_tables(&bld, data, aux) < 0) return -1;
    dt->cells = data;
    dt->original = bld.original;
    dt->B = B;
    return 0;
}

int dhc_decode_prepared(const DhcDTable *dt, const DhcAnsBlkHeader *h, uint8_t *dst)
{
    const int main_bits = dt->B < DHC_MAIN_BITS ? dt->B : DHC_MAIN_BITS;
    return decompress_multi_streams(h, dt->cells, dst, main_bits, dt->B, dt->original);
}
