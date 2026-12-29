/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_decode_x86.h
 * @brief x86-64 四流解码循环，仅由 dhc_decode_engine.c 在表项布局确定后包含。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 *
 * 一次 DHC_X86_STEP 按一个状态索引访问同一条 8 字节记录。汇编分三次
 * 加载字段，逻辑上仍是一次查表。CL 是补读位数，CH 是实际输出长度。
 * ROL 将高位转到低端，BZHI 取补读位，XOR 清掉这些位。剩下的窗口
 * 等价于左移，最低标记位的位置给出本批累计消耗的位数。
 */
_Static_assert(sizeof(DhcDecCell) == 8 && offsetof(DhcDecCell, syms) == 0 &&
               offsetof(DhcDecCell, newBase) == 4 &&
               offsetof(DhcDecCell, nbBits) == 6 &&
               offsetof(DhcDecCell, outLen) == 7, "Unexpected decoder cell layout");
_Static_assert(DHC_MAIN_BITS == 11 && DHC_B_MAX <= 15 &&
               DHC_LOOKAHEAD_MAX_DEPTH == 4, "Recheck window and output bounds");

/* The state is a full-width index operand for x86 addressing. The two
 * early-clobber temporaries and the three read/write operands never
 * alias the table pointer. The store is visible through the memory clobber.
 */
#define DHC_X86_STEP(i) do {                                               \
    DHC_TRACE_BEGIN(op##i);                                                \
    uint32_t ctl, tmp;                                                     \
    __asm__(                                                               \
        "movzwl 6(%[tab],%[s],8), %%ecx\n\t"                               \
        "movl   (%[tab],%[s],8), %%edx\n\t"                                \
        "movzwl 4(%[tab],%[s],8), %k[s]\n\t"                               \
        "movl   %%edx, (%[out])\n\t"                                       \
        "rolq   %%cl, %[bits]\n\t"                                         \
        "movzbl %%ch, %%edx\n\t"                                           \
        "addq   %%rdx, %[out]\n\t"                                         \
        "bzhi   %%ecx, %k[bits], %%edx\n\t"                                \
        "addl   %%edx, %k[s]\n\t"                                          \
        "xorq   %%rdx, %[bits]"                                            \
        : [s] "+&r"(st##i), [out] "+&r"(op##i), [bits] "+&r"(w##i),        \
          "=&c"(ctl), "=&d"(tmp)                                           \
        : [tab] "r"(cells)                                                 \
        : "cc", "memory");                                                 \
    DHC_TRACE_END(op##i);                                                  \
} while (0)

#define DHC_X86_FOUR(f) f(0); f(1); f(2); f(3)
#define DHC_X86_INIT(i)                                                    \
    uintptr_t st##i = dc[i].state;                                         \
    uint8_t *op##i = dc[i].op;                                             \
    const char *ip##i = dc[i].bd.ptr;                                      \
    unsigned rest##i = dc[i].bd.bitsConsumed

#define DHC_X86_LIMIT(i) do {                                              \
    size_t o = (size_t)(dc[i].op_end - op##i) / 20;                        \
    size_t in = (size_t)(ip##i - dc[i].bd.start) / 8;                      \
    if (loops > o) loops = o;                                              \
    if (loops > in) loops = in;                                            \
} while (0)
#define DHC_X86_LOAD(i)                                                    \
    uint64_t w##i = (MEM_readLE64(ip##i) | 1ULL) << rest##i
#define DHC_X86_ADVANCE(i) do {                                            \
    unsigned used = (unsigned)__builtin_ctzll(w##i);                       \
    ip##i -= used >> 3;                                                    \
    rest##i = used & 7;                                                    \
} while (0)
#define DHC_X86_SAVE(i) do {                                               \
    dc[i].state = (uint32_t)st##i;                                         \
    dc[i].op = op##i;                                                      \
    dc[i].bd.ptr = ip##i;                                                  \
    dc[i].bd.bitsConsumed = rest##i;                                       \
    dc[i].bd.bitContainer = MEM_readLE64(ip##i);                           \
} while (0)

static __attribute__((noinline)) void
dhc_decode_bulk_x86(DecStreamCtx dc[4], const DhcDecCell *cells)
{
    /* Short streams may only have a partial window. Leave those, and
     * the final bytes of all other streams, to the original tail paths. */
    for (int i = 0; i < 4; ++i) {
        if (dc[i].bd.ptr - dc[i].bd.start < 8 || dc[i].bd.bitsConsumed > 7)
            return;
    }
    DHC_X86_FOUR(DHC_X86_INIT);
    for (;;) {
        /* Each table step takes at most 11 bits. Merging is legal only
         * when the next run covers all previous input bits, so the same
         * bound holds after lookahead. 7 + 5*11 = 62 < 64. Bit zero is
         * never consumed. Five stores per lane need at most 20 bytes. */
        size_t loops = SIZE_MAX;
        DHC_X86_FOUR(DHC_X86_LIMIT);
        if (loops == 0) break;
        do {
            DHC_X86_FOUR(DHC_X86_LOAD);
            DHC_X86_FOUR(DHC_X86_STEP);
            DHC_X86_FOUR(DHC_X86_STEP);
            DHC_X86_FOUR(DHC_X86_STEP);
            DHC_X86_FOUR(DHC_X86_STEP);
            DHC_X86_FOUR(DHC_X86_STEP);
            DHC_X86_FOUR(DHC_X86_ADVANCE);
        } while (--loops);
    }
    DHC_X86_FOUR(DHC_X86_SAVE);
}
#undef DHC_X86_FOUR
#undef DHC_X86_INIT
#undef DHC_X86_LIMIT
#undef DHC_X86_LOAD
#undef DHC_X86_STEP
#undef DHC_X86_ADVANCE
#undef DHC_X86_SAVE
