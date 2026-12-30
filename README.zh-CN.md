<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# DHC · 对偶霍夫曼编码

[English](README.md) · [快速上手](#快速上手) · [算法推导](docs/DUALITY.zh-CN.md) · [性能实测](#性能实测) · [C 接口](#接入项目) · [MIT](LICENSE)

**一个概率为 75% 的符号，理想信息量约为 0.415 比特。只用整数长度的二进制前缀，怎样表示这不到一位的信息？**

DHC（Dual Huffman Coding）把一个符号分配到多个状态区间，每个区间有一对前缀。解码器用一个前缀认出符号，再用另一个前缀更新状态。两者的长度差决定这一步要从码流补读几位。有些步骤需要一位，有些只改写状态，不读新位。把许多步放在一起，平均用量就可以小于一位。

这套 C11 无损文件压缩库按块统计字节频率，采用零阶 ANS 模型。状态里保留的信息有时还能确定后续几个字节。DHC 利用这一点，在**同一条码流上一次查表最多输出四个字节**。

**Beta 阶段** · 默认块长 **128 KiB** · 库版本 `0.0.0` · 文件格式 [v0](docs/FORMAT.md) · 作者 叶国栋，开源软件与实时系统教育部工程研究中心

> **Beta 软件。 文件格式可能在任何版本更新中变化，不保证跨版本兼容。** 详见[兼容性说明](#beta-兼容性)。

## 从两套前缀看一次解码

取 3,072 个 A 和 1,024 个 B。默认精度为 14 位，总计 16,384 个状态。A 分到 12,288 个，B 分到 4,096 个。把 A 的份额拆成三段，每段 4,096 个状态。B 分成两段，每段 2,048 个状态。这五段就是这个模型的五个**子信道**。

![左侧是一棵全局前缀树，右侧是 A、B 各自的前缀树。五行的补读位数依次为 0、0、1、2、2。](docs/images/prefixes-zh.svg)

从左右两端的根节点走向中间，读出同一行的两个前缀。左边的全局前缀 G 同时确定符号和子信道，右边的前缀 S 只需在这个符号内部区分子信道。可以沿图中的三行试着解码。

- 全局前缀 `10` 确定 A。把 `10` 换成 `00`，保留后缀，两边等长，补读 0 位。
- 全局前缀 `00` 也确定 A。换成 `1` 后，状态空出一位，从码流补读 1 位。
- 全局前缀 `010` 确定 B。换成 `0` 后，补读 2 位。

编码沿相反方向操作。已知要编码的符号，就能选择右边的树，写出状态末尾的相应位，再换回全局前缀。两套树描述同一份状态映射，实际码流只保存模型信息、码流数据和必要的边界信息。[完整推导](docs/DUALITY.zh-CN.md)解释了两套前缀如何覆盖状态空间，以及平均码长与 `−log₂ p` 的关系。

## 一次查表为什么能输出四个字节

以主表索引 `1280` 为例。它的 11 位二进制表示是 `10100000000`。前两位 `10` 已经确定 A，换成 `00` 后得到 `00100000000`，即索引 `256`。这一刻，码流里的下一位还没有读。

![从索引 1280 开始，四步各读 0、1、0、2 位。合并后一次输出 AAAB，读三位得到下一个索引。](docs/images/lookup.svg)

设接下来的一位为 `x`，再后面的两位合起来为 `y`。第二步的后继有 `1536` 和 `1537` 两种可能，但它们都输出 A。再往前推，两条路径又都会输出 B。直到第四步结束，三位输入的八种取值影响的都只是最终索引 `4x + y`。

建表器可以把这四步预先合成一个表项。运行时直接写出 `AAAB`，一次读三位得到下一个索引。如果接下来的三位是 `101`，最终索引就是 `5`。可以用[固定测试](tests/test_lookup.c)逐一核对八种输入。

这里有三个容易混淆的概念。

- **零阶模型**只统计单字节频率。`AAAB` 用于演示状态转移。把这 4,096 个字节打乱，直方图和模型相同，实际经过的状态却会改变。
- **表项合并**减少一条流中相互依赖的查表次数。只有可能的后继具备一致的输出、补位数和基址递增规律时，才能继续合并。
- **四流交错**让处理器交替推进四条独立的状态链。每个合并表项中的字节都属于同一条流。

## 性能实测

### Proba80 · 高偏斜数据

在 16 MiB Proba80 样本上，Intel GCC 优化版解压达到 **3,973 MiB/s**，约为 FSE 的 **5.78 倍**。鲲鹏服务器上达到 **2,594 MiB/s**，约为 FSE 的 **7.08 倍**。两种算法的压缩块大小接近。

| 构建 | DHC 压缩 | FSE 压缩 | DHC 解压 | FSE 解压 |
| --- | ---: | ---: | ---: | ---: |
| Intel · GCC x86 优化 | 728.1 | 608.3 | 3,973.1 | 687.5 |
| Intel · MSVC 便携 | 544.8 | 538.5 | 3,383.2 | 642.4 |
| 鲲鹏 · GCC AArch64 | 420.4 | 389.6 | 2,594.0 | 366.6 |

单位为 MiB/s，预热一轮后测量 15 轮取中位数。确定性样本的经验零阶熵为 **0.9044 比特/字节**。DHC 块合计 1,904,376 字节，平均**0.9081 比特/字节**，FSE 为 1,897,928 字节，平均**0.9050 比特/字节**。

![三种构建的 Proba80 压缩吞吐量](docs/images/prob80-encode-zh.svg)

![三种构建的 Proba80 解压吞吐量](docs/images/prob80-decode-zh.svg)

[原始测量与复现方法](docs/PLATFORMS.md#proba80)

### Silesia

在 Silesia 的 128 KiB 块测试中，DHC 解压吞吐量达到 **1,326 MiB/s**，约为 FSE 的 **1.70 倍**，压缩后块大小基本相当。同一平台上的压缩吞吐量为 **728 MiB/s**，比 FSE 高约 **10.9%**。

| 算法 | 块输出占原文比例 | 压缩 MiB/s | 解压 MiB/s |
| --- | ---: | ---: | ---: |
| DHC | 61.931% | 727.7 | 1,326.2 |
| FSE 0.9.0 | 61.957% | 656.4 | 778.5 |

本轮测试中，DHC 在 12 个文件上的解压速度均更快。以 `nci` 为例，DHC 为 2,227 MiB/s，FSE 为 687 MiB/s，约为其 3.24 倍。

数据为 Intel Core Ultra 5 225H、Windows x64、GCC 15.2 上五轮测试的中位数。两种算法使用相同逻辑核和块边界，并启用本机指令集优化。计时包含建模和建表，排除文件 I/O、外层封装和 CRC32C。块大小包含各自的块内表示。结果受处理器、编译器和输入影响。

#### 逐文件压缩率

![Silesia 各文件 DHC 与 FSE 的压缩块大小占原文比例](docs/images/silesia-size-zh.svg)

#### 逐文件压缩速度

![Silesia 各文件 DHC 与 FSE 的压缩吞吐量](docs/images/silesia-encode-zh.svg)

#### 逐文件解压速度

![Silesia 各文件 DHC 与 FSE 的解压吞吐量](docs/images/silesia-decode-zh.svg)

#### 鲲鹏服务器 · Linux AArch64

在鲲鹏 920 AArch64 虚拟机上，DHC 的 Silesia 解压吞吐量为 **915.8 MiB/s**，FSE 为 **436.6 MiB/s**，约为其 **2.10 倍**。压缩吞吐量分别为 416.7 和 408.8 MiB/s。QEMU 虚拟机暴露了两个逻辑 CPU。

![鲲鹏服务器上 Silesia 逐文件压缩吞吐量](docs/images/kunpeng-encode-zh.svg)

![鲲鹏服务器上 Silesia 逐文件解压吞吐量](docs/images/kunpeng-decode-zh.svg)

[平台测试详情，含 4 KiB 与 MSVC](docs/PLATFORMS.md) · [压缩率图](docs/images/kunpeng-size-zh.svg)

### 表项合并带来多少收益

启用合并后，Silesia 的查表次数从 **2.165 亿次降至 1.501 亿次**。配对实验中，解压吞吐量从 **1,077.4 升至 1,314.0 MiB/s**，提高 **22.0%**。八轮测量均有提升，两种构建的压缩大小相同。

![Silesia 各文件的块类型与每次查表输出字节数](docs/images/files-zh.svg)

在 1,610 个 ANS 块上，平均每次查表输出 **1.403 字节**。输出 2 至 4 字节的表项占查表次数的 31.33%，贡献了 53.86% 的输出字节。二级表跳转计为零输出查表。

### 小块测试

在 4 KiB 测试中，DHC 的块输出占原文 61.406%，FSE 为 62.724%。解压吞吐量分别为 528.4 和 545.9 MiB/s。DHC 默认采用 128 KiB 块。

[完整基准报告、原始数据与复现命令](docs/BENCHMARKS.md) · [重新生成图表](#重新生成图表)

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

最后一条命令逐字节比较两份文件，一致时返回 0。在 PowerShell 中可使用 `.\build\dhc.exe`。使用 GCC 13 及以上版本和支持 BMI2、AVX2 的 x86-64 处理器时，可在配置阶段加上 `-DDHC_ENABLE_X86_OPT=ON`。[构建说明](docs/INSTALL.md)还列出了 CMake 3.16 至 3.19 的用法。

| 编码设置 | 块长 | ANS 状态数 | 单文件输入上限 |
| --- | ---: | ---: | ---: |
| 默认值（`DHC_DEFAULT_BLOCK_LOG2=17`） | 128 KiB | 16,384 | 1 TiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=12` | 4 KiB | 1,024 | 32 GiB |
| `-DDHC_DEFAULT_BLOCK_LOG2=26` | 64 MiB | 16,384 | 1 TiB |

块长在构建时选定，解码器直接读取文件头中的参数。单一字节重复块使用 RLE。ANS 编码没有节省空间时，存储原文。编码器对整份原文计算 CRC32C。默认双缓冲编码的工作区约为 701 KiB，另计块索引等开销。详见[内存预算](docs/API.md#memory)和[安全说明](SECURITY.md)。

```sh
./build/dhc selftest
./build/dhc bench README.md
./build/dhc prob80 16
./build/dhc silesia data/silesia
```

依次执行自检、文件基准、高偏斜样本测试和完整语料测试。最后一条命令需自行准备 [12 个 Silesia 文件](tests/silesia.sha256)。

## 重新生成图表

在仓库根目录运行 `python3 benchmarks/plot_results.py`，即可从随附的 128 KiB 测量数据生成六张中英文图表。见[基准复现说明](docs/BENCHMARKS.md)。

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
