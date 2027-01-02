<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# DHC C API

[Public header](../include/dhc.h) · [Build and link](INSTALL.md) · [Examples](EXAMPLES.md)

Link `dhc::dhc` from C or C++. Include `<dhc.h>` for file operations or [`<dhc_block.h>`](../include/dhc_block.h) for independent in-memory blocks. All calls are synchronous.

## Independent blocks

[Model preparation](#model-preparation) · [Encoding](#encoding-and-fallback) · [Decoding](#decoding-and-validation) · [中文](BLOCK_API.zh-CN.md)

The experimental [block example](../examples/block_roundtrip.c) encodes and restores one byte buffer. Use `dhc_block_compress_bound(n)` for output allocation. Zero indicates an unsupported input size. `dhc_block_compress(dst, cap, src, n)` takes the original length. Pass the exact compressed length to `dhc_block_decompress(dst, cap, src, compressed_size)`. In both calls `cap` is the writable capacity and the result is a byte count or an encoded error. Check `dhc_block_status(result) == DHC_OK` before using the length. A decoded length of zero is valid. On error discard the destination. `DHC_OUTPUT_TOO_SMALL` means the caller should provide more destination space.

Store the exact compressed length and identify the codec and format in the container. See the [v0 block layout and worked examples](BLOCK_FORMAT.md). The block contains its type and decoded size. MULTI carries enough frequency information to derive the precision. Each block is independent. For untrusted inputs, bound the output and verify integrity separately. `dhc_block_content_size` reads an untrusted size hint. The file-level ratio and CRC checks apply to archives only.

The one-shot API allocates temporary storage as needed. For repeated calls allocate `dhc_block_context_size(max_bits, max_input)` bytes once, then call `dhc_block_context_init(&ctx, storage, bytes, max_bits, max_input)`. Keep the storage at a fixed address. Use the two `_using` functions with that context. The size covers all precisions from 4 through `max_bits`. The context uses `max_input` for sizing encoder scratch and stores no length limit. For decoding only, pass zero. Enforce application limits on each call. Short output buffers produce the same bytes when the result fits and can require a slower encoding path.

For custom layouts, initialize read-only templates with `dhc_block_tables_init` and supply the scratch address and size separately. Each simultaneous call needs distinct scratch. See [workspace sizing, lifecycle and integration (中文)](BLOCK_API.zh-CN.md) and the [DHC, FSE and Huff0 comparison](../benchmarks/switch_codec.c).

### External histograms and prepared tables

The optional [model API](../include/dhc_block_model.h) accepts an existing array of 256 byte counts via `dhc_block_compress_counted`. It checks the total and symbol coverage. Exact per-symbol counts reproduce the adaptive encoder at the same precision and full bound. Use `dhc_frequency_normalize`, `dhc_frequency_write` and `dhc_frequency_read` for standalone quantized distributions. Store the exact frequency segment length separately. Use `dhc_block_read_frequency` to extract a model from a complete block. It returns zero precision for RAW and RLE. For MULTI it parses the model and stream sizes without decoding the streams.

For a stable distribution, the [prepared table example](../examples/block_model.c) builds read-only encoder and decoder tables. After the last build, you can release the precision templates and build scratch if they have no other users. Encoding still needs per-call scratch. If you pass `ctx.scratch`, keep its backing allocation alive through the last encode. Decoding needs no additional workspace. A missing symbol or another MULTI distribution returns `DHC_MODEL_MISMATCH`. The prepared block decoder requires a valid table even for RAW and RLE, which skip the model comparison. Each encoded block stays self-contained. Reuse may increase compressed size when the distribution changes. See the [lifetime and migration guide (中文)](BLOCK_API.zh-CN.md).

For diagnostic errors use `dhc_ctable_build` and `dhc_dtable_build`. They return a status and publish the table pointer only on success. The pointer-returning `_init` variants are still available.

Build tables before sharing them with other threads. Keep the table storage fixed and read-only until all users have finished. Each encoder needs its own scratch and each operation needs a separate destination. Copying a `DhcBlockContext` copies the scratch pointer. The [concurrent C++ example](../tests/consumer/parallel.cpp) releases the build context before sharing both tables across four workers.

### Shared-model payloads

Containers that already identify a common distribution can opt into `dhc_payload_compress` and `dhc_payload_decompress`. These operate on nonempty inputs and store only the four streams and their size trailer. Use `dhc_payload_compress_bound(bits, n)` because there is no RAW fallback. Pass the exact original size as the decoder's destination size after checking it fits. Store both exact lengths, the model identity and any required integrity check. A wrong model can decode silently. The [C-Blosc2 example](../examples/blosc2/) shows a separate container integration using complete blocks.

### Model preparation

Precision templates cover all supported values through `max_bits`. A distribution selects one precision `bits`. Reuse the templates and scratch with `_using` or build one table per direction to reuse a fixed distribution.

```mermaid
flowchart TD
    H["Histogram"] -->|dhc_frequency_normalize| F["DhcFrequency"]
    S["Frequency segment"] -->|dhc_frequency_read| F
    M["Complete MULTI block"] -->|dhc_block_read_frequency| F
    F -->|dhc_ctable_build| C["DhcCTable"]
    F -->|dhc_dtable_build| D["DhcDTable"]
    C --> X["One scratch buffer per call"]
    D --> Y["No extra decode scratch"]
```

### Encoding and fallback

Check parameters and symbol coverage first. A missing symbol gives `DHC_MODEL_MISMATCH`. A full block may fall back to RAW if trial encoding fails. Payload encoding requires a prepared table and nonempty input.

```mermaid
flowchart TD
    A["Complete block"] -->|Empty| R["RAW"]
    A -->|Nonempty| C{"Prepared table?"}
    C -->|No| Q["Count or use supplied counts, then quantize"]
    Q -->|One active symbol| L["RLE"]
    Q -->|Otherwise| T["Try MULTI with header, four streams and trailer"]
    C -->|Yes| T
    T -->|Failed or at least as large as RAW| R
    T -->|Smaller than RAW including prefix| M["MULTI"]
    P["Payload with CTable"] --> U["Four streams and trailer only"]
```

### Decoding and validation

Supply the exact stored length for both inputs. Complete blocks take `dst_capacity`. Payloads take the exact original length `dst_size`. Check the model ID and both lengths before decoding a payload, as in the [container example](../examples/block_model.c).

```mermaid
flowchart TD
    B["Check prefix and output capacity"] -->|RAW / RLE| R["Copy or fill the exact original length"]
    B -->|MULTI| F["Parse levels and stream sizes"]
    F -->|Adaptive| T["Recover B and build a table"]
    F -->|DTable| V["Match all 256 levels"]
    P["Payload with verified model and lengths"] --> H["Read trailer and use DTable"]
    T --> D["Decode four streams"]
    V --> D
    H --> D
    D --> K["Check unused bits and terminal states"]
```

The [ten-byte example](BLOCK_FORMAT.md#ten-byte-example) shows how a valid size and frequency segment can accompany an invalid stream. Only use the output after a successful decode and any required integrity check.

## File operations

```c
DhcStatus dhc_compress_file(const char *input_path, const char *output_path,
                            DhcStats *stats);
DhcStatus dhc_decompress_file(const char *input_path, const char *output_path,
                              DhcStats *stats);
const char *dhc_error_string(DhcStatus status);
```

- Both paths must be nonempty NUL-terminated strings valid for the duration of the call. They follow the C runtime's narrow-string conventions. Use different regular files. Both operations require a seekable input. Compression accepts empty files.
- A private temporary file is created under the destination directory. On success it replaces the destination after closing both streams. On POSIX the new file has mode 0600 or stricter. On Windows with ACL support, only the current user is explicitly granted access. Existing sharing permissions and file identity are not preserved. Failure leaves an existing destination intact. The library attempts to clean up temporary files. This is not a crash-durability guarantee.
- Use a trusted output directory. Coordinate writes to the same path. Calls using distinct files have separate codec state. Each nonempty operation allocates its own workspace and, for multiple blocks, a separate index. A single block uses synchronous I/O, as do 4 KiB pages and archives with an average decoded block size below 4 KiB.
- Compression writes v0 with CRC32C. Decompression checks output length and verifies CRC32C when the file declares it. An absent CRC field gives no checksum guarantee. Limit output storage and memory when processing external data.
- `stats` can be `NULL`. Any supplied structure belongs to the caller. Fields are zeroed on failure. Use distinct structures if both directions' statistics are needed. No library object needs to be freed.
- `dhc_error_string` returns a static English message. It also accepts unknown status values and returns `"Unknown DHC status"`.

| `DhcStats` field | Meaning |
| --- | --- |
| `input_bytes`, `output_bytes` | Bytes read and produced in this direction, including the consumed or generated file header |
| `block_count` | Block count, zero for an empty file |
| `precision_bits`, `block_log2` | File parameters B and log₂ of the maximum uncompressed block length |
| `codec_seconds` | Sum of elapsed seconds inside block processing, excluding I/O and CRC computation |

## Status codes

For block and model calls returning byte counts, decode the result with `dhc_block_status` first. A zero decoded length is valid. Allocation queries return zero for unsupported parameters. The path and destination rules below apply to file operations.

For in-memory calls, `DHC_OK` means the operation succeeded, `DHC_INVALID_ARGUMENT` covers invalid pointers, overlapping buffers or invalid precision, and `DHC_SIZE_LIMIT` includes a block or count total above `DHC_BLOCK_MAX_SIZE`.

| Return | Interpretation |
| --- | --- |
| `DHC_OK` | The destination has been committed |
| `DHC_INVALID_ARGUMENT` | A path pointer is NULL, a path is empty, or the paths name the same file |
| `DHC_IO_ERROR` | The input cannot be opened, the destination is unavailable, or a file operation failed |
| `DHC_RESOURCE_ERROR` | Insufficient workspace, memory or worker resources |
| `DHC_INVALID_FORMAT` | Invalid, truncated or unsupported input |
| `DHC_CHECKSUM_MISMATCH` | Computed CRC32C differs from the stored one |
| `DHC_SIZE_LIMIT` | The input exceeds the writer limit (32 GiB for 4 KiB pages, 1 TiB otherwise) or decoding exceeds a local output, block count or expansion limit |
| `DHC_ENCODE_ERROR` | A valid block, frequency segment or file header could not be generated |
| `DHC_OUTPUT_TOO_SMALL` | Increase the destination capacity for block I/O, a frequency segment or payload encoding |
| `DHC_MODEL_MISMATCH` | Check the count total, symbol coverage or the MULTI distribution against the prepared table |

An input path of `NULL` or `""` returns `DHC_INVALID_ARGUMENT`. A nonempty input path naming a nonexistent file returns `DHC_IO_ERROR`. Compare the named constants rather than parsing messages.

## Decoder limits

The [local budgets](../src/lib/common/dhc_resource_limits.h) are build settings. The decoder validates the metadata first. Before allocating the index or writing output it checks the declared original size, block count and optional expansion factor. Equality is allowed. A refusal returns `DHC_SIZE_LIMIT` and preserves the destination. An inconsistent header returns `DHC_INVALID_FORMAT`.

By default the decoder accepts up to 1 TiB of output and 8,388,608 blocks per file. Set `DHC_DECODE_MAX_OUTPUT_MIB` and `DHC_DECODE_MAX_BLOCKS` independently. For example, a 256 MiB output limit and 65,536 blocks allow 256 MiB of full 4 KiB pages. Smaller blocks can reach the block limit sooner.

Set `DHC_DECODE_MAX_RATIO` to a positive integer to require `output bytes ≤ ratio × archive bytes`, including the header and index in the archive size. Zero disables this check by default so long runs of identical bytes remain decodable. Even the local encoder can produce files above a configured ratio. These limits also apply to the decode step of CLI round trips.

## Memory

The library allocates one arena per nonempty operation. It holds the level cache, one or two pairs of I/O buffers and temporary codec storage. Each buffer includes up to 63 bytes for alignment. The encoder checks the worst-case size of each of its four streams, including the final state, stop bit and full-word writes. When two streams fit in the payload buffer, the first stays in place and the second moves next to it after encoding. The others reuse the temporary model storage. Decompression reserves the larger of the tree and table work areas.

With 4 KiB pages and B = 10, the encoder uses synchronous I/O and requests 28,250 arena bytes for a full page, including one pair of buffers. The tree-builder portion of that request is now bounded by 5,407 bytes. Multiple pages add four bytes each for the in-memory index. The packed index uses 13 bits per page on disk. The template pool scales with the precision. The sum of symbol frequencies bounds the number of subchannels, including the dominant split. See the [capacity derivation and measurements](OPTIMIZATION.zh-CN.md).

With 128 KiB blocks and B = 14, the tested double-buffered encoder requests 699,820 arena bytes. The tree-builder portion is bounded by 9,783 bytes. Decoding the same writer's archives needs less than 675 KiB for the arena. Single-block calls use smaller allocations based on actual lengths. Empty files need no arena. For multiple blocks add four bytes per block for the index, up to 32 MiB at the default block count limit. Index bit packing uses a fixed 4 KiB stack buffer in batches of 1,024 entries.

The [capacity calculation](../src/lib/core/dhc_workspace.h) deducts the index, cache, scratch and one input/output pair from the budget before enabling a second pair. If only one pair fits, the codec switches to synchronous I/O. For variable-size archives with multiple blocks, the decoder can reduce its synchronous output buffer further and check each actual block length against the remaining budget. A block exceeding this buffer returns `DHC_RESOURCE_ERROR`. The default ceiling is 1,569 MiB per call, derived from the maximum v0 block (512 MiB), twice that size for compressed input, the default 32 MiB index allowance and 1 MiB for tables, headers and alignment. Increasing the block count limit leaves the memory budget unchanged. The library requests only the computed working size. The decoder uses the archive's parameters independently of the encoder build.

Set `-DDHC_MEMORY_LIMIT_MIB=1` for a 1 MiB budget on default blocks. For a 64 MiB block at B = 14, the encoder needs about 184.06 MiB with one buffer pair or 312.06 MiB with two, plus the index. A 185 MiB budget permits synchronous encoding of these blocks. The budget excludes paths, stdio, thread stacks and allocator overhead. Choose a limit for the expected input and concurrency. The optional `DHC_PROB_MAX_MIB` separately restricts the CLI's synthetic input size. See [large-block tests](../tests/check_large_blocks.py).

## Versions

```c
const char *dhc_version_string(void);
unsigned dhc_version_number(void);
```

The linked library provides a static version string and a number computed as `10000 × major + 100 × minor + patch`. The header defines `DHC_VERSION_MAJOR`, `DHC_VERSION_MINOR`, `DHC_VERSION_PATCH` and `DHC_VERSION_NUMBER`. For 0.0.0 the numeric value is 0. The independent constant `DHC_FORMAT_VERSION` is 0. The reader rejects unknown format numbers before processing the block index. Default parameters are `DHC_DEFAULT_B = 14` and `DHC_DEFAULT_BLOCK_LOG2 = 17`.

[Compatibility vectors](../tests/vectors/README.md) cover valid and damaged archives. Two MULTI cases pin the encoded bytes at both B = 10 and B = 14.
