<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# Platform measurements · 平台测试

> **Earlier measurements · 历史测试**
>
> See the [Intel and Kunpeng measurements used in the README](benchmarks/6b4f9c9/README.md) and the [earlier technical report](paper/README.md). 本页保留历史记录。首页使用的双平台实测见[本轮数据](benchmarks/6b4f9c9/README.md)。

[中文说明](#中文说明) · [Home](../README.md) · [Benchmark method](BENCHMARKS.md)

## Linux AArch64 and Windows x64

The server uses a Kunpeng 920 processor. The AArch64 QEMU guest exposed two logical CPUs, one core and two threads per core. GCC 13.3 compiled the portable ARM64 paths with `-O3 -DNDEBUG -mcpu=native`. Both codecs ran on logical CPU 0.

The Windows MSVC run used an Intel Core Ultra 5 225H, logical CPU 2, Visual Studio 2022 Developer Command Prompt 17.14.26 and MSVC 19.44.35222. The build used `/std:c11 /O2 /Ob2 /utf-8` and the portable DHC path. The GCC x64 result in the main report enables the GCC-specific x86 optimization path with `-march=native`. These runs differ in both compiler and codec implementation path.

| Platform and block | Codec | Output / input | Encode MiB/s | Decode MiB/s |
| --- | --- | ---: | ---: | ---: |
| AArch64 · 128 KiB | DHC | 61.931% | 416.7 | 915.8 |
| AArch64 · 128 KiB | FSE | 61.957% | 408.8 | 436.6 |
| AArch64 · 4 KiB | DHC | 61.406% | 267.0 | 444.0 |
| AArch64 · 4 KiB | FSE | 62.724% | 278.9 | 338.3 |
| Intel MSVC · 128 KiB | DHC | 61.931% | 458.8 | 1,090.8 |
| Intel MSVC · 128 KiB | FSE | 61.957% | 516.5 | 646.7 |

On the ARM guest, DHC decoded 128 KiB blocks at about 2.10 times FSE's throughput. At 4 KiB it decoded at about 1.31 times FSE's throughput and produced smaller blocks. The output sizes match the x64 runs for each codec and block size.

Each test used all 12 Silesia files, one warm-up and five timed rounds. Rates are full-corpus medians. Both codecs verified restored bytes. Timings include model and table construction and exclude file I/O, allocation, outer framing and CRC32C. The machine and compiler affect throughput. On x86, register allocation and code generation can influence the decoding loop substantially. These measurements do not isolate register allocation or establish which compiler is fastest on all paths. Inspect generated assembly and benchmark the intended build on the target CPU.

![AArch64 encoding by file](images/kunpeng-encode-en.svg)

![AArch64 decoding by file](images/kunpeng-decode-en.svg)

Raw results · [AArch64 128 KiB](benchmarks/kunpeng-block17.json) · [AArch64 4 KiB](benchmarks/kunpeng-block12.json) · [MSVC 128 KiB](benchmarks/msvc-block17.json)

Regenerate this page's five Kunpeng charts from the archived data. Add `--out build/charts` to include the English size chart in a separate export.

```sh
python3 benchmarks/plot_results.py --input docs/benchmarks/kunpeng-block17.json --prefix kunpeng
```

## Reproduce on AArch64

From the repository root, supply the 12 Silesia files in `data/silesia`. The server used GCC directly. The following commands build and run the same block comparison.

```sh
mkdir -p build
for exp in 17 12; do
  gcc -std=gnu11 -O3 -DNDEBUG -mcpu=native -D_FILE_OFFSET_BITS=64 \
    -D_POSIX_C_SOURCE=200809L -DDHC_DEFAULT_BLOCK_LOG2=$exp \
    -Iinclude -Isrc/lib -Isrc/lib/common -Isrc/lib/core -Isrc/lib/format \
    -Ithird_party -Ithird_party/FiniteStateEntropy/lib \
    benchmarks/compare_blocks.c src/lib/*.c src/lib/common/*.c \
    src/lib/core/*.c src/lib/format/*.c \
    third_party/FiniteStateEntropy/lib/fse_compress.c \
    third_party/FiniteStateEntropy/lib/fse_decompress.c \
    third_party/FiniteStateEntropy/lib/entropy_common.c \
    third_party/FiniteStateEntropy/lib/hist.c -lm -pthread -o build/compare$exp
  python3 benchmarks/compare_blocks.py --exe build/compare$exp \
    --corpus data/silesia --runs 5 --pin 0 --out build/arm$exp.json
done
```

Use an available CPU index for `--pin`. The MSVC run compiled the same sources in the x64 Developer Command Prompt with `/std:c11 /O2 /Ob2 /DNDEBUG /utf-8 /D_CRT_SECURE_NO_WARNINGS`, `DHC_DEFAULT_BLOCK_LOG2=17`, the include directories above and `advapi32.lib`. Run the Python comparison driver with the resulting executable.

## 中文说明

服务器采用鲲鹏 920 处理器。AArch64 QEMU 虚拟机暴露 2 个逻辑 CPU、1 个核心、每核心 2 个线程。使用 GCC 13.3、`-O3 -DNDEBUG -mcpu=native` 构建 ARM64 路径，在逻辑 CPU 0 上测量。

128 KiB 块下，DHC 解压速度约为 FSE 的 **2.10 倍**。4 KiB 块下约为 **1.31 倍**，同时压缩块更小。各算法的输出大小与对应的 x64 测试一致。

Intel Core Ultra 5 225H 上另用 Visual Studio 2022 Developer Command Prompt 17.14.26、MSVC 19.44.35222 测试便携路径。主报告中的 GCC x64 测试启用了 GCC 专用的 x86 优化路径。两次构建同时存在编译器和实现路径差异，无法据此单独判断寄存器分配的影响。x86 解码循环对代码生成较敏感，建议在目标编译器和处理器上测量并检查汇编。

每组测试使用全部 12 个 Silesia 文件，预热一轮后测量五轮，报告全语料吞吐量中位数。计时包含建模和建表，排除文件 I/O、内存分配、外层封装和 CRC32C。每轮均逐字节核对还原结果。

![鲲鹏平台逐文件压缩速度](images/kunpeng-encode-zh.svg)

![鲲鹏平台逐文件解压速度](images/kunpeng-decode-zh.svg)

[压缩率图](images/kunpeng-size-zh.svg) · [原始数据](benchmarks/kunpeng-block17.json) · [复现命令](#reproduce-on-aarch64)

## Proba80

The sample is 16 MiB of deterministic data generated with the same 2,048-entry probability table and unsigned 32-bit PRNG as the CLI `prob80` command. The first symbol has probability 1,638/2,048. All three builds used the same input SHA-256. One warm-up and 15 measured rounds alternated codec order. The table reports median throughput in MiB/s.

| Build | DHC encode | FSE encode | DHC decode | FSE decode | Decode ratio |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel GCC x86 optimized | 728.1 | 608.3 | 3,973.1 | 687.5 | 5.78× |
| Intel MSVC portable | 544.8 | 538.5 | 3,383.2 | 642.4 | 5.27× |
| Kunpeng GCC AArch64 | 420.4 | 389.6 | 2,594.0 | 366.6 | 7.08× |

DHC produced 1,904,376 block bytes and FSE 1,897,928. The input entropy was 0.904445 bits per byte. Timings include model and table construction and byte verification occurs outside the timed interval. These block totals exclude file framing.

![Proba80 encode throughput](images/prob80-encode-en.svg)

![Proba80 decode throughput](images/prob80-decode-en.svg)

[Intel GCC data](benchmarks/prob80-gcc.json) · [Intel MSVC data](benchmarks/prob80-msvc.json) · [Kunpeng data](benchmarks/prob80-kunpeng.json)

Run with the `compare_blocks` executable built above or in the main benchmark guide.

```sh
python3 benchmarks/compare_prob80.py --exe build/compare17 \
  --mib 16 --runs 15 --pin 0 --out build/prob80.json
python3 benchmarks/plot_prob80.py
```

## Proba80 中文说明

样本使用与 CLI 的 `prob80` 相同的概率表和 32 位伪随机数生成器，大小为 16 MiB。三个构建使用相同的输入摘要。每组预热一轮后交替测试两种算法，测量 15 轮。鲲鹏、Intel GCC 和 Intel MSVC 的 DHC 解压速度分别为 FSE 的 7.08、5.78 和 5.27 倍。DHC 块合计 1,904,376 字节，FSE 为 1,897,928 字节。经验零阶熵为 0.904445 比特/字节。

![Proba80 压缩吞吐量](images/prob80-encode-zh.svg)

![Proba80 解压吞吐量](images/prob80-decode-zh.svg)

生成图表时使用随附的三份 JSON。复测可运行 `compare_prob80.py`，并将 `--pin` 设置为可用的逻辑 CPU 编号。
