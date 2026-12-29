<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# DHC

[简体中文](README.zh-CN.md) · [Build](docs/INSTALL.md) · [C API](docs/API.md) · [Algorithm](docs/ALGORITHM.md) · [Benchmarks](docs/BENCHMARKS.md)

DHC is a lossless file compressor written in C11. It models byte frequencies independently in each block using zero-order asymmetric numeral systems (ANS). Its decoder can emit **up to four bytes per table lookup**.

For example, start at index `1280` in the [AAAB model](docs/ALGORITHM.md#a-worked-example). Every possible value of the next three bits yields the same four bytes. The decoder can emit `AAAB` in one step and use those bits to select the next index.

![Four ANS steps on one stream folded into a single table entry](docs/images/lookup.svg)

DHC interleaves four independent streams. Each lookup belongs to one stream. Repeated-byte blocks use run-length encoding, and blocks that would expand under ANS fall back to raw storage. The writer records a file-wide CRC32C.

## Quick start

Use a 64-bit little-endian target, a C11 compiler, CMake 3.20+ and Ninja for these commands. The tests include fixed archives and run offline.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure

./build/dhc compress README.md build/sample.dhc
./build/dhc decompress build/sample.dhc build/restored.md
cmake -E compare_files README.md build/restored.md
```

The last command exits with status zero when the files match. In PowerShell, use `.\build\dhc.exe`. See [installation](docs/INSTALL.md) for other generators, CMake 3.16–3.19 and package integration.

## Use the library

Link `dhc::dhc` and include [`<dhc.h>`](include/dhc.h). The [C example](examples/roundtrip.c) calls `dhc_compress_file` and `dhc_decompress_file`, checks the return codes and reports sizes. Both functions take file paths. A successful call replaces the destination. A failed call leaves the previous destination intact.

| Encoder setting | Block size | ANS states | Maximum input |
| --- | ---: | ---: | ---: |
| Default (`DHC_DEFAULT_BLOCK_LOG2=17`) | 128 KiB | 16,384 | 1 TiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=12` | 4 KiB | 1,024 | 32 GiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=26` | 64 MiB | 16,384 | 1 TiB |

Choose a block size at build time. The decoder reads it from the archive. See [memory use](docs/API.md#memory) for working sizes, automatic buffering and limits. The library version is `0.0.0` and the [file format](docs/FORMAT.md) is `v0`. The public API and format may change.

## Silesia results

| Block | Codec | Output / input | Encode MiB/s | Decode MiB/s |
| --- | --- | ---: | ---: | ---: |
| 128 KiB | DHC | 61.931% | 727.7 | 1,326.2 |
| 128 KiB | FSE | 61.957% | 656.4 | 778.5 |
| 4 KiB | DHC | 61.406% | 391.7 | 528.4 |
| 4 KiB | FSE | 62.724% | 394.9 | 545.9 |

Single-threaded in-memory blocks on an Intel Core Ultra 5 225H, Windows x64, GCC 15.2 with native CPU tuning. The table shows the median throughput over five runs on all 12 files. Timing includes per-block model and table construction. File I/O, archive framing and CRC32C are excluded. Every decoded file was compared byte for byte. See [measurements and commands](docs/BENCHMARKS.md) for full archive sizes, compiler flags and input hashes.

## Further reading

- [Examples](docs/EXAMPLES.md) and [API contract](docs/API.md)
- [Decoder design](docs/ALGORITHM.md), [format specification](docs/FORMAT.md) and [test vectors](tests/vectors/README.md)
- [Development guide](docs/DEVELOPMENT.md), [contributing](CONTRIBUTING.md) and [security](SECURITY.md)

Written by 叶国栋 · 开源软件与实时系统教育部工程研究中心

[MIT license](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.md)
