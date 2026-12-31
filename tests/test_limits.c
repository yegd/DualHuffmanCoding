/* SPDX-License-Identifier: MIT */
/* A locally restricted decoder must still understand the same v0 headers. */
#include "dhc_file_format.h"
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

enum { MIB = 1 << 20 };
#ifdef DHC_TEST_VARIABLE
static const char archive[] = "variable.dhc";
static const char target[] = "variable.out";
#else
static const char archive[] = "limit.dhc";
static const char target[] = "limit.out";
#endif

static void check_decode(const DhcFileHeader *h, const uint32_t *sizes,
                         const uint8_t *payload, size_t length, DhcStatus expected)
{
    FILE *f = fopen(archive, "wb");
    CHECK(f && dhc_hdr_write(f, h, sizes) == DHC_OK);
    CHECK(fwrite(payload, 1, length, f) == length && fclose(f) == 0);
    f = fopen(target, "wb");
    CHECK(f && fputc('!', f) == '!' && fclose(f) == 0);
    DhcStats stats;
    memset(&stats, 0x55, sizeof(stats));
    CHECK(dhc_decompress_file(archive, target, &stats) == expected);
    f = fopen(target, "rb");
    CHECK(f);
    if (expected == DHC_OK) {
        CHECK(stats.output_bytes == h->total_size && stats.block_count == h->n_blocks);
        CHECK(fseek(f, 0, SEEK_END) == 0 && ftell(f) == (long)h->total_size);
    } else {
        CHECK(!stats.input_bytes && !stats.output_bytes && !stats.block_count);
        CHECK(fgetc(f) == '!' && fgetc(f) == EOF && !ferror(f));
    }
    CHECK(fclose(f) == 0);
}

#ifdef DHC_TEST_VARIABLE
int main(void)
{
    DhcFileHeader h;
    dhc_hdr_init_defaults(&h);
    h.has_param[DHC_PARAM_B] = h.has_param[DHC_PARAM_BLOCK_LOG2] = 1;
    h.has_param[DHC_PARAM_BLK_SIZES_BITS] = 1;
    h.B = 14;
    h.block_log2 = 29;
    h.block_sizes_bits = 4;
    h.n_blocks = 4;
    uint32_t sizes[4] = {2, 2, 2, 2};
    uint8_t payload[] = {82, 'a', 82, 'b', 82, 'c', 82, 'd'};
    h.total_size = MIB;
    check_decode(&h, sizes, payload, sizeof(payload), DHC_OK);
    h.has_param[DHC_PARAM_CRC32C_D] = 1;
    h.crc32c_d = 1;
    check_decode(&h, sizes, payload, sizeof(payload), DHC_CHECKSUM_MISMATCH);
    h.has_param[DHC_PARAM_CRC32C_D] = 0;
    payload[0] = 84; /* exceeds logical size after reserving later blocks */
    check_decode(&h, sizes, payload, sizeof(payload), DHC_INVALID_FORMAT);
    h.total_size += 3 * MIB / 4;
    check_decode(&h, sizes, payload, sizeof(payload), DHC_RESOURCE_ERROR);
    payload[0] = 0x80;
    check_decode(&h, sizes, payload, sizeof(payload), DHC_INVALID_FORMAT);
    remove(archive);
    remove(target);
    return 0;
}
#else
int main(void)
{
    DhcFileHeader h;
    dhc_hdr_init_defaults(&h);
    h.has_param[DHC_PARAM_B] = h.has_param[DHC_PARAM_BLOCK_LOG2] = 1;
    h.has_param[DHC_PARAM_BLK_SIZES_BITS] = 1;
    h.B = 14;
    h.block_log2 = 29;
    h.block_sizes_bits = 3;
    uint32_t sizes[5] = {2, 2, 2, 2, 2};
    static uint8_t payload[MIB + 16];

    /* The block count is independent of the declared maximum block size. */
    for (unsigned i = 0; i < 5; ++i)
        CHECK(dhc_blk_write_rle(payload + 2 * i, 2, 'z', 1) == 2);
    for (unsigned n = 4; n <= 5; ++n) {
        h.total_size = h.n_blocks = n;
        check_decode(&h, sizes, payload, 2 * n, n == 4 ? DHC_OK : DHC_SIZE_LIMIT);
    }

    /* 27 metadata bytes + 1 index byte + 4 RLE bytes. Exactly 31x is allowed. */
    h.n_blocks = 1;
    sizes[0] = 4;
    CHECK(dhc_hdr_calc_size(&h) + sizes[0] == 32);
    for (unsigned n = 992; n <= 993; ++n) {
        h.total_size = n;
        CHECK(dhc_blk_write_rle(payload, 4, 'z', n) == 4);
        check_decode(&h, sizes, payload, 4, n == 992 ? DHC_OK : DHC_SIZE_LIMIT);
    }

    /* Two blocks stay below the ratio cap, isolating the 1 MiB output limit. */
    h.n_blocks = 2;
    h.block_sizes_bits = 21;
    sizes[0] = MIB / 2 + 1;
    payload[0] = 19; /* RAW, 2^19 bytes */
    for (unsigned extra = 0; extra <= 1; ++extra) {
        h.total_size = MIB + extra;
        int rle = dhc_blk_write_rle(payload + sizes[0], 8, 'z', MIB / 2 + extra);
        CHECK(rle > 0);
        sizes[1] = (uint32_t)rle;
        check_decode(&h, sizes, payload, sizes[0] + sizes[1], extra ? DHC_SIZE_LIMIT : DHC_OK);
    }

    /* One full RAW block needs more than 2 MiB including its input buffer. */
    h.n_blocks = 1;
    h.total_size = MIB;
    sizes[0] = MIB + 1;
    payload[0] = 20;
    check_decode(&h, sizes, payload, sizes[0], DHC_RESOURCE_ERROR);
    h.total_size = 1;
    sizes[0] = 2;
    payload[0] = 0x80; /* Reserved block type */
    check_decode(&h, sizes, payload, 2, DHC_INVALID_FORMAT);
    remove(archive);
    remove(target);
    return 0;
}
#endif
