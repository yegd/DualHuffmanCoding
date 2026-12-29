<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# 第三方代码与许可

DHC 核心库使用以下三个头文件，公共头 `dhc.h` 不引用第三方类型。应用无需额外安装或链接 Zstandard 或 FSE。

| 本地文件 | 来源线索 | 在 DHC 中的用途 |
| --- | --- | --- |
| `third_party/zstd/bits.h` | [Zstandard · lib/common/bits.h](https://github.com/facebook/zstd/blob/dev/lib/common/bits.h)，Meta Platforms, Inc. and affiliates | 计算前导零和尾随零 |
| `third_party/zstd/mem.h` | [Zstandard · lib/common/mem.h](https://github.com/facebook/zstd/blob/dev/lib/common/mem.h)，Yann Collet、Facebook, Inc. | 定宽整数、非对齐读写、大小端转换 |
| `third_party/zstd/bitstream.h` | 文件头标明 [FiniteStateEntropy](https://github.com/Cyan4973/FiniteStateEntropy)，亦见 [Zstandard · lib/common/bitstream.h](https://github.com/facebook/zstd/blob/dev/lib/common/bitstream.h)，Yann Collet、Facebook, Inc. | 四流 ANS 的位流容器、读写及末尾标记 |

## 版本和本地差异

三个头文件的上游提交号未记录。表中链接用于标明代码来源，随附文件的 SHA-256 见下表。

- `bits.h`、`mem.h` 保留各自的版权和授权说明。
- `bitstream.h` 保留位流接口和错误返回，去掉对 `dhc_util.h` 的引用和四处 `DHC_ERR` 调用，并将依赖项目宏 `UNLIKELY` 的判断改为普通条件判断。这样第三方头可以独立包含。
- 命令行的 `prob` 数据生成器使用 FSE 风格的伪随机序列。没有额外的 FSE 二进制依赖。

## 授权与分发

三个头文件原版权声明均允许在 BSD 风格许可和 GPLv2 中选择。这里按 BSD 选项随附许可文本，并保留原文件的版权声明。二进制再分发时请在随附材料中一并保留版权、许可条件和免责声明。

- [Zstandard BSD 许可](third_party/zstd/LICENSE) 取自 [Zstandard v1.5.7 的 LICENSE](https://github.com/facebook/zstd/blob/v1.5.7/LICENSE)。该标签仅标识许可文本来源。
- [FSE BSD 许可](third_party/zstd/LICENSE.FSE) 取自 [FiniteStateEntropy 的 LICENSE](https://github.com/Cyan4973/FiniteStateEntropy/blob/dev/LICENSE)。

Win32、POSIX Threads、C 标准库及数学库由系统或工具链提供。CMake、Ninja 和 Doxygen 是开发工具。复现基准数据可使用 Python 标准库。Silesia 测试语料未随项目分发。DHC 自有代码和文档采用 [MIT 许可证](LICENSE)，第三方文件按各自的许可条款分发。

## 发布快照

以下 SHA-256 对应此版本随附的头文件。原始上游提交号未知。

| 文件 | SHA-256 |
| --- | --- |
| bits.h | 942617ccaebf79b3f9e1d2c607a46fcb725af804dc116af66b5e9ce94a89a7b8 |
| bitstream.h | cb060fa5b304b746dc9aa3011dcb032b07501bddef1d538243e3b0a264aa7d15 |
| mem.h | 852ece98bcc2fefea678b1f752735f75409a655edbeba9df4ff54fbd5304b2a1 |

## Windows 工具链

源码包不含预编译程序和运行库 DLL。使用 MinGW-w64 重新打包时请核对实际链接的运行库及其许可。随附的 `third_party/mingw/COPYING.winpthreads` 保留 winpthreads 许可和版权声明。GCC 运行库的许可及运行库例外见 `COPYING3` 和 `COPYING.RUNTIME`。此处的文本对应编译器运行库，DHC 自有代码依然使用 MIT。

## DHC 与 FSE 基准测试

[FiniteStateEntropy 0.9.0](https://github.com/Cyan4973/FiniteStateEntropy/tree/9f30e0918f87bd835fa040d922a208d7b219e50b) 的来源为提交 `9f30e0918f87bd835fa040d922a208d7b219e50b`。本包提供 [lib 源码](third_party/FiniteStateEntropy/lib/)及 [BSD 许可证](third_party/FiniteStateEntropy/LICENSE)。两个独立对比程序 `compare_blocks.exe` 和 `compare_blocks_12.exe` 静态链接其中的 `fse_compress.c`、`fse_decompress.c`、`entropy_common.c` 和 `hist.c`。常规 DHC 库和 CLI 不链接此基准库。
