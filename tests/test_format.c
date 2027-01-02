/* SPDX-License-Identifier: MIT */
/**
 * @file test_format.c
 * @brief 单独检查 v0 参数注册、长度表、块前缀、档位表和流长尾部。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */

#include "dhc_block_format.h"
#include "dhc_file_format.h"
#include "dhc_resource_limits.h"
#include "dhc_temp.h"
#include "dhc_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

static void check_header(void)
{
    DhcFileHeader original, parsed;
    uint32_t sizes[] = {2, 131073, 4}, recovered[3];
    uint8_t bytes[128];
    dhc_hdr_init_defaults(&original);
    CHECK(dhc_hdr_pack(&original, NULL, bytes, sizeof(bytes)) == DHC_HDR_FIXED_SIZE);
    CHECK(bytes[DHC_HDR_FIXED_SIZE - 1] == 0);
    CHECK(original.version == DHC_FORMAT_VERSION && original.version == 0);
    original.version = 1;
    CHECK(!dhc_hdr_pack(&original, NULL, bytes, sizeof(bytes)));
    original.version = DHC_FORMAT_VERSION;
    original.has_param[DHC_PARAM_BLK_SIZES_BITS] = 1;
    original.block_sizes_bits = 0;
    CHECK(!dhc_hdr_pack(&original, NULL, bytes, sizeof(bytes)));
    original.total_size = 2u * (1u << 17) + 3;
    original.n_blocks = 3;
    original.B = 14;
    original.block_log2 = 17;
    original.block_sizes_bits = 18;
    original.crc32_h = 11;
    original.crc32_c = 22;
    original.crc32_d = 33;
    original.crc32c_d = 44;
    for (unsigned i = 1; i <= 7; ++i) original.has_param[i] = 1;
    size_t n = (size_t)dhc_hdr_calc_size(&original);
    CHECK(n == 21 + 7 + 3 + 16 + 7);
    CHECK(dhc_hdr_pack(&original, NULL, bytes, sizeof(bytes)) == 0);
    CHECK(dhc_hdr_pack(&original, sizes, bytes, n - 1) == 0);
    CHECK(dhc_hdr_pack(&original, sizes, bytes, sizeof(bytes)) == n);
    FILE *f = dhc_temp_stream();
    CHECK(f && fwrite(bytes, 1, n, f) == n);
    rewind(f);
    CHECK(dhc_hdr_read_meta(f, &parsed) == DHC_OK);
    CHECK(parsed.B == 14 && parsed.block_log2 == 17 && parsed.block_sizes_bits == 18);
    CHECK(parsed.crc32_h == 11 && parsed.crc32_c == 22);
    CHECK(parsed.crc32_d == 33 && parsed.crc32c_d == 44);
    CHECK(dhc_hdr_read_block_sizes(f, &parsed, recovered, 3) == DHC_OK);
    CHECK(memcmp(sizes, recovered, sizeof(sizes)) == 0);
    CHECK(fclose(f) == 0);
    /* The last index byte has two unused high bits. */
    bytes[n - 1] |= 0x80;
    f = dhc_temp_stream();
    CHECK(f && fwrite(bytes, 1, n, f) == n);
    rewind(f);
    CHECK(dhc_hdr_read_meta(f, &parsed) == DHC_OK);
    CHECK(dhc_hdr_read_block_sizes(f, &parsed, recovered, 3) != DHC_OK);
    CHECK(fclose(f) == 0);
    for (int id = 1; id <= 3; ++id) {
        original.has_param[id] = 0;
        CHECK(!dhc_hdr_pack(&original, sizes, bytes, sizeof(bytes)));
        original.has_param[id] = 1;
    }
    original.total_size = 2;
    CHECK(!dhc_hdr_pack(&original, sizes, bytes, sizeof(bytes)));
    original.total_size = 2u * (1u << 17) + 3;
    sizes[0] = 0;
    CHECK(!dhc_hdr_pack(&original, sizes, bytes, sizeof(bytes)));
    sizes[0] = 2;
    original.has_param[0x80] = 1;
    CHECK(dhc_hdr_pack(&original, sizes, bytes, sizeof(bytes)) == 0);
}

/* Exercise the wire fields independently of any decoder budget. */
static void check_large_header(void)
{
    enum { N = 2049 };
    uint32_t sizes[N];
    uint8_t bytes[1024];
    DhcFileHeader h, parsed;
    dhc_hdr_init_defaults(&h);
    h.has_param[DHC_PARAM_B] = h.has_param[DHC_PARAM_BLOCK_LOG2] = 1;
    h.has_param[DHC_PARAM_BLK_SIZES_BITS] = 1;
    h.B = 14;
    h.block_log2 = 29;
    h.block_sizes_bits = 2;
    h.n_blocks = N;
    h.total_size = (1ULL << 40) + 1;
    for (size_t i = 0; i < N; ++i) sizes[i] = 2;
    size_t n = dhc_hdr_pack(&h, sizes, bytes, sizeof(bytes));
    CHECK(n == 27 + (N + 3) / 4);
    FILE *f = dhc_temp_stream();
    CHECK(f && fwrite(bytes, 1, n, f) == n);
    rewind(f);
    CHECK(dhc_hdr_read_meta(f, &parsed) == DHC_OK && parsed.total_size == h.total_size);
    CHECK(dhc_hdr_read_block_sizes(f, &parsed, sizes, N) == DHC_OK);
    CHECK(fclose(f) == 0);

    /* Reject an impossible index width before applying local size limits. */
    bytes[26] = 1;
    f = dhc_temp_stream();
    CHECK(f && fwrite(bytes, 1, 27, f) == 27);
    rewind(f);
    CHECK(dhc_hdr_read_meta(f, &parsed) == DHC_ERR_BAD_BITS_WIDTH);
    CHECK(fclose(f) == 0);

    /* Use just the metadata for the largest possible index. No large allocation. */
    h.n_blocks = UINT32_MAX;
    h.block_sizes_bits = 32;
    h.total_size = (uint64_t)UINT32_MAX << h.block_log2;
    CHECK(dhc_hdr_calc_size(&h) == 27 + 4ULL * UINT32_MAX);
    CHECK(dhc_hdr_pack(&h, NULL, bytes, sizeof(bytes)) == 0);
    dhc_write_le32(bytes + 16, h.n_blocks);
    bytes[26] = h.block_sizes_bits;
    const uint64_t totals[] = {h.total_size, h.total_size + 1, UINT64_MAX, UINT32_MAX - 1u};
    for (size_t i = 0; i < sizeof(totals) / sizeof(totals[0]); ++i) {
        dhc_write_le64(bytes + 8, totals[i]);
        f = dhc_temp_stream();
        CHECK(f && fwrite(bytes, 1, 27, f) == 27);
        rewind(f);
        int rc = dhc_hdr_read_meta(f, &parsed);
        if (i == 0) {
            CHECK(rc == DHC_OK && parsed.n_blocks == UINT32_MAX);
            CHECK(dhc_hdr_read_block_sizes(f, &parsed, sizes, N) == DHC_ERR_BUF_TOO_SMALL);
        } else {
            CHECK(rc == DHC_ERR_INCONSISTENT_HEADER);
        }
        CHECK(fclose(f) == 0);
    }
}

/* Variable-sized files need neither full blocks nor a checksum field.
 * The declared maximum must not dictate the buffers for these short blocks. */
static void check_small_blocks(void)
{
    DhcFileHeader h;
    dhc_hdr_init_defaults(&h);
    h.has_param[DHC_PARAM_B] = h.has_param[DHC_PARAM_BLOCK_LOG2] = 1;
    h.has_param[DHC_PARAM_BLK_SIZES_BITS] = 1;
    h.B = DHC_DEFAULT_B;
    h.block_log2 = DHC_BLOCK_LOG2_MAX;
    h.block_sizes_bits = 2;
    h.n_blocks = 3;
    h.total_size = 3;
    const uint32_t sizes[] = {2, 2, 2};
    uint8_t bytes[64];
    size_t len = dhc_hdr_pack(&h, sizes, bytes, sizeof(bytes));
    CHECK(len > 0);
    for (int i = 0; i < 3; ++i) {
        CHECK(dhc_blk_write_rle(bytes + len, (int)(sizeof(bytes) - len), 'a' + i, 1) == 2);
        len += 2;
    }
    FILE *f = fopen("short-blocks.dhc", "wb");
    CHECK(f && fwrite(bytes, 1, len, f) == len && fclose(f) == 0);
    DhcStats stats;
    DhcStatus status = dhc_decompress_file("short-blocks.dhc", "short-blocks.out", &stats);
    if (h.n_blocks > DHC_DECODE_MAX_BLOCKS) {
        CHECK(status == DHC_SIZE_LIMIT && !stats.input_bytes && !stats.output_bytes);
        remove("short-blocks.dhc");
        return;
    }
    CHECK(status == DHC_OK);
    CHECK(stats.input_bytes == len && stats.block_count == 3 && stats.output_bytes == 3);
    f = fopen("short-blocks.out", "rb");
    CHECK(f && fread(bytes, 1, sizeof(bytes), f) == 3 && fclose(f) == 0);
    CHECK(memcmp(bytes, "abc", 3) == 0);
    remove("short-blocks.dhc");
    remove("short-blocks.out");
}

/* Full batches are byte aligned even for odd bit widths. Only the last
 * partial byte may have padding, and its unused bits must be zero. */
static void check_index_batches(void)
{
    enum { N = 2049 };
    static uint32_t sizes[N], got[N];
    static uint8_t reference[4 * N + 128], actual[sizeof(reference)];
    DhcFileHeader h;
    dhc_hdr_init_defaults(&h);
    h.B = DHC_DEFAULT_B;
    h.block_log2 = 17;  /* 此处刻意构造 17 位的长度项。 */
    h.has_param[DHC_PARAM_B] = h.has_param[DHC_PARAM_BLOCK_LOG2] = 1;
    h.has_param[DHC_PARAM_BLK_SIZES_BITS] = 1;
    for (unsigned bits = 2; bits <= 32; ++bits) {
        h.block_sizes_bits = (uint8_t)bits;
        for (unsigned i = 0; i < N; ++i)
            sizes[i] = 2 + (i * 31u) % ((1u << (bits < 17 ? bits : 17)) - 2);
        const unsigned counts[] = {1023, 1024, 1025, N};
        for (size_t j = 0; j < sizeof(counts) / sizeof(counts[0]); ++j) {
            unsigned n = counts[j];
            h.total_size = h.n_blocks = n;
            size_t len = dhc_hdr_pack(&h, sizes, reference, sizeof(reference));
            CHECK(len && len == dhc_hdr_calc_size(&h));
            FILE *f = dhc_temp_stream();
            CHECK(f && dhc_hdr_write(f, &h, sizes) == DHC_OK);
            rewind(f);
            CHECK(fread(actual, 1, sizeof(actual), f) == len);
            CHECK(!memcmp(reference, actual, len));
            rewind(f);
            DhcFileHeader parsed;
            CHECK(dhc_hdr_read_meta(f, &parsed) == DHC_OK);
            CHECK(dhc_hdr_read_block_sizes(f, &parsed, got, N) == DHC_OK);
            CHECK(!memcmp(sizes, got, n * sizeof(*got)));
            CHECK(fclose(f) == 0);
        }
    }

    h.block_sizes_bits = 17;
    size_t len = dhc_hdr_pack(&h, sizes, reference, sizeof(reference));
    CHECK(len > 1);
    reference[len - 1] |= 0x80;
    for (size_t trim = 0; trim < 2; ++trim) {
        FILE *f = dhc_temp_stream();
        CHECK(f && fwrite(reference, 1, len - trim, f) == len - trim);
        rewind(f);
        CHECK(dhc_hdr_read_meta(f, &h) == DHC_OK);
        CHECK(dhc_hdr_read_block_sizes(f, &h, got, N) ==
              (trim ? DHC_ERR_SHORT_READ_BLKSIZES : DHC_ERR_INCONSISTENT_HEADER));
        CHECK(fclose(f) == 0);
    }
}

static void check_blocks(void)
{
    const uint32_t counts[] = {0, 1, 2, 3, 255, 256, 257, 65535, 65536, 131071, 131072,
                               (1u << 26) - 1, 1u << 26, (1u << 26) + 1, 1u << 29};
    uint8_t bytes[512] = {0};
    for (size_t i = 0; i < sizeof(counts)/sizeof(counts[0]); ++i) {
        int type;
        uint32_t n;
        int written = dhc_blk_write_prefix(bytes, sizeof(bytes), DHC_BTYPE_RAW, counts[i]);
        CHECK(written > 0 && written <= 5);
        CHECK(dhc_blk_read_prefix(bytes, written, &type, &n) == written);
        CHECK(type == DHC_BTYPE_RAW && n == counts[i]);
        CHECK(dhc_blk_write_prefix(bytes, (uint32_t)written, DHC_BTYPE_RAW, n) == written);
        bytes[0] = 0xa5;
        CHECK(dhc_blk_write_prefix(bytes, (uint32_t)written - 1, DHC_BTYPE_RAW, n) < 0);
        CHECK(bytes[0] == 0xa5);
    }
    /* Only RAW can be empty. Type 2 is reserved at every length. */
    const uint8_t invalid[] = {0x60, 0xe0, 0x80, 0xa0};
    for (size_t i = 0; i < sizeof(invalid); ++i) {
        int type;
        uint32_t n;
        CHECK(dhc_blk_read_prefix(invalid + i, 1, &type, &n) < 0);
    }
    const uint8_t empty_rle[] = {0x60, 'X'};
    CHECK(dhc_blk_write_prefix(bytes, sizeof(bytes), DHC_BTYPE_RESERVED, 1) < 0);
    CHECK(dhc_blk_write_prefix(bytes, sizeof(bytes), DHC_BTYPE_MULTI, 0) < 0);
    CHECK(dhc_blk_write_rle(bytes, sizeof(bytes), 'X', 0) < 0);
    CHECK(dhc_blk_read_rle(empty_rle, sizeof(empty_rle), bytes, 0, 1) < 0);
    CHECK(bytes[0] == 0xa5);
    memcpy(bytes, "example", 7);
    CHECK(dhc_blk_write_raw(bytes, 9, bytes, 7) == 9);
    CHECK(dhc_blk_read_raw(bytes, 9, bytes, 7, 2) == 7);
    CHECK(memcmp(bytes, "example", 7) == 0);
    CHECK(dhc_blk_read_raw(bytes, 1, bytes, 0, 2) < 0);
    CHECK(dhc_blk_read_raw(bytes, 1, bytes, UINT32_MAX, 2) < 0);
    CHECK(dhc_blk_read_rle(bytes, 0, bytes, 1, UINT32_MAX) < 0);
    uint16_t levels[256] = {0}, decoded[256];
    levels[0] = 41;
    levels[1] = 7;
    levels[255] = 5;
    int length = dhc_blk_write_freq(levels, bytes, sizeof(bytes));
    CHECK(length > 0 && dhc_blk_parse_freq(bytes, length, decoded) == 0);
    CHECK(memcmp(levels, decoded, sizeof(levels)) == 0);
    bytes[length] = 0;
    CHECK(dhc_blk_parse_freq(bytes, length + 1, decoded) < 0);
    memset(levels, 0, sizeof(levels));
    levels[0] = 1;
    length = dhc_blk_write_freq(levels, bytes, sizeof(bytes));
    CHECK(length == 2 && dhc_blk_parse_freq(bytes, length, decoded) == 0);
    bytes[length - 1] |= 1;
    CHECK(dhc_blk_parse_freq(bytes, length, decoded) < 0);
    /* Deltas -1, 0, +1 map to 1, 0, 2 in the two-bit trailer. */
    const uint32_t sizes[][4] = {{3,4,5,4}, {4,4,4,4}, {7,2,19,9}, {250,1,4,3}};
    CHECK(dhc_blk_encode_stream_sizes(sizes[0], bytes, sizeof(bytes)) == 1);
    CHECK(bytes[0] == 0x86);
    for (size_t i = 0; i < sizeof(sizes)/sizeof(sizes[0]); ++i) {
        DhcAnsBlkHeader h = {0};
        int total = (int)(sizes[i][0] + sizes[i][1] + sizes[i][2] + sizes[i][3]);
        int tail = dhc_blk_encode_stream_sizes(sizes[i], bytes + total, (int)sizeof(bytes) - total);
        CHECK(tail > 0 && tail <= DHC_STREAM_SIZES_MAX_BYTES);
        CHECK(dhc_blk_parse_ans_stream(bytes, total + tail, 1024, &h) == 0);
        CHECK(h.payload == bytes && memcmp(h.stream_sizes, sizes[i], sizeof(sizes[i])) == 0);
    }
}

/* Compare the selected k and encoded size against exhaustive scalar costs. */
static void check_level_costs(void)
{
    uint16_t levels[256], restored[256];
    uint8_t out[DHC_ENC_FREQ_MAX_BYTES];
    for (unsigned v = 0; v < DHC_LEVEL_MAX; ++v) {
        unsigned count = 1 + (v & 255);
        for (unsigned i = 0; i < 256; ++i)
            levels[i] = i < count ? (uint16_t)(i % 3 ? v : (v ^ 17)) : 0;
        if (!levels[count - 1]) levels[count - 1] = 1;
        int best = INT32_MAX, choice = -1;
        for (int k = 0; k <= DHC_EG_K_MAX; ++k) {
            int bits = 12;
            for (unsigned i = 0; i < count; ++i) {
                unsigned x = levels[i] + (1u << k);
                bits += 1 - k;
                while ((x >>= 1)) bits += 2;
            }
            if (bits < best) {
                best = bits;
                choice = k;
            }
        }
        int n = dhc_blk_write_freq(levels, out, sizeof(out));
        if ((best + 7) / 8 > DHC_ENC_FREQ_MAX_BYTES) {
            CHECK(n < 0);
            continue;
        }
        CHECK(n == (best + 7) / 8 && (out[1] >> 4) == choice);
        CHECK(dhc_blk_parse_freq(out, n, restored) == 0);
        CHECK(!memcmp(levels, restored, sizeof(levels)));
    }
    levels[0] = DHC_LEVEL_MAX;
    CHECK(dhc_blk_write_freq(levels, out, sizeof(out)) < 0);
}

int main(void)
{
    check_level_costs();
    check_header();
    check_large_header();
    check_index_batches();
    check_blocks();
    check_small_blocks();
    return 0;
}
