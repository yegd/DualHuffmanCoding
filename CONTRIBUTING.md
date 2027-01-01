<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# Contributing to DHC

[中文参与指南](#中文参与指南) · [Open starter tasks](https://github.com/yegd/DualHuffmanCoding/issues?q=is%3Aissue%20is%3Aopen%20label%3A%22good%20first%20issue%22) · [All issues](https://github.com/yegd/DualHuffmanCoding/issues)

**DHC is in beta.** You can help with one measurement, a small test or a proposed experiment. English and Chinese are welcome. Keep original files while the API and archive format are evolving.

## Pick a first contribution

| If you want to… | Start here | What to share |
| --- | --- | --- |
| Try DHC on your CPU | [Run the synthetic benchmark](https://github.com/yegd/DualHuffmanCoding/issues/1) | A comment with your build, result or the first step that failed |
| Integrate a byte buffer | [Try the block and model examples](#try-the-block-api) | A call that felt awkward, a missing use case or a small example |
| Work in Python | [Show per-file speed changes](https://github.com/yegd/DualHuffmanCoding/issues/2) | A small patch and sample output using the checked-in JSON |
| Work in C | [Check decoder statistics](https://github.com/yegd/DualHuffmanCoding/issues/3) | A regression test using the two 4,096-byte examples |
| Explore entropy coding | [Study lookup counts](https://github.com/yegd/DualHuffmanCoding/issues/4) or [estimate model overhead](https://github.com/yegd/DualHuffmanCoding/issues/5) | A table, counterexample or reproducible experiment |

These starting points require no external dataset. For a Python-only start, run `python3 docs/benchmarks/6b4f9c9/verify.py` from the repository root. On Windows use `python`. The script checks the recorded timings without compiling DHC.

Check the linked issue for recent work. A short comment about your approach helps avoid duplicate work. To submit a patch, fork the repository, create a branch from `main` and open a pull request back to `main`. Link the issue and say what you checked. For API or format ideas, a sketch in an issue is a useful first step.

See the [file API](include/dhc.h), [block API](include/dhc_block.h), [model API](include/dhc_block_model.h), [algorithm](docs/ALGORITHM.md) and [format notes](docs/FORMAT.md). The [development guide](docs/DEVELOPMENT.md) maps implementation files to responsibilities.

## Report a problem

For ordinary bugs, include the output of `dhc --version`, operating system, architecture, compiler, exact command, expected result and actual result. Attach the smallest public input you can share or describe how to generate it. Follow the [security policy](SECURITY.md) for sensitive issues.

## Test your change

For C changes, run the following from the repository root with a C11 compiler, CMake 3.20+ and Ninja. On Windows use an x64 developer prompt. See [other build options](docs/INSTALL.md).

**Updating an existing checkout?** Start with a fresh build directory after the block API update. On Windows with MSVC and Ninja, reusing a directory from before the update caused round-trip and compatibility failures that disappeared in a fresh build.

```sh
cmake -S . -G Ninja -B build-dev -DCMAKE_BUILD_TYPE=Release -DDHC_BUILD_EXAMPLES=ON
cmake --build build-dev --config Release --parallel
ctest --test-dir build-dev -C Release --output-on-failure
```

Repeat in a separate Debug build with `DHC_ENABLE_PROFILING=ON` when changing profiling or the inner loops. With Bash, Ninja, CMake 3.20+ and C and C++ compilers available, `bash scripts/ci.sh` also runs the downstream package and source tests. It checks each public header in C and C++ and consumes both default and 4 KiB installations. Set `CI_BUILD_DIR` to an ASCII-only absolute path for MinGW if needed.

### Try the block API

After the build above, run these two self-contained C examples.

```sh
./build-dev/dhc_block_example
./build-dev/dhc_model_example
```

On Windows append `.exe` to both paths. The [first example](examples/block_roundtrip.c) compresses a 4,096-byte buffer, restores it and checks every byte. The [second](examples/block_model.c) reuses a frequency table across four blocks. For shared payloads, the container must supply the correct model and lengths. See the [API contract](docs/API.md#shared-model-payloads). What would make this easier to integrate? [Share a use case](https://github.com/yegd/DualHuffmanCoding/issues/1).

## Keep changes reviewable

- Use C11 in the library. Keep the public header usable from C and C++. Document ownership, byte units, errors and any concurrency restrictions for a new API.
- Put file layout changes in `src/lib/format` and test them independently. Never regenerate the fixed inputs to hide a decoder mismatch. Explain intentional changes to the encoder's golden bytes.
- For performance work, include compiler flags, hardware, input hashes, sizes, measured rounds and the timing boundary. Use the same baseline for both versions. Verify restored bytes outside the timed region.
- Keep private test data and local build outputs out of the repository. Only add redistributable fixtures. Preserve upstream notices and record any local changes.
- Include a short description of the problem, the change, tests run and any effect on format compatibility. Update user-facing documentation when behavior changes.

## 中文参与指南

DHC 还在 Beta 阶段，接口和文件格式都可能变化。请保留原始数据。欢迎全程用中文交流，也可以先留言分享一次测量、构建失败或实验反例。

- **试跑** · 按 [#1](https://github.com/yegd/DualHuffmanCoding/issues/1) 生成测试数据并运行，在帖中留下处理器、系统、编译器和结果。无需下载语料。
- **试用内存块接口** · 按[构建步骤](#test-your-change)编译，再运行[两个 C 示例](#try-the-block-api)，分别尝试单块往返和复用频率表。有关共享模型、缓冲区及长度的约定，请参阅[内存块接口说明](docs/BLOCK_API.zh-CN.md)。从旧版升级时建议使用新的构建目录，Windows 上复用旧目录曾导致回解校验失败。
- **首次提交** · [#2](https://github.com/yegd/DualHuffmanCoding/issues/2) 只需 Python 标准库和随库数据。可以先运行 `python3 docs/benchmarks/6b4f9c9/verify.py`，Windows 上用 `python`。熟悉 C 的开发者可以从 [#3](https://github.com/yegd/DualHuffmanCoding/issues/3) 的归档参数测试开始。
- **研究实验** · [#4](https://github.com/yegd/DualHuffmanCoding/issues/4) 关注查表次数与解码吞吐量，[#5](https://github.com/yegd/DualHuffmanCoding/issues/5) 关注 4 KiB 小块的模型开销。欢迎提交可复现的负面结果。

先看看[仍开放的入门任务](https://github.com/yegd/DualHuffmanCoding/issues?q=is%3Aissue%20is%3Aopen%20label%3A%22good%20first%20issue%22)和已有留言。准备写代码时，可以先留言介绍思路，减少重复工作。将仓库 Fork 到自己的账号，从 `main` 新建分支，修改后向本仓库的 `main` 提交拉取请求，注明关联议题和验证方法。C 代码可按[上面的命令](#test-your-change)构建和测试。涉及接口或格式的提议，建议先发议题讨论。

报告问题时请移除私人路径和数据。敏感问题请遵循[安全报告说明](SECURITY.md)，不要在公开议题中上传样本或细节。
