/* SPDX-License-Identifier: MIT */
/* A container may switch codecs using an explicit codec ID. All three
 * simple *compress and *decompress functions have the same C signature.
 * Never infer the codec from the compressed length. */
#include <dhc_block.h>
#include <fse.h>
#include <huf.h>
#include <stdio.h>
#include <string.h>

typedef size_t (*Transform)(void *, size_t, const void *, size_t);
enum Id { DHC, FSE, HUF };
static const struct {
    const char *name;
    size_t (*bound)(size_t);
    Transform compress, decompress;
} codec[] = {
    {"DHC", dhc_block_compress_bound, dhc_block_compress, dhc_block_decompress},
    {"FSE", FSE_compressBound, FSE_compress, FSE_decompress},
    {"HUF", HUF_compressBound, HUF_compress, HUF_decompress}
};

static int failed(enum Id id, size_t result)
{
    if (id == DHC) return dhc_block_status(result) != DHC_OK;
    return id == FSE ? FSE_isError(result) != 0 : HUF_isError(result) != 0;
}

/* This example stores non-empty records of at most 128 KiB.
 * The container keeps the codec ID, stored size and original size. */
static size_t pack(enum Id id, unsigned char *dst, size_t cap,
                   const unsigned char *src, size_t size)
{
    if (!size || size > HUF_BLOCKSIZE_MAX || cap < codec[id].bound(size) || cap < size)
        return 0;
    size_t n = codec[id].compress(dst, cap, src, size);
    if (failed(id, n)) return 0;
    if (id != DHC) {
        if (!n) { memcpy(dst, src, size); return size; }
        if (n == 1) dst[0] = src[0];
    }
    return n;
}

static int unpack(enum Id id, unsigned char *dst, size_t cap, size_t expected,
                  const unsigned char *src, size_t n)
{
    if (!expected || expected > cap || !n) return 0;
    if (id == FSE) {
        if (n == expected) { memcpy(dst, src, n); return 1; }
        if (n == 1) { memset(dst, src[0], expected); return 1; }
    }
    /* HUF requires the exact size. This container knows it for all codecs. */
    size_t made = codec[id].decompress(dst, expected, src, n);
    return !failed(id, made) && made == expected;
}

int main(void)
{
    const char *names[] = {"uniform", "one-symbol", "3:1"};
    unsigned char src[4096], dst[8192], restored[4096];
    puts("codec,case,input,stored,verified");
    for (int i = 0; i < 3; ++i) {
        enum Id id = (enum Id)i;
        for (unsigned k = 0; k < 3; ++k) {
            for (size_t j = 0; j < sizeof(src); ++j)
                src[j] = k == 0 ? (unsigned char)j : k == 1 ? 42 : (j % 4 == 3);
            size_t n = pack(id, dst, sizeof(dst), src, sizeof(src));
            memset(restored, 0xa5, sizeof(restored));
            if (!n || !unpack(id, restored, sizeof(restored), sizeof(src), dst, n) ||
                memcmp(src, restored, sizeof(src))) return 1;
            printf("%s,%s,%zu,%zu,yes\n", codec[id].name, names[k], sizeof(src), n);
        }
    }
    return 0;
}
