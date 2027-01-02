<!-- SPDX-License-Identifier: MIT -->

# 独立内存块的 C 接口

[头文件](../include/dhc_block.h) · [一次性往返](../examples/block_roundtrip.c) · [三种编码器的容器示例](../benchmarks/switch_codec.c) · [块格式](BLOCK_FORMAT.zh-CN.md) · [流程图](#预计算与模型复用) · [English](API.md#independent-blocks) · [文件格式](FORMAT.md) · [回归测试](../tests/test_block.c)

实验接口，支持 C11 和 C++。每次传入一个完整的 v0 块，压缩和解压均无文件 I/O。应用已经有页、记录或消息边界时，优先从这里接入。需要文件头、索引和 CRC32C 时使用 `<dhc.h>` 中的文件 API。

## 第一次调用

```c
#include <dhc_block.h>

DhcStatus roundtrip(void *out, size_t out_cap, void *packed, size_t packed_cap,
                    const void *input, size_t len)
{
    size_t n = dhc_block_compress(packed, packed_cap, input, len);
    DhcStatus rc = dhc_block_status(n);
    if (rc != DHC_OK) return rc;

    size_t m = dhc_block_decompress(out, out_cap, packed, n);
    rc = dhc_block_status(m);
    if (rc != DHC_OK) return rc;
    return m == len ? DHC_OK : DHC_INVALID_FORMAT;
}
```

- 用 `dhc_block_compress_bound(len)` 申请压缩缓冲。超出单块 512 MiB 的原文上限时返回 0。上界包含试编码空间，当前为 `len + 277`。只保存实际写出的 `n` 字节。若调用方已有较短缓冲，可以直接尝试压缩。只要最终结果装得下，写出的字节与按上界分配时一致。输入与工作区都有效时，少一个字节返回 `DHC_OUTPUT_TOO_SMALL`。窄缓冲可能改用逐路编码。
- 解压传入准确的压缩长度和可写容量。原长未知时，先调用 `dhc_block_content_size(packed, n)`。先检查状态，再检查应用允许的最大长度。这个函数只做初步检查，不能验证 MULTI 内容。
- 先调用 `dhc_block_status`，再把结果用作字节数。用 `dhc_error_string(rc)` 获取可读说明。空输入编码为一个字节的空 RAW，解压成功返回 0。禁止用 `n == 1` 判断 RLE。
- 输入和输出须分离。仅当对应长度或容量为零时可以传空指针。失败时丢弃目标缓冲中的内容，可以直接重试。
- 单块没有校验和、版本标识或压缩长度字段。容器应标明编码方式与格式版本，提供块边界，根据需要另存校验和。文件层的总量与倍率限制不适用于独立块。

## 连续处理许多块

一次性入口由库准备并释放所需存储。连续处理时，先查询一次容量，再把上层分配的地址和可用字节数交给库。可以用 `malloc`，也可以从已有的 arena 取出这一段。初始化成功后，精度模板和临时区都在这段内存中。

```c
#include <dhc_block.h>
#include <stdlib.h>

/* 调用方在最后一次使用 ctx 后释放返回的原地址。 */
void *setup(DhcBlockContext *ctx, unsigned max_bits, size_t max_input)
{
    size_t bytes = dhc_block_context_size(max_bits, max_input);
    if (!bytes) return NULL;
    void *base = malloc(bytes);
    if (!base) return NULL;
    if (dhc_block_context_init(ctx, base, bytes, max_bits, max_input) != DHC_OK) {
        free(base);
        return NULL;
    }
    return base;
}
```

在循环里把一次性入口换成以下调用。先检查 `n` 的状态，再将它作为精确块长传给解码器。

```c
size_t n = dhc_block_compress_using(&ctx, packed, cap, input, len, bits);
if (dhc_block_status(n) != DHC_OK) return dhc_block_status(n);
size_t m = dhc_block_decompress_using(&ctx, output, out_cap, packed, n);
if (dhc_block_status(m) != DHC_OK) return dhc_block_status(m);
```

`bits` 取 4 到 15。模板初始化参数是最大精度，压缩参数是本块实际精度。一次性压缩使用库的 `DHC_DEFAULT_B`。解压自动恢复精度。使用组合初始化时，传入 15 即可接受全部 v0 精度。`max_input` 用于规划编码工作区，可以为 0。较短的输入也能使用这段空间，解码长度由实际输出容量限制。应用若有硬性块长限制，请在调用前检查。初始化失败时保留原上下文。

只做单向操作，或多线程共享精度模板时，可以分开调用 `dhc_block_tables_size` 和 `dhc_block_tables_init`。用 `dhc_block_encode_scratch_size(bits, max_input)` 查询单个编码精度所需的工作区，多个精度取最大值。用 `dhc_block_decode_scratch_size(max_bits)` 一次覆盖全部较低解码精度。

模板初始化后地址固定，可以跨线程只读共享。每个并发调用需要独立的可写临时区，输入、输出、模板和临时区相互分离。容量以字节计，已含对齐余量。上下文只借用这些地址，复制上下文仍然指向同一段临时区。两种 `_using` 调用都不向堆申请空间，也不保留上一个块的模型。串行往返所需存储为 `T + max(E,D)`，并行编解码为 `T + E + D`，输入输出另计。

| 状态 | 调用方应检查的内容 |
| --- | --- |
| `DHC_OUTPUT_TOO_SMALL` | 压缩结果或解压原文超出目标容量，可以换大缓冲重试 |
| `DHC_RESOURCE_ERROR` | 模板覆盖范围、临时区大小或一次性内存预算。较小的模板无法判断超出自身范围的档位是否合法 |
| `DHC_INVALID_FORMAT` | 输入截断、保留类型、无效频率和、码流或终态错误 |
| `DHC_INVALID_ARGUMENT` | 指针、重叠缓冲或精度参数非法 |
| `DHC_SIZE_LIMIT` | 原长或合并计数超过单块上限 |
| `DHC_MODEL_MISMATCH` | 计数总量或符号覆盖错误，或完整块与固定模型不同 |
| `DHC_ENCODE_ERROR` | 模型无法写成 v0 频率段，或编码器无法生成合法输出 |

## 频率表如何连接两端

每个 MULTI 块都携带自己的量化分布。v0 扩大模板精度时只追加新档，已有档位的代表频率保持不变。解码器先逐项检查档位是否在表内，再计算 `S = Σ T.level_freq[levels[i]]`。独立 MULTI 要求至少两个非零档位，S 必须是 16 到 32768 之间的二次幂。唯一的实际精度为 `B = log₂(S)`。这一步不能用档位编号直接相加。文件路径仍以文件头声明的 B 为准，并在建模时验证总和。RAW 和 RLE 不需要 B。

| 原文均为 4096 字节，按 3 比 1 分布 | 档位 | 代表频率 | 和 | 实际 B | 块长 |
| --- | --- | --- | ---: | ---: | ---: |
| [page-multi.dhc](../tests/vectors/page-multi.dhc) 去掉 34 字节文件头和索引 | 78、46 | 768、256 | 1024 | 10 | 395 |
| [multi.dhc](../tests/vectors/multi.dhc) 去掉 35 字节文件头和索引 | 318、190 | 12288、4096 | 16384 | 14 | 395 |

[格式层](../src/lib/format/dhc_frequency.c)负责档位的序列化和解析。[模型层](../src/lib/core/dhc_subchannel.c)负责档位语义和状态总量。[解码入口](../src/lib/core/dhc_decompress.c)把档位数组和码流视图分开交付。ANS 解码阶段只借用码流和建好的模型。普通入口根据每块数据决定分布。已有直方图或已知分布时，使用可选头文件 [dhc_block_model.h](../include/dhc_block_model.h)。

### 预计算与模型复用

精度模板覆盖到 `max_bits`，一个分布使用一个实际精度 `bits`。用 `_using` 可以复用模板和临时区。固定分布时可按方向分别建表。

```mermaid
flowchart TD
    H["原始直方图"] -->|dhc_frequency_normalize| F["DhcFrequency"]
    S["独立频率段"] -->|dhc_frequency_read| F
    M["完整 MULTI 块"] -->|dhc_block_read_frequency| F
    F -->|dhc_ctable_build| C["DhcCTable"]
    F -->|dhc_dtable_build| D["DhcDTable"]
    C --> X["每个并发编码调用独占临时区"]
    D --> Y["解码无需额外临时区"]
```

### 编码与回退

先检查参数和符号覆盖。模型缺少输入符号时返回 `DHC_MODEL_MISMATCH`。完整块试编码失败时可以回退到 RAW。裸载荷编码要求成品编码表和非空输入。

```mermaid
flowchart TD
    A["完整块"] -->|空输入| R["RAW"]
    A -->|非空| C{"使用预计算表？"}
    C -->|否| Q["自行统计或取外部计数，再量化"]
    Q -->|一个非零档位| L["RLE"]
    Q -->|其他情况| T["试写 MULTI 头、四条流和尾部"]
    C -->|是| T
    T -->|失败、等长或更长| R
    T -->|短于含前缀的 RAW| M["MULTI"]
    P["裸载荷与编码表"] --> U["仅写四条流和尾部"]
```

### 解码与校验

两种输入都要传准确的存储长度。完整块解压传 `dst_capacity`，裸载荷解压传精确原长 `dst_size`。解码裸载荷前，按[容器示例](../examples/block_model.c)核对模型标识和两个长度。

```mermaid
flowchart TD
    B["检查前缀和输出容量"] -->|RAW / RLE| R["按精确原长复制或填充"]
    B -->|MULTI| F["解析档位和流长尾部"]
    F -->|普通解码| T["恢复 B 并建解码表"]
    F -->|DTable| V["核对全部 256 个档位"]
    P["已核对模型和长度的裸载荷"] --> H["读尾部并复用解码表"]
    T --> D["解码四条流"]
    V --> D
    H --> D
    D --> K["检查未用位与终态"]
```

[十字节示例](BLOCK_FORMAT.zh-CN.md#十字节示例)展示了原长和频率读取成功但码流无效的情况。解码成功并通过所需的完整性校验后才能使用输出。

## 已有统计或固定分布时如何选择

| 上层已有的东西 | 推荐入口 | 每块还要做什么 |
| --- | --- | --- |
| 只有输入与输出缓冲 | `dhc_block_compress` | 统计、量化、建表、编码 |
| 共享精度模板和独立工作区 | `dhc_block_compress_using` | 同上，省去内存申请及模板初始化 |
| 这块的 256 项原始计数 | `dhc_block_compress_counted` | 验证覆盖、量化、建表、编码 |
| 一批块共用同一分布 | `dhc_block_compress_ctable` | 验证覆盖、复制频率段、编码 |
| 解码端有相同分布的表 | `dhc_block_decompress_dtable` | 解析块、核对档位、解码 |
| 容器还管理精确长度与共享模型 | `dhc_payload_compress` / `dhc_payload_decompress` | 只处理码流及流长尾部 |

### 复用上层已有的计数

```c
#include <dhc_block_model.h>

size_t encode_counted(const DhcBlockContext *ctx, void *dst, size_t cap,
                      const void *src, size_t n, const uint32_t counts[256])
{
    return dhc_block_compress_counted(ctx, dst, cap, src, n, 14, counts);
}
```

计数数组按字节值索引，未出现的项清零。已有计数就直接传入。需要独立统计时，`dhc_histogram_count(counts, src, n)` 会覆盖全部 256 项。普通压缩一次即可完成统计和编码，无须特意把计数拆成两次调用。

计数之和按 64 位累加，必须等于输入长度。所有 256 个符号都有计数时可跳过覆盖扫描。稀疏分布仍需扫描输入，防止误写 RLE 或访问无效转移。总量错误或输入含未覆盖的符号会返回 `DHC_MODEL_MISMATCH`。只要覆盖正确、总量相同，权重允许偏离实际比例。精确计数配合同样的 B 和完整的试编码容量可复现普通编码字节。空块、单符号块和当前精度容纳不了的字母表仍走普通块的 RAW / RLE 决策。

### 复用量化分布和最终码表

[完整 C 示例](../examples/block_model.c)使用一段外部分配的内存。编码端从合并计数建表，解码端从独立频率段恢复分布。两端可以分别初始化，表内没有对输入、模板或建表工作区的引用。

1. 调用 `dhc_block_context_init` 即可覆盖下面的建表和用表工作区。需要单独规划建表内存时，先用 `dhc_block_tables_init` 准备精度模板。把模板和至少 `dhc_model_scratch_size(B)` 字节的临时区填入 `DhcBlockContext`。这个查询针对实际 B。可能用多个精度时分别查询再取最大值。
2. 编码端用 `dhc_frequency_normalize(&f, ctx.tables, counts, B)` 生成 `DhcFrequency`。合并样本的总计数可以和单块长度不同，上限为 `DHC_BLOCK_MAX_SIZE`。要求至少两个非零符号，且数量不超过 `2^B`。若 B=8 且 256 个符号都出现，所有状态都会被均分，完整块会回退为 RAW。
3. 用 `dhc_block_read_frequency` 从完整块提取模型。它不解码各路码流，成功也不能保证载荷有效。RAW / RLE 时成功返回且 `f.bits == 0`，直接普通解压即可。外部已有[独立频率段](BLOCK_FORMAT.zh-CN.md#频率段和精度)时，使用 `dhc_frequency_read` 并传准确段长。`dhc_frequency_write` 写出最后一个非零档位的符号编号、k、档位码字和填充位，段长另存。容量上限为 `DHC_FREQUENCY_MAX_SIZE`。超出 v0 频率段预算时，写段返回 `DHC_ENCODE_ERROR`，编码表初始化失败。直接复制 C 结构体不能持久化模型。
4. 用 `dhc_ctable_size(B)` 和 `dhc_dtable_size(B)` 分别规划长期存储，按需要调用 `dhc_ctable_init`、`dhc_dtable_init`。若只做一种操作，只需相应的表。两次建表可串行使用同一段临时区。初始化失败返回 NULL。需要诊断时调用 `dhc_ctable_build(&ct, ...)` 或 `dhc_dtable_build(&dt, ...)`，其余参数与 `_init` 相同。它们直接返回 `DhcStatus`，仅成功时设置表指针。请在空闲存储上建表，避免覆盖仍在使用的表。保持成品表的地址固定。最后一次建表后可以回收不再使用的模板和临时区。如果后续编码仍传入 `ctx.scratch`，须保留它所在的整段分配，直到编码结束。
5. 每个并发编码调用另需 `dhc_ctable_scratch_size(B, max_input)` 字节和输出缓冲。复用编码表跳过 RLE 探测，空块仍写 RAW，其他块按 MULTI 与 RAW 的实际大小取舍。解码表使用通用多符号布局，不随单块长度或载荷重新选择。`dhc_block_decompress_dtable` 始终要求传入有效表，RAW 和 RLE 跳过档位比对。调用时无需额外的解码工作区。多个线程可以共享只读表，并分别提供可写空间。

**模型不匹配时由上层决定是否重试。** 编码遇到表外符号，或解码发现 MULTI 的 256 个档位和表不一致时，返回 `DHC_MODEL_MISMATCH`。可以重新调用普通块接口。每个 MULTI 块仍携带频率段，原有解码器可以独立读取。比较档位只能确认分布相同，不能代替完整性校验。只要分布可能变化，就应同时关注压缩大小与时间。固定表可能增加输出大小，即使每个符号都在表中。

### 容器已经管理共享模型时

只有在编码和解码两端能确认相同分布时才选用裸载荷。它省去前缀、频率段长度及频率段，保留四路码流和流长尾部。相同输入与码表下，它与 MULTI 块的对应部分逐字节相同。完整块为 RAW 或 RLE 时没有可截取的载荷。

```c
size_t p = dhc_payload_compress(ct, packed, cap, input, n,
                                ctx.scratch, ctx.scratch_size);
if (dhc_block_status(p) != DHC_OK) return dhc_block_status(p);
if (record_model_id != decoder_model_id) return DHC_MODEL_MISMATCH;
if (n > output_capacity) return DHC_OUTPUT_TOO_SMALL;
size_t m = dhc_payload_decompress(dt, output, n, packed, p);
return dhc_block_status(m);
```

- 只接受非空输入。输出可能大于原文，按 `dhc_payload_compress_bound(bits, n)` 分配，精度与编码表一致。输入为空、过长或精度越界时查询返回 0。容器决定何时改存原文，并显式记录该选择。
- `n` 是精确原长，`p` 是精确载荷长度。给解码器传入原长前，先验证它没有超过应用限制或实际缓冲容量。不要把较大的缓冲容量作为原长传入。
- 容器须保存模型标识、两种长度及格式版本，需要完整性保障时另存校验信息。给错模型或长度可能成功解出错误数据。需要独立解码或核对模型时请使用完整块。
- [可运行的用表示例](../examples/block_model.c) 同时演示两种方式。[C-Blosc2 接入示例](../examples/blosc2/) 使用完整块和容器自己的原文回退机制。

### 对应 FSE 和 Huff0 的哪些步骤

| 操作 | [FSE](../third_party/FiniteStateEntropy/lib/fse.h) | [Huff0](../third_party/FiniteStateEntropy/lib/huf.h) | DHC |
| --- | --- | --- | --- |
| 从计数得到分布 | `FSE_normalizeCount` | `HUF_buildCTable` 直接从计数构表 | `dhc_frequency_normalize` 使用精度模板 |
| 保存与恢复 | `FSE_writeNCount` / `FSE_readNCount` | `HUF_writeCTable` / `HUF_readDTableX1` 等 | `dhc_frequency_write` / `dhc_frequency_read` |
| 最终表 | `FSE_buildCTable` / `FSE_buildDTable` | 编码表和按布局选择的解码表 | `dhc_ctable_init` / `dhc_dtable_init` |
| 用表处理 | `FSE_compress_usingCTable` / `FSE_decompress_usingDTable` | `HUF_compress4X_usingCTable` / `HUF_decompress4X_usingDTable` | `dhc_block_compress_ctable` / `dhc_block_decompress_dtable` |

对应 FSE 用表压缩省略频率头的场景，可以选用 `dhc_payload_*`。完整块编解码入口保留 v0 块前缀。迁移时保留各自的块边界、返回值约定和格式标识。

## 从其他编解码器迁移

[切换示例](../benchmarks/switch_codec.c)用同一种 C 函数指针签名调用 DHC、FSE 和 Huff0。它针对非空且不超过 128 KiB 的记录，容器同时知道原长和存储长度。DHC 的两个普通入口也可以在只知道输出容量时工作。既有存量数据仍用原来的解码器读取。

```sh
cmake -S . -B build -DDHC_BUILD_EXAMPLES=ON -DDHC_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release -R api.block --output-on-failure
cmake -S benchmarks -B build-switch
cmake --build build-switch --config Release --target switch_codec
```

运行生成的 `switch_codec`。FSE 和 Huff0 只链接到这个对照程序，DHC 库本身不依赖它们。解码器回归和持续模糊测试的用法见[测试说明](../tests/fuzz/README.md)。
