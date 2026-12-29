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

**128 KiB** default block · Library `0.0.0` · [Format v0](docs/FORMAT.md) · 叶国栋 · 开源软件与实时系统教育部工程研究中心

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

### How often does fusion help?

On the 1,610 ANS blocks of Silesia, the default decoder emitted an average of **1.403 bytes per lookup**. Entries that wrote two to four bytes accounted for **31.33% of lookups** and produced **53.86% of the decoded bytes**.

![Per-file Silesia results. The decoder emits 2.634 bytes per lookup on nci and 0.974 on sao.](docs/images/files.svg)

The left column counts all compressed blocks. The right counts ANS blocks only. The dashed line marks one byte per lookup. On `nci` the average is 2.634. On `sao` the average falls to 0.974 because long prefixes can require a zero-output redirect into a secondary table. These redirects outnumber the lookups saved by multi-byte output on that file.

We isolated fusion by switching off the merging step and keeping the encoder and four-stream decoding loop unchanged. The output sizes matched for each file. Every restored file was checked byte for byte.

| Silesia, 128 KiB blocks | Fusion off | Fusion on | Change |
| --- | ---: | ---: | ---: |
| ANS lookups | 216,531,227 | 150,055,209 | −30.70% |
| Decode throughput, median of eight runs | 1,077.4 MiB/s | 1,314.0 MiB/s | +21.96% |

The default decoder was faster in each of the eight rounds. With independent 4 KiB pages it often skips fusion. The lookup count fell by just 0.76% and the speed difference changed sign across rounds. The [paired experiment](docs/BENCHMARKS.md#isolating-table-fusion) includes raw measurements and reproduction commands.

### DHC and FSE on the same blocks

| Block | Codec | Block bytes / input | Encode MiB/s | Decode MiB/s |
| --- | --- | ---: | ---: | ---: |
| 128 KiB | DHC | 61.931% | 727.7 | 1,326.2 |
| 128 KiB | FSE | 61.957% | 656.4 | 778.5 |
| 4 KiB | DHC | 61.406% | 391.7 | 528.4 |
| 4 KiB | FSE | 62.724% | 394.9 | 545.9 |

This separate comparison reports five-run medians on an Intel Core Ultra 5 225H running Windows x64. GCC 15.2 targeted the local CPU for both codecs. Each ran on the same logical core with identical block boundaries. Timing includes per-block model and table construction and excludes file I/O, outer framing and CRC32C. See [input hashes, flags and timings](docs/BENCHMARKS.md).

### Why did smaller pages compress better but decode more slowly?

Smaller blocks capture more local distributions. On Silesia the empirical zero-order entropy per block, weighted by input bytes and expressed as a fraction of input size, fell from 61.756% to 59.210%. The number of independent blocks rose from 1,621 to 51,746 and model precision changed from 14 to 10 bits. Actual DHC block size fell from 61.931% to 61.406%.

On short pages some symbols appear only a few times, leaving little work over which to spread the cost of building the table. DHC uses payload length and subchannel count to decide whether to precompute additional transitions. In the 4 KiB comparison DHC saved 2,793,800 bytes relative to FSE, while FSE decoded faster. DHC defaults to 128 KiB.

### Zero-bit steps on skewed data

A symbol with more than half the states can have transitions that read zero bits. For normalized probability `p` between ½ and 1, DHC requires a global prefix length of at least `ceil(−log₂(1−p))`. At `p = 0.8` the bound is three bits. Both prefixes can still have length three, so the transition itself reads zero bits.

Running `dhc prob80 16` gave a **1,904,696-byte** archive for a 16 MiB pseudorandom multi-symbol input. Including the header and index, that is **0.9082 bits per input byte** against an empirical zero-order entropy of 0.9044 bits per byte. The fractional value is an average over the archive. Each step reads or writes an integer number of bits.

See [zero-bit transitions](docs/ALGORITHM.md#zero-bit-transitions) for the distinction between prefix width, cycles, reachability and termination.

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

The [public header](include/dhc.h) exposes synchronous file operations. The statistics argument may be `NULL`. Failure preserves the previous destination. The API and file format may change.

[API](docs/API.md) · [C example](examples/roundtrip.c) · [CLI](docs/EXAMPLES.md) · [Test vectors](tests/vectors/README.md) · [Development](docs/DEVELOPMENT.md) · [Contributing](CONTRIBUTING.md) · [Third-party notices](THIRD_PARTY_NOTICES.md)
