/* SPDX-License-Identifier: MIT */
/* Exercise both the portable fallback and the actual runtime dispatch. */
#include "../src/lib/common/dhc_util.c"
#include <stdio.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "CRC failure at %d\n", __LINE__); return 1; } } while (0)

int main(void)
{
    uint8_t data[512];
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)(i * 73 + (i >> 3));
    uint32_t start = dhc_crc32c_init();
    CHECK(dhc_crc32c_final(dhc_crc32c_update(start, "123456789", 9)) == 0xe3069283u);
    CHECK(dhc_crc32c_final(s_crc32c_sw(start, "123456789", 9)) == 0xe3069283u);
#ifdef DHC_HAS_ARM_CRC
    CHECK((s_crc32c_update_impl == s_crc32c_arm) == !!(getauxval(AT_HWCAP) & HWCAP_CRC32));
#endif
    for (unsigned i = 0; i < 16; ++i) {
        for (unsigned n = 0; n <= sizeof(data) - i; ++n) {
            uint32_t mid = dhc_crc32c_update(start, data + i, n / 3);
            CHECK(dhc_crc32c_update(mid, data + i + n / 3, n - n / 3) ==
                  s_crc32c_sw(start, data + i, n));
        }
    }
    return 0;
}
