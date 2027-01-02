<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# 对偶霍夫曼编码（DHC）· C11 多符号 tANS 熵编码库

[![Build and test](https://github.com/yegd/DualHuffmanCoding/actions/workflows/ci.yml/badge.svg)](https://github.com/yegd/DualHuffmanCoding/actions/workflows/ci.yml) [![MIT license](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)

[English](README.md) · [参与开发](CONTRIBUTING.md#中文参与指南) · [熵编码优化](#熵编码优化) · [快速上手](#快速上手) · [算法原理](#算法原理) · [性能实测](#性能实测) · [C 接口](#接入项目) · [MIT](LICENSE)

DHC（Dual Huffman Coding）是用于无损压缩的 C11 熵编码库。它用双侧前缀码构建表式非对称数字系统（tANS），**一次查表最多能从同一条码流中连续解出四个字节**。

> **Beta 阶段，欢迎参与开发。** 接口和[文件格式 v0](docs/FORMAT.md) 仍可能变化，请[保留原始数据](#beta-兼容性)。
>
> 可以先[在自己的机器上跑一次基准测试](https://github.com/yegd/DualHuffmanCoding/issues/1)，用中文或英文留言。无需下载语料或提交代码。
> 想提交第一个补丁，可以[用 Python 统计逐文件的解码收益](https://github.com/yegd/DualHuffmanCoding/issues/2)，或[用 C 测试解码器返回的统计信息](https://github.com/yegd/DualHuffmanCoding/issues/3)。

用单线程解码 Silesia 全部 12 个文件，按 128 KiB 分块，DHC 的解码吞吐量在 **Intel 上是 FSE 0.9.0 的 2.13 倍，在鲲鹏上是 2.17 倍**。两者的块输出分别占输入的 61.931% 和 61.957%。[测试方法与原始数据](docs/benchmarks/6b4f9c9/README.md)

[**动手试试单次查表解码**](https://yegd.github.io/DualHuffmanCoding/zh/) · [切换处理器和块大小对比性能](https://yegd.github.io/DualHuffmanCoding/zh/#bench) · [AtomGit](https://atomgit.com/lzuorc/DualHuffmanCoding)

## 项目特点

- 通用 C 解码器支持多符号表项合并，可选 AVX2/BMI2 加速。
- 对每个数据块独立建立字节频率模型。
- 提供实验性的[内存块接口](docs/BLOCK_API.zh-CN.md)，支持[复用熵编码表](CONTRIBUTING.md#try-the-block-api)。
- 提供 CMake 库目标与命令行压缩工具。DHC 自有代码采用 [MIT 许可](LICENSE)，包含 [BSD 许可的第三方代码](THIRD_PARTY_NOTICES.md)。
- 提供高偏斜数据和 Silesia 语料上的 FSE 对比实验。
- 提供带 CRC32C 和解码资源限制的文件压缩接口。

[**技术报告《对偶霍夫曼编码》**](docs/paper/DHC.zh-CN.md) · [中文 PDF](docs/paper/DHC.zh-CN.pdf) · [English report](docs/paper/DHC.md) · [报告配套实验](docs/paper/README.md)

下表给出 **128 KiB** 独立块下 DHC 的单线程解码速度中位数，括号内为其与随库 FSE 0.9.0 的速度比。prob80 是合成样本，其中约 80% 的字节取值相同。

| 输入 | Intel Core Ultra 5 225H · MSVC | 鲲鹏 920 · GCC | 块输出大小（DHC / FSE） |
| --- | ---: | ---: | ---: |
| Silesia · 12 个文件 | 1,816.3 MiB/s（**2.13×**） | 935.5 MiB/s（**2.17×**） | 原文的 61.931% / 61.957% |
| prob80 · 16 MiB | 5,479.5 MiB/s（**7.47×**） | 2,607.2 MiB/s（**7.11×**） | 0.9081 / 0.9050 比特/字节 |

## 熵编码优化

欢迎参与 [tANS 解码加速](https://github.com/yegd/DualHuffmanCoding/issues/4)和 [4 KiB 小块压缩率](https://github.com/yegd/DualHuffmanCoding/issues/5)实验。即使只找到一个反例或得到一组可复现的测量结果，也欢迎直接在议题里分享。

**一次查表多解几个字节，什么时候值得？** 在 [Intel 上的 128 KiB 分块实验](docs/benchmarks/6b4f9c9/intel-fusion.json)中，开启表项合并后，`nci` 的解码吞吐量中位数**提高了 84.92%**，`x-ray` 却**降低了 2.18%**。每个文件都用两种 DHC 构建做了八轮配对测试，压缩大小保持一致。

| 可以尝试的问题 | 从哪里入手 |
| --- | --- |
| 能否仅凭字节频数判断何时跳过表项合并？ | 对比[单符号](docs/benchmarks/6b4f9c9/intel-count-single.json)与[合并后](docs/benchmarks/6b4f9c9/intel-count.json)的查表次数。测量解码速度时计入[建表](src/lib/core/dhc_decode_engine.c)耗时。 |
| 能否改进频率量化，在不反复试编码的情况下提高压缩率？ | 从[量化函数](src/lib/core/dhc_subchannel.c)和频数 `(8064, 8064, 256)` 入手。[已有实验](docs/OPTIMIZATION.zh-CN.md)中，逻辑码长比经验熵高 0.09635 位/字节。用新排列验证收益。 |
| 4 KiB 小块的模型还能缩小多少？ | 在 Silesia 上，[频率表](src/lib/format/dhc_frequency.c)约占[超出逐页零阶熵的位数](docs/benchmarks/zero-order/entropy.csv)的 78%。比较时把模型计入压缩块总字节数。 |

<details>
<summary>复核已有数据，或测试自己的改动</summary>

在仓库根目录运行以下 Python 3 命令。复核用的是随库数据，无需下载语料。

```sh
python3 docs/paper/verify_example.py
python3 docs/benchmarks/6b4f9c9/verify.py
```

最后两行给出 Silesia 全集的结果，解码吞吐量中位数**提高 16.06%**，查表次数**减少 30.70%**。要在自己的 64 位机器上重新计时，请将 [12 个文件](tests/silesia.sha256) 解压到 `data/silesia`，用同一编译器和编译选项构建两份程序。以下命令需要 CMake 和 Ninja。

```sh
cmake -S benchmarks -B build/fused -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake -S benchmarks -B build/single -G Ninja -DCMAKE_BUILD_TYPE=Release -DDHC_BENCH_SINGLE_SYMBOL=ON
cmake --build build/fused --target compare_blocks
cmake --build build/single --target compare_blocks
python3 benchmarks/paired_lookup.py --merged build/fused/compare_blocks --single build/single/compare_blocks --corpus data/silesia --out build/fusion.json
```

在 Windows 上将 `python3` 换成 `python`，两个可执行文件路径都要加上 `.exe`。[测试脚本](benchmarks/paired_lookup.py)交替切换两份程序的运行顺序，校验还原数据并比较压缩长度。原实验的 Intel 编译选项和绑核方法见[测试说明](docs/benchmarks/6b4f9c9/README.md)。[如何提交结果](CONTRIBUTING.md)

</details>

## 适用场景

DHC 适合存储格式、列式数据、遥测数据块、二进制资源流水线，以及已经处理成字节符号、需要高速解码的自定义压缩格式。已有容器可以试用[内存块接口](docs/BLOCK_API.zh-CN.md)，完整归档可使用[文件接口](docs/API.md#file-operations)。

## 快速上手

下面的命令用 C11 编译器和 CMake 3.20 以上版本构建通用实现并运行测试。使用 CMake 3.16–3.19 请参阅[安装说明](docs/INSTALL.md)，使用预编译包请参阅 [SDK 接入说明](docs/SDK.md#中文说明)。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

**Windows x64 优化配置**与上表 Intel 测试一致。使用支持 AVX2 和 BMI2 的处理器，在 Visual Studio 2022 的 x64 开发人员命令提示符中运行以下命令。需要 CMake 3.20 及以上版本、Ninja 和 MASM。[Linux、ARM64 和通用构建说明](docs/INSTALL.md)

```bat
cmake -S . -B build-msvc -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DDHC_ENABLE_MSVC_BMI2=ON "-DCMAKE_C_FLAGS_RELEASE=/O2 /Ob2 /DNDEBUG /arch:AVX2"
cmake --build build-msvc --parallel
ctest --test-dir build-msvc --output-on-failure

.\build-msvc\dhc.exe compress README.md build-msvc\sample.dhc
.\build-msvc\dhc.exe decompress build-msvc\sample.dhc build-msvc\restored.md
cmake -E compare_files README.md build-msvc\restored.md
```

最后一条命令逐字节比较还原文件和原文，一致时返回 0。`/arch:AVX2` 对全部 C 代码生效，因此运行该程序需要 AVX2。解码器在运行时检测到 BMI2 后才会启用四流汇编循环。

```bat
.\build-msvc\dhc.exe selftest
.\build-msvc\dhc.exe bench README.md
.\build-msvc\dhc.exe prob80 16
.\build-msvc\dhc.exe silesia data\silesia
```

依次执行自检、单文件基准、高偏斜样本测试和完整语料测试。最后一条命令需要先准备 [12 个 Silesia 文件](tests/silesia.sha256)。在 Windows 上运行基准测试需要可写的临时目录。

### 块长与内存

| 编码设置 | 块长 | ANS 状态数 | 默认编码输入上限 |
| --- | ---: | ---: | ---: |
| 默认值（`DHC_DEFAULT_BLOCK_LOG2=17`） | 128 KiB | 16,384 | 1 TiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=12` | 4 KiB | 1,024 | 32 GiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=26` | 64 MiB | 16,384 | 1 TiB |

块长在构建时选定，解码器直接读取文件头中的参数。单一字节重复块使用 RLE。ANS 编码没有节省空间时，存储原文。编码器对整份原文计算 CRC32C。默认块长下，双缓冲编码工作区为 699,820 字节（约 683.4 KiB），另计块索引等开销。解码器可单独设置[输出大小、块数和解压倍率限制](docs/DEVELOPMENT.md#本地资源限制)。详见[内存预算](docs/API.md#memory)和[安全说明](SECURITY.md)。

## 算法原理

**每次只能读取整数位，怎样让平均每个符号消耗不到一位？** 以 3,072 个 A 和 1,024 个 B 为例。DHC 给 A 分配三个状态区间，给 B 分配两个。每个区间称为一个子信道，同时拥有全局前缀 `G` 和符号内部的前缀 `S`。

![从左右两端的根向中央读，同一行的两个前缀互相配对，五行依次补读 0、0、1、2、2 位。](docs/images/prefixes-zh.svg)

解码器通过 `G` 认出符号，把 `G` 替换成 `S`，保留后缀，再从码流中补读 `b = |G| − |S|` 位。同样输出 A，`10 → 00` 两侧等长，**不读新位**。`00 → 1` 空出一位，**补读一位**。编码器已知符号，沿相反方向完成替换。

固定这张表，让 A、B 分别以 3/4、1/4 的概率独立出现。达到稳态后，平均每个符号消耗 **23/28 ≈ 0.8214 位**。A 的三个区间虽然等宽，实际访问频率却不同。[技术报告](docs/paper/DHC.zh-CN.md)推导了这个平均值，证明了单步可逆性，并说明两侧的树在哪种权重下满足霍夫曼性质。

### 一次查表为什么能输出四个字节

![同一条流上四步依次读 0、1、0、2 位。合并后一次输出 AAAB，三位输入决定后继索引。](docs/images/lookup-zh.svg)

从索引 `1280` 出发，接下来三位的八种取值都会输出 `AAAB`，只有最终索引不同。建表器就能把四步合为一项。若输入为 `101`，一次查表即可输出 `AAAB`，并转到索引 `5`。这四个字节来自**同一条流**。实现中还使用四流交错，让处理器同时推进多条独立的状态链。

[核对八种输入](tests/test_lookup.c) · [双侧前缀码图解](docs/DUALITY.zh-CN.md) · [报告与验证程序](docs/paper/README.md)

## 性能实测

本轮测试使用[同一份源码](https://github.com/yegd/DualHuffmanCoding/tree/6b4f9c9d82896a71794b08471c35612c4761eb97)。Intel Core Ultra 5 225H 运行 Windows x64，使用上面的 MSVC 配置。鲲鹏 920 运行 Linux AArch64 虚拟机，使用 GCC 13.3。两种算法固定在同一逻辑核上，交替先后顺序。预热一轮后取 **18 轮中位数**，单位为 **MiB/s**。

[内存块对测](docs/benchmarks/6b4f9c9/README.md)包含频率统计、建模、建表和块处理，排除文件 I/O、外层封装和 CRC32C。每次解码后都逐字节核对。以下两组使用默认的 128 KiB 块。

### prob80 · 高偏斜数据

一个字节占生成器概率表的约 80%。16 MiB 样本的经验零阶熵为 0.9044 比特/字节。DHC 的块输出为 **1,904,376 字节**，比 FSE 的 1,897,928 字节多 6,448 字节。两台机器上的 DHC 解码速度均超过 FSE 的 **7 倍**。

| 平台 | DHC 编码 | FSE 编码 | DHC 解码 | FSE 解码 | 解码速度比 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel 225H | 840.6 | 669.1 | 5,479.5 | 733.6 | **7.47×** |
| 鲲鹏 920 | 456.4 | 388.4 | 2,607.2 | 366.5 | **7.11×** |

![prob80 在两台处理器上的编码与解码速度，左右两栏采用不同量程](docs/images/6b4f9c9/prob80-zh.svg)

### Silesia · 12 个文件

逐文件比较时，**两台机器上全部 12 个文件的 DHC 编码和解码中位数都高于 FSE**。例如 `nci` 在 Intel 上的解码速度为 2,957.2 MiB/s，FSE 为 741.4 MiB/s。全语料共 211,938,580 字节，DHC 压缩块合计 131,255,321 字节，比 FSE 少 **54,772 字节**。

| 平台 | DHC 编码 | FSE 编码 | DHC 解码 | FSE 解码 | 解码速度比 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel 225H | 793.1 | 696.7 | 1,816.3 | 852.6 | **2.13×** |
| 鲲鹏 920 | 446.9 | 408.8 | 935.5 | 431.1 | **2.17×** |

![Silesia 两平台逐文件解码速度和全语料结果](docs/images/6b4f9c9/silesia-decode-zh.svg)

<details>
<summary>展开逐文件编码速度和压缩后占比</summary>

![Silesia 两平台逐文件编码速度](docs/images/6b4f9c9/silesia-encode-zh.svg)

![Silesia 逐文件压缩块占原文比例，两台机器上的输出大小一致](docs/images/6b4f9c9/silesia-size-zh.svg)

</details>

### 块长如何影响速度和大小

在本次 Silesia 测试中，4 KiB 页更贴合局部字节分布，压缩后最小。代价是需要对 51,746 个独立页分别统计频率。默认 128 KiB 只需处理 1,621 个块。将块长上限调至 64 MiB 后，每个文件各占一个未满的块，解码更快，压缩后也更大。

| Silesia 块长 | 块输出占原文（DHC / FSE） | Intel 解码（DHC / FSE） | 鲲鹏解码（DHC / FSE） |
| --- | ---: | ---: | ---: |
| 4 KiB | 61.310% / 62.724% | 719.0 / 595.1 | 462.7 / 340.4 |
| **128 KiB** | 61.931% / 61.957% | 1,816.3 / 852.6 | 935.5 / 431.1 |
| 64 MiB | 64.998% / 64.999% | 2,131.9 / 858.2 | 1,059.1 / 439.2 |

另用 **64 MiB 的 prob80** 填满一个块。Intel 上 DHC 解码为 6,278.4 MiB/s，FSE 为 762.1 MiB/s。鲲鹏上分别为 2,976.7 和 373.8 MiB/s。[查看全部块长的编码、解码和输出字节数](docs/benchmarks/6b4f9c9/README.md#results)

### 表项合并带来多少收益

在 Intel 上单独开关多符号表项合并，保持压缩大小相同。Silesia 的逻辑查表次数从 216,531,227 降至 150,055,209，**减少 30.70%**。八轮配对中七轮更快，解码中位数从 1,468.8 升至 1,704.6 MiB/s，**提高 16.06%**。这组对照独立计时。

![Silesia 各文件的压缩后占比和每次查表输出字节数](docs/images/files-zh.svg)

在 1,610 个 ANS 块上，平均每次查表输出 **1.403 字节**。一次输出 2 至 4 字节的表项贡献了 53.86% 的输出字节。二级表跳转计为零输出查表。

### 解码表优化的实际效果

最近的[解码表优化](docs/ALGORITHM.md)将默认精度下的解码临时工作区从 87,173 降至 71,813 字节，节省 **15 KiB**。在[与上一版的 24 轮配对测试](docs/benchmarks/6b4f9c9/README.md#revision-comparison)中，128 KiB 的 Silesia 解码在 Intel 和鲲鹏上分别提高 3.13% 和 2.32%。同样条件下 prob80 在 Intel 上基本持平，鲲鹏上下降 2.33%。

[本轮数据与复现步骤](docs/benchmarks/6b4f9c9/README.md) · [零阶优化报告](docs/OPTIMIZATION.zh-CN.md) · [技术报告及实验](docs/paper/README.md) · [历次 Silesia 测试](docs/BENCHMARKS.md)

## 接入项目

安装后可在 CMake 工程中使用 `dhc::dhc`。源码集成时可将第一行换成 `add_subdirectory(vendor/dhc)`。

```cmake
find_package(dhc CONFIG REQUIRED)
add_executable(my_app main.c)
target_link_libraries(my_app PRIVATE dhc::dhc)
```

将下列代码保存为 `main.c`，在运行目录准备 `input.bin`。**成功时会替换同名输出文件**，请使用三个不同的路径。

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

公共头文件为 [dhc.h](include/dhc.h)。两个文件接口均同步执行，统计参数可传 `NULL`。操作失败时保留原目标。

[接口约定](docs/API.md) · [块格式](docs/BLOCK_FORMAT.zh-CN.md) · [完整示例](examples/roundtrip.c) · [命令行](docs/EXAMPLES.md) · [固定样本](tests/vectors/README.md) · [开发指南](docs/DEVELOPMENT.md) · [参与贡献](CONTRIBUTING.md) · [第三方声明](THIRD_PARTY_NOTICES.md)

## Beta 兼容性

任何版本更新（包括修订版本）都可能调整公开接口和文件格式。文件格式不保证向后或向前兼容。需要长期保留的归档请同时保存对应版本的解码器，或在升级前解压并重新压缩。运行 `dhc --version` 可以分别查看库版本和文件格式标识。[变更记录](CHANGELOG.md) · [发布前验证](docs/RELEASING.md#中文发布检查)

---

叶国栋 · 开源软件与实时系统教育部工程研究中心
