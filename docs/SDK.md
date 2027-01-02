# DHC SDK

See `BUILD.txt` in the SDK root for the source commit, library version and compiler. This beta uses archive format v0. Keep the matching decoder and retain original data. The library and archive versions evolve independently.

## Try the command line

From the unpacked SDK directory, run `bin/dhc --version` and `bin/dhc selftest`. On Windows use `.\bin\dhc.exe`. Compression and decompression replace the destination on success. Use three distinct filenames.

```sh
bin/dhc compress README.md sample.dhc
bin/dhc decompress sample.dhc restored.md
cmake -E compare_files README.md restored.md
```

## Link the static library

Use a compatible target architecture and C runtime. The Windows x64 package uses MSVC Release and the dynamic runtime. On Linux, use a compatible system and compiler or rebuild from the source archive.

```cmake
find_package(dhc CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE dhc::dhc)
```

Set `CMAKE_PREFIX_PATH` to the unpacked SDK directory. The following commands build all three C examples from the SDK root with CMake 3.20 or newer.

```sh
cmake -S share/doc/dhc/examples -B build -DCMAKE_PREFIX_PATH="$PWD" -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Use `dhc.h` for files, `dhc_block.h` for independent buffers and `dhc_block_model.h` for reusable tables. Each concurrent encoder needs separate scratch space. Validate sizes and protect the integrity of blocks in your container. File CRC32C detects accidental corruption. Limit disk, memory and CPU use when handling untrusted inputs. The default file output cap is 1 TiB. Rebuild from source for tighter limits.

When distributing the CLI, library or an application linked with DHC, carry over `LICENSE`, `THIRD_PARTY_NOTICES.md` and the applicable texts in `third_party/` from `share/doc/dhc`. DHC code uses MIT and includes BSD-licensed components. Check the runtime libraries you ship. The matching source archive includes the format, API and security guides.

## 中文说明

在 SDK 根目录查看 `BUILD.txt`，核对提交、版本和工具链。用 `bin/dhc selftest` 自检，Windows 下运行 `.\bin\dhc.exe selftest`。上面的三条 CMake 命令可在 Bash 或 PowerShell 中编译并测试文件、内存块和预计算模型示例。接入工程时将 `CMAKE_PREFIX_PATH` 指向 SDK 根目录，链接 `dhc::dhc`。

当前为 Beta，归档格式是 v0。请保留原件及配套解码器，压缩、解压成功都会替换目标文件。处理外部输入时限制输出空间、内存和运行时间。默认单文件解压上限为 1 TiB，需要更小的上限时请用配套源码重新构建。

DHC 自有代码采用 MIT 许可，包含 BSD 许可的组件。分发 CLI、静态库或链接 DHC 的应用时，请随附 `share/doc/dhc` 下的 `LICENSE`、`THIRD_PARTY_NOTICES.md` 及 `third_party/` 中适用的许可文本，并核对随附运行库的许可。
