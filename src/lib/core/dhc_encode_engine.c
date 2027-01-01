/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_encode_engine.c
 * @brief 将不等深状态前缀展开到编码状态表，按四条流逆序编码。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 编码状态和状态表跨阶段存活。其后的临时区先用于建模，再用于四流编码。
 */

#include <string.h>
#include <limits.h>
#include <stdalign.h>

#include "dhc.h"
#include "dhc_encode_engine.h"
#include "dhc_model.h"
#include "dhc_tree.h"
#include "dhc_subchannel.h"   /* DHC_MAX_SUBS_PER_SYM */
#include "dhc_block_format.h"
#include "dhc_limits.h"
#include "dhc_profile.h"
#include "dhc_util.h"
#include <zstd/bitstream.h>
#ifdef DHC_ENABLE_X86_OPT
#include <immintrin.h>
#endif

_Static_assert(DHC_NB_STREAMS == 4 && DHC_B_MAX < 16,
               "recheck the two-stream output bound");
/* 包括每路的终态、结束位和快速刷新时写入的完整机器字。 */
static inline size_t stream_capacity(size_t max_len, unsigned B)
{
    size_t bits = (max_len + 1) * B + 1;
    size_t bound = (bits + 7) / 8 + sizeof(size_t) + 1;
    /* 段间步长取整到缓存行。 */
    return (bound + DHC_BUFFER_ALIGNMENT - 1) & ~(size_t)(DHC_BUFFER_ALIGNMENT - 1);
}

/* 两路预留满足 2 * stride <= 15*n/16 + 160。原长至少 4096 时，
 * 按完整块推荐容量分配的输出可以借用前两路。对较短输入也保留
 * 四路空间上界，确保最大块长的查询结果能覆盖全部更短的块。 */
static size_t stream_scratch(unsigned bits, size_t max_src_size)
{
    size_t len = (max_src_size + 3) / 4;
    size_t small = 4 * stream_capacity(len < 1024 ? len : 1024, bits);
    size_t large = 2 * stream_capacity(len, bits);
    return DHC_ALIGNED_BYTES(small > large ? small : large, DHC_BUFFER_ALIGNMENT);
}

size_t dhc_encode_scratch(int B, uint32_t src_size)
{
    if (B < DHC_B_MIN || B > DHC_B_MAX) return 0;
    size_t live = DHC_ALIGNED_BYTES(sizeof(DhcEncCtx), alignof(DhcEncCtx)) +
                  DHC_ALIGNED_BYTES(sizeof(uint16_t) << B, alignof(uint16_t));
    size_t tree = DHC_ALIGNED_BYTES(sizeof(Sub) * dhc_sub_limit(B), alignof(Sub)) + dhc_tree_scratch(B);
    size_t streams = stream_scratch((unsigned)B, src_size);
    return live + (tree > streams ? tree : streams);
}

/* ===================================================================
 * dhc_build_enc_tables
 * =================================================================== */
MEM_STATIC void dhc_build_enc_tables(DhcEncCtx *ectx, const DhcCtx *ctx)
{
    const int B = ctx->B;
    const int  n_subs   = ctx->n_subs;
    const Sub * restrict all_subs = ctx->all_subs;
    uint16_t  * restrict tab = ectx->stateTable_fse;
    const DhcSymbolTransform * restrict stt = ectx->symbolTT_fse;

    for (int i = 0; i < n_subs; i++) {
        const Sub s = all_subs[i];
        const uint32_t n_uniq = 1u << s.j;
        const uint16_t sigma  = (uint16_t)((s.sigma  + (1ULL << s.ell)) << s.j);
        const uint16_t state  = (uint16_t)((s.code_c << s.j) + (1ULL << B));
        /* 先算完整偏移。deltaFindState 允许为负，sigma 单独可能超过表长。 */
        const int32_t offset = (int32_t)sigma + stt[s.symbol].deltaFindState;
        uint16_t * restrict dst = tab + offset;

        for (uint32_t j = 0; j < n_uniq; j++)
            dst[j] = (uint16_t)(state + j);
    }
}

/* ===================================================================
 * dhc_skipzero: 编码起始阶段跳过前导零
 * -------------------------------------------------------------------
 * 在压缩最开始的预热阶段被循环调用 (每流各自), 直到写入首个 1 为止:
 *   return 1 -> 当前有效位仍全为 0, 继续跳零
 *   return 0 -> 撞到首个有效 1, 前导零阶段结束, 转入正常写入
 * 跳零流的 flush 由本函数内部负责 (else 分支的整字节 flush)。
 * =================================================================== */
MEM_STATIC int dhc_skipzero(BIT_CStream_t* bitC)
{
    unsigned const ctz = ctz_u64(bitC->bitContainer);   /* 全零安全, 返回 64 */
    if (ctz >= bitC->bitPos) {
        /* 有效区间 [0, bitPos) 全为 0: 清零而非右移,
         * 否则 return 1 后下一批 bits |= (...)<<0 会与高位垃圾做或运算而污染 */
        bitC->bitContainer = 0;
        bitC->bitPos = 0;
        return 1;
    } else {
        /* 低 ctz 位是前导零, 砍掉; 第 ctz 位是首个有效 1 */
        bitC->bitContainer >>= ctz;      /* ctz < bitPos <= 63, 移位安全 */
        bitC->bitPos       -= ctz;
        if (bitC->bitPos >= 8) {
            BIT_flushBitsFast(bitC);         /* 刷整字节, 尾部残留留给 closeCStream */
        }
        return 0;
    }
}

/* ===================================================================
 * 编码内部宏 (热路径)
 * =================================================================== */
#ifdef DHC_ENABLE_X86_OPT
#define DHC_APPEND(n, nb) BIT_addBitsFast(&bc##n, _bzhi_u32(st##n, nb), nb)
#define DHC_NEXT(st, nb, tr) stab[((st) >> (nb)) + (uint32_t)(tr).deltaFindState]

/* 状态转移仍是四条独立的标量依赖链，只有位流写入需要跨路打包。 */
typedef struct {
    uint32_t value;
    uint32_t count;
} DhcEncBits;

MEM_STATIC DhcEncBits dhc_take_bits(uint32_t *state, DhcSymbolTransform tr,
                                    const uint16_t *stab)
{
    const uint32_t st = *state;
    const uint32_t nb = (st + tr.deltaNbBits) >> 16;
    const DhcEncBits bits = { _bzhi_u32(st, nb), nb };
    *state = DHC_NEXT(st, nb, tr);
    return bits;
}
#else
#if defined(__aarch64__) || defined(_M_ARM64)
/* 复用查表所需的高位，异或消去它们。nb 为零时同样得到零。 */
#define DHC_APPEND(n, nb) BIT_addBitsFast(&bc##n, st##n ^ ((st##n >> (nb)) << (nb)), nb)
#else
#define DHC_APPEND(n, nb) BIT_addBitsFast(&bc##n, st##n & ((1u << (nb)) - 1u), nb)
#endif
#define DHC_NEXT(st, nb, tr) stab[(int32_t)((st) >> (nb)) + (tr).deltaFindState]
#endif

/* 先写状态低 nb 位，再用其余高位查编码表。deltaFindState 可能为负，
 * 优化路径的无符号加法按 2^32 取模，最终下标与通用路径一致。 */
#define DHC_ENC_SYMBOL(n, sym) do {                                          \
    const DhcSymbolTransform tr = tt[(sym)];                                 \
    const uint32_t nb = ((uint32_t)st##n + tr.deltaNbBits) >> 16;            \
    DHC_APPEND(n, nb);                                                       \
    st##n = DHC_NEXT(st##n, nb, tr);                                        \
} while (0)
#define DHC_ENC(n, ii) DHC_ENC_SYMBOL(n, base##n[ii])

/* 四路缓冲分别刷新整字节，调用前由编码器保证缓冲空间。 */
#define DHC_FLUSH(n)                                                          \
    do {                                                                      \
        BIT_flushBitsFast(&bc##n);                                                \
    } while (0)

/* 跳零门控: 标记为真调 dhc_skipzero (内部管 flush), 否则正常 flush。
 * dhc_skipzero 返回值直接赋回标记 (1=继续跳, 0=撞 1 结束)。 */
#define DHC_SKIP_OR_FLUSH(n)                                                  \
    do {                                                                      \
        if (skip##n) skip##n = dhc_skipzero(&bc##n);                          \
        else         BIT_flushBitsFast(&bc##n);                                   \
    } while (0)

/* 预热时每两步刷新。主循环在 4*B + 7 < 64 时每四步刷新一次。 */
#define DHC_B_FITS(B) (3 * (B) + 7 <= (int)(sizeof(size_t) * 8))

/* 直接写入时，第 0 路已就位，第 1 路前移可能重叠。
 * 其余码流都在独立的临时缓冲区。 */
MEM_STATIC void dhc_store_stream(uint8_t *dst, const char *src, size_t size,
                                 int stream, int direct)
{
    if (direct && stream == 0) return;
    if (direct && stream == 1)
        memmove(dst, src, size);
    else
        memcpy(dst, src, size);
}

/* 输出只够容纳最终结果，且临时区放不下四路时，每次复用一段。
 * 仍按原有顺序逆向编码各段，省略的前导零和结束标记保持不变。 */
static int encode_serial(DhcWorkspace scratch, size_t stride, const DhcEncCtx *enc,
                         const uint8_t *src, const int starts[5], int B,
                         uint8_t *dst, int capacity, uint32_t sizes[4])
{
    uint8_t *tmp = dhc_workspace_split(scratch, stride, DHC_BUFFER_ALIGNMENT, NULL);
    if (!tmp) return -1;
    const DhcSymbolTransform *tt = enc->symbolTT_fse;
    const uint16_t *stab = enc->stateTable_fse;
    int total = 0;
    for (int s = 0; s < 4; ++s) {
        sizes[s] = 0;
        if (starts[s] == starts[s + 1]) continue;
        BIT_CStream_t bc0;
        if (BIT_initCStream(&bc0, tmp, stride) != 0) return -1;
        uint32_t st0 = 1u << B;
        int skip0 = 1;
        for (int i = starts[s + 1]; i > starts[s]; --i) {
            DHC_ENC_SYMBOL(0, src[i - 1]);
            DHC_SKIP_OR_FLUSH(0);
        }
        BIT_addBits(&bc0, st0, B);
        size_t written = BIT_closeCStream(&bc0);
        if (!written || written > (size_t)(capacity - total)) return -1;
        memcpy(dst + total, tmp, written);
        sizes[s] = (uint32_t)written;
        total += (int)written;
    }
    return total;
}

/* ===================================================================
 * 4 流并行编码
 * =================================================================== */
MEM_STATIC int dhc_encode_phase(DhcWorkspace scratch, const DhcEncCtx *ectx,
                            const uint8_t *src, int src_size, int B,
                            uint8_t *payload, int payload_cap,
                            uint32_t *stream_sizes)
{
#if DHC_NB_STREAMS != 4
#error "dhc_encode_phase is hard-unrolled for exactly 4 streams"
#endif
    if (payload_cap < 0 || src_size <= 0 || src_size > INT_MAX - 3) return -1;
    if (!DHC_B_FITS(B))      return -1;

    /* ---- 冷路径: 段划分 ---- */
    int seg_size = (src_size + 3) / 4;
    int seg_starts[5];
    for (int s = 0; s < 4; s++) {
        int start = s * seg_size;
        seg_starts[s] = (start > src_size) ? src_size : start;
    }
    seg_starts[4] = src_size;

    const int len0 = seg_starts[1] - seg_starts[0];
    const int len1 = seg_starts[2] - seg_starts[1];
    const int len2 = seg_starts[3] - seg_starts[2];
    const int len3 = seg_starts[4] - seg_starts[3];
    const int max_len = len0;      /* 本划分下 len0 恒为最大 */
    const int min_len = len3;      /* len3 恒为最小 */

    /* 每符号最多写 B 位，末尾还有 B 位状态和 1 位结束标记。
     * 快速刷新会写完整机器字，关闭时还要留出一字节余量。
     * 工作区与调用者提供的最终输出容量分别校验，热循环无需分支。 */
    size_t per_stream_cap = stream_capacity((size_t)max_len, (unsigned)B);

    /* 必须在写入第一个机器字前核对完整上界。前两路可以借用最终输出，
     * 第一路就地保留，第二路关闭后前移。其余两路始终独立于输出。 */
    const int direct = 2 * per_stream_cap <= (size_t)payload_cap;
    uint8_t *tmp_buf = dhc_workspace_split(scratch, per_stream_cap * (direct ? 2 : 4),
                                           DHC_BUFFER_ALIGNMENT, NULL);
    if (!tmp_buf && !direct)
        return encode_serial(scratch, per_stream_cap, ectx, src, seg_starts, B,
                             payload, payload_cap, stream_sizes);
    if (!tmp_buf) return -1;
    uint8_t *first = direct ? payload : tmp_buf;
    uint8_t *last = direct ? tmp_buf : tmp_buf + 2 * per_stream_cap;

    /* ---- 空流也初始化 (代价可忽略), 换热路径无分支; 收尾时跳过 ---- */
    BIT_CStream_t bc0, bc1, bc2, bc3;
    if (BIT_initCStream(&bc0, first, per_stream_cap) != 0 ||
        BIT_initCStream(&bc1, first + per_stream_cap, per_stream_cap) != 0 ||
        BIT_initCStream(&bc2, last, per_stream_cap) != 0 ||
        BIT_initCStream(&bc3, last + per_stream_cap, per_stream_cap) != 0)
        return -1;

    /* ---- Tier 0: 每符号只读 ---- */
    const uint8_t *base0 = src + seg_starts[0];
    const uint8_t *base1 = src + seg_starts[1];
    const uint8_t *base2 = src + seg_starts[2];
    const uint8_t *base3 = src + seg_starts[3];
    const DhcSymbolTransform *tt   = ectx->symbolTT_fse;
    const uint16_t     *stab = ectx->stateTable_fse;
    const uint16_t      msb  = (uint16_t)(1u << B);

    /* ---- Tier 1: 每符号 RMW 热值, 提升为标量 ---- */
#if defined(DHC_ENABLE_X86_OPT) || defined(__aarch64__) || defined(_M_ARM64)
    /* ARM64 热循环使用原生 32 位运算。查表时仍读取 16 位状态。 */
    uint32_t st0 = msb, st1 = msb, st2 = msb, st3 = msb;
#else
    uint16_t st0 = msb, st1 = msb, st2 = msb, st3 = msb;
#endif

    #define ENC_SAFE(n, ii)  do { if ((ii) < len##n) DHC_ENC(n, ii); } while (0)
    #define ENC_ALL_SAFE(ii) do { ENC_SAFE(0,ii); ENC_SAFE(1,ii);            \
                                  ENC_SAFE(2,ii); ENC_SAFE(3,ii); } while (0)
    #define ENC_ALL_FAST(ii) do { DHC_ENC(0,ii); DHC_ENC(1,ii);              \
                                  DHC_ENC(2,ii); DHC_ENC(3,ii); } while (0)
    #define FLUSH_ALL() do { DHC_FLUSH(0); DHC_FLUSH(1);                     \
                             DHC_FLUSH(2); DHC_FLUSH(3); } while (0)
    #define SKIP_OR_FLUSH_ALL() do { DHC_SKIP_OR_FLUSH(0); DHC_SKIP_OR_FLUSH(1); \
                                     DHC_SKIP_OR_FLUSH(2); DHC_SKIP_OR_FLUSH(3); } while (0)

    /* 每流独立跳零标记: 空流 (len==0) 直接标记为已完成, 不参与跳零 */
    int skip0 = (len0 > 0), skip1 = (len1 > 0),
        skip2 = (len2 > 0), skip3 = (len3 > 0);

    int i = (max_len - 1) | 3;

    /* ---- 预热阶段: 尾部对齐区, 带长度判断 ---- */
    for (; i >= min_len; i -= 4) {
        ENC_ALL_SAFE(i);   ENC_ALL_SAFE(i-1);
        SKIP_OR_FLUSH_ALL();
        ENC_ALL_SAFE(i-2); ENC_ALL_SAFE(i-3);
        SKIP_OR_FLUSH_ALL();
    }

    /* ---- 预热阶段: 核心区 (若仍有流在跳零), 带跳零门控 ---- */
    for (; i > 0 && (skip0 | skip1 | skip2 | skip3); i -= 4) {
        ENC_ALL_FAST(i);   ENC_ALL_FAST(i-1);
        SKIP_OR_FLUSH_ALL();
        ENC_ALL_FAST(i-2); ENC_ALL_FAST(i-3);
        SKIP_OR_FLUSH_ALL();
    }

    /* 预热后四路均有四个可读符号。每路已有 0..7 位，最多追加 4*B 位。 */
    if (4 * B + 7 < 64) {
#ifdef DHC_ENABLE_X86_OPT
        /* 每个 64 位通道对应一条码流。各自的位数和写指针可以不同，
         * 以整字节刷新后只保留各路余下的低 0..7 位。 */
        __m256i window = _mm256_setr_epi64x(bc0.bitContainer, bc1.bitContainer,
                                            bc2.bitContainer, bc3.bitContainer);
        __m256i pos = _mm256_setr_epi64x(bc0.bitPos, bc1.bitPos, bc2.bitPos, bc3.bitPos);
        const __m256i low3 = _mm256_set1_epi64x(7);
        for (int j = i; j > 0; j -= 4) {
            #pragma GCC unroll 4
            for (int k = 0; k < 4; ++k) {
                const DhcEncBits a = dhc_take_bits(&st0, tt[base0[j-k]], stab);
                const DhcEncBits b = dhc_take_bits(&st1, tt[base1[j-k]], stab);
                const DhcEncBits c = dhc_take_bits(&st2, tt[base2[j-k]], stab);
                const DhcEncBits d = dhc_take_bits(&st3, tt[base3[j-k]], stab);
                const __m256i value = _mm256_cvtepu32_epi64(
                    _mm_setr_epi32(a.value, b.value, c.value, d.value));
                const __m256i count = _mm256_cvtepu32_epi64(
                    _mm_setr_epi32(a.count, b.count, c.count, d.count));
                window = _mm256_or_si256(window, _mm256_sllv_epi64(value, pos));
                pos = _mm256_add_epi64(pos, count);
            }

            /* 和 BIT_flushBitsFast 一样，每路缓冲都已预留整字写入空间。 */
            const __m256i bytes = _mm256_srli_epi64(pos, 3);
            #define DHC_FLUSH_LANE(n) do {                                    \
                MEM_writeLE64(bc##n.ptr, _mm256_extract_epi64(window, n));     \
                bc##n.ptr += _mm256_extract_epi64(bytes, n);                  \
            } while (0)
            DHC_FLUSH_LANE(0); DHC_FLUSH_LANE(1);
            DHC_FLUSH_LANE(2); DHC_FLUSH_LANE(3);
            #undef DHC_FLUSH_LANE
            window = _mm256_srlv_epi64(window, _mm256_andnot_si256(low3, pos));
            pos = _mm256_and_si256(pos, low3);
        }
        #define DHC_SAVE_LANE(n) do {                                         \
            bc##n.bitContainer = (size_t)_mm256_extract_epi64(window, n);      \
            bc##n.bitPos = (unsigned)_mm256_extract_epi64(pos, n);            \
        } while (0)
        DHC_SAVE_LANE(0); DHC_SAVE_LANE(1);
        DHC_SAVE_LANE(2); DHC_SAVE_LANE(3);
        #undef DHC_SAVE_LANE
#else
        /* 小端读入后从高字节到低字节处理，与逆序访问相同。 */
        #define DHC_WORD(n) MEM_readLE32(base##n + j - 3)
        #define DHC_BYTE(n, shift) DHC_ENC_SYMBOL(n, (uint8_t)(bytes##n >> (shift)))
        for (int j = i; j > 0; j -= 4) {
            uint32_t bytes0 = DHC_WORD(0); DHC_BYTE(0, 24);
            uint32_t bytes1 = DHC_WORD(1); DHC_BYTE(1, 24);
            uint32_t bytes2 = DHC_WORD(2); DHC_BYTE(2, 24);
            uint32_t bytes3 = DHC_WORD(3); DHC_BYTE(3, 24);
            DHC_BYTE(0, 16); DHC_BYTE(1, 16); DHC_BYTE(2, 16); DHC_BYTE(3, 16);
            DHC_BYTE(0,  8); DHC_BYTE(1,  8); DHC_BYTE(2,  8); DHC_BYTE(3,  8);
            DHC_BYTE(0,  0); DHC_FLUSH(0);
            DHC_BYTE(1,  0); DHC_FLUSH(1);
            DHC_BYTE(2,  0); DHC_FLUSH(2);
            DHC_BYTE(3,  0); DHC_FLUSH(3);
        }
        #undef DHC_BYTE
        #undef DHC_WORD
#endif
    } else {
        for (; i > 0; i -= 4) {
            ENC_ALL_FAST(i);   ENC_ALL_FAST(i-1);
            FLUSH_ALL();
            ENC_ALL_FAST(i-2); ENC_ALL_FAST(i-3);
            FLUSH_ALL();
        }
    }

    #undef ENC_SAFE
    #undef ENC_ALL_SAFE
    #undef ENC_ALL_FAST
    #undef FLUSH_ALL
    #undef SKIP_OR_FLUSH_ALL

    /* 写入每路终态的低 B 位，关闭位流，再按原文分段顺序拼接。 */
    int total_written = 0;
    #define DHC_CLOSE(n)                                                      \
        do {                                                                  \
            if (len##n > 0) {                                                 \
                BIT_addBits(&bc##n, st##n, B);                                \
                size_t _cs = BIT_closeCStream(&bc##n);                        \
                if (!_cs || _cs > (size_t)(payload_cap - total_written)) return -1; \
                stream_sizes[n] = (uint32_t)_cs;                              \
                dhc_store_stream(payload + total_written, bc##n.startPtr,     \
                                 _cs, n, direct);                             \
                total_written += (int)_cs;                                    \
            } else stream_sizes[n] = 0;                                       \
        } while (0)

    DHC_CLOSE(0); DHC_CLOSE(1); DHC_CLOSE(2); DHC_CLOSE(3);
    #undef DHC_CLOSE

    return total_written;
}

size_t dhc_ctable_scratch_size(unsigned bits, size_t max_src_size)
{
    if (bits < DHC_B_MIN || bits > DHC_B_MAX || max_src_size > DHC_BLOCK_MAX_SIZE)
        return 0;
    return stream_scratch(bits, max_src_size);
}

int dhc_prepare_encoder(DhcCtx *ctx, DhcWorkspace scratch,
                        const uint16_t levels[256], DhcEncCtx *ectx)
{
    const int B = ctx->B;
    DHC_PROFILE_TIME(tB);
    memset(ectx->symbolTT_fse, 0, sizeof(ectx->symbolTT_fse));
    memset(ectx->stateTable_fse, 0, sizeof(uint16_t) << B);

    /* 编码表生成后不再读取子信道，四流临时缓冲复用整段建模空间。 */
    DhcWorkspace tree;
    ctx->all_subs = dhc_workspace_split(scratch, sizeof(Sub) * dhc_sub_limit(B),
                                         alignof(Sub), &tree);
    if (!ctx->all_subs) return -1;

    if (dhc_build_model(tree, levels, ctx, ectx->symbolTT_fse) < 0) {
        ctx->all_subs = NULL;
        return -1;
    }
    DHC_PROFILE_TIME(tC);
    DHC_PROFILE_ADD(enc_build_dhc, tC - tB);

    /* --- 建表阶段 --- */
    DHC_PROFILE_TIME(t0);
    dhc_build_enc_tables(ectx, ctx);
    ctx->all_subs = NULL;
    DHC_PROFILE_ADD(enc_table, dhc_now_sec() - t0);

    return 0;
}

int dhc_encode_ans_block(DhcCtx *ctx, const uint8_t *src, int src_size,
                         const uint16_t levels[DHC_LEVEL_COUNT],
                         const DhcCTable *prepared,
                         uint8_t *payload, int payload_cap,
                         uint32_t stream_sizes[DHC_NB_STREAMS])
{
    if (!ctx || !src || (!levels && !prepared) || !payload || !stream_sizes) return -1;
    DhcWorkspace scratch = ctx->scratch;
    const int B = ctx->B;
    if (B < DHC_B_MIN || B > DHC_B_MAX) return -1;

    const DhcEncCtx *enc;
    if (prepared) {
        enc = &prepared->enc;
    } else {
        DhcEncCtx *tmp = dhc_workspace_split(scratch, sizeof(*tmp), alignof(DhcEncCtx), &scratch);
        if (!tmp) return -1;
        tmp->stateTable_fse = dhc_workspace_split(scratch, sizeof(uint16_t) << B,
                                                   alignof(uint16_t), &scratch);
        if (!tmp->stateTable_fse) return -1;
        if (dhc_prepare_encoder(ctx, scratch, levels, tmp) < 0) return -1;
        enc = tmp;
    }

    DHC_PROFILE_TIME(start);
    int written = dhc_encode_phase(scratch, enc, src, src_size, B, payload,
                                    payload_cap, stream_sizes);
    DHC_PROFILE_ADD(enc_stream, dhc_now_sec() - start);
    return written;
}
