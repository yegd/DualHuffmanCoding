<!-- SPDX-License-Identifier: MIT -->

# 独立内存块的 C 接口

[头文件](../include/dhc_block.h) · [一次性往返](../examples/block_roundtrip.c) · [三种编码器的容器示例](../benchmarks/switch_codec.c) · [块格式](FORMAT.md) · [回归测试](../tests/test_block.c)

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

- 用 `dhc_block_compress_bound(len)` 申请压缩缓冲。超出单块 512 MiB 的原文上限时返回 0。上界包含试编码空间，当前为 `len + 277`。只保存实际写出的 `n` 字节。容量较小可能触发 RAW 回退或空间不足，即使最终压缩结果本身装得下。
- 解压传入准确的压缩长度和可写容量。原长未知时，先调用 `dhc_block_content_size(packed, n)`。先检查状态，再检查应用允许的最大长度。这个函数只做初步检查，不能验证 MULTI 内容。
- 先调用 `dhc_block_status`，再把结果用作字节数。用 `dhc_error_string(rc)` 获取可读说明。空输入编码为一个字节的空 RAW，解压成功返回 0。禁止用 `n == 1` 判断 RLE。
- 输入和输出须分离。仅当对应长度或容量为零时可以传空指针。失败时丢弃目标缓冲中的内容，可以直接重试。
- 单块没有校验和、版本标识或压缩长度字段。容器应标明编码方式与格式版本，提供块边界，根据需要另存校验和。文件层的总量与倍率限制不适用于独立块。

## 连续处理许多块

一次性入口由库准备并释放所需存储。批量调用时把以下初始化放在循环外。这个例子在一段外部分配的内存里放入模板和可复用工作区。若上层已有 arena，同样可以从中取出这两段。

```c
#include <dhc_block.h>
#include <stdlib.h>

/* 单线程顺序复用，调用方最后 free 返回的原地址。 */
void *setup(DhcBlockContext *ctx, unsigned bits, size_t max_input)
{
    size_t t = dhc_block_tables_size(bits);
    size_t e = dhc_block_encode_scratch_size(bits, max_input);
    size_t d = dhc_block_decode_scratch_size(bits);
    if (!ctx || !t || !e || !d) return NULL;
    size_t s = e > d ? e : d;
    unsigned char *base = malloc(t + s);
    if (!base) return NULL;
    ctx->tables = dhc_block_tables_init(base, t, bits);
    if (!ctx->tables) { free(base); return NULL; }
    ctx->scratch = base + t;
    ctx->scratch_size = s;
    return base;
}
```

在循环里把一次性入口换成下面两行。两次调用之间仍须检查 `n` 的状态，随后再检查 `m`。

```c
size_t n = dhc_block_compress_using(&ctx, packed, cap, input, len, bits);
if (dhc_block_status(n) != DHC_OK) return dhc_block_status(n);
size_t m = dhc_block_decompress_using(&ctx, output, out_cap, packed, n);
```

`bits` 取 4 到 15。模板初始化参数是最大精度，压缩参数是本块实际精度。一次性压缩使用库的 `DHC_DEFAULT_B`。解压自动恢复精度。需要接收任意精度时用 15 查询模板和解码临时区。若编码精度变化，请对所有计划使用的精度分别查询编码空间并取最大值。

模板初始化后地址固定，可以跨线程只读共享。每个并发调用需要独立的可写临时区，输入、输出、模板和临时区相互分离。容量以字节计，已含对齐余量。上下文只借用这些地址，复制上下文仍然指向同一段临时区。两种 `_using` 调用都不向堆申请空间，也不保留上一个块的模型。串行往返所需存储为 `T + max(E,D)`，并行编解码为 `T + E + D`，输入输出另计。

| 状态 | 调用方应检查的内容 |
| --- | --- |
| `DHC_OUTPUT_TOO_SMALL` | 压缩是否留够试编码空间，解压时原长是否超出目标容量 |
| `DHC_RESOURCE_ERROR` | 模板覆盖范围、临时区大小或一次性内存预算。较小的模板无法判断超出自身范围的档位是否合法 |
| `DHC_INVALID_FORMAT` | 输入截断、保留类型、无效频率和、码流或终态错误 |
| `DHC_INVALID_ARGUMENT` | 指针、重叠缓冲或精度参数非法 |
| `DHC_SIZE_LIMIT` | 原长超过单块上限 |

## 频率表如何连接两端

```text
只读模板 T(max_B) ─── 档位 → 代表频率、子信道模板和排序键
                              ↓
编码   原文 → 直方图 → 量化档位 → 构树 → 编码表 → 四路码流
                         │                         │
MULTI 块     前缀 | 频率段长度 | 频率段 | 四路码流 | 流长尾部
                               │          │
解码               解析出量化档位          码流视图
                         ↓                 ↓
                    恢复 B → 构树 → 解码表 → 原文
```

每个 MULTI 块都携带自己的量化分布。v0 扩大模板精度时只追加新档，已有档位的代表频率保持不变。解码器先逐项检查档位是否在表内，再计算 `S = Σ T.level_freq[levels[i]]`。S 必须是 16 到 32768 之间的二次幂。唯一的实际精度为 `B = log₂(S)`。这一步不能用档位编号直接相加。文件路径仍以文件头声明的 B 为准，并在建模时验证总和。RAW 和 RLE 不需要 B。

| 原文均为 4096 字节，按 3 比 1 分布 | 档位 | 代表频率 | 和 | 实际 B | 块长 |
| --- | --- | --- | ---: | ---: | ---: |
| [page-multi.dhc](../tests/vectors/page-multi.dhc) 去掉 34 字节文件头和索引 | 78、46 | 768、256 | 1024 | 10 | 395 |
| [multi.dhc](../tests/vectors/multi.dhc) 去掉 35 字节文件头和索引 | 318、190 | 12288、4096 | 16384 | 14 | 395 |

[格式层](../src/lib/format/dhc_frequency.c)负责档位的序列化和解析。[模型层](../src/lib/core/dhc_subchannel.c)负责档位语义和状态总量。[解码入口](../src/lib/core/dhc_decompress.c)把档位数组和码流视图分开交付。ANS 解码阶段只借用码流和建好的模型。当前接口未开放外部频率注入或跨块复用最终码表。

## 从其他编解码器迁移

[切换示例](../benchmarks/switch_codec.c)用同一种 C 函数指针签名调用 DHC、FSE 和 Huff0。它针对非空且不超过 128 KiB 的记录，容器同时知道原长和存储长度。DHC 的两个普通入口也可以在只知道输出容量时工作。既有存量数据仍用原来的解码器读取。

```sh
cmake -S . -B build -DDHC_BUILD_EXAMPLES=ON -DDHC_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release -R api.block --output-on-failure
cmake -S benchmarks -B build-switch
cmake --build build-switch --config Release --target switch_codec
```

运行生成的 `switch_codec`。FSE 和 Huff0 只链接到这个对照程序，DHC 库本身不依赖它们。
