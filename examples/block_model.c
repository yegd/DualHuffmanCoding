/* SPDX-License-Identifier: MIT */
/* The two ends can prepare independently. Every output remains a complete
 * v0 block, even if the other end has no cached table. */
#include <dhc_block_model.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { B = 14, N = 32768 };
static unsigned char input[N], restored[N];

int main(void)
{
    /* A caller can take these slices from an arena. */
    size_t t = dhc_block_tables_size(B);
    size_t c = dhc_ctable_size(B), d = dhc_dtable_size(B);
    size_t m = dhc_model_scratch_size(B), e = dhc_ctable_scratch_size(B, N);
    size_t s = m > e ? m : e;
    size_t cap = dhc_block_compress_bound(N);
    unsigned char *mem = malloc(t + c + d + s + cap);
    if (!mem) return 1;
    unsigned char *work = mem + t + c + d, *packed = work + s;
    DhcBlockContext ctx = {dhc_block_tables_init(mem, t, B), work, s};
    int rc = 1;
    /* These are pooled weights, independent of the individual block sizes. */
    const uint32_t counts[256] = {60, 30, 10};
    DhcFrequency freq;
    if (dhc_frequency_normalize(&freq, ctx.tables, counts, B) != DHC_OK) goto done;
    const DhcCTable *ct = dhc_ctable_init(mem + t, c, &ctx, &freq);
    const DhcDTable *dt = NULL;
    if (!ct) goto done;
    for (unsigned block = 0; block < 4; ++block) {
        size_t n = N - 17 * block;
        for (size_t i = 0; i < n; ++i) {
            unsigned v = (unsigned)((i + block) % 10);
            input[i] = (unsigned char)((v >= 6) + (v >= 9));
        }
        size_t len = dhc_block_compress_ctable(ct, packed, cap, input, n, work, s);
        if (dhc_block_status(len) != DHC_OK) goto done;
        /* Learn the decoder table from the first MULTI block. */
        if (!dt) {
            DhcFrequency received;
            if (dhc_block_read_frequency(&received, ctx.tables, packed, len) != DHC_OK)
                goto done;
            if (received.bits) {
                dt = dhc_dtable_init(mem + t + c, d, &ctx, &received);
                if (!dt) goto done;
            }
        }
        size_t got = dt ? dhc_block_decompress_dtable(dt, restored, N, packed, len)
                        : dhc_block_decompress(restored, N, packed, len);
        if (got != n || memcmp(input, restored, n)) goto done;
        printf("block %u   %zu -> %zu -> %zu\n", block, n, len, got);
    }
    rc = dt ? 0 : 1;
done:
    free(mem);
    return rc;
}
