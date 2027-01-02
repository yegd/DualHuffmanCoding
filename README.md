<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# Dual Huffman Coding (DHC) · Multi-symbol tANS entropy coding in C11

[![Build and test](https://github.com/yegd/DualHuffmanCoding/actions/workflows/ci.yml/badge.svg)](https://github.com/yegd/DualHuffmanCoding/actions/workflows/ci.yml) [![MIT license](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)

[简体中文](README.zh-CN.md) · [Contribute](CONTRIBUTING.md) · [Entropy coding optimization](#entropy-coding-optimization) · [Quick start](#quick-start) · [How it works](#how-it-works) · [Measurements](#measurements) · [C API](#use-the-library) · [MIT](LICENSE)

DHC is a C11 library for the entropy coding stage of lossless compression. It uses paired prefix codes to build a tabled asymmetric numeral system (tANS). **One table lookup can decode up to four consecutive bytes from the same stream.**

> **Beta · Contributions welcome.** The API and [file format v0](docs/FORMAT.md) may change. [Keep your original data](#beta-compatibility).
>
> [Try a benchmark on your CPU](https://github.com/yegd/DualHuffmanCoding/issues/1) and share the result in English or Chinese. No dataset download or pull request needed.
> For a first patch, [report per-file gains in Python](https://github.com/yegd/DualHuffmanCoding/issues/2) or [test decoder statistics in C](https://github.com/yegd/DualHuffmanCoding/issues/3).

On the 12 files of the Silesia corpus, DHC reached **2.13× the decode throughput of FSE 0.9.0 on Intel and 2.17× on Kunpeng**. Both used one thread and 128 KiB blocks. Block output was 61.931% of the input for DHC and 61.957% for FSE. [Method and raw results](docs/benchmarks/6b4f9c9/README.md)

[**Try the interactive decoder**](https://yegd.github.io/DualHuffmanCoding/) · [Compare CPUs and block sizes](https://yegd.github.io/DualHuffmanCoding/#bench) · [AtomGit](https://atomgit.com/lzuorc/DualHuffmanCoding)

## Why DHC

- Portable C decoder with multi-symbol table fusion and optional AVX2/BMI2 acceleration.
- Independent byte-frequency modeling for each block.
- Experimental [in-memory block API](include/dhc_block.h) with optional [reusable entropy tables](CONTRIBUTING.md#try-the-block-api).
- CMake library target and command-line compressor. DHC code is [MIT](LICENSE) with [BSD-licensed components](THIRD_PARTY_NOTICES.md).
- Reproducible comparisons with FSE on skewed data and the Silesia corpus.
- File compression and decompression with CRC32C and decoder resource limits.

[**Technical report**](docs/paper/DHC.md) · [PDF](docs/paper/DHC.pdf) · [中文报告](docs/paper/DHC.zh-CN.md) · [Report experiments](docs/paper/README.md)

The table shows median single-thread DHC decode rates for **128 KiB** blocks, with the ratio to the bundled FSE 0.9.0 in parentheses. The synthetic prob80 sample has one symbol accounting for about 80% of the input.

| Input | Intel Core Ultra 5 225H · MSVC | Kunpeng 920 · GCC | DHC / FSE block output |
| --- | ---: | ---: | ---: |
| Silesia · 12 files | 1,816.3 MiB/s (**2.13×**) | 935.5 MiB/s (**2.17×**) | 61.931% / 61.957% of input |
| prob80 · 16 MiB | 5,479.5 MiB/s (**7.47×**) | 2,607.2 MiB/s (**7.11×**) | 0.9081 / 0.9050 bits per byte |

## Entropy coding optimization

Join the experiments on [tANS decoding speed](https://github.com/yegd/DualHuffmanCoding/issues/4) or [compression ratio on 4 KiB pages](https://github.com/yegd/DualHuffmanCoding/issues/5). A counterexample or a reproducible measurement in a comment is useful on its own.

**When does decoding more symbols per lookup pay off?** In an [Intel experiment with 128 KiB blocks](docs/benchmarks/6b4f9c9/intel-fusion.json), turning on table fusion increased median decode throughput by **84.92% on `nci`** and reduced it by **2.18% on `x-ray`**. Compressed sizes stayed equal. These are eight paired runs of two DHC builds on each file.

| Research question | Where to start |
| --- | --- |
| Can a byte histogram predict when to skip table fusion? | Compare [single-symbol](docs/benchmarks/6b4f9c9/intel-count-single.json) and [fused](docs/benchmarks/6b4f9c9/intel-count.json) lookup counts. Include [table construction](src/lib/core/dhc_decode_engine.c) in the timing. |
| Can better frequency quantization improve the compression ratio without trial encodes? | Try counts `(8064, 8064, 256)` in the [quantizer](src/lib/core/dhc_subchannel.c). The [study](docs/OPTIMIZATION.zh-CN.md) measured a gap of 0.09635 bits per byte above empirical entropy. Test on fresh permutations. |
| Can a smaller model help 4 KiB pages? | On Silesia, [frequency tables](src/lib/format/dhc_frequency.c) accounted for about 78% of the [bits above per-page zero-order entropy](docs/benchmarks/zero-order/entropy.csv). Compare total block bytes, including the model. |

<details>
<summary>Recheck the data or benchmark your own change</summary>

Run these Python 3 checks from the repository root. They use the committed data and need no corpus download.

```sh
python3 docs/paper/verify_example.py
python3 docs/benchmarks/6b4f9c9/verify.py
```

The last two lines report **16.06% higher median throughput** and **30.70% fewer lookups** across Silesia. To repeat the experiment on a 64-bit system, unpack the [12 files](tests/silesia.sha256) under `data/silesia`. Use the same compiler and flags for both builds. These commands use CMake and Ninja.

```sh
cmake -S benchmarks -B build/fused -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake -S benchmarks -B build/single -G Ninja -DCMAKE_BUILD_TYPE=Release -DDHC_BENCH_SINGLE_SYMBOL=ON
cmake --build build/fused --target compare_blocks
cmake --build build/single --target compare_blocks
python3 benchmarks/paired_lookup.py --merged build/fused/compare_blocks --single build/single/compare_blocks --corpus data/silesia --out build/fusion.json
```

On Windows, use `python` and append `.exe` to both executable paths. The [driver](benchmarks/paired_lookup.py) alternates build order, checks restored bytes and compares compressed lengths. For the published Intel flags and CPU affinity, see the [benchmark notes](docs/benchmarks/6b4f9c9/README.md). [How to report results](CONTRIBUTING.md)

</details>

## Use cases

DHC is a practical candidate for storage formats, columnar or telemetry blocks, binary resource pipelines, and custom compression formats that already operate on byte symbols. Try the [experimental in-memory block API](docs/API.md#independent-blocks) for a custom container or the [file API](docs/API.md#file-operations) for a complete archive.

## Quick start

Use a C11 compiler and CMake 3.20+ for these commands. They build the portable implementation and run the test suite. See [installation](docs/INSTALL.md) for CMake 3.16–3.19 and [SDK instructions](docs/SDK.md) for prebuilt packages.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The **optimized Windows x64 build** matches the Intel measurements above. On a CPU with AVX2 and BMI2, run the following commands in the Visual Studio 2022 x64 Native Tools Command Prompt with CMake 3.20+, Ninja and MASM. [Linux, ARM64 and portable builds](docs/INSTALL.md)

```bat
cmake -S . -B build-msvc -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DDHC_ENABLE_MSVC_BMI2=ON "-DCMAKE_C_FLAGS_RELEASE=/O2 /Ob2 /DNDEBUG /arch:AVX2"
cmake --build build-msvc --parallel
ctest --test-dir build-msvc --output-on-failure

.\build-msvc\dhc.exe compress README.md build-msvc\sample.dhc
.\build-msvc\dhc.exe decompress build-msvc\sample.dhc build-msvc\restored.md
cmake -E compare_files README.md build-msvc\restored.md
```

The last command compares the restored file with the original byte for byte and returns zero on success. `/arch:AVX2` applies to all C code. The four-stream assembly loop checks for BMI2 at runtime. The rest of this build still requires AVX2.

```bat
.\build-msvc\dhc.exe selftest
.\build-msvc\dhc.exe bench README.md
.\build-msvc\dhc.exe prob80 16
.\build-msvc\dhc.exe silesia data\silesia
```

These commands run the self-test, benchmark one file, generate a skewed sample and test a full corpus. Supply the [12 unpacked Silesia files](tests/silesia.sha256) for the last command. On Windows, the benchmark needs a writable temporary directory.

### Block size and memory

| Encoder setting | Block size | ANS states | Default writer limit |
| --- | ---: | ---: | ---: |
| Default (`DHC_DEFAULT_BLOCK_LOG2=17`) | 128 KiB | 16,384 | 1 TiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=12` | 4 KiB | 1,024 | 32 GiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=26` | 64 MiB | 16,384 | 1 TiB |

Choose a block size at build time. The decoder reads it from the archive. Blocks containing just one distinct byte use RLE. RAW storage handles blocks where ANS saves no space. The writer includes a file-wide CRC32C. At the default block size, the double-buffered encoder requests 699,820 bytes (about 683.4 KiB) plus the block index and other overhead. The decoder has independent [output, block count and expansion limits](docs/API.md#decoder-limits). See [memory limits](docs/API.md#memory) and [security](SECURITY.md).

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

Both platforms ran [the same source revision](https://github.com/yegd/DualHuffmanCoding/tree/6b4f9c9d82896a71794b08471c35612c4761eb97). The Intel Core Ultra 5 225H used Windows x64 and the MSVC configuration above. The Kunpeng 920 used GCC 13.3 in a Linux AArch64 guest. Both codecs ran on one fixed logical CPU per system and alternated order. Rates are **median MiB/s over 18 rounds** after one warm-up.

The [in-memory comparison](docs/benchmarks/6b4f9c9/README.md) times histograms, modeling, table construction and block processing. File I/O, outer framing and CRC32C are excluded. Each decoded result was checked byte for byte. The next two tests use the default 128 KiB blocks.

### prob80 · Skewed byte frequencies

One byte occupies about 80% of the generator's probability table. The 16 MiB sample has an empirical zero-order entropy of 0.9044 bits per byte. DHC produced **1,904,376 block bytes**, 6,448 more than FSE's 1,897,928. DHC decoded at **over 7×** FSE's throughput on both CPUs.

| Platform | DHC encode | FSE encode | DHC decode | FSE decode | Decode ratio |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel 225H | 840.6 | 669.1 | 5,479.5 | 733.6 | **7.47×** |
| Kunpeng 920 | 456.4 | 388.4 | 2,607.2 | 366.5 | **7.11×** |

![prob80 throughput on both CPUs. The encode and decode panels use different scales.](docs/images/6b4f9c9/prob80-en.svg)

### Silesia · 12 files

DHC had **higher median encode and decode rates on all 12 files** than FSE on both systems. On Intel, `nci` decoded at 2,957.2 MiB/s with DHC and 741.4 MiB/s with FSE. Across 211,938,580 input bytes, DHC produced 131,255,321 block bytes, **54,772 fewer** than FSE.

| Platform | DHC encode | FSE encode | DHC decode | FSE decode | Decode ratio |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel 225H | 793.1 | 696.7 | 1,816.3 | 852.6 | **2.13×** |
| Kunpeng 920 | 446.9 | 408.8 | 935.5 | 431.1 | **2.17×** |

![Silesia decode throughput by file and across the corpus on both CPUs](docs/images/6b4f9c9/silesia-decode-en.svg)

<details>
<summary>Per-file encoding throughput and compressed size</summary>

![Encoding throughput on both CPUs](docs/images/6b4f9c9/silesia-encode-en.svg)

![Block output as a percentage of input. Both CPUs gave identical sizes.](docs/images/6b4f9c9/silesia-size-en.svg)

</details>

### How block size affects speed and size

On Silesia, 4 KiB pages capture local byte distributions and give the smallest output. The encoder counts frequencies independently for 51,746 pages. The default 128 KiB setting needs 1,621 blocks. With a 64 MiB limit, each file fits in one partial block. Decoding gets faster and the output grows.

| Silesia block | Output / input (DHC / FSE) | Intel decode (DHC / FSE) | Kunpeng decode (DHC / FSE) |
| --- | ---: | ---: | ---: |
| 4 KiB | 61.310% / 62.724% | 719.0 / 595.1 | 462.7 / 340.4 |
| **128 KiB** | 61.931% / 61.957% | 1,816.3 / 852.6 | 935.5 / 431.1 |
| 64 MiB | 64.998% / 64.999% | 2,131.9 / 858.2 | 1,059.1 / 439.2 |

A separate **64 MiB prob80** sample filled a whole block. On Intel, DHC decoded at 6,278.4 MiB/s and FSE at 762.1 MiB/s. On Kunpeng the corresponding rates were 2,976.7 and 373.8 MiB/s. [All rates and output sizes](docs/benchmarks/6b4f9c9/README.md#results)

### What does table fusion contribute?

A separate paired test on Intel toggled multi-symbol table fusion and kept the encoded sizes constant. Fusion reduced logical lookups on Silesia by **30.70%**, from 216,531,227 to 150,055,209. Median decode throughput rose from 1,468.8 to 1,704.6 MiB/s, a **16.06% gain**. The fused version was faster in seven of eight pairs.

![Silesia block output and bytes per lookup](docs/images/files.svg)

Across 1,610 ANS blocks, the decoder emitted **1.403 bytes per lookup** on average. Entries emitting two to four bytes produced 53.86% of the output. Counts include zero-output secondary-table redirects.

### Decode table construction

The recent [decode table change](docs/ALGORITHM.md) reduced scratch space at the default precision from 87,173 to 71,813 bytes, saving **15 KiB**. In [24 pairs against the previous revision](docs/benchmarks/6b4f9c9/README.md#revision-comparison), 128 KiB Silesia decode throughput improved by 3.13% on Intel and 2.32% on Kunpeng. On prob80, Intel was nearly unchanged and Kunpeng slowed by 2.33%.

[Reproduction and raw results](docs/benchmarks/6b4f9c9/README.md) · [Zero-order optimization study (Chinese)](docs/OPTIMIZATION.zh-CN.md) · [Technical report and experiments](docs/paper/README.md) · [Earlier Silesia measurements](docs/BENCHMARKS.md)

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

[API](docs/API.md) · [Block format](docs/BLOCK_FORMAT.md) · [C example](examples/roundtrip.c) · [CLI](docs/EXAMPLES.md) · [Test vectors](tests/vectors/README.md) · [Development](docs/DEVELOPMENT.md) · [Contributing](CONTRIBUTING.md) · [Third-party notices](THIRD_PARTY_NOTICES.md)

## Beta compatibility

The API and file format may change in any release, including patch releases. Backward and forward file compatibility are not guaranteed. Keep the matching decoder with archives you need to retain, or decompress and re-encode before upgrading. Run `dhc --version` to check the library version and the separate format identifier. [Changelog](CHANGELOG.md) · [Package verification](docs/RELEASING.md)

---

叶国栋 · 开源软件与实时系统教育部工程研究中心
