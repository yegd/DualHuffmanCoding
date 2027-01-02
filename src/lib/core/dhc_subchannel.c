/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_subchannel.c
 * @brief 将单字节频率归一化，再拆成可由二进制前缀表示的状态区间。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 量化后的频率 F 是符号在 2^B 个状态中所占的位置数。一个 Sub 的
 * 区间大小为 2^j，属于同一符号的这些区间大小之和为 F。较大的
 * 区间在状态树中拥有较短的前缀。同一符号的各个前缀可以不同长。
 *
 * dhc_tables_create 预计算各档的 j、ell、sigma 和排序键。
 * dhc_build_subs 按块绑定 symbol、检查总量，限制高频符号的最短前缀，
 * 并在编码方向填充状态变换参数。两端共用同一份档位和配对规则。
 */

#include "dhc_subchannel.h"
#include "dhc_util.h"
#include "dhc_platform.h"

#include <string.h>
#include <stdint.h>
#include <math.h>
#ifdef DHC_ENABLE_X86_OPT
#include <immintrin.h>
#elif defined(_MSC_VER) && defined(_M_X64) && !defined(__clang__) && !defined(_M_ARM64EC)
#define DHC_SUB_SSE2 1
#include <emmintrin.h>
#endif

/* ============================================================
 * [1] dhc_count_raw — 字节直方图 (小块直接计数，大块 8 路并行)  [纯函数, 与 T 无关]
 * ============================================================ */

void dhc_count_raw(const uint8_t *block, const int n_bytes, uint32_t raw[256])
{
    const uint8_t *ip   = block;
    const uint8_t *iend = block + n_bytes;

    if (n_bytes < 3500) {   /* 阈值抬高：8 KB 清零成本比 4 表版高一倍 */
        memset(raw, 0, sizeof(uint32_t) * 256);
        while (ip < iend) raw[*ip++]++;
        return;
    }

    uint32_t c[8][256] = {{0}};

    /* 每轮恰好消费 16 字节；条件保证两次 read64 都不越界 */
    while (ip <= iend - 16) {
        uint64_t c0 = dhc_read_native64(ip);
        uint64_t c1 = dhc_read_native64(ip + 8);
        ip += 16;

        c[0][(uint8_t) c0       ]++;
        c[1][(uint8_t)(c0 >> 8) ]++;
        c[2][(uint8_t)(c0 >> 16)]++;
        c[3][(uint8_t)(c0 >> 24)]++;
        c[4][(uint8_t)(c0 >> 32)]++;
        c[5][(uint8_t)(c0 >> 40)]++;
        c[6][(uint8_t)(c0 >> 48)]++;
        c[7][          c0 >> 56 ]++;

        c[0][(uint8_t) c1       ]++;
        c[1][(uint8_t)(c1 >> 8) ]++;
        c[2][(uint8_t)(c1 >> 16)]++;
        c[3][(uint8_t)(c1 >> 24)]++;
        c[4][(uint8_t)(c1 >> 32)]++;
        c[5][(uint8_t)(c1 >> 40)]++;
        c[6][(uint8_t)(c1 >> 48)]++;
        c[7][          c1 >> 56 ]++;
    }

    /* tail：最多 15 字节 */
    while (ip < iend) c[0][*ip++]++;

    for (int s = 0; s < 256; s++) {
        raw[s] = c[0][s] + c[1][s] + c[2][s] + c[3][s]
               + c[4][s] + c[5][s] + c[6][s] + c[7][s];
    }
}

/* ============================================================
 * quickselect 分区选择  [纯函数]
 * ============================================================ */

static inline void topk_by_raw(int *arr, int lo, int hi, int K, const uint32_t *raw)
{
    if (K <= 0 || K >= hi - lo) return;

    while (hi - lo > 1) {
        int mid = lo + (hi - lo) / 2;
        uint32_t pivot = raw[arr[mid]];
        int t = arr[mid]; arr[mid] = arr[hi-1]; arr[hi-1] = t;
        int store = lo;
        for (int i = lo; i < hi - 1; i++) {
            if (raw[arr[i]] > pivot) {
                t = arr[i]; arr[i] = arr[store]; arr[store] = t;
                store++;
            }
        }
        t = arr[store]; arr[store] = arr[hi-1]; arr[hi-1] = t;
        int rank = store - lo;
        if (rank == K - 1) return;
        if (rank >= K) {
            hi = store;
        } else {
            lo = store + 1;
            K  = K - rank - 1;
        }
    }
}

static inline void botk_by_raw(int *arr, int lo, int hi, int K, const uint32_t *raw)
{
    if (K <= 0 || K >= hi - lo) return;

    while (hi - lo > 1) {
        int mid = lo + (hi - lo) / 2;
        uint32_t pivot = raw[arr[mid]];
        int t = arr[mid]; arr[mid] = arr[hi-1]; arr[hi-1] = t;
        int store = lo;
        for (int i = lo; i < hi - 1; i++) {
            if (raw[arr[i]] < pivot) {
                t = arr[i]; arr[i] = arr[store]; arr[store] = t;
                store++;
            }
        }
        t = arr[store]; arr[store] = arr[hi-1]; arr[hi-1] = t;
        int rank = store - lo;
        if (rank == K - 1) return;
        if (rank >= K) {
            hi = store;
        } else {
            lo = store + 1;
            K  = K - rank - 1;
        }
    }
}

/* ============================================================
 * freq → level 就近映射 (表驱动)
 *
 *  f 落在区间 [2^s, 2^(s+1))，s = highbit(f)。
 *  档位 = lvl_base[s] + round(delta / 2^k), delta = f - 2^s,
 *  k = lvl_kshift[s]. 就近舍入 (前半归下档) = 右移前加半步长.
 *
 *  边界自洽:
 *    f = 2^s 精确档点: delta = 0 → lvl_base[s], 无需特判;
 *    f 逼近 2^(s+1): idx 最大 2^(s-k), 恰为下一个 lvl_base.
 *
 *  定义域 f ∈ [1, L]; 调用方负责 [1, n_levels-1] 钳制.
 * ============================================================ */
static inline uint16_t freq_to_level_le(const DhcTables *T, uint16_t f)
{
    const int      s     = dhc_highbit32(f);
    const int      k     = T->lvl_kshift[s];
    const uint32_t delta = (uint32_t)f - (1u << s);
    const uint32_t idx   = ((delta * 2u >> k) + 1u) >> 1;
    return (uint16_t)(T->lvl_base[s] + idx);
}

/* ============================================================
 * [2] normalize_levels — 把 raw[256] 投影到档位空间
 * ============================================================ */

static inline void normalize_levels(const DhcTables *T, int B,
                             const uint32_t raw[256], int n_bytes,
                             uint16_t level[256])
{
    const int L        = 1 << B;
    const int n_levels = T->n_levels_at_B[B];
    const uint16_t *LF = T->level_freq;

    int     bucket_count[DHC_N_LEVELS_MAX];
    /* member 只缓存一个候选。仅当桶内恰有一个成员且仍在该桶时使用。
     * 多成员桶需要调整时，再按原始频数选取最小或最大者。 */
    uint8_t member[DHC_N_LEVELS_MAX] = {0};
    memset(bucket_count, 0, (size_t)n_levels * sizeof(*bucket_count));
    memset(level, 0, 256 * sizeof(uint16_t));

    int present[256], n_present = 0;
    if (n_bytes <= 0) return;
    const uint64_t total_raw = (unsigned)n_bytes;
    /* 长度为二次幂时用移位代替除法。 */
    const unsigned shift = dhc_ctz64(total_raw);
    const int power2 = (total_raw & (total_raw - 1)) == 0;
    uint64_t rounding = total_raw / 2;
    /* 满页每四次出现对应一个状态。至少半数字母出现且没有符号
     * 超过 1/4 时，把恰好半个状态的平局向下舍入，缓和最低一项
     * 和随后映射到档位时的向上偏差。完整档位仍按 v0 写入。 */
    if (B == 10 && n_bytes == 4096) {
        unsigned count = 0, peak = 0;
        for (int i = 0; i < 256; ++i) {
            count += raw[i] != 0;
            if (raw[i] > peak) peak = raw[i];
        }
        if (count >= 128 && peak <= 1024) rounding = total_raw / 4;
    }
    int k_max = 0;
    int64_t sum_freq = 0;
    for (int sym = 0; sym < 256; ++sym) {
        if (!raw[sym]) continue;
        present[n_present++] = sym;
        uint64_t scaled = raw[sym] * (uint64_t)L + rounding;
        uint64_t ideal = power2 ? scaled >> shift : scaled / total_raw;
        if (ideal < 1) ideal = 1;

        uint16_t lv = freq_to_level_le(T, (uint16_t)ideal);
        if (lv < 1) lv = 1;
        if (lv >= n_levels) lv = (uint16_t)(n_levels - 1);

        level[sym] = lv;
        bucket_count[lv]++;
        if (lv > k_max) k_max = lv;
        sum_freq += LF[lv];

        member[lv] = (uint8_t)sym;
    }

    /* ── 阶段 C: Δ > 0, 批量降档 ── */
    while (sum_freq > L) {
        int64_t delta = sum_freq - L;

        int k = -1;
        for (int kk = k_max; kk >= 2; kk--) {
            if (bucket_count[kk] == 0) continue;
            int64_t step = (int64_t)LF[kk] - (int64_t)LF[kk-1];
            if (step <= delta) { k = kk; break; }
        }

        if (k < 0) {
            for (int kk = 2; kk < n_levels; kk++) {
                if (bucket_count[kk] > 0) { k = kk; break; }
            }
            if (k < 0) break;

            int chosen = bucket_count[k] == 1 ? member[k] : -1;
            if (chosen < 0 || level[chosen] != k) {
                chosen = -1;
                for (int i = 0; i < n_present; i++) {
                    int s = present[i];
                    if (level[s] == k) {
                        if (chosen < 0 || raw[s] < raw[chosen]) chosen = s;
                    }
                }
                if (chosen < 0) break;   /* 防御: 桶计数与实际不符 */
            }

            sum_freq -= (int64_t)LF[k] - (int64_t)LF[k-1];
            bucket_count[k]--;
            bucket_count[k - 1]++;
            level[chosen] = (uint16_t)(k - 1);
            continue;
        }

        int64_t step = (int64_t)LF[k] - (int64_t)LF[k-1];
        int lone = member[k];
        if (bucket_count[k] == 1 && level[lone] == k) {
            level[lone] = (uint16_t)(k - 1);
            bucket_count[k] = 0;
            bucket_count[k - 1]++;
            member[k - 1] = (uint8_t)lone;
            sum_freq -= step;
            continue;
        }
        int want = (int)(delta / step);
        if (want > bucket_count[k]) want = bucket_count[k];

        int pool[256], n_pool = 0;
        for (int i = 0; i < n_present; i++) {
            int s = present[i];
            if (level[s] == k) pool[n_pool++] = s;
        }
        if (n_pool == 0) {              /* 防御: 桶计数与实际不符 */
            bucket_count[k] = 0;
            continue;
        }
        if (want > n_pool) want = n_pool;

        botk_by_raw(pool, 0, n_pool, want, raw);

        for (int i = 0; i < want; i++)
            level[pool[i]] = (uint16_t)(k - 1);
        bucket_count[k]     -= want;
        bucket_count[k - 1] += want;
        sum_freq            -= step * want;
    }

    /* 阶段 D 起点: 最高的非空档 */
    while (k_max > 0 && bucket_count[k_max] == 0) k_max--;

    /* ── 阶段 D: Δ < 0, 升档收尾 ── */
    while (sum_freq < L) {
        int64_t deficit = (int64_t)L - sum_freq;

        int     k    = -1;
        int64_t step = 0;
        int start = (k_max < n_levels - 1) ? k_max : n_levels - 2;
        for (int kk = start; kk >= 1; kk--) {
            if (bucket_count[kk] == 0) continue;
            int64_t s = (int64_t)LF[kk + 1] - (int64_t)LF[kk];
            if (s > deficit) continue;
            k = kk; step = s; break;
        }
        if (k < 0) break;
        k_max = k;

        /* Case A: 只能升 1 个 */
        if (step * 2 > deficit) {
            int chosen = bucket_count[k] == 1 ? member[k] : -1;
            if (chosen < 0 || level[chosen] != k) {
                chosen = -1;
                for (int i = 0; i < n_present; i++) {
                    int s = present[i];
                    if (level[s] == k) {
                        if (chosen < 0 || raw[s] > raw[chosen]) chosen = s;
                    }
                }
                if (chosen < 0) { bucket_count[k] = 0; continue; }  /* 防御 */
            }
            level[chosen] = (uint16_t)(k + 1);
            bucket_count[k]--;
            bucket_count[k + 1]++;
            sum_freq += step;
            continue;
        }

        /* Case B1: 该档仅 1 个符号 */
        if (bucket_count[k] == 1) {
            int chosen = bucket_count[k] == 1 ? member[k] : -1;
            if (chosen < 0 || level[chosen] != k) {
                chosen = -1;
                for (int i = 0; i < n_present; i++) {
                    int s = present[i];
                    if (level[s] == k) { chosen = s; break; }
                }
                if (chosen < 0) { bucket_count[k] = 0; continue; }  /* 防御 */
            }
            int m = 1;
            for (int mm = 2; k + mm < n_levels; mm++) {
                int64_t gap = (int64_t)LF[k + mm] - (int64_t)LF[k];
                if (gap <= deficit) m = mm;
                else break;
            }

            int new_lv = k + m;
            sum_freq += (int64_t)LF[new_lv] - (int64_t)LF[k];
            bucket_count[k]--;
            bucket_count[new_lv]++;
            level[chosen] = (uint16_t)new_lv;
            continue;
        }

        /* Case B2: 多符号 pool */
        int pool[256];
        int n_pool = 0;
        for (int i = 0; i < n_present; i++) {
            int s = present[i];
            if (level[s] == k) pool[n_pool++] = s;
        }
        if (n_pool == 0) {              /* 防御: 桶计数与实际不符 */
            bucket_count[k] = 0;
            continue;
        }

        int cur_lv = k;

        /* B2.1: 整体升 */
        {
            int64_t cur_def  = (int64_t)L - sum_freq;
            int64_t per_step = cur_def / n_pool;

            int m = 0;
            for (int mm = 1; cur_lv + mm < n_levels; mm++) {
                int64_t gap = (int64_t)LF[cur_lv + mm]
                            - (int64_t)LF[cur_lv];
                if (gap <= per_step) m = mm;
                else break;
            }

            if (m > 0) {
                int new_lv = cur_lv + m;
                int64_t gap = (int64_t)LF[new_lv] - (int64_t)LF[cur_lv];
                for (int i = 0; i < n_pool; i++)
                    level[pool[i]] = (uint16_t)new_lv;
                bucket_count[cur_lv] -= n_pool;
                bucket_count[new_lv] += n_pool;
                sum_freq += gap * n_pool;
                cur_lv = new_lv;
            }
        }

        /* B2.2: top-K 收尾 */
        if (cur_lv < n_levels - 1) {
            int64_t st      = (int64_t)LF[cur_lv + 1] - (int64_t)LF[cur_lv];
            int64_t cur_def = (int64_t)L - sum_freq;
            int want = (int)(cur_def / st);
            if (want > n_pool) want = n_pool;

            if (want > 0) {
                topk_by_raw(pool, 0, n_pool, want, raw);
                for (int i = 0; i < want; i++)
                    level[pool[i]] = (uint16_t)(cur_lv + 1);
                bucket_count[cur_lv]     -= want;
                bucket_count[cur_lv + 1] += want;
                sum_freq += st * want;
            }
        }
    }
}

/* ============================================================
 * 子信道分解 helpers  [纯函数, 与 T 无关]
 * ============================================================ */

typedef struct {
    uint32_t H, M;               /* 两个区间的状态数，F = H + M      */
    uint32_t ell_high, ell_low;  /* 两段码长: ell_high = ell_low + 1 */
    uint32_t ell_max;            /* 格子带对齐位宽                   */
} FseInfo;

static inline FseInfo s_fse_split(int F)
{
    FseInfo r;
    int b = dhc_highbit32((uint32_t)F);
    r.ell_high = b + 1;
    r.ell_low  = b;
    r.ell_max  = b - dhc_ctz32((uint32_t)F);
    r.M        = (1 << r.ell_high) - F;
    r.H        = F - r.M;
    return r;
}

static inline int s_binary_decompose(int N, int *out)
{
    int tmp[32], cnt = 0, bit = 0;
    while (N > 0) {
        if (N & 1) tmp[cnt++] = bit;
        N >>= 1;
        bit++;
    }
    for (int i = 0; i < cnt; i++) out[i] = tmp[cnt - 1 - i];
    return cnt;
}

/* 量化排序键仅供构树阶段使用，随后会被实际码字覆盖。 */
static inline uint16_t s_calc_code_c(int j, int ell, uint32_t sigma, uint32_t F)
{
    const uint64_t one_dot = (((1u << ell) + sigma) << 1) + 1;
    const uint64_t x = ((one_dot * (12 * one_dot - 1) - 4) << (j + 7)) / ((12 * one_dot - 1) * F);
    const int q = (int)x - 256;
    return (uint16_t)(q < 0 ? 0 : (q > 255 ? 255 : q));
}

static inline void s_fill_sub(Sub *s, int j, int ell,
                              uint32_t sigma, uint32_t F)
{
    s->symbol = 0;
    s->ell    = (uint8_t)ell;
    s->j      = (uint8_t)j;
    s->sigma  = (uint16_t)sigma;
    s->code_c = s_calc_code_c(j, ell, sigma, F);
}

static inline void s_emit_subs(SubCache *cc, int N, int ell_base,
                        int ell_max, uint32_t F,
                        int pos_start, int pos_dir)
{
    int js[32];
    int n = s_binary_decompose(N, js);
    int pos = pos_start;

    for (int i = 0; i < n; i++) {
        const int j     = js[i];
        const int ell   = ell_base - j;
        const int shift = ell_max - ell;
        const int block = 1 << shift;

        if (pos_dir < 0) pos -= block;

        s_fill_sub(&cc->subs[cc->n_subs], j, ell,
                   (uint32_t)(pos >> shift), F);
        cc->n_subs++;

        if (pos_dir > 0) pos += block;
    }
}

static inline void s_emit_subs_rev(SubCache *cc, int N, int ell_base,
                            int ell_max, uint32_t F)
{
    int js[32];
    int n = s_binary_decompose(N, js);   /* js: j 降序 */

    int pos = 0;
    for (int i = 0; i < n; i++)
        pos += 1 << (ell_max - (ell_base - js[i]));

    for (int i = n - 1; i >= 0; i--) {   /* j 升序迭代 */
        const int j     = js[i];
        const int ell   = ell_base - j;
        const int shift = ell_max - ell;

        pos -= 1 << shift;

        s_fill_sub(&cc->subs[cc->n_subs], j, ell,
                   (uint32_t)(pos >> shift), F);
        cc->n_subs++;
    }
}

/* ============================================================
 * s_build_level_cache — 给某个 level 预计算 Sub 模板  [B-free]
 * ============================================================ */

static inline void s_build_level_cache(DhcTables *T, int level)
{
    SubCache *cc = &T->cache[level];

    cc->subs   = &T->sub_cache[T->sub_cache_used];
    cc->n_subs = 0;

    int F = (int)T->level_freq[level];
    cc->F = T->level_freq[level];
    if (F <= 0) return;

    FseInfo info = s_fse_split(F);

    /* F 为 2 的幂时，F=1、2 各用一个区间；F>=4 平分成两个区间。 */
    if (info.ell_max == 0) {
        Sub *s = &cc->subs[cc->n_subs];
        s->symbol = 0;
        s->ell    = 0;
        s->j      = (uint8_t)(dhc_highbit32((uint32_t)F));
        s->sigma  = 0;
        s->code_c = s_calc_code_c(s->j, 0, 0, F);     /* 初始排序键 */
        cc->n_subs++;

        if (s->j > 1) {
            s->ell    = 1;
            s->j     -= 1;
            s->code_c = s_calc_code_c(s->j, 1, 0, F);
            s = &cc->subs[cc->n_subs];
            s->symbol = 0;
            s->ell    = 1;
            s->j      = (uint8_t)(dhc_highbit32((uint32_t)F) - 1);
            s->sigma  = 1;
            s->code_c = s_calc_code_c(s->j, 1, 1, F);
            cc->n_subs++;
        }
        return;
    }

    s_emit_subs(cc, info.M, info.ell_low,
                info.ell_max, F, 1 << info.ell_max, -1);
    s_emit_subs_rev(cc, info.H, info.ell_high,
                    info.ell_max, F);
}

/* 每个区间 (2^s, 2^(s+1)] 有 N=2^q 个档，q=ceil(s/2)。
 * 内点 i=1..N-1 各需 q+1-ctz(i) 项，合计 q*N 项。
 * 幂次档 1、2 各一项，其余各两项。另留一个最大模板，既能在
 * 写入前检查余量，也能让最后一个模板安全地按四项批读。 */
typedef struct { unsigned levels, subs; } TableLayout;

static TableLayout table_layout(int B)
{
    TableLayout size = {2, 2u * (unsigned)B + DHC_MAX_SUBS_PER_SYM};
    for (int s = 0; s < B; ++s) {
        unsigned q = (unsigned)(s + 1) / 2;
        size.levels += 1u << q;
        size.subs += q << q;
    }
    return size;
}

static size_t table_storage_size(TableLayout size)
{
    return sizeof(DhcTables) + size.levels * sizeof(SubCache) + size.subs * sizeof(Sub);
}

size_t dhc_tables_bytes(const DhcTables *T)
{
    /* 计入最后一项模板后的批读余量。 */
    TableLayout size = {T->n_levels, T->sub_cache_used + DHC_MAX_SUBS_PER_SYM};
    return table_storage_size(size);
}

size_t dhc_table_workspace(int B)
{
    if (B < DHC_B_MIN || B > DHC_B_MAX) return 0;
    return DHC_ALIGNED_BYTES(table_storage_size(table_layout(B)), _Alignof(DhcTables));
}

/* ============================================================
 * dhc_tables_create — 初始化当前精度以内的档位表
 *
 *  档位表: 等 KL 预算 (步距 ∝ sqrt(F)), 密度 t = DHC_QDENS_LOG2.
 *  生成 = 逐区间发射: 区间 (2^s, 2^(s+1)] 发 2^(s-k) 个档,
 *  步距 2^k, k = clamp((s + 2 - t) / 2, 0, s).
 *  区间端点恒为档点 → 每个 L=2^b 精确命中, 顺手记录
 *  n_levels_at_B[b] 与映射辅助表 lvl_base / lvl_kshift.
 *
 *  每次初始化都重新构建，后续块复用同一张表。
 * ============================================================ */

const DhcTables *dhc_tables_create(DhcWorkspace storage, int B)
{
    if (B < DHC_B_MIN || B > DHC_B_MAX) return NULL;
    _Static_assert(_Alignof(DhcTables) >= _Alignof(SubCache) &&
                   _Alignof(SubCache) >= _Alignof(Sub), "table layout alignment");
    const TableLayout size = table_layout(B);
    /* 一次核对整张表的范围，容量不足时不写入半张表。 */
    uint8_t *base = dhc_workspace_split(storage, table_storage_size(size),
                                        _Alignof(DhcTables), NULL);
    if (!base || size.levels > DHC_N_LEVELS_MAX) return NULL;
    DhcTables *T = (DhcTables *)base;
    memset(T, 0, sizeof(*T));
    T->cache = (SubCache *)(base + sizeof(*T));
    T->sub_cache = (Sub *)(base + sizeof(*T) + size.levels * sizeof(SubCache));
    T->cache[0] = (SubCache){0};
    memset(T->sub_cache, 0, size.subs * sizeof(Sub));
    const uint32_t L_MAX = 1u << B;

    uint32_t freq = 0;
    int      lv   = 1;

    /* 起始状态: 先发单档 {freq=1}, 之后从区间 s=0 起逐区间推进.
     * s 与 seg_left 的初值让首次 --seg_left==0 时进入 s=0. */
    int      s        = -1;
    uint32_t step     = 1;
    int      seg_left = 1;

    while (freq < L_MAX) {
        if ((unsigned)lv >= size.levels) return NULL;
        /* (a) 定档频 */
        freq += step;
        T->level_freq[lv] = (uint16_t)freq;

        /* (a') 2 的幂档点 → 记录截断数 + 映射辅助表.
         * 区间端点 2^(s+1) 恒为档点, 此分支每区间末尾必命中. */
        if ((freq & (freq - 1)) == 0) {
            const int b = dhc_highbit32(freq);
            T->lvl_base[b]      = (uint16_t)lv;
            T->n_levels_at_B[b] = (uint16_t)(lv + 1);
        }

        /* (b) 建该档 Sub 缓存 (带池越界防御) */
        if (T->sub_cache_used + DHC_MAX_SUBS_PER_SYM > size.subs) return NULL;
        s_build_level_cache(T, lv);
        T->sub_cache_used += T->cache[lv].n_subs;
        lv++;

        /* (c) 区间推进: k = clamp((s + 2 - t) / 2, 0, s) */
        if (--seg_left == 0) {
            s++;
            int k = s + 2 - DHC_QDENS_LOG2;
            k = (k > 0) ? (k >> 1) : 0;      /* 负数右移是 IB, 先钳 0 */
            if (k > s) k = s;
            T->lvl_kshift[s] = (uint8_t)k;
            step     = 1u << k;
            seg_left = 1 << (s - k);
        }
    }
    if ((unsigned)lv != size.levels ||
        T->sub_cache_used + DHC_MAX_SUBS_PER_SYM != size.subs) return NULL;
    T->n_levels = (uint16_t)lv;
    return T;
}

/* ============================================================
 * 块级接口
 * ============================================================ */

/* v0 的档位表随精度增大只追加新档。恢复代表频率后才能求和。
 * 文件解码仍直接使用头部声明的 B，由 dhc_build_subs 核对总量。 */
DhcStatus dhc_precision_from_levels(const DhcTables *T, const uint16_t levels[256], int *B)
{
    uint32_t sum = 0;
    unsigned symbols = 0;
    for (int i = 0; i < 256; ++i) {
        symbols += levels[i] != 0;
        if (levels[i] >= T->n_levels)
            return T->n_levels_at_B[DHC_B_MAX] ? DHC_INVALID_FORMAT : DHC_RESOURCE_ERROR;
        sum += T->level_freq[levels[i]];
    }
    if (symbols < 2) return DHC_INVALID_FORMAT;
    if (sum < (1u << DHC_B_MIN) || sum > (1u << DHC_B_MAX) || (sum & (sum - 1)))
        return DHC_INVALID_FORMAT;
    int bits = (int)dhc_highbit32(sum);
    if (!T->n_levels_at_B[bits]) return DHC_RESOURCE_ERROR;
    *B = bits;
    return DHC_OK;
}

void dhc_normalize_freq_quantized(
    const uint8_t *block, const DhcTables *T, int B, int n_bytes,
    uint16_t enc_bytes[256])
{
    uint32_t raw[256];
    dhc_count_raw(block, n_bytes, raw);
    dhc_normalize_counts(raw, T, B, n_bytes, enc_bytes);
}

void dhc_normalize_counts(
    const uint32_t raw[256], const DhcTables *T, int B, int n_bytes,
    uint16_t enc_bytes[256])
{
    normalize_levels(T, B, raw, n_bytes, enc_bytes);
}

/* L/2 < F < L 时，M = L - F，H = 2F - L。
 * F < 3L/4 时两段都小于 L/2，二进制分解后宽度至多 L/4，
 * 已满足最短前缀 2 位，直接复制缓存即可。
 * 令 j = floor(log2 M)，则 B - j = ceil(-log2(1 - F/L))。
 * M 段本来就满足宽度限制。H 段中宽度不小于 2^j 的模板
 * 恰好覆盖 [0, floor(H/2^j) * 2^j)，统一按 sigma 递增展开。
 * 同一排序桶内保留输入顺序，反序拼接这些区间可能产生零位自环。
 * 拆分同时减小 j、增加 ell，实际补位数 B - j - ell 不变。 */
static int s_append_dominant(Sub *out, int capacity, const SubCache *cc, int B, uint8_t symbol)
{
    const uint32_t L = 1u << B;
    const int j = dhc_highbit32(L - cc->F);
    const int width_count = (int)((2u * cc->F - L) >> j);
    int count = 0;
    for (int i = 0; i < cc->n_subs; ++i) {
        const Sub s = cc->subs[i];
        if (s.j + s.ell == B && s.j >= j) continue;
        if (count >= capacity) return -1;
        out[count] = s;
        out[count++].symbol = symbol;
    }
    if (width_count > capacity - count) return -1;
    for (int sigma = 0; sigma < width_count; ++sigma) {
        s_fill_sub(&out[count], j, B - j, (uint32_t)sigma, cc->F);
        out[count++].symbol = symbol;
    }
    return count;
}

#ifdef DHC_ENABLE_X86_OPT
/* 32 个档位压成 32 字节，只判断是否为零。饱和压缩不会把非法的
 * 非零档位变成零，后续仍以原来的 uint16_t 做范围检查。 */
static inline uint32_t s_present_mask(const uint16_t *levels)
{
    const __m256i lo = _mm256_loadu_si256((const __m256i *)levels);
    const __m256i hi = _mm256_loadu_si256((const __m256i *)(levels + 16));
    /* packs 在两个 128 位半区内各自拼接，交换中间两组以恢复符号顺序。 */
    const __m256i v = _mm256_permute4x64_epi64(_mm256_packs_epi16(lo, hi), 0xd8);
    return ~(uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, _mm256_setzero_si256()));
}
#elif defined(DHC_SUB_SSE2)
/* MSVC x64 基线指令集。两次饱和压缩仅检测零，保留 32 个符号的顺序。 */
static inline uint32_t s_present_mask(const uint16_t *levels)
{
    const __m128i a = _mm_loadu_si128((const __m128i *)levels);
    const __m128i b = _mm_loadu_si128((const __m128i *)(levels + 8));
    const __m128i c = _mm_loadu_si128((const __m128i *)(levels + 16));
    const __m128i d = _mm_loadu_si128((const __m128i *)(levels + 24));
    const __m128i z = _mm_setzero_si128();
    const unsigned lo = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_packs_epi16(a, b), z));
    const unsigned hi = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_packs_epi16(c, d), z));
    return ~(lo | (hi << 16));
}
#endif

int dhc_build_subs(const uint16_t enc_bytes[256], const DhcTables *T, int B,
                   Sub *all_subs, DhcSymbolTransform *transforms)
{
    if (B < DHC_B_MIN || B > DHC_B_MAX) return -1;
    const uint32_t L  = 1u << B;
    uint32_t total    = 0;
    int      n_subs   = 0;
    const int capacity = dhc_sub_limit(B);

#if defined(DHC_ENABLE_X86_OPT) || defined(DHC_SUB_SSE2)
    int base = 0;
    uint32_t present = s_present_mask(enc_bytes);
    for (;;) {
        while (!present) {
            base += 32;
            if (base == 256) break;
            present = s_present_mask(enc_bytes + base);
        }
        if (base == 256) break;
        const int b = base + (int)dhc_ctz32(present);
        present &= present - 1;
#else
    for (int b = 0; b < 256; b++) {
        if (enc_bytes[b] == 0) continue;
#endif

        if (enc_bytes[b] >= T->n_levels_at_B[B]) return -1;
        const SubCache *cc = &T->cache[enc_bytes[b]];
        if (!cc->n_subs || cc->n_subs > capacity - n_subs) return -1;
        if (transforms) {
            int max_nbBits = B - dhc_highbit32(cc->F);
            uint32_t threshold = cc->F << max_nbBits;
            transforms[b].deltaNbBits =
                ((uint32_t)max_nbBits << 16) - threshold;
            int32_t dFS = (int32_t)total - (int32_t)cc->F;
            transforms[b].deltaFindState = dFS;
        }
        total += cc->F;
        if (total > L) return -1;

        if (4u * cc->F >= 3u * L && cc->F < L) {
            int count = s_append_dominant(all_subs + n_subs, capacity - n_subs,
                                          cc, B, (uint8_t)b);
            if (count < 0) return -1;
            n_subs += count;
            continue;
        }

#if defined(DHC_ENABLE_X86_OPT) || defined(DHC_SUB_SSE2)
        /* 初始化每个模板前保证池内至少还剩 DHC_MAX_SUBS_PER_SYM 项，
         * 模板的 symbol 初值为零。只在输出有四项空间时整组写入，
         * 游标按实际项数推进，多写的尾项不参与构树。 */
        _Static_assert(sizeof(Sub) == 8 && offsetof(Sub, symbol) == 4 &&
                       DHC_MAX_SUBS_PER_SYM >= 4, "unexpected subchannel layout");
        if (cc->n_subs <= 4 && capacity - n_subs >= 4) {
#ifdef DHC_ENABLE_X86_OPT
            const __m256i subs = _mm256_loadu_si256((const __m256i *)cc->subs);
            const __m256i symbol = _mm256_set1_epi64x((int64_t)b << 32);
            _mm256_storeu_si256((__m256i *)(all_subs + n_subs), _mm256_or_si256(subs, symbol));
#else
            const __m128i symbol = _mm_set_epi32(b, 0, b, 0);
            const __m128i a = _mm_loadu_si128((const __m128i *)cc->subs);
            const __m128i c = _mm_loadu_si128((const __m128i *)(cc->subs + 2));
            _mm_storeu_si128((__m128i *)(all_subs + n_subs), _mm_or_si128(a, symbol));
            _mm_storeu_si128((__m128i *)(all_subs + n_subs + 2), _mm_or_si128(c, symbol));
#endif
            n_subs += (int)cc->n_subs;
            continue;
        }
#endif
        for (uint32_t i = 0; i < cc->n_subs; i++) {
            all_subs[n_subs + i] = cc->subs[i];
            all_subs[n_subs + i].symbol = (uint8_t)b;
        }
        n_subs += (int)cc->n_subs;
    }

    if (total != L) return -1;

    return n_subs;
}
