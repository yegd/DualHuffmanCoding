/* SPDX-License-Identifier: MIT */
/* A shared model can produce independent blocks or unframed payloads.
 * This example stores the distribution once and builds each end separately. */
#include <dhc_block_model.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { B = 14, N = 32768 };
static unsigned char input[N], restored[N];

int main(void)
{
    /* One allocation from the application or its arena. */
    size_t bytes = dhc_block_context_size(B, N);
    size_t c = dhc_ctable_size(B), d = dhc_dtable_size(B);
    size_t cap = dhc_block_compress_bound(N);
    size_t payload_cap = dhc_payload_compress_bound(B, N);
    unsigned char *mem = malloc(bytes + c + d + (cap > payload_cap ? cap : payload_cap));
    if (!mem) return 1;
    unsigned char *cm = mem + bytes, *dm = cm + c, *packed = dm + d;
    DhcBlockContext ctx;
    DhcStatus rc = dhc_block_context_init(&ctx, mem, bytes, B, N);
    if (rc != DHC_OK) goto done;

    const uint32_t counts[256] = {60, 30, 10};
    DhcFrequency freq;
    const DhcCTable *ct;
    const DhcDTable *dt;
    rc = dhc_frequency_normalize(&freq, ctx.tables, counts, B);
    if (rc != DHC_OK) goto done;
    rc = dhc_ctable_build(&ct, cm, c, &ctx, &freq);
    if (rc != DHC_OK) goto done;

    /* The receiver needs the exact distribution. Send its length too. */
    unsigned char model[DHC_FREQUENCY_MAX_SIZE];
    size_t model_size = dhc_frequency_write(model, sizeof(model), ctx.tables, &freq);
    rc = dhc_block_status(model_size);
    if (rc != DHC_OK) goto done;
    DhcFrequency received;
    rc = dhc_frequency_read(&received, ctx.tables, model, model_size);
    if (rc != DHC_OK) goto done;
    rc = dhc_dtable_build(&dt, dm, d, &ctx, &received);
    if (rc != DHC_OK) goto done;

    printf("shared frequency segment: %zu bytes\n", model_size);
    for (unsigned block = 0; block < 4; ++block) {
        size_t n = N - 17 * block;
        for (size_t i = 0; i < n; ++i) {
            unsigned v = (unsigned)((i + block) % 10);
            input[i] = (unsigned char)((v >= 6) + (v >= 9));
        }
        /* A complete block can also be read without the cached table. */
        size_t len = dhc_block_compress_ctable(ct, packed, cap, input, n,
                                              ctx.scratch, ctx.scratch_size);
        rc = dhc_block_status(len);
        if (rc != DHC_OK) goto done;
        size_t got = dhc_block_decompress_dtable(dt, restored, N, packed, len);
        rc = dhc_block_status(got);
        if (rc != DHC_OK) goto done;
        if (got != n || memcmp(input, restored, n)) { rc = DHC_INVALID_FORMAT; goto done; }

        /* An outer container must associate this payload with its model,
         * both exact lengths and any integrity check it requires. */
        size_t p = dhc_payload_compress(ct, packed, payload_cap, input, n,
                                        ctx.scratch, ctx.scratch_size);
        rc = dhc_block_status(p);
        if (rc != DHC_OK) goto done;
        memset(restored, 0, n);
        got = dhc_payload_decompress(dt, restored, n, packed, p);
        rc = dhc_block_status(got);
        if (rc != DHC_OK) goto done;
        if (got != n || memcmp(input, restored, n)) { rc = DHC_INVALID_FORMAT; goto done; }
        printf("block %u   original %zu   complete %zu   payload %zu\n", block, n, len, p);
    }
done:
    if (rc != DHC_OK) fprintf(stderr, "%s\n", dhc_error_string(rc));
    free(mem);
    return rc != DHC_OK;
}
