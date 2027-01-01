/* SPDX-License-Identifier: MIT
 * Companion experiment for the DHC technical report. Uses the actual
 * constructor. Only the check below knows the implicit binary heap layout.
 */
#include "dhc_subchannel.h"
#include "dhc_tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const DhcTables *tables;
static Sub leaves[DHC_MAX_TOTAL_SUBS];
static unsigned weight[2u << DHC_B_MAX];

static int check_tree(const Sub *s, int n, int B, int local, unsigned total)
{
    if (n <= 0) return 0;
    int max_depth = 0;
    for (int i = 0; i < n; ++i) {
        if (s[i].j > B || s[i].ell > B - s[i].j) return 0;
        int d = local ? s[i].ell : B - s[i].j;
        if (d > max_depth) max_depth = d;
    }
    unsigned limit = 2u << max_depth;
    memset(weight, 0, limit * sizeof(*weight));
    for (int i = 0; i < n; ++i) {
        int d = local ? s[i].ell : B - s[i].j;
        unsigned c = local ? s[i].sigma : s[i].code_c;
        if (c >= (1u << d)) return 0;
        unsigned index = (1u << d) + c;
        if (weight[index]) return 0;
        weight[index] = 1u << s[i].j;
    }
    for (unsigned i = limit / 2 - 1; i > 0; --i) {
        unsigned a = weight[2*i], b = weight[2*i + 1];
        if ((!a != !b) || (a && weight[i])) return 0;
        weight[i] += a + b;
    }
    if (weight[1] != total) return 0;

    /* Non-root nodes in depth then prefix order. Fullness above guarantees
     * adjacent siblings. A nonincreasing order witnesses Gallager's test.
     * Failure of THIS order alone would not exclude some other witness. */
    unsigned previous = total;
    for (unsigned i = 2; i < limit; ++i) {
        if (!weight[i]) continue;
        if (weight[i] > previous) return 0;
        previous = weight[i];
    }
    return 1;
}

int main(void)
{
    size_t bytes = dhc_table_workspace(DHC_B_MAX);
    DhcWorkspace storage = {malloc(bytes), bytes};
    size_t scratch = dhc_tree_scratch(DHC_B_MAX);
    DhcWorkspace tree = {malloc(scratch), scratch};
    tables = dhc_tables_create(storage, DHC_B_MAX);
    if (!tables || !tree.base) {
        free(tree.base);
        free(storage.base);
        return 2;
    }
    int models = 0, skew = 0, local_trees = 0;
    for (int B = DHC_B_MIN; B <= DHC_B_MAX; ++B) {
        int L = 1 << B;
        for (int level = 1; level < tables->n_levels_at_B[B]; ++level) {
            int F = tables->level_freq[level];
            if (F == L) continue;
            uint16_t levels[256] = {0};
            levels[0] = (uint16_t)level;
            for (int bit = 0; bit < B; ++bit)
                if ((L - F) & (1 << bit)) levels[bit+1] = tables->lvl_base[bit];
            int n = dhc_build_subs(levels, tables, B, leaves, NULL);
            if (n <= 0 || n > dhc_sub_limit(B) ||
                dhc_build_tree(tree, leaves, n, B) < 0 ||
                !check_tree(leaves, n, B, 0, (unsigned)L)) goto failed;
            int pos = 0;
            for (int sym = 0; sym <= B; ++sym) {
                if (!levels[sym]) continue;
                int start = pos;
                while (pos < n && leaves[pos].symbol == sym) ++pos;
                if (!check_tree(leaves+start, pos-start, B, 1,
                                tables->level_freq[levels[sym]])) goto failed;
                ++local_trees;
            }
            if (pos != n) goto failed;
            ++models;
            skew += 4*F >= 3*L;
            continue;
failed:
            fprintf(stderr, "Tree check failed at B=%d F=%d\n", B, F);
            free(tree.base);
            free(storage.base);
            return 1;
        }
    }
    free(tree.base);
    free(storage.base);
    printf("global=%d local=%d target_at_least_75_percent=%d\n",
           models, local_trees, skew);
    return models ? 0 : 1;
}
