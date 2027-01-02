<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# Silesia benchmarks

> **Earlier measurements · 历史测试**
>
> See the [Intel and Kunpeng measurements used in the README](benchmarks/6b4f9c9/README.md) and the [earlier technical report](paper/README.md). 本页保留历史记录。首页使用的双平台实测见[本轮数据](benchmarks/6b4f9c9/README.md)。

[Home](../README.md) · [中文首页](../README.zh-CN.md) · [How the decoder works](ALGORITHM.md) · [Build options](INSTALL.md)

These measurements cover all 12 [Silesia files](../tests/silesia.sha256), totaling **211,938,580 bytes**. Each file starts on its own block boundary. The corpus is excluded from the repository.

For Linux AArch64 and Visual Studio measurements, see [platform results / 平台测试](PLATFORMS.md).

## Main results

At 128 KiB, DHC decoded at **1,326.2 MiB/s** versus **778.5 MiB/s** for FSE, about **1.70×** the throughput. The block output ratios were 61.931% and 61.957%, respectively. Table fusion reduced lookups by 30.70% in the separate paired experiment.

![Compressed size by file](images/silesia-size-en.svg)

![Encoding throughput by file](images/silesia-encode-en.svg)

![Decoding throughput by file](images/silesia-decode-en.svg)

The charts use the five measured rounds in [block17.json](benchmarks/block17.json). Per-file throughput is the median of each file's rates. Corpus throughput uses total bytes divided by total time.

Run `python3 benchmarks/plot_results.py` to regenerate the three English charts above. Add `--out build/charts` to export both English and Chinese versions separately.

## In-memory block comparison

The [benchmark](../benchmarks/compare_blocks.c) runs one codec at a time on one logical CPU. Both codecs use the same block boundaries. Each rate is the median of five full-corpus runs, followed by the observed minimum and maximum. Output percentages are compressed bytes divided by input bytes. Lower percentages mean smaller output.

| Block | Codec | Output bytes | Output / input | Encode MiB/s | Decode MiB/s |
| --- | --- | ---: | ---: | ---: | ---: |
| 128 KiB | DHC | 131,255,321 | 61.931% | 727.7 (726.9–730.2) | 1,326.2 (1,311.9–1,337.4) |
| 128 KiB | FSE | 131,310,093 | 61.957% | 656.4 (654.8–663.2) | 778.5 (768.6–780.2) |
| 4 KiB | DHC | 130,142,453 | 61.406% | 391.7 (388.6–403.7) | 528.4 (520.6–545.2) |
| 4 KiB | FSE | 132,936,253 | 62.724% | 394.9 (377.5–408.2) | 545.9 (541.2–561.9) |

The default 128 KiB blocks produced the highest DHC throughput in this comparison. At 4 KiB, DHC produced smaller blocks than FSE while FSE decoded faster. Workloads with different distributions or hardware can give different results.

- **Machine.** Intel Core Ultra 5 225H, logical CPU 2, Windows x64 build 26300, GCC 15.2.0 with the MinGW-w64 UCRT runtime, Release build. Both codecs used `-march=native`. DHC also used `DHC_ENABLE_X86_OPT=ON`. The default library build leaves that option off.
- **Codecs.** DHC 0.0.0 with B = 14 for 128 KiB and B = 10 for 4 KiB. The [bundled FSE 0.9.0](../THIRD_PARTY_NOTICES.md) uses `FSE_compress` with its defaults. The benchmark copies RAW bytes for an FSE return value of zero and stores one byte for RLE. Both decoders receive the original and compressed lengths externally. FSE uses these lengths to identify RAW and RLE. DHC retains its internal block prefixes.
- **Timing.** Each file uses one complete encoding pass followed by a decoding pass. Histogram construction, model building, table creation and fallback handling are timed. File I/O, memory allocation, initial table template setup, outer file headers, CRC32C and byte comparison are excluded. Every decoded file is compared with its source.
- **Aggregation.** The [driver](../benchmarks/compare_blocks.py) alternates codec order across files and rounds and discards one warm-up. Each round divides the total input in MiB by the sum of that codec's elapsed seconds over all files. No per-file rate averaging is used.

The [128 KiB measurements](benchmarks/block17.json) and [4 KiB measurements](benchmarks/block12.json) contain all rounds, execution order, versions, input hashes and executable hashes.

## DHC archives

The [CLI check](../scripts/benchmark.py) writes one v0 archive per input file. The extra space is the sum of the 12 file headers, including CRC32C and packed length indexes. The writer uses 18 bits per block index entry at 128 KiB and 13 bits at 4 KiB. For each file the check restores the original bytes, tests a flipped checksum and a truncated archive, and verifies that a failed decode preserves the destination.

| Block | Blocks | Block bytes | Headers and indexes | Archive bytes | Output / input |
| --- | ---: | ---: | ---: | ---: | ---: |
| 128 KiB | 1,621 | 131,255,321 | 4,037 | 131,259,358 | 61.933% |
| 4 KiB | 51,746 | 130,142,453 | 84,476 | 130,226,929 | 61.446% |

## What changes with block size?

A smaller block can capture a more local byte distribution. Each block must also carry its own model, and the construction cost is spread across fewer bytes. The [empirical zero-order entropy](ALGORITHM.md#interpret-the-entropy-comparison) uses each block's actual histogram. The gap is the DHC block percentage minus this reference, in percentage points. It includes model representation, state and coding overhead.

| Block | H₀ / 8 | Gap (pp) | ANS blocks | Lookups | Bytes per lookup |
| --- | ---: | ---: | ---: | ---: | ---: |
| 128 KiB | 61.756% | 0.175 | 1,610 | 150,055,209 | 1.4028 |
| 4 KiB | 59.210% | 2.196 | 50,524 | 205,356,592 | 1.0077 |

The [128 KiB counts](benchmarks/count17.json) and [4 KiB counts](benchmarks/count12.json) come from a separate instrumented build. Only ANS blocks contribute. Each `counts` array lists transitions emitting zero through four bytes in that order. The denominator includes zero-output redirects. The short-page decoder can skip lookahead, so most 4 KiB lookups emit one byte. The distribution depends on the input and the decoder implementation.

## Reproduce the comparison

Run from the repository root with Python 3.9+, CMake, Ninja and a 64-bit GCC toolchain. Put the unpacked files directly in `data/silesia/`. Check their hashes against [the manifest](../tests/silesia.sha256). In a POSIX shell with GNU coreutils, run `(cd data/silesia && sha256sum -c ../../tests/silesia.sha256)`.

The commands below target x86-64 with GCC 13+, BMI2 and AVX2. On other CPUs omit both `-DDHC_ENABLE_X86_OPT=ON` and `-DCMAKE_C_FLAGS=-march=native`. Use an available logical CPU for `--pin` or omit that option. On Windows add `.exe` to the executable paths. Use separate build directories for timing and counting.

```sh
for log in 17 12
do
  cmake -S benchmarks -B "build/bench-$log" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DDHC_DEFAULT_BLOCK_LOG2="$log" -DDHC_ENABLE_X86_OPT=ON -DCMAKE_C_FLAGS=-march=native
  cmake --build "build/bench-$log" --parallel
  python3 benchmarks/compare_blocks.py --exe "build/bench-$log/compare_blocks" \
    --corpus data/silesia --runs 5 --pin 2 --out "build/block$log.json"
  python3 benchmarks/entropy_reference.py --results "build/block$log.json" \
    --corpus data/silesia --out "build/entropy$log.json"

  cmake -S benchmarks -B "build/count-$log" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DDHC_DEFAULT_BLOCK_LOG2="$log" -DDHC_ENABLE_X86_OPT=ON -DCMAKE_C_FLAGS=-march=native \
    -DDHC_COUNT_LOOKUPS=ON
  cmake --build "build/count-$log" --parallel
  python3 benchmarks/lookup_stats.py --exe "build/count-$log/count_lookups" \
    --corpus data/silesia --out "build/count$log.json"
done
```

For the file checks, build the two CLIs using the [installation guide](INSTALL.md#build-and-test). The archive totals above were checked with the portable default CLI and an x86-optimized 4 KiB CLI. Both configurations produce the same format. The script records separate wall and codec times. Its results include file-level operations, so use the block driver above for direct comparisons with FSE.

```sh
python3 scripts/benchmark.py --exe build/dhc --corpus data/silesia --runs 1 --out build/cli17.json
python3 scripts/benchmark.py --exe build4k/dhc --corpus data/silesia --runs 1 --out build/cli12.json
```

To isolate the cost of merging transitions, configure another benchmark directory with `-DDHC_BENCH_SINGLE_SYMBOL=ON` and the same compiler and block settings. Pass the two `compare_blocks` executables to [paired_lookup.py](../benchmarks/paired_lookup.py) using `--merged`, `--single`, `--corpus` and `--out`. This test runs eight measured rounds with alternating execution order.

## Isolating table fusion

The [single-symbol build](../benchmarks/CMakeLists.txt) disables table fusion during construction. The paired experiment alternates build order and codec order on logical CPU 2, discards one warm-up and records eight rounds. Both builds use the same block boundaries and produce equal compressed sizes. Each run verifies the restored bytes.

| Block | Lookups, fusion off | Lookups, fusion on | Reduction | Decode off, MiB/s | Decode on, MiB/s |
| --- | ---: | ---: | ---: | ---: | ---: |
| 128 KiB | 216,531,227 | 150,055,209 | 30.70% | 1,077.4 | 1,314.0 |
| 4 KiB | 206,933,268 | 205,356,592 | 0.76% | 462.2 | 487.7 |

The rates are medians of full-corpus throughput. At 128 KiB the fused build was faster in all eight rounds. At 4 KiB the decoder can select its single-symbol page path, and the paired rates varied in both directions. The two medians alone do not establish a stable speedup for pages.

The [128 KiB paired runs](benchmarks/ablate17.json) and [4 KiB paired runs](benchmarks/ablate12.json) include per-file times. Lookup counts for the control builds are in [128 KiB](benchmarks/scount17.json) and [4 KiB](benchmarks/scount12.json). The normal counts are in [count17.json](benchmarks/count17.json) and [count12.json](benchmarks/count12.json).

For each block size, build a control using the same flags as the normal benchmark and add `-DDHC_BENCH_SINGLE_SYMBOL=ON`. Use `-DDHC_COUNT_LOOKUPS=ON` in a separate control build to count its lookups. For example

```sh
cmake -S benchmarks -B build/single17 -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DDHC_DEFAULT_BLOCK_LOG2=17 -DDHC_ENABLE_X86_OPT=ON \
  -DCMAKE_C_FLAGS=-march=native -DDHC_BENCH_SINGLE_SYMBOL=ON
cmake --build build/single17 --parallel
python3 benchmarks/paired_lookup.py --merged build/bench-17/compare_blocks \
  --single build/single17/compare_blocks --corpus data/silesia \
  --pin 2 --out build/paired17.json
```
