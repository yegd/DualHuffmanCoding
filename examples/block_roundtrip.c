/* SPDX-License-Identifier: MIT */
#include <dhc_block.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    unsigned char input[4096], output[sizeof(input)];
    for (size_t i = 0; i < sizeof(input); ++i) input[i] = (i % 4 == 3);

    size_t capacity = dhc_block_compress_bound(sizeof(input));
    void *block = malloc(capacity);
    if (!block) return 1;
    size_t n = dhc_block_compress(block, capacity, input, sizeof(input));
    DhcStatus status = dhc_block_status(n);
    if (status == DHC_OK) {
        /* Save n with the block. Only the n written bytes go to the decoder. */
        size_t m = dhc_block_decompress(output, sizeof(output), block, n);
        status = dhc_block_status(m);
        if (status == DHC_OK && m == sizeof(input) && !memcmp(input, output, m)) {
            printf("%zu -> %zu -> %zu bytes\n", sizeof(input), n, m);
            free(block);
            return 0;
        }
    }
    fprintf(stderr, "%s\n", status == DHC_OK ? "Round trip mismatch" : dhc_error_string(status));
    free(block);
    return 1;
}
