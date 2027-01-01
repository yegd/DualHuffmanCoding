<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# DHC · Dual Huffman Coding

[简体中文](README.zh-CN.md) · [Quick start](#quick-start) · [How it works](#how-it-works) · [Measurements](#measurements) · [C API](#use-the-library) · [MIT](LICENSE)

DHC is a C11 lossless compression library. It models byte frequencies in independent blocks and uses paired prefix codes to build a tabled asymmetric numeral system (tANS). A single table lookup can decode **up to four consecutive bytes from one stream**.

[**Technical report**](docs/paper/DHC.md) · [PDF](docs/paper/DHC.pdf) · [中文报告](docs/paper/DHC.zh-CN.md) · [Experiments and source data](docs/paper/README.md)

> **Beta · Library `0.0.0` · [Format v0](docs/FORMAT.md)**
>
> The API and file format may change in any release. Cross-version compatibility is not guaranteed. [Retaining archives](#beta-compatibility)

With the default **128 KiB** blocks, the optimized GCC build on an Intel Core Ultra 5 225H gave the following results against the bundled FSE 0.9.0. Rates include model and table construction.

| Input | DHC decode | FSE decode | Speedup | DHC / FSE block size |
| --- | ---: | ---: | ---: | ---: |
| Proba80 · 16 MiB | 3,913.0 MiB/s | 678.4 MiB/s | **5.77×** | 0.9081 / 0.9050 bits per byte |
| Silesia · 12 files | 1,270.0 MiB/s | 753.8 MiB/s | **1.68×** | 61.931% / 61.957% of input |

## Quick start

Use a 64-bit little-endian target, a C11 compiler, CMake 3.20+ and Ninja. These commands build the portable library, run offline tests and round-trip this page.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure

./build/dhc compress README.md build/sample.dhc
./build/dhc decompress build/sample.dhc build/restored.md
cmake -E compare_files README.md build/restored.md
```

The last command exits with status zero when the files match. In PowerShell use `.\build\dhc.exe`. See [installation](docs/INSTALL.md) for other generators and CMake 3.16–3.19.

Two optional CMake flags target x86-64 builds.

- **GCC 13+** · `-DDHC_ENABLE_X86_OPT=ON` targets the local CPU and requires BMI2 and AVX2.
- **MSVC x64** · `-DDHC_ENABLE_MSVC_BMI2=ON` adds a four-stream decoder built with MASM. CPUs without BMI2 use the C loop.

On Windows, some C runtimes create `tmpfile()` files in the root of the current drive. If tests or benchmarks fail to create temporary files, build and run on a drive where that location is writable.

| Encoder setting | Block size | ANS states | Default writer limit |
| --- | ---: | ---: | ---: |
| Default (`DHC_DEFAULT_BLOCK_LOG2=17`) | 128 KiB | 16,384 | 1 TiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=12` | 4 KiB | 1,024 | 32 GiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=26` | 64 MiB | 16,384 | 1 TiB |

Choose a block size at build time. The decoder reads it from the archive. Blocks containing just one distinct byte use RLE. RAW storage handles blocks where ANS saves no space. The writer includes a file-wide CRC32C. The default double-buffered encoder uses about 701 KiB of workspace plus the block index and other overhead. The decoder has independent [output, block count and expansion limits](docs/API.md#decoder-limits). See [memory limits](docs/API.md#memory) and [security](SECURITY.md).

```sh
./build/dhc selftest
./build/dhc bench README.md
./build/dhc prob80 16
./build/dhc silesia data/silesia
```

These commands run the self-test, benchmark one file, generate a skewed sample and test the full corpus, respectively. Supply the [12 unpacked Silesia files](tests/silesia.sha256) for the final command.

## How it works

**How can a decoder read less than one bit per symbol on average?** Consider a block of 3,072 A's and 1,024 B's. DHC assigns A three state intervals and B two. Each interval, or *subchannel*, has a global prefix `G` and a prefix `S` local to its symbol.

![Read from the two outer roots toward the middle. The five pairs consume zero, zero, one, two and two bits.](docs/images/prefixes.svg)

The decoder uses `G` to identify the symbol, replaces `G` with `S`, keeps the suffix and reads `b = |G| − |S|` bits. For A, `10 → 00` reads **zero bits** and `00 → 1` reads **one bit**. The encoder starts with the known symbol and reverses the substitution.

With this fixed table and independent draws at probabilities ¾ and ¼, the stationary mean is **23/28 ≈ 0.8214 bits per symbol**. The three A intervals have equal widths but different visit frequencies. The [technical report](docs/paper/DHC.md) derives this average, proves the one-step inverse and explains the weights that make both sides Huffman trees.

### Four bytes in one lookup

![Four successive steps on one stream emit AAAB. The three bits select a successor from zero to seven.](docs/images/lookup.svg)

Starting at index `1280`, all eight possible three-bit inputs produce `AAAB`. Only the next index changes. The builder can combine these steps so that `101` emits `AAAB` and selects index `5` in one lookup. This example traces **one stream**. Four-stream interleaving separately lets the CPU advance independent states.

[Check all eight inputs](tests/test_lookup.c) · [Implementation notes](docs/ALGORITHM.md) · [Report and verification programs](docs/paper/README.md)

## Measurements

The [zero-order optimization report (Chinese)](docs/OPTIMIZATION.zh-CN.md) compares the current encoder with the previous DHC and FSE over 18 paired runs. On [prob80](docs/benchmarks/zero-order/prob80.svg), 128 KiB encoding improved **9.42%** on Kunpeng 920. On [Silesia](docs/benchmarks/zero-order/silesia.svg), default archive sizes stayed identical and 4 KiB archives shrank by **202,692 bytes**. MSVC page encoding and decoding improved **8.25% and 5.80%**. The encoder arena for one full page fell from 73,018 to 28,250 bytes. See [paired measurements and regressions](docs/benchmarks/zero-order/speed.csv).

### Historical measurements

Both codecs use the same block boundaries. Rates are median MiB/s after one warm-up, excluding file I/O, outer framing and CRC32C. The Intel runs used [`cdf4c2e`](https://github.com/yegd/DualHuffmanCoding/tree/cdf4c2e25fb817a958a50c63f5ce25bd228069a5), Windows x64, CPU 2, GCC 15.2 with x86 optimizations or portable MSVC 19.44. The Kunpeng 920 results come from [earlier Linux AArch64 runs](docs/PLATFORMS.md) in a QEMU guest. Compare codecs within each row.

### Proba80 · skewed byte frequencies

One byte occupies about 80% of the generator's probability table. The 16 MiB sample has an empirical entropy of 0.9044 bits per byte. DHC stored 1,904,376 block bytes and FSE stored 1,897,928. Across 15 measured rounds, median DHC decode throughput reached **3,913 MiB/s on Intel GCC** and **2,594 MiB/s on Kunpeng**.

| Platform and build | DHC encode | FSE encode | DHC decode | FSE decode | Decode ratio |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel GCC | 706.0 | 593.3 | 3,913.0 | 678.4 | 5.77× |
| Intel MSVC | 544.4 | 541.4 | 3,390.9 | 640.8 | 5.29× |
| Kunpeng GCC (archived) | 420.4 | 389.6 | 2,594.0 | 366.6 | 7.08× |

![Proba80 decode throughput](docs/images/cdf4c2e/prob80-decode-en.svg)

<details>
<summary>Proba80 encoding chart</summary>

![Proba80 encode throughput](docs/images/cdf4c2e/prob80-encode-en.svg)

</details>

### Silesia

DHC decoded **all 12 files faster** in each of the three builds at 128 KiB. On `nci`, Intel GCC reached 2,212.6 MiB/s versus 674.9 for FSE. Across the corpus, DHC produced 54,772 fewer block bytes. Each row summarizes five measured rounds.

| Platform and build | DHC encode | FSE encode | DHC decode | FSE decode | Decode ratio |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel GCC | 689.7 | 641.0 | 1,270.0 | 753.8 | 1.68× |
| Intel MSVC | 534.3 | 561.3 | 1,131.4 | 676.1 | 1.67× |
| Kunpeng GCC (archived) | 416.7 | 408.8 | 915.8 | 436.6 | 2.10× |

![Intel GCC decode throughput by file](docs/images/cdf4c2e/silesia-decode-en.svg)

<details>
<summary>Intel GCC size and encoding charts</summary>

![Block output as a fraction of input](docs/images/cdf4c2e/silesia-size-en.svg)

![Encode throughput](docs/images/cdf4c2e/silesia-encode-en.svg)

</details>

<details>
<summary>Kunpeng 920 decode, encode and size charts (archived)</summary>

![Kunpeng decode throughput](docs/images/kunpeng-decode-en.svg)

![Kunpeng encode throughput](docs/images/kunpeng-encode-en.svg)

![Kunpeng block size](docs/images/kunpeng-size-en.svg)

</details>

### What does table fusion contribute?

A paired test on Intel GCC held the encoded sizes constant. Fusion reduced logical lookups by **30.70%**, from 216,531,227 to 150,055,209. Median decoding rose from 1,080.1 to 1,310.3 MiB/s, a **21.3% gain**. The fused build was faster in all eight pairs.

![Silesia block types and bytes per lookup](docs/images/files.svg)

Across 1,610 ANS blocks, the decoder emitted **1.403 bytes per lookup** on average. Entries emitting two to four bytes produced 53.86% of output. Counts include zero-output secondary-table redirects.

### 4 KiB pages

At 4 KiB the Intel GCC build produced 61.406% of input versus 62.724% for FSE. The respective decode medians were 457.9 and 502.9 MiB/s. The archived Kunpeng medians were 444.0 and 338.3 MiB/s. Table construction recurs on every page.

[Reproduce the experiments and charts](docs/paper/README.md) · [Detailed analysis](docs/paper/DHC.md) · [Earlier Silesia benchmarks](docs/BENCHMARKS.md)

## Use the library

Link the installed target `dhc::dhc`. For source integration replace the first line with `add_subdirectory(vendor/dhc)`.

```cmake
find_package(dhc CONFIG REQUIRED)
add_executable(my_app main.c)
target_link_libraries(my_app PRIVATE dhc::dhc)
```

Save the code below as `main.c` and place `input.bin` in the working directory. Use three distinct paths. **Success replaces the destination file.**

```c
#include <dhc.h>
#include <stdio.h>

int main(void)
{
    DhcStats stats;
    DhcStatus rc = dhc_compress_file("input.bin", "archive.dhc", &stats);
    if (rc == DHC_OK) {
        printf("%u blocks\n", (unsigned)stats.block_count);
        rc = dhc_decompress_file("archive.dhc", "restored.bin", NULL);
    }
    if (rc == DHC_OK) return 0;
    fprintf(stderr, "%s\n", dhc_error_string(rc));
    return 1;
}
```

The [public header](include/dhc.h) exposes synchronous file operations. The statistics argument may be `NULL`. Failure preserves the previous destination.

[API](docs/API.md) · [C example](examples/roundtrip.c) · [CLI](docs/EXAMPLES.md) · [Test vectors](tests/vectors/README.md) · [Development](docs/DEVELOPMENT.md) · [Contributing](CONTRIBUTING.md) · [Third-party notices](THIRD_PARTY_NOTICES.md)

## Beta compatibility

The API and file format may change in any release, including patch releases. Backward and forward file compatibility are not guaranteed. Keep the matching decoder with archives you need to retain, or decompress and re-encode before upgrading. The current format identifier is 0.

---

叶国栋 · 开源软件与实时系统教育部工程研究中心
