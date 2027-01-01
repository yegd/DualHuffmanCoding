/* SPDX-License-Identifier: MIT */
/* Check state prefixes directly. A round trip can hide a change in both builders. */
#include "dhc_tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

typedef struct {
    int k, key, code, deep;
} Leaf;

static void check_prefixes(DhcWorkspace scratch, int B, const Leaf *leaves, int n)
{
    Sub s[32] = {0};
    CHECK(n <= 32);
    for (int i = 0; i < n; ++i) {
        s[i].symbol = (uint8_t)i;
        s[i].j = (uint8_t)(B - leaves[i].k);
        s[i].code_c = (uint16_t)leaves[i].key;
        s[i].deep = 255;
    }
    CHECK(dhc_build_tree(scratch, s, n, B) == 2*n - 2);
    for (int i = 0; i < n; ++i) {
        CHECK(s[i].symbol == i && s[i].j == B - leaves[i].k);
        CHECK(s[i].code_c == leaves[i].code);
        CHECK(s[i].deep == (B > DHC_MAIN_BITS ? leaves[i].deep : 0));
    }
}

static void check_order(DhcWorkspace scratch)
{
    const Leaf single[] = {{0, 255, 0, 0}};
    /* Keys 31 and 16 share a bucket. Their input order must survive. */
    const Leaf bucket[] = {{2, 31, 1, 0}, {2, 16, 2, 0}, {2, 15, 0, 0}, {2, 32, 3, 0}};
    /* The parent of 7 and 8 rounds up to 8. It precedes an equal native key. */
    const Leaf rounded[] = {{1, 7, 0, 0}, {2, 7, 2, 0}, {2, 8, 3, 0}};
    const Leaf tied[] = {{1, 8, 1, 0}, {2, 7, 0, 0}, {2, 8, 1, 0}};
    check_prefixes(scratch, 4, single, 1);
    check_prefixes(scratch, 4, bucket, 4);
    check_prefixes(scratch, 4, rounded, 3);
    check_prefixes(scratch, 4, tied, 3);

    /* The first seven leaves leave two positions at depth 8. At depth 9
     * the incoming key 210 is nearer 220 than 20. Reversing the three
     * natives gives parents 215 and 60, re-bucketed in the opposite order. */
    Leaf v[16] = {0};
    for (int k = 1; k <= 7; ++k) v[k-1] = (Leaf){k, 0, (1 << k) - 2, 0};
    v[7] = (Leaf){9, 20, 509, 9};
    v[8] = (Leaf){9, 100, 508, 9};
    v[9] = (Leaf){9, 220, 511, 10};
    v[10] = (Leaf){10, 210, 1020, 10};
    v[11] = (Leaf){10, 210, 1021, 10};
    check_prefixes(scratch, 10, v, 12);
    check_prefixes(scratch, 14, v, 12);

    /* At equal distances the natives stay in order. */
    v[7] = (Leaf){9, 20, 509, 10};
    v[8] = (Leaf){9, 100, 510, 9};
    v[9] = (Leaf){9, 220, 511, 9};
    v[10] = (Leaf){10, 120, 1016, 10};
    v[11] = (Leaf){10, 120, 1017, 10};
    check_prefixes(scratch, 14, v, 12);

    /* A single folded parent ties a native leaf at the cutoff. */
    v[7] = (Leaf){8, 40, 255, 0};
    v[8] = (Leaf){9, 40, 508, 9};
    v[9] = (Leaf){9, 40, 509, 9};
    check_prefixes(scratch, 14, v, 10);

    /* A comb reaches the maximum depth. All descendants of the same
     * folded root must agree on the secondary table width. */
    for (int k = 1; k < 15; ++k) v[k-1] = (Leaf){k, 0, 1, k > 8 ? 15 : 0};
    v[14] = (Leaf){15, 0, 0, 15};
    v[15] = (Leaf){15, 0, 1, 15};
    check_prefixes(scratch, 15, v, 16);
}

static void check_capacity(DhcWorkspace scratch, int B)
{
    static Sub s[DHC_MAX_TOTAL_SUBS];
    static uint16_t used[1 << DHC_B_MAX];
    const int n = dhc_sub_limit(B);
    int k = 0;
    while ((1 << (k+1)) <= n) ++k;
    /* Split n - 2^k of the leaves of a full k-bit layer. */
    for (int i = 0; i < n; ++i) {
        s[i].j = (uint8_t)(B - k - (i < 2*(n - (1 << k))));
        s[i].code_c = (uint8_t)(37*i);
    }
    scratch.capacity = dhc_tree_scratch(B);
    scratch.base[scratch.capacity] = 0xa5;
    CHECK(dhc_build_tree(scratch, s, n, B) == 2*n - 2);
    CHECK(scratch.base[scratch.capacity] == 0xa5);
    memset(used, 0, sizeof(*used) << B);
    for (int i = 0; i < n; ++i) {
        int first = s[i].code_c << s[i].j;
        int end = first + (1 << s[i].j);
        CHECK(end <= (1 << B));
        for (int x = first; x < end; ++x) ++used[x];
    }
    for (int x = 0; x < (1 << B); ++x) CHECK(used[x] == 1);
    --scratch.capacity;
    CHECK(dhc_build_tree(scratch, s, n, B) < 0);
}

int main(void)
{
    const size_t bytes = dhc_tree_scratch(DHC_B_MAX);
    uint8_t *mem = malloc(bytes + 2);
    CHECK(mem);
    DhcWorkspace scratch = {mem + 1, bytes};  /* Worst-case alignment padding. */
    check_order(scratch);
    for (int B = DHC_B_MIN; B <= DHC_B_MAX; ++B) check_capacity(scratch, B);
    Sub bad[3] = {{0}};
    bad[0].j = 5;
    CHECK(dhc_build_tree(scratch, bad, 1, 4) < 0);
    bad[0].j = 3;
    CHECK(dhc_build_tree(scratch, bad, 1, 4) < 0);
    CHECK(dhc_build_tree(scratch, bad, 2, 4) < 0);
    bad[1].j = bad[2].j = 3;
    CHECK(dhc_build_tree(scratch, bad, 3, 4) < 0);
    free(mem);
    return 0;
}
