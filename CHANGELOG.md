# DHC changelog

## Unreleased

DHC is in beta. Library version `0.0.0` is a development placeholder. Archive format v0 has its own identifier. Keep your original files and the corresponding decoder.

- Compress and restore files with CRC32C, resource limits and destination replacement after successful processing. The CLI reports the linked library and archive versions with `dhc --version`.
- Encode independent memory blocks with one-shot or caller-owned workspaces. Applications may supply byte histograms, serialize frequencies and share prepared tables. Unframed payloads require the original model, both lengths and an external integrity check.
- Read v0 archives with 32-bit and 64-bit implementations on little-endian and big-endian hosts. The default writer uses 128 KiB blocks. A 4 KiB page build is available.
- Consume `dhc::dhc` from an installed package or source tree. [SDK examples](docs/SDK.md) cover file, block and shared-model integration.
- Reject reserved block types, invalid empty blocks and inconsistent encoder model inputs. See the [v0 specification](docs/BLOCK_FORMAT.md) and [compatibility fixtures](tests/vectors/README.md).

### 中文摘要

当前为开发中版本。文件接口支持 CRC32C 和资源限制，块接口支持调用方工作区、外部直方图及预计算表复用。v0 文件可跨大小端及 32 位、64 位平台读取。默认块长为 128 KiB，可构建 4 KiB 页版。新版会拒绝保留块类型、非法空块和不一致的编码模型参数。请保留原始数据和配套解码器。
