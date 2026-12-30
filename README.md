<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# DHC · Dual Huffman Coding

[简体中文](README.zh-CN.md) · [Quick start](#quick-start) · [Algorithm](docs/ALGORITHM.md) · [Measurements](#measurements) · [C API](#use-the-library) · [MIT](LICENSE)

**A symbol with probability ¾ carries about 0.415 bits of information. How can a decoder express that with integer-length binary prefixes?**

DHC assigns a symbol to several state intervals. Each interval has two prefixes. One identifies the symbol and subchannel, and the other identifies the subchannel within that symbol. The difference in their lengths tells the decoder how many bits to read. Some steps read a bit, others only change the state. Over many steps the average can fall below one bit.

DHC is a lossless file compression library written in C11. It uses a zero-order asymmetric numeral systems (ANS) model of byte frequencies in each block. When the state already determines several successive symbols, the decoder can emit **up to four bytes from one stream in a single lookup**.

**Beta** · **128 KiB** default block · Library `0.0.0` · [Format v0](docs/FORMAT.md) · 叶国栋 · 开源软件与实时系统教育部工程研究中心

> **Beta software.** The file format can change in any release. Cross-version compatibility is not guaranteed. See [compatibility](#beta-compatibility).

## Two prefixes, one state transition

Take a block of 3,072 A's and 1,024 B's. At the default precision of 14 bits, A gets 12,288 of the 16,384 states. B gets the other 4,096. Divide A's share into three intervals of 4,096 states and B's into two intervals of 2,048. Each interval is a **subchannel**.

![One global tree and two symbol-specific trees. The five matching pairs consume zero, zero, one, two and two bits.](docs/images/prefixes.svg)

Read from the two outer roots toward the center. Each row pairs a global state prefix G with a prefix S local to the output symbol. G identifies both the symbol and the subchannel. S only has to identify the subchannel within that symbol.

- `10` selects A. Replace `10` with `00` and keep the suffix. Both prefixes have the same length, so the decoder reads **zero bits**.
- `00` also selects A. Replacing it with `1` leaves room for **one bit** from the stream.
- `010` selects B. Replacing it with `0` leaves room for **two bits**.

The encoder knows the symbol, so it can start at that symbol's tree on the right. It writes the low bits of the state and restores the global prefix. Both directions reconstruct these trees from the same frequency levels. See [the derivation](docs/ALGORITHM.md#two-prefixes-per-transition) for how the subchannels partition the states and how the average bit cost relates to `−log₂ p`.

## How one lookup emits four bytes

Start at primary index `1280`. Its 11-bit representation is `10100000000`. The first two bits select A. Replacing `10` with `00` gives `00100000000`, or index `256`. The decoder has yet to read a single new bit.

![Four transitions on the same stream emit AAAB. One combined lookup reads three bits to select an index from zero to seven.](docs/images/lookup.svg)

Let `x` be the next bit and `y` the value of the following two bits. Step two can reach either `1536` or `1537`. Both emit A, and both paths then emit B. For all eight possible inputs, the three bits only affect the final index `4x + y`.

The table builder can combine the four steps. At runtime the decoder writes `AAAB` and reads three bits once. If those bits are `101`, the next index is `5`. The [lookup tests](tests/test_lookup.c) check all eight possibilities.

Three different ideas are at work here.

- **Zero-order modeling** uses individual byte counts. Shuffling the 4,096 bytes preserves the histogram and the model, but it can change the path through the states. The ordered example illustrates a transition.
- **Table fusion** shortens the chain of dependent lookups within a stream. The builder checks for consistent outputs, a common bit count and a fixed stride between successor bases.
- **Four-stream interleaving** gives the processor four independent state chains to advance. A combined entry only emits bytes from its own stream.

## Measurements

### Proba80 · a highly skewed distribution

On the 16 MiB Proba80 sample, the optimized Intel build decoded at **3,973 MiB/s**, about **5.78×** FSE. On the Kunpeng server the rate was **2,594 MiB/s**, about **7.08×** FSE. Both codecs produced similarly sized blocks.

| Build | DHC encode | FSE encode | DHC decode | FSE decode |
| --- | ---: | ---: | ---: | ---: |
| Intel · GCC x86 optimized | 728.1 | 608.3 | 3,973.1 | 687.5 |
| Intel · MSVC portable | 544.8 | 538.5 | 3,383.2 | 642.4 |
| Kunpeng · GCC AArch64 | 420.4 | 389.6 | 2,594.0 | 366.6 |

Rates are MiB/s, median of 15 measured rounds after one warm-up. The deterministic sample has a zero-order entropy of 0.9044 bits per byte. DHC produced 1,904,376 block bytes and FSE 1,897,928 bytes. The block totals exclude outer file framing.

![Proba80 encode throughput across the three builds](docs/images/prob80-encode-en.svg)

![Proba80 decode throughput across the three builds](docs/images/prob80-decode-en.svg)

[Raw measurements and reproduction](docs/PLATFORMS.md#proba80)

### Silesia

On Silesia with 128 KiB blocks, DHC decoded at **1,326 MiB/s**, about **1.70×** FSE's throughput, while producing nearly the same block size. Encoding reached **728 MiB/s**, about **10.9%** above FSE on this machine.

| Codec | Block output / input | Encode MiB/s | Decode MiB/s |
| --- | ---: | ---: | ---: |
| DHC | 61.931% | 727.7 | 1,326.2 |
| FSE 0.9.0 | 61.957% | 656.4 | 778.5 |

DHC decoded faster on all 12 files in this run. On `nci`, it reached 2,227 MiB/s versus 687 MiB/s for FSE, about 3.24× the throughput.

These are five-run medians on an Intel Core Ultra 5 225H, Windows x64, GCC 15.2. Both codecs used the same logical CPU and block boundaries with native CPU optimization. Timing includes model and table construction and excludes file I/O, outer framing and CRC32C. Block sizes include each codec's block representation. Results depend on the processor, compiler and input.

#### Compression ratio by file

![DHC and FSE compressed block size as a percentage of input for each Silesia file](docs/images/silesia-size-en.svg)

#### Encoding speed by file

![DHC and FSE encoding throughput for each Silesia file](docs/images/silesia-encode-en.svg)

#### Decoding speed by file

![DHC and FSE decoding throughput for each Silesia file](docs/images/silesia-decode-en.svg)

#### Kunpeng server · Linux AArch64

On the HiSilicon AArch64 virtual machine, DHC decoded Silesia at **915.8 MiB/s** versus **436.6 MiB/s** for FSE, about **2.10×** the throughput. Encoding reached 416.7 versus 408.8 MiB/s. The server exposed two logical CPUs under QEMU. Its exact processor model was not reported.

![Silesia encoding throughput on the Kunpeng server](docs/images/kunpeng-encode-en.svg)

![Silesia decoding throughput on the Kunpeng server](docs/images/kunpeng-decode-en.svg)

[Platform measurements, including 4 KiB and MSVC](docs/PLATFORMS.md) · [Size chart](docs/images/kunpeng-size-en.svg)

### What does table fusion contribute?

With fusion enabled, the default decoder reduced Silesia lookups from **216.5 million to 150.1 million**. In the paired experiment, decoding rose from **1,077.4 to 1,314.0 MiB/s**, a **22.0%** gain. Fusion was faster in all eight measured rounds. The two builds produced equal compressed sizes.

![Distribution of output bytes and ANS block types on Silesia](docs/images/files.svg)

On 1,610 ANS blocks, the decoder emitted **1.403 bytes per lookup** on average. Entries emitting two to four bytes accounted for 31.33% of lookups and 53.86% of output bytes. Secondary-table redirects count as zero-output lookups.

### Smaller blocks

At 4 KiB, DHC produced 61.406% of input versus FSE's 62.724%. Decode throughput was 528.4 versus 545.9 MiB/s. DHC defaults to 128 KiB for the balance shown above.

[Full benchmark report, raw data and reproduction commands](docs/BENCHMARKS.md) · [Regenerate charts](#regenerate-charts)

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

The last command exits with status zero when the files match. In PowerShell use `.\build\dhc.exe`. With GCC 13+ on x86-64 with BMI2 and AVX2, add `-DDHC_ENABLE_X86_OPT=ON` at configure time to target the local CPU. See [installation](docs/INSTALL.md) for other generators and CMake 3.16–3.19.

| Encoder setting | Block size | ANS states | Maximum input |
| --- | ---: | ---: | ---: |
| Default (`DHC_DEFAULT_BLOCK_LOG2=17`) | 128 KiB | 16,384 | 1 TiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=12` | 4 KiB | 1,024 | 32 GiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=26` | 64 MiB | 16,384 | 1 TiB |

Choose a block size at build time. The decoder reads it from the archive. Blocks containing just one distinct byte use RLE. RAW storage handles blocks where ANS saves no space. The writer includes a file-wide CRC32C. The default double-buffered encoder uses about 701 KiB of workspace plus the block index and other overhead. See [memory limits](docs/API.md#memory) and [security](SECURITY.md).

```sh
./build/dhc selftest
./build/dhc bench README.md
./build/dhc prob80 16
./build/dhc silesia data/silesia
```

These commands run the self-test, benchmark one file, generate a skewed sample and test the full corpus, respectively. Supply the [12 unpacked Silesia files](tests/silesia.sha256) for the final command.

## Regenerate charts

Run `python3 benchmarks/plot_results.py` from the repository root to render the six English and Chinese charts from the checked-in 128 KiB measurements. See [benchmark reproduction](docs/BENCHMARKS.md).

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
