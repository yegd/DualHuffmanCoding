<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# 开发指南

## 从哪里开始

文件操作见 [include/dhc.h](../include/dhc.h) 和 [examples/roundtrip.c](../examples/roundtrip.c)。内存块操作见[接口与编解码流程图](BLOCK_API.zh-CN.md#预计算与模型复用)、[块接口](../include/dhc_block.h)和[模型接口](../include/dhc_block_model.h)。修改文件行为时先看 [dhc_file.c](../src/lib/dhc_file.c)，修改文件头或块布局时先读 [FORMAT.md](FORMAT.md)。

| 目录 | 责任 | 依赖边界 |
| --- | --- | --- |
| `include/` | 公共 C 接口、返回值、统计结构体 | 只依赖标准头 |
| `src/cli/` | 参数解析、帮助、自检、基准输出 | 文件命令只调用公共 API，基准额外使用内部文件流和计时接口 |
| `src/lib/` | 路径检查、临时输出、文件头和读写流水线 | 组合 core、format 和 common，不依赖 CLI |
| `src/lib/core/` | 块类型选择、建模、构树、ANS 编解码 | 不解析命令行，无需基准统计结构 |
| `src/lib/format/` | 文件头、块前缀、RAW/RLE、频率表及流长尾部 | 格式字段独立测试，不调用算法引擎 |
| `src/lib/common/` | 线性分配器、异步 I/O、计时、CRC32C 和平台适配 | 第三方头仅在库内部可见 |
| `third_party/zstd/` | `mem.h` 和两份 BSD 许可 | 仅 [dhc_util.h](../src/lib/common/dhc_util.h) 引用 `mem.h` |
| `third_party/FiniteStateEntropy/` | 对比基准使用的 FSE 源码 | 仅由 `benchmarks` 的独立工程链接 |
| `tests/` | 公共 API 回归、查表模型、命令行测试、固定样本 | 通过 CTest 运行 |
| `scripts/benchmark.py` 和 `benchmarks/` | 文件与内存块基准 | 复测步骤见[基准说明](BENCHMARKS.md) |

### 跨平台验证

- 格式字段用 `dhc_read_le*`、`dhc_write_le*` 或对应的大端接口。直方图和解码工作区可以使用本机字序。默认使用 `memcpy` 处理非对齐访问。
- `dhc_clz32/64` 和 `dhc_ctz32/64` 在输入为零时返回位宽，`dhc_highbit32` 只接受非零输入。定义 `DHC_FORCE_PORTABLE_BITS` 可以测试纯 C 位操作。
- [位流窗口](../src/lib/core/dhc_bitstream.h)始终为 64 位。按小端载入，解码从最后一个字节的结束位向前读。短流只读实际长度，读完后按编码规则补零。频率段保留高位先行的位序。
- 解码表以 64 位整数保存，最低字节最先输出。调用者提供的字节缓冲可从任意地址开始。内部数组由工作区切分函数对齐。
- 文件长度、索引序列化长度与内存预算用 64 位计算。单次分配前检查 `PTRDIFF_MAX`。跨进程传输时只传归档、完整块或频率数据和载荷，接收端按本机查询的容量重新建表。
- [跨平台测试](../tests/test_portability.c)按 4 到 15 位精度和 8 种起始偏移核对完整块与预计算载荷。对照值来自 `1def9c2` 的 x64 编码器。修改格式时同时检查 `format.golden` 和 `api.compatibility`。
- [CI](../.github/workflows/ci.yml)包含 Win32、QEMU s390x 大端及严格对齐的 AArch64 和 32 位 ARM。交叉构建通过 CMake 的 `CMAKE_CROSSCOMPILING_EMULATOR` 运行目标程序，命令行脚本由原生构建覆盖。

### 一次压缩如何执行

1. `dhc_compress_file` 检查路径，在目标目录独占创建临时文件。
2. `dhc_encode_stream` 计算块数并预留文件头，初始化本次调用的工作区和量化表。
3. 单块文件、4 KiB 页和预算仅够一对缓冲的文件同步读写。其余多块压缩时，读线程预取下一块，主线程计算 CRC32C 并编码当前块，写线程提交上一块。两个输出缓冲交替使用。
4. `dhc_compress_block` 识别单字节重复块，否则尝试 ANS，必要时回退到 RAW。编码器和解码器共用 `dhc_build_model`，以保持子信道顺序和前缀分配一致。
5. 全部块和后台读写完成后回填文件头。文件关闭成功后才替换输出路径。解压时按索引中最大块长分配输入缓冲。平均原始块长小于 4 KiB 时使用同步读写。提交前检查文件边界、还原长度及文件头声明的 CRC32C。

### 内部块接口的内存约定

`dhc_block_decompress` 和内部 `dhc_decompress_block` 都接收目标容量。解析前缀并检查容量后，传给 `dhc_blk_read_raw` 和 `dhc_blk_read_rle` 的 `decoded_size` 是精确原长。裸载荷省去前缀，`dhc_payload_decompress` 由调用方传入精确原长。

文件层的 `FileJob` 用 [`DhcArena`](../src/lib/common/dhc_arena.h) 持有存储，等读写线程退出后统一释放。算法层只接收 [`DhcWorkspace`](../src/lib/common/dhc_memory.h)，其中 `base` 是起始地址，`capacity` 是可写字节数。地址可以非对齐。调用方须保证范围真实可写，在使用期间保持地址稳定，并让输入、输出、模板和临时区互不重叠。

| 需要的存储 | 容量查询 | 使用期限 |
| --- | --- | --- |
| 预计算模板 | `dhc_table_workspace(max_B)` | `dhc_tables_create(storage, max_B)` 返回的指针借用这段存储，最后一次使用前不能移动、覆盖或释放 |
| 编码临时区 | `dhc_encode_scratch(B, n)` | 一次编码。输出容量按 `n + DHC_BLK_HDR_MAX_SIZE` 预留 |
| 解码临时区 | `dhc_decode_scratch(B)` | 一次解码。子信道存活到解码表建好 |
| 顺序往返的临时区 | `dhc_roundtrip_scratch(B, n)` | 取编解码两者较大值，下一次调用可覆盖 |
| 模板和顺序往返临时区 | `dhc_roundtrip_workspace(B, n)` | 一次初始化后可逐块复用 |

已有一段连续存储时，按下例初始化一次。容量查询返回 0 表示参数无效。初始化只检查模板及临时区的划分，各阶段还会按实际对齐和用量检查边界。查询值包含最坏对齐开销，低于上界的范围有时仍能容纳当前块。ANS 空间不足时编码可能回退到 RAW，解码 MULTI 会失败。

```c
/* storage 由调用方持有，bytes 为可用字节数。 */
size_t need = dhc_roundtrip_workspace(B, n);
DhcCtx ctx;
if (!need || bytes < need ||
    dhc_init_context(&ctx, B, (DhcWorkspace){storage, bytes}) < 0)
    return -1;
```

需要共享预计算时，用 `dhc_tables_create` 单独建表，各上下文分别设置 `B`、`dhc_cache` 和 `scratch`。实际精度须满足 `DHC_B_MIN <= B <= max_B`。只读模板可以共享，同时工作的上下文各用独立的临时区。参见[顺序往返](../benchmarks/compare_blocks.c)和[分离模板与临时区的测试](../tests/test_pages.c)。

编码时，编码状态和状态表保留到四路码流完成，四路缓冲可覆盖建模区。解码时，子信道数组和构树区分开，解码表只复用构树区。块函数返回时 `all_subs` 为空，仅成功的 MULTI 保留 `n_subs`。

## 构建与安装

| CMake 选项 | 单独构建默认值 | 含义 |
| --- | --- | --- |
| `DHC_BUILD_CLI` | `ON` | 构建 `dhc_cli` 目标，输出名 `dhc` |
| `DHC_BUILD_TESTS` | `ON` | 启用 CTest，关闭 CLI 时仍运行 API 测试 |
| `DHC_BUILD_EXAMPLES` | `OFF` | 编译文件、内存块与共享模型[示例](EXAMPLES.md) |
| `DHC_ENABLE_MSVC_BMI2` | `OFF` | 用 MSVC x64 和 MASM 构建四流汇编解码循环。运行时检查 BMI2 支持，不支持时自动使用 C 实现 |
| `DHC_ENABLE_X86_OPT` | `OFF` | 使用 GCC 13 及以上版本针对本机 x86-64 处理器优化，需要 BMI2 和 AVX2。详见[构建说明](INSTALL.md) |
| `DHC_ENABLE_PROFILING` | `OFF` | 开启分阶段计时。关闭时仍保留块级耗时统计 |
| `DHC_DEFAULT_BLOCK_LOG2` | 17 | 编码块长指数，可选 12（4 KiB、B = 10、单文件上限 32 GiB）或 17 至 29（B = 14）。设置 26 得到 64 MiB 块 |
| `DHC_DECODE_MAX_OUTPUT_MIB` | 1048576 | 单个文件允许解压出的最大字节数，以 MiB 配置，默认 1 TiB |
| `DHC_DECODE_MAX_BLOCKS` | 8388608 | 单个文件允许解码的块数，限制索引开销和逐块处理次数 |
| `DHC_DECODE_MAX_RATIO` | 0 | 原文大小与完整归档大小的最大整数倍率，0 表示关闭 |
| `DHC_MEMORY_LIMIT_MIB` | 自动计算 | 单次调用中工作区、输入输出和索引的合计预算，单位 MiB |
| `DHC_PROB_MAX_MIB` | 编码上限 | 命令行合成样本大小上限，单位 MiB。页模式最多 32768，其余配置最多 1048576 |

MSVC x64 默认使用优化后的 C 循环。在 x64 开发者命令提示符中配置 CMake 时，加上 `-DDHC_ENABLE_MSVC_BMI2=ON` 即可编入汇编循环。该选项只影响解码，不改变文件格式，也无需为整个程序指定 `/arch:AVX2`。汇编按批次处理四条流中的完整窗口，余下数据和终态校验仍由 C 代码处理。统计查表次数时使用 C 循环，以便逐次计数。

库目标 `dhc` 始终构建。通过 `add_subdirectory` 引入时，CLI 和测试默认关闭。以下命令可在独立构建目录验证示例并安装到本地目录。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DDHC_BUILD_EXAMPLES=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix build/install
```

安装内容包含静态库、公共头、[MIT 许可证](../LICENSE)、第三方声明及许可文本和所选的 CLI。Windows 下可通过 `$env:BUILD_DIR = "build-debug"`、`$env:CONFIG = "Debug"` 切换脚本构建目录和配置。若已有目录缓存了其他生成器，请选择新目录。

分发静态库、CLI 或静态链接 DHC 的应用时，请随附 MIT 许可、[第三方声明](../THIRD_PARTY_NOTICES.md)及适用的许可文本。独立安装默认将这些材料放入 `share/doc/dhc`。使用 `add_subdirectory` 时由上层项目打包。MinGW 构建还需核对实际链接的运行库和分发的 DLL，`third_party/mingw/COPYING.winpthreads` 同时包含 CRT 声明。

安装 Doxygen 后，在项目根目录运行 `.\scripts\build_docs.ps1` 生成公共 API 参考手册。从 `build/docs/html/files.html` 进入文件、内存块和模型三个头文件的说明。脚本使用临时目录，兼容部分 Windows 版本 Doxygen 无法直接写入中文路径的问题。其他系统在构建目录存在时可运行 `doxygen docs/Doxyfile`。

## 本地资源限制

[dhc_resource_limits.h](../src/lib/common/dhc_resource_limits.h) 集中定义本机预算。文件头解析只检查格式，解码器按文件中的参数工作。以下示例将单次解压限制在 256 MiB 输出、65,536 块、1,024 倍膨胀，另为每次编解码设置 64 MiB 内存预算。

```sh
cmake -S . -B build-limited -DCMAKE_BUILD_TYPE=Release \
  -DDHC_DECODE_MAX_OUTPUT_MIB=256 -DDHC_DECODE_MAX_BLOCKS=65536 \
  -DDHC_DECODE_MAX_RATIO=1024 -DDHC_MEMORY_LIMIT_MIB=64
cmake --build build-limited --config Release
```

前三项独立生效，等于上限时允许继续处理。超过任一项时，解码器在分配索引和写出原文之前返回 `DHC_SIZE_LIMIT`。倍率以含文件头和索引的归档总字节数为分母。一个 128 KiB 的全零块可以用两个字节表示，开启倍率限制可能拒绝本机编码器生成的合法归档。需要支持这类数据时可以只限制总输出、块数和内存。

多块文件的内存索引每块占 4 字节。提高块数上限不会自动提高内存预算。若预算只够一对缓冲，编解码器退回同步读写。多块解码还可收缩同步输出缓冲，逐块核对前缀声明的实际长度。若实际所需的一对缓冲和工作区仍放不下，返回 `DHC_RESOURCE_ERROR`。处理外部文件时还要为并发任务、临时文件和运行时间设置独立预算。

运行 prob80 时，省略大小默认使用 16 MiB。程序会根据合成样本、输出、块数与可用工作区限制缩小默认值。指定大小超限会明确报错。解码倍率取决于实际归档大小，在编码完成后检查。

Linux ARM64 通过 HWCAP_CRC32 选择 CRC32C 指令，x86-64 通过 CPUID 选择 SSE4.2。通用构建将硬件指令限定在独立函数内，硬件不支持时使用软件表。

## 验证与兼容性

常规 CTest 只做轻量级容量计算和代表性块测试。额外的[大块测试](../tests/check_large_blocks.py)使用两套独立构建，检查实际块数、64 MiB 前后各一字节、长尾部和跨构建解码。复测命令见[构建说明](INSTALL.md#build-and-test)。

| 测试 | 重点 |
| --- | --- |
| `api.roundtrip` | 空文件、单字节、3499/3500 字节计数分界、128 KiB 块边界、多块、统计值 |
| `api.errors` | 空路径、同文件别名、缺失文件、截断、非法参数、损坏的 CRC、失败后保留目标文件 |
| `api.limits` | 独立的小预算解码器，验证输出、块数、倍率的临界值，区分内存不足和格式错误，检查失败时的目标文件 |
| `api.variable_blocks` | 1 MiB 工作区下的变长块、坏校验和、非法块前缀及真正超限的块 |
| `codec.crc32c` | 已知向量、不同对齐和分段长度，比较运行时路径与软件回退 |
| `api.compatibility` | 解码[固定输入](../tests/vectors/README.md)，验证合法输入和损坏副本 |
| `codec.pages` | 独立页、短尾、定长缓冲区、偏斜分布、逐位变异和截断输入 |
| `codec.bounds`、`codec.workspace` | 检查紧容量、对齐、少一字节的工作区、预读上界和失败路径 |
| `model.skew` | 逐档核对高频拆分与长码数量，对选定模型遍历零位转移和编码可达性 |
| `cli.selftest`、`cli.prob` | 合成数据完整往返与逐字节校验 |
| `cli.options`、`cli.files` | 非法参数、版本、空格路径、压缩解压命令与相邻文件保护 |
| `format.fields`、`format.golden` | 检查文件格式组件，单独固定指定样本的编码结果 |
| `model.lookup`、`model.lookup_single` | 校验 AAAB 的前缀和合并表项，再遍历 8 种可能的三位输入，核对四步转移 |
| `cli.silesia` | 核对缺失语料的退出码和部分结果标签 |

## 集成验证

发布包的构建、校验和人工发布步骤见[发布检查](RELEASING.md#中文发布检查)。`tests/check_interop.py` 可以直接交换两套 CLI 生成的归档。两个构建的块长相同时还会逐字节比较编码结果。不同块长使用 `--left-log` 和 `--right-log` 指定，例如 `python3 tests/check_interop.py build/dhc build4k/dhc --right-log 12`。

下游工程用 `DHC_TEST_PREFIX` 限定测试所使用的安装目录。`consumer.parallel` 释放建表上下文后，在四个线程间共享只读编码表和解码表，每个线程独立分配临时区和输出缓冲区，同时验证完整块与无帧载荷。

在具备 Bash、CMake 3.20 以上、Ninja、C 与 C++ 编译器的环境运行 `bash scripts/ci.sh`。库和安装接入测试都从 `include/dhc.h` 中读取版本，测试要求安装包版本与源码完全相同。脚本分别安装默认版和 4 KiB 页版，再用独立的 C 和 C++ 工程检查这两种安装包和源码接入。每个公共头单独编译，并重复包含一次。安装包检查直接读取头文件中的块长默认值，避免 CMake 目标的编译定义掩盖错误。单独运行 `consumer.cpp` 时，CTest 会先运行 `consumer.c` 生成测试归档。

`CI_BUILD_DIR` 可以是相对路径或绝对路径。默认的两个安装目录是其下的 `sdk` 和 `pages-sdk`。`CI_INSTALL_PREFIX` 可以单独指定默认版安装路径。MinGW 链接器无法识别库路径时，建议把整个 `CI_BUILD_DIR` 设为纯英文绝对路径。

## 可选交叉测试

在 Windows x64 上用 MinGW-w64 UCRT 和支持 BMI2、AVX2 的处理器执行。下列命令编译两份默认块长的测试 DLL。Python 脚本先核对 [Silesia 文件摘要](../tests/silesia.sha256)，再比较编码字节，交换解码器还原并检查目标缓冲区边界。实际库提供公共文件、块和模型接口，测试 DLL 的辅助函数仅用于对照。

```powershell
cmake -S . -B build/portable -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=Release
cmake -S . -B build/optimized -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=Release -DDHC_ENABLE_X86_OPT=ON
foreach ($dir in 'build/portable','build/optimized') {
    cmake --build $dir --parallel
    gcc -O2 -shared tests/dhc_probe.c -Iinclude -Isrc/lib/common -Isrc/lib/format -Isrc/lib/core "$dir/libdhc.a" -o "$dir/test.dll"
}
python tests/check_dhc.py build/portable/test.dll build/optimized/test.dll data/silesia build/cross-check.json
```
