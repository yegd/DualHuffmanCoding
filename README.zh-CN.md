<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# DHC · 对偶霍夫曼编码

[English](README.md) · [快速上手](#快速上手) · [算法原理](#算法原理) · [性能实测](#性能实测) · [C 接口](#接入项目) · [MIT](LICENSE)

DHC（Dual Huffman Coding）是一个用 C11 编写的无损压缩库。它对每个块独立统计字节频率，用双侧前缀码构建表式非对称数字系统（tANS）。解码时，**一次查表最多能从同一条码流中连续输出四个字节**。

[**技术报告《对偶霍夫曼编码》**](docs/paper/DHC.zh-CN.md) · [中文 PDF](docs/paper/DHC.zh-CN.pdf) · [English report](docs/paper/DHC.md) · [复现实验与原始数据](docs/paper/README.md)

> **Beta 阶段 · 库版本 `0.0.0` · [文件格式 v0](docs/FORMAT.md)**
>
> 任何版本更新都可能调整接口和文件格式，**不保证跨版本兼容**。请参阅[归档保留建议](#beta-兼容性)。

默认块长为 **128 KiB**。下表是 Intel Core Ultra 5 225H 上 GCC 优化版与随库 FSE 0.9.0 的对照结果，计时包括建模和建表。

| 输入 | DHC 解码 | FSE 解码 | 解码速度比 | 块输出大小（DHC / FSE） |
| --- | ---: | ---: | ---: | ---: |
| Proba80 · 16 MiB | 3,913.0 MiB/s | 678.4 MiB/s | **5.77 倍** | 0.9081 / 0.9050 比特/字节 |
| Silesia · 12 个文件 | 1,270.0 MiB/s | 753.8 MiB/s | **1.68 倍** | 原文的 61.931% / 61.957% |

## 快速上手

需要 64 位小端平台、C11 编译器、CMake 3.20 及以上版本和 Ninja。下面的命令构建通用版、运行离线测试，再压缩和还原本页。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure

./build/dhc compress README.md build/sample.dhc
./build/dhc decompress build/sample.dhc build/restored.md
cmake -E compare_files README.md build/restored.md
```

最后一条命令逐字节比较两份文件，一致时返回 0。在 PowerShell 中可使用 `.\build\dhc.exe`。[构建说明](docs/INSTALL.md)还列出了 CMake 3.16 至 3.19 的用法。

在 x86-64 平台上，可根据编译器选择 CMake 优化选项。

- **GCC 13 及以上版本** · `-DDHC_ENABLE_X86_OPT=ON` 针对本机处理器优化，要求支持 BMI2 和 AVX2。
- **MSVC x64** · `-DDHC_ENABLE_MSVC_BMI2=ON` 使用 MASM 编入四流汇编解码循环。处理器不支持 BMI2 时自动使用 C 实现。

Windows 下，部分 C 运行库的 `tmpfile()` 需要在当前盘符根目录创建文件。若自检或基准提示临时文件写入失败，可在允许创建临时文件的数据盘上构建并运行。

| 编码设置 | 块长 | ANS 状态数 | 默认编码输入上限 |
| --- | ---: | ---: | ---: |
| 默认值（`DHC_DEFAULT_BLOCK_LOG2=17`） | 128 KiB | 16,384 | 1 TiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=12` | 4 KiB | 1,024 | 32 GiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=26` | 64 MiB | 16,384 | 1 TiB |

块长在构建时选定，解码器直接读取文件头中的参数。单一字节重复块使用 RLE。ANS 编码没有节省空间时，存储原文。编码器对整份原文计算 CRC32C。默认双缓冲编码的工作区约为 701 KiB，另计块索引等开销。解码器可单独设置[输出大小、块数和解压倍率限制](docs/DEVELOPMENT.md#本地资源限制)。详见[内存预算](docs/API.md#memory)和[安全说明](SECURITY.md)。

```sh
./build/dhc selftest
./build/dhc bench README.md
./build/dhc prob80 16
./build/dhc silesia data/silesia
```

依次执行自检、文件基准、高偏斜样本测试和完整语料测试。最后一条命令需自行准备 [12 个 Silesia 文件](tests/silesia.sha256)。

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

[零阶优化报告](docs/OPTIMIZATION.zh-CN.md)给出了与优化前 DHC、FSE 的 18 轮对照。[prob80](docs/benchmarks/zero-order/prob80.svg) 下，鲲鹏 920 的 128 KiB 编码提高 **9.42%**。[Silesia](docs/benchmarks/zero-order/silesia.svg) 下，默认归档大小保持不变，独立页归档减少 **202,692 字节**。MSVC 独立页编码和解码分别提高 **8.25% 和 5.80%**。满页编码工作区从 73,018 降至 28,250 字节。报告附逐轮数据、码长分解和回退样本。

### 历史基准

两种算法采用相同的块边界。表中速率为预热一轮后的中位数，单位为 MiB/s，计时排除文件 I/O、外层封装和 CRC32C。Intel 数据来自 [`cdf4c2e`](https://github.com/yegd/DualHuffmanCoding/tree/cdf4c2e25fb817a958a50c63f5ce25bd228069a5)，运行于 Windows x64，固定逻辑 CPU 2，分别使用 GCC 15.2 的 x86 优化路径和 MSVC 19.44 的通用路径。鲲鹏 920 数据来自 [Linux AArch64 的 QEMU 虚拟机存档](docs/PLATFORMS.md)。请在同一行内比较两种算法。

### Proba80 · 高偏斜数据

最高频字节占生成器概率表的约 80%。16 MiB 样本的经验零阶熵为 0.9044 比特/字节。DHC 块输出共 1,904,376 字节，FSE 为 1,897,928 字节。测量 15 轮，DHC 解码中位数在 **Intel GCC 上达到 3,913 MiB/s**，在**鲲鹏上达到 2,594 MiB/s**。

| 平台与路径 | DHC 编码 | FSE 编码 | DHC 解码 | FSE 解码 | 解码比 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel GCC | 706.0 | 593.3 | 3,913.0 | 678.4 | 5.77× |
| Intel MSVC | 544.4 | 541.4 | 3,390.9 | 640.8 | 5.29× |
| 鲲鹏 GCC（存档） | 420.4 | 389.6 | 2,594.0 | 366.6 | 7.08× |

![Proba80 解码吞吐量](docs/images/cdf4c2e/prob80-decode-zh.svg)

<details>
<summary>展开 Proba80 编码速度图</summary>

![Proba80 编码吞吐量](docs/images/cdf4c2e/prob80-encode-zh.svg)

</details>

### Silesia

在 128 KiB 块下，对三种构建逐一比较，DHC 在 **12 个文件上的解码速度均快于 FSE**。以 `nci` 为例，Intel GCC 下 DHC 为 2,212.6 MiB/s，FSE 为 674.9 MiB/s。全语料的 DHC 压缩块合计少 54,772 字节。每组测量五轮。

| 平台与路径 | DHC 编码 | FSE 编码 | DHC 解码 | FSE 解码 | 解码比 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel GCC | 689.7 | 641.0 | 1,270.0 | 753.8 | 1.68× |
| Intel MSVC | 534.3 | 561.3 | 1,131.4 | 676.1 | 1.67× |
| 鲲鹏 GCC（存档） | 416.7 | 408.8 | 915.8 | 436.6 | 2.10× |

![Intel GCC 逐文件解码速度](docs/images/cdf4c2e/silesia-decode-zh.svg)

<details>
<summary>Intel GCC 逐文件压缩率和编码速度</summary>

![压缩块占原文比例](docs/images/cdf4c2e/silesia-size-zh.svg)

![编码速度](docs/images/cdf4c2e/silesia-encode-zh.svg)

</details>

<details>
<summary>鲲鹏 920 逐文件解码、编码和压缩率（存档）</summary>

![鲲鹏解码速度](docs/images/kunpeng-decode-zh.svg)

![鲲鹏编码速度](docs/images/kunpeng-encode-zh.svg)

![鲲鹏压缩块占比](docs/images/kunpeng-size-zh.svg)

</details>

### 表项合并带来多少收益

在 Intel GCC 配对实验中，两种构建的压缩大小相同。合并使逻辑查表次数从 216,531,227 降至 150,055,209，**减少 30.70%**。解码中位数从 1,080.1 升至 1,310.3 MiB/s，**提高 21.3%**。八轮配对测量均有提升。

![Silesia 各文件的块类型和每次查表输出字节数](docs/images/files-zh.svg)

在 1,610 个 ANS 块上，解码器平均每次查表输出 **1.403 字节**。一次输出 2 至 4 字节的表项贡献了 53.86% 的字节。二级表跳转计为零输出查表。

### 4 KiB 页

在 4 KiB 下，Intel GCC 版 DHC 和 FSE 的块输出分别占原文 61.406% 和 62.724%，解码中位数分别为 457.9 和 502.9 MiB/s。鲲鹏存档中两者分别为 444.0 和 338.3 MiB/s。每个独立页都需要重新建表。

[复现实验与图表](docs/paper/README.md) · [完整分析](docs/paper/DHC.zh-CN.md) · [历次 Silesia 实验](docs/BENCHMARKS.md)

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

[接口约定](docs/API.md) · [完整示例](examples/roundtrip.c) · [命令行](docs/EXAMPLES.md) · [固定样本](tests/vectors/README.md) · [开发指南](docs/DEVELOPMENT.md) · [参与贡献](CONTRIBUTING.md) · [第三方声明](THIRD_PARTY_NOTICES.md)

## Beta 兼容性

任何版本更新（包括修订版本）都可能调整公开接口和文件格式。文件格式不保证向后或向前兼容。需要长期保留的归档请同时保存对应版本的解码器，或在升级前解压并重新压缩。当前文件格式标识为 0。

---

叶国栋 · 开源软件与实时系统教育部工程研究中心
