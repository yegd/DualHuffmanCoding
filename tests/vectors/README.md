<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# DHC format v0 test vectors

The files are small, synthetic, fixed inputs. The suite copies them into its build directory. No network, Python or external corpus is needed. The expected original bytes are constructed directly by [test_api.c](../test_api.c), independently of the encoder under test.

| File | Expected result |
| --- | --- |
| [empty.dhc](empty.dhc) | Empty output, zero blocks |
| [raw.dhc](raw.dhc) | One RAW block containing bytes 0 to 31 in order |
| [rle.dhc](rle.dhc) | One RLE block of 3,499 uppercase ASCII Z characters |
| [mixed.dhc](mixed.dhc) | 131,072 uppercase ASCII Z characters followed by the three bytes `abc`, with one RLE block and one partial RAW block |
| [skew.dhc](skew.dhc) | 4,096 bytes with about 80% zeros and a tail of 13 symbols |
| [multi.dhc](multi.dhc) | One four-stream block containing `00 00 00 01` repeated 1,024 times |
| [page-multi.dhc](page-multi.dhc) | Same data as `multi.dhc` in a 4 KiB page at B = 10 |
| [page-skew.dhc](page-skew.dhc) | Same data as `skew.dhc` in a 4 KiB page at B = 10 |
| [truncated.dhc](truncated.dhc) | The RLE fixture without its final byte. Expect `DHC_INVALID_FORMAT` and preserve an existing destination |
| [bad-crc.dhc](bad-crc.dhc) | The RLE fixture with the low bit of CRC32C flipped at offset 28. Expect `DHC_CHECKSUM_MISMATCH` and preserve an existing destination |

**Decoder compatibility** is checked by `api.compatibility`. Valid archives must produce the stated bytes, regardless of how a newer encoder chooses to encode the same input. Invalid examples must return the expected status.

**Encoder stability** is separately checked by `format.golden`. It pins the 430-byte MULTI file and the 799-byte skewed sample at B = 14. At B = 10 it checks the 429-byte and 800-byte page fixtures for the same inputs.

The tests also reject unsupported format numbers and check that a failed decode preserves the destination. All fixtures are distributed under MIT as indicated in their adjacent license files.
