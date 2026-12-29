<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# DHC

[English](README.md) · [构建与安装](docs/INSTALL.md) · [C 接口](docs/API.md) · [算法原理](docs/ALGORITHM.md) · [性能测试](docs/BENCHMARKS.md)

DHC 是一个用 C11 实现的无损文件压缩库。它在每个块内独立统计字节频率，采用零阶非对称数字系统（ANS）编码。解码时，**一次查表最多可以输出四个字节**。

以 [AAAB 模型](docs/ALGORITHM.md#a-worked-example)为例。从索引 `1280` 出发，接下来的三位无论取什么值，四次状态转移都会输出 `AAAB`。建表时可以把这四步合并。解码时一次写出四个字节，再用这三位确定下一个索引。

![同一条流上的四次状态转移合并为一次查表](docs/images/lookup.svg)

每个 ANS 块交错处理四条独立码流。上图中的四次转移发生在同一条流里。整块只有一种字节时使用游程编码，ANS 编码没有节省空间时按原文存储。压缩文件带有整份原文的 CRC32C 校验值。

## 快速上手

以下命令适用于 64 位小端平台，需要 C11 编译器、CMake 3.20 及以上版本和 Ninja。测试自带固定样本，可以离线运行。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure

./build/dhc compress README.md build/sample.dhc
./build/dhc decompress build/sample.dhc build/restored.md
cmake -E compare_files README.md build/restored.md
```

最后一条命令逐字节比较原文和还原文件，一致时返回 0。在 PowerShell 中可用 `.\build\dhc.exe`。其他生成器、CMake 3.16 至 3.19 和安装方式见[构建说明](docs/INSTALL.md)。

## 接入项目

链接 `dhc::dhc`，包含公共头文件 [`<dhc.h>`](include/dhc.h)。[C 示例](examples/roundtrip.c)展示了如何调用 `dhc_compress_file` 和 `dhc_decompress_file`、检查返回值并读取统计结果。两个接口都接收文件路径。操作成功后替换目标文件，失败时保留原目标。

| 编码设置 | 块长 | ANS 状态数 | 单文件输入上限 |
| --- | ---: | ---: | ---: |
| 默认值（`DHC_DEFAULT_BLOCK_LOG2=17`） | 128 KiB | 16,384 | 1 TiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=12` | 4 KiB | 1,024 | 32 GiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=26` | 64 MiB | 16,384 | 1 TiB |

编码块长在构建时选定。解码器从文件头读取参数，各种块长的构建可以互相解码。工作区容量、单双缓冲选择和预算限制见[内存说明](docs/API.md#memory)。当前库版本为 `0.0.0`，[文件格式](docs/FORMAT.md)为 `v0`。公开接口和格式仍可能调整。

## Silesia 测试

| 块长 | 编解码器 | 输出占原文比例 | 压缩 MiB/s | 解压 MiB/s |
| --- | --- | ---: | ---: | ---: |
| 128 KiB | DHC | 61.931% | 727.7 | 1,326.2 |
| 128 KiB | FSE | 61.957% | 656.4 | 778.5 |
| 4 KiB | DHC | 61.406% | 391.7 | 528.4 |
| 4 KiB | FSE | 62.724% | 394.9 | 545.9 |

测试平台为 Intel Core Ultra 5 225H、Windows x64、GCC 15.2，启用了本机指令集优化。表中为全部 12 个文件的单线程内存块测试，吞吐量取五轮中位数。计时包含各块的建模和建表，排除文件读写、归档封装和 CRC32C。每轮均逐字节核对解压结果。[测试方法与复现命令](docs/BENCHMARKS.md)列出了完整归档大小、编译参数和输入摘要。

## 延伸阅读

- [命令行与示例](docs/EXAMPLES.md)和 [C 接口约定](docs/API.md)
- [解码原理](docs/ALGORITHM.md)、[格式说明](docs/FORMAT.md)和[固定样本](tests/vectors/README.md)
- [开发指南](docs/DEVELOPMENT.md)、[参与贡献](CONTRIBUTING.md)和[安全说明](SECURITY.md)

作者为叶国栋，单位为开源软件与实时系统教育部工程研究中心。

[MIT 许可证](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md)
