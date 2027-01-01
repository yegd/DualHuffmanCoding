# DHC and FSE · Intel Core Ultra 5 225H and Kunpeng 920

[English home](../../../README.md) · [中文首页](../../../README.zh-CN.md) · [Source tested](https://github.com/yegd/DualHuffmanCoding/tree/6b4f9c9d82896a71794b08471c35612c4761eb97) · [Verify the numbers](verify.py) · [Regenerate the charts](render.py)

两台机器使用相同的 DHC 源码和随库 FSE 0.9.0。下表中的文件链接包含每轮计时、输入和程序的 SHA-256。**块输出**不含外层文件头、索引和 CRC32C。完整归档另列。与上一版的对照按轮配对统计，和 DHC 对 FSE 的测试各自独立。

## Results

Each input links to its raw measurements. The rate columns are median MiB/s. Ratios divide the unrounded DHC and FSE decode medians. Both platforms produced identical byte counts for every input and codec.

| Input | Block | Platform | DHC encode | FSE encode | DHC decode | FSE decode | Decode ratio |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| [prob80](intel-prob80-17.json) | 128 KiB | Intel | 840.6 | 669.1 | 5,479.5 | 733.6 | 7.47× |
| [prob80](kunpeng-prob80-17.json) | 128 KiB | Kunpeng | 456.4 | 388.4 | 2,607.2 | 366.5 | 7.11× |
| [prob80](intel-prob80-12.json) | 4 KiB | Intel | 714.4 | 542.7 | 1,618.6 | 627.9 | 2.58× |
| [prob80](kunpeng-prob80-12.json) | 4 KiB | Kunpeng | 400.6 | 329.9 | 860.0 | 323.1 | 2.66× |
| [prob80](intel-prob80-26.json) | 64 MiB | Intel | 839.8 | 688.5 | 6,278.4 | 762.1 | 8.24× |
| [prob80](kunpeng-prob80-26.json) | 64 MiB | Kunpeng | 459.8 | 398.1 | 2,976.7 | 373.8 | 7.96× |
| [Silesia](intel-silesia-17.json) | 128 KiB | Intel | 793.1 | 696.7 | 1,816.3 | 852.6 | 2.13× |
| [Silesia](kunpeng-silesia-17.json) | 128 KiB | Kunpeng | 446.9 | 408.8 | 935.5 | 431.1 | 2.17× |
| [Silesia](intel-silesia-12.json) | 4 KiB | Intel | 455.2 | 423.6 | 719.0 | 595.1 | 1.21× |
| [Silesia](kunpeng-silesia-12.json) | 4 KiB | Kunpeng | 286.2 | 279.1 | 462.7 | 340.4 | 1.36× |
| [Silesia](intel-silesia-26.json) | 64 MiB | Intel | 782.7 | 705.2 | 2,131.9 | 858.2 | 2.48× |
| [Silesia](kunpeng-silesia-26.json) | 64 MiB | Kunpeng | 447.8 | 420.5 | 1,059.1 | 439.2 | 2.41× |

### Output sizes

The [prob80 generator](../../../benchmarks/compare_prob80.py) uses seed 1 and a 2,048-entry table. The Silesia runs use [12 files](../../../tests/silesia.sha256) totaling 211,938,580 bytes. Each file starts a new block. At the 64 MiB setting the synthetic sample fills one full block, while each Silesia file occupies one partial block.

| Input | Block | Blocks | DHC bytes | FSE bytes | DHC / FSE bits per input byte |
| --- | ---: | ---: | ---: | ---: | ---: |
| prob80 · 16 MiB | 128 KiB | 128 | 1,904,376 | 1,897,928 | 0.90808 / 0.90500 |
| prob80 · 16 MiB | 4 KiB | 4,096 | 1,955,376 | 1,922,960 | 0.93240 / 0.91694 |
| prob80 · 64 MiB | 64 MiB | 1 | 7,609,167 | 7,587,778 | 0.90708 / 0.90453 |
| Silesia | 128 KiB | 1,621 | 131,255,321 | 131,310,093 | 4.95447 / 4.95653 |
| Silesia | 4 KiB | 51,746 | 129,939,761 | 132,936,253 | 4.90481 / 5.01792 |
| Silesia | 64 MiB | 12 | 137,756,833 | 137,758,321 | 5.19988 / 5.19993 |

A separate [Windows CLI check](archives.json) compressed each Silesia file into its own v0 archive. The JSON keys give the block limit in bytes. The default decoder restored all 36 archives byte for byte. The extra bytes include the file headers, packed length indexes where present and CRC32C.

| Block | Extra bytes | DHC archive bytes | Archives / input |
| --- | ---: | ---: | ---: |
| 128 KiB | 4,037 | 131,259,358 | 61.933% |
| 4 KiB | 84,476 | 130,024,237 | 61.350% |
| 64 MiB | 432 | 137,757,265 | 64.999% |

## Method

- **Intel Core Ultra 5 225H** ran Windows 11 x64 on logical CPU 11. Visual Studio 2022 Developer Command Prompt v17.14.26 supplied MSVC 19.44.35222 and MASM. Both codecs used `/O2 /Ob2 /DNDEBUG /arch:AVX2`. DHC enabled its BMI2 four-stream decoder. A preliminary run coincided with other CPU-intensive tasks. We repeated the entire Intel matrix with the same binaries after that load subsided and report the complete second run.
- **Kunpeng 920** ran GCC 13.3.0 on vCPU 0 of a two-vCPU Linux AArch64 guest. Both codecs used `-O3 -DNDEBUG -mcpu=native`.
- **Timing** uses [compare_blocks.c](../../../benchmarks/compare_blocks.c) and the bundled [FSE](../../../THIRD_PARTY_NOTICES.md) with default `FSE_compress` settings. Both decoders receive block lengths. DHC retains internal block prefixes. The FSE wrapper copies uncompressed blocks and stores one byte for runs of a single symbol. Timings include those paths, histograms, modeling and per-block table construction. Allocation, initial template setup, file I/O, outer framing, CRC32C and byte comparisons are outside the timed intervals.
- **Aggregation** uses one warm-up and 18 measured rounds. Codec order alternates across rounds and files. For Silesia, each round divides total input MiB by the sum of that codec's times over all files. Per-file charts use each file's own median. A successful sample requires byte-for-byte verification. All 18 measured rounds contribute, including slow rounds.

## Revision comparison

The [previous revision](https://github.com/yegd/DualHuffmanCoding/tree/0a53b7ac2ec26d1e79e3bc9581e9d6b6b7aeef8a) already had the MSVC four-stream loop. The [next revision](https://github.com/yegd/DualHuffmanCoding/commit/6b4f9c9d82896a71794b08471c35612c4761eb97) changed decoder table construction and secondary backups. Both used the same flags per platform. The [paired driver](pair_revisions.py) alternates revision order and checks the output length of each file. The prob80 sample is 16 MiB. Each batch has one warm-up and 12 measured pairs. For each pair we compute `before_ns / after_ns − 1` using total decode times. The last two columns use all 24 pairs.

| Platform | Block | Input | First batch | Repeat | Median change | Faster pairs |
| --- | ---: | --- | ---: | ---: | ---: | ---: |
| Intel | 128 KiB | prob80 | [+0.58%](intel-pair-17.json) | [−0.39%](intel-pair-17-repeat.json) | −0.04% | 11/24 |
| Intel | 128 KiB | Silesia | +2.87% | +5.01% | **+3.13%** | 18/24 |
| Intel | 4 KiB | prob80 | [−0.19%](intel-pair-12.json) | [+0.35%](intel-pair-12-repeat.json) | −0.07% | 11/24 |
| Intel | 4 KiB | Silesia | −1.14% | +4.48% | +1.24% | 14/24 |
| Kunpeng | 128 KiB | prob80 | [−2.33%](kunpeng-pair-17.json) | [−1.79%](kunpeng-pair-17-repeat.json) | −2.33% | 3/24 |
| Kunpeng | 128 KiB | Silesia | +2.39% | +2.23% | **+2.32%** | 22/24 |
| Kunpeng | 4 KiB | prob80 | [+0.78%](kunpeng-pair-12.json) | [+0.64%](kunpeng-pair-12-repeat.json) | +0.72% | 22/24 |
| Kunpeng | 4 KiB | Silesia | +2.44% | +2.25% | +2.28% | 23/24 |

The Intel 4 KiB Silesia batches disagree on the direction of the change. On Kunpeng, both 128 KiB batches show a small prob80 slowdown. Per-file block lengths were unchanged in all pairs.

### Table fusion

A separate [eight-pair Intel comparison](intel-fusion.json) toggled multi-symbol fusion on the same revision at 128 KiB. The ratio of the two decode medians gives a 16.06% gain, from 1,468.8 to 1,704.6 MiB/s. The fused decoder won seven pairs. The [single-step](intel-count-single.json) and [fused](intel-count.json) histograms came from separate untimed C builds. The counter observes bytes actually emitted and includes zero-output redirects. It records 216,531,227 versus 150,055,209 logical lookups. Compressed lengths match throughout.

## Reproduce the results

Run from the repository root. Python 3.9+ and the standard library suffice to check the recorded rounds and regenerate the figures. Both commands use the checked-in JSON files. The raw input corpus is only needed for new measurements.

```sh
python docs/benchmarks/6b4f9c9/verify.py
python docs/benchmarks/6b4f9c9/render.py
```

For a fresh comparison use the [measured sources](https://github.com/yegd/DualHuffmanCoding/tree/6b4f9c9d82896a71794b08471c35612c4761eb97) and place the unpacked files in `data/silesia`. Verify their [hashes](../../../tests/silesia.sha256). The programs below build the isolated benchmark, which links both libraries. Use a logical CPU available on your system.

### Intel · x64 Native Tools Command Prompt for VS 2022

```bat
cmake -S benchmarks -B build-compare -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DDHC_DEFAULT_BLOCK_LOG2=17 -DDHC_ENABLE_MSVC_BMI2=ON ^
  "-DCMAKE_C_FLAGS_RELEASE=/O2 /Ob2 /DNDEBUG /arch:AVX2"
cmake --build build-compare --parallel
python benchmarks\compare_prob80.py --exe build-compare\compare_blocks.exe --mib 16 --pin 11 --runs 18 --out build-compare\prob80.json
python benchmarks\compare_blocks.py --exe build-compare\compare_blocks.exe --corpus data\silesia --pin 11 --runs 18 --out build-compare\silesia.json
```

### Kunpeng · Linux AArch64

```sh
mkdir -p build-compare
gcc -std=gnu11 -O3 -DNDEBUG -mcpu=native -D_FILE_OFFSET_BITS=64 -D_POSIX_C_SOURCE=200809L \
  -DDHC_DEFAULT_BLOCK_LOG2=17 -Iinclude -Isrc/lib -Isrc/lib/common -Isrc/lib/core \
  -Isrc/lib/format -Ithird_party -Ithird_party/FiniteStateEntropy/lib \
  benchmarks/compare_blocks.c src/lib/*.c src/lib/common/*.c src/lib/core/*.c src/lib/format/*.c \
  third_party/FiniteStateEntropy/lib/fse_compress.c third_party/FiniteStateEntropy/lib/fse_decompress.c \
  third_party/FiniteStateEntropy/lib/entropy_common.c third_party/FiniteStateEntropy/lib/hist.c \
  -lm -pthread -o build-compare/compare_blocks
python3 benchmarks/compare_prob80.py --exe build-compare/compare_blocks --mib 16 --pin 0 --runs 18 --out build-compare/prob80.json
python3 benchmarks/compare_blocks.py --exe build-compare/compare_blocks --corpus data/silesia --pin 0 --runs 18 --out build-compare/silesia.json
```

Use separate build and output directories for `DHC_DEFAULT_BLOCK_LOG2=12` (4 KiB) and `26` (64 MiB). Use `--mib 64` for the latter. The drivers also accept `--cpu` and `--build` to label reports. To check the complete archive totals, run `dhc compress` once per file and sum the archive sizes.

### Paired measurements

For the revision comparison, build `compare_blocks` from each revision with identical flags and save both executables. Run the following command twice with distinct output paths. Use the appropriate executable names and CPU number. The second batch tested the page configuration first.

```sh
python docs/benchmarks/6b4f9c9/pair_revisions.py --before build-before/compare_blocks --after build-after/compare_blocks --corpus data/silesia --pin 11 --out build-after/pairs.json
```

For the fusion experiment build a second Intel benchmark with `-DDHC_BENCH_SINGLE_SYMBOL=ON`. Pass the normal and single-step executables to [paired_lookup.py](../../../benchmarks/paired_lookup.py) as `--merged` and `--single`, with `--pin 11 --corpus data/silesia --out build-compare/fusion.json`. Configure each again in a fresh directory with `-DDHC_COUNT_LOOKUPS=ON` and pass each `count_lookups` executable to [lookup_stats.py](../../../benchmarks/lookup_stats.py) with `--exe`, `--corpus` and separate `--out` paths.
