/* SPDX-License-Identifier: MIT */
/* Check the full B-bit state graph before decoder lookahead. */
#include "dhc_model.h"
#include "dhc_tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        return 1; \
    } \
} while (0)

enum { MAX_STATES = 1 << DHC_B_MAX };
static const DhcTables *tables;
static Sub subs[DHC_MAX_TOTAL_SUBS];

static int level_of(int f)
{
    for (int i = 1; i < tables->n_levels; ++i)
        if (tables->level_freq[i] == f) return i;
    return 0;
}

/* Cross the 8-, 16- and 32-lane boundaries with empty groups in between.
 * Sixteen unit frequencies exactly fill the B=4 workspace. */
static int check_symbol_order(void)
{
    static const uint8_t symbols[] = {
        0, 7, 8, 15, 16, 23, 24, 31, 32, 63, 128, 159, 224, 239, 240, 255
    };
    uint16_t levels[256] = {0};
    Sub out[17] = {0};
    out[16].symbol = 0xa5;
    for (int i = 0; i < 16; ++i) levels[symbols[i]] = (uint16_t)level_of(1);
    CHECK(dhc_build_subs(levels, tables, 4, out, NULL) == 16);
    for (int i = 0; i < 16; ++i) CHECK(out[i].symbol == symbols[i]);
    CHECK(out[16].symbol == 0xa5);

    /* The byte mask must not silently skip invalid high-bit levels. */
    levels[95] = UINT16_MAX;
    CHECK(dhc_build_subs(levels, tables, 4, out, NULL) < 0);
    CHECK(out[16].symbol == 0xa5);
    return 0;
}

/* Check every cached frequency, including those whose complement needs
 * several symbols. Verify the bounds used by both workspace calculators. */
/* Minimize independent linear upper bounds on any set of normal symbols. */
static int normal_limit(int states, int symbols)
{
    static const int slope[] = {2, 7, 26, 100};
    static const int bias[] = {1, 11, 68, 364};
    int best = states;
    for (int i = 0; i < 4; ++i) {
        int limit = (states + symbols * bias[i]) / slope[i];
        if (limit < best) best = limit;
    }
    return best;
}

static int check_levels(int B)
{
    const int L = 1 << B;
    const int d = B > DHC_MAIN_BITS ? B - DHC_MAIN_BITS : 0;
    CHECK(normal_limit(L, 256) <= dhc_sub_limit(B));
    CHECK(tables->n_levels_at_B[B] && tables->n_levels_at_B[B] <= tables->n_levels);
    CHECK(tables->level_freq[tables->n_levels_at_B[B] - 1] == L);
    for (int i = 1; i < tables->n_levels_at_B[B]; ++i) {
        const SubCache *cc = &tables->cache[i];
        const int F = cc->F;
        CHECK(F && F == tables->level_freq[i]);
        CHECK(cc->n_subs <= normal_limit(F, 1));
        CHECK(cc->n_subs && cc->n_subs <= DHC_MAX_SUBS_PER_SYM);
        CHECK(cc->subs + cc->n_subs <= tables->sub_cache + tables->sub_cache_used);
        int long_count = 0, long_width = 0;
        for (int k = 0; k < cc->n_subs; ++k) {
            if (cc->subs[k].j >= d) continue;
            long_width += 1 << cc->subs[k].j;
            ++long_count;
        }
        if (d) CHECK(long_width <= (1 << d) + (1 << (d-1)) - (1 << (d/2)));
        CHECK(long_count <= d + 1);
        if (2 * F <= L || F == L) continue;

        uint16_t levels[256] = {0};
        levels[0] = (uint16_t)i;
        for (int bit = 0; bit < B; ++bit)
            if ((L - F) & (1 << bit)) levels[bit + 1] = (uint16_t)level_of(1 << bit);
        int count = dhc_build_subs(levels, tables, B, subs, NULL);
        CHECK(count > 0 && count <= DHC_MAX_TOTAL_SUBS);
        int used = 0, sum = 0, expanded_long = 0, expanded_width = 0;
        while (used < count && subs[used].symbol == 0) {
            const Sub s = subs[used];
            CHECK((1 << s.j) <= L - F);
            expanded_long += s.j < d;
            if (s.j < d) expanded_width += 1 << s.j;
            sum += 1 << s.j;
            if (4 * F < 3 * L) {
                CHECK(used < cc->n_subs);
                const Sub old = cc->subs[used];
                CHECK(s.j == old.j && s.ell == old.ell && s.sigma == old.sigma &&
                      s.code_c == old.code_c);
            }
            ++used;
        }
        CHECK(sum == F && used <= cc->n_subs + DHC_MAX_EXPANSION);
        CHECK(expanded_long == long_count && expanded_width == long_width);
        CHECK(used + normal_limit(L - F, 255) <= dhc_sub_limit(B));
    }
    return 0;
}

static int check_model(DhcCtx *ctx, int dominant, int second, int third)
{
    const int B = ctx->B, L = 1 << B;
    const int F = L - second - third;
    uint16_t levels[256] = {0};
    DhcSymbolTransform tt[256];
    static int next[MAX_STATES], mark[MAX_STATES], encoder[MAX_STATES], queue[MAX_STATES];
    const int alphabet[] = {dominant, 1, 2};
    levels[dominant] = (uint16_t)level_of(F);
    levels[1] = (uint16_t)level_of(second);
    levels[2] = (uint16_t)level_of(third);
    CHECK(levels[dominant] && levels[1] && (!third || levels[2]));
    CHECK(dhc_build_model(ctx->scratch, levels, ctx, tt) == 0);
    for (int x = 0; x < L; ++x) {
        next[x] = -2;
        encoder[x] = mark[x] = -1;
    }

    /* Width <= L - F is equivalent to k >= ceil(-log2(1 - F/L)). */
    for (int i = 0; i < ctx->n_subs; ++i) {
        const Sub s = subs[i];
        const int width = 1 << s.j;
        const int bits = B - s.j - s.ell;
        const int offset = ((s.sigma + (1 << s.ell)) << s.j) + tt[s.symbol].deltaFindState;
        CHECK(bits >= 0 && offset >= 0 && offset + width <= L);
        if (s.symbol == dominant && 2 * F > L) CHECK(width <= L - F);
        for (int r = 0; r < width; ++r) {
            int x = (s.code_c << s.j) + r;
            int y = (s.sigma << s.j) + r;
            CHECK(x < L && next[x] == -2 && encoder[offset + r] == -1);
            next[x] = bits ? -1 : y;
            encoder[offset + r] = x;
        }
    }
    /* A change of direction alone is harmless. Follow all zero-bit edges. */
    for (int i = 0; i < L; ++i) {
        int x = i;
        CHECK(next[i] != -2);
        while (x >= 0 && mark[x] < 0) {
            mark[x] = i;
            x = next[x];
        }
        CHECK(x < 0 || mark[x] != i);
    }

    /* Explore every symbol from each state reachable from the encoder's L. */
    memset(mark, 0, (size_t)L * sizeof(*mark));
    int tail = 1;
    queue[0] = 0;
    mark[0] = 1;
    for (int i = 0; i < tail; ++i) {
        uint32_t x = (uint32_t)(L + queue[i]);
        for (int k = 0; k < (third ? 3 : 2); ++k) {
            const DhcSymbolTransform tr = tt[alphabet[k]];
            unsigned bits = (x + tr.deltaNbBits) >> 16;
            int p = (int)(x >> bits) + tr.deltaFindState;
            CHECK(p >= 0 && p < L && encoder[p] >= 0);
            if (!mark[encoder[p]]) {
                mark[encoder[p]] = 1;
                queue[tail++] = encoder[p];
            }
        }
    }
    CHECK(tail == L);
    return 0;
}

int main(void)
{
    DhcCtx ctx = {0};
    ctx.all_subs = subs;
    const size_t bytes = dhc_table_workspace(DHC_B_MAX);
    DhcWorkspace cache = {malloc(bytes), bytes};
    tables = dhc_tables_create(cache, DHC_B_MAX);
    CHECK(tables);
    ctx.dhc_cache = tables;
    CHECK(check_symbol_order() == 0);
    ctx.scratch.capacity = dhc_tree_scratch(DHC_B_MAX);
    ctx.scratch.base = malloc(ctx.scratch.capacity);
    CHECK(ctx.scratch.base);
    for (int B = DHC_B_MIN; B <= DHC_B_MAX; ++B) {
        ctx.B = B;
        CHECK(check_levels(B) == 0);
        int L = 1 << B;
        for (int i = 1; i < tables->n_levels_at_B[B]; ++i) {
            int f = tables->level_freq[i];
            if (f <= L / 2 || f == L || !level_of(L - f)) continue;
            CHECK(check_model(&ctx, 0, L - f, 0) == 0);
            CHECK(check_model(&ctx, 255, L - f, 0) == 0);
        }
    }
    /* Prob98 and Prob99 models that had cycles with reversed equal-bucket order. */
    ctx.B = 14;
    CHECK(check_model(&ctx, 0, 304, 16) == 0);
    CHECK(check_model(&ctx, 255, 184, 8) == 0);
    free(ctx.scratch.base);
    free(cache.base);
    return 0;
}
