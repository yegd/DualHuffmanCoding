<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# Build, install and integrate DHC

[Home](../README.md) · [中文首页](../README.zh-CN.md) · [API](API.md) · [Examples](EXAMPLES.md)

DHC builds a static library and, by default, a command line tool. The portable build requires C11, CMake 3.16 or later, 8-bit bytes and a 32-bit or 64-bit address space. Both little-endian and big-endian hosts use the same [v0 format](FORMAT.md). The file API uses 64-bit offsets. The commands below use Ninja. On Windows use a Visual Studio developer shell or a MinGW-w64 UCRT toolchain.

The [CI workflow](../.github/workflows/ci.yml) includes MSVC Win32 and x64, MinGW-w64, native Linux GCC and Clang, plus Linux tests under QEMU for big-endian s390x, AArch64 and 32-bit ARM with strict alignment. The optional BMI2 and GCC x86 optimizations require x86-64. The standalone comparison suite in `benchmarks/` requires a 64-bit build.

On 32-bit systems each contiguous workspace and index must fit in `PTRDIFF_MAX` bytes. The file pipeline falls back to one buffer pair if two would exceed the budget or the addressable object size. Large allocations can still fail due to available memory or fragmentation. For reusable blocks, query workspace sizes on the target and rebuild prepared tables from the serialized frequency data. The in-memory objects contain pointers.

## Build and test

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DDHC_BUILD_EXAMPLES=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

For CMake 3.16–3.19, run `ctest --output-on-failure` from inside `build`. Multi-configuration generators use `cmake --build build --config Release` and `ctest --test-dir build -C Release`. Substitute the appropriate binary directory below.

The build helpers `.\scripts\build_main.bat` and `bash scripts/build.sh` honor `BUILD_DIR` and `CONFIG`. Use a new build directory when changing generators. The C library has no Python, Doxygen or external compression library requirement. Its only bundled third-party header is [mem.h](../third_party/zstd/mem.h), used internally for unaligned access and byte order conversion. Applications need only the public DHC headers and library. The separate comparison project uses the FSE sources in `third_party/FiniteStateEntropy`.

| CMake option | Standalone default | Purpose |
| --- | --- | --- |
| `DHC_BUILD_CLI` | ON | Build target `dhc_cli` with output name `dhc` |
| `DHC_BUILD_TESTS` | ON | Register CTest tests, including format vectors |
| `DHC_BUILD_EXAMPLES` | OFF | Build the [file, block and shared-model examples](EXAMPLES.md) |
| `DHC_ENABLE_MSVC_BMI2` | OFF | Build the optional four-stream decoder with MSVC x64 and MASM. CPUs without BMI2 use the C loop. |
| `DHC_ENABLE_X86_OPT` | OFF | Target the local x86-64 CPU with GCC 13+, BMI2 and AVX2. Use AVX2 to pack four streams, build subchannels and pair tree nodes on short pages. Enable AVX-512 table merging when available at compile time. |
| `DHC_ENABLE_PROFILING` | OFF | Record and print detailed timing for individual codec phases in benchmarks |
| `DHC_DEFAULT_BLOCK_LOG2` | 17 | Use 12 for independent 4 KiB pages (B = 10) or 17 through 29 for larger blocks (B = 14). Use 26 for 64 MiB. The decoder reads the exponent from each archive. |
| `DHC_DECODE_MAX_OUTPUT_MIB` | 1048576 | Maximum decompressed size per file in MiB (default 1 TiB) |
| `DHC_DECODE_MAX_BLOCKS` | 8388608 | Maximum blocks per decoded file |
| `DHC_DECODE_MAX_RATIO` | 0 | Maximum integer expansion factor for the entire archive. Zero disables this check. |
| `DHC_MEMORY_LIMIT_MIB` | Automatic | [Per-call budget](API.md#memory) for tables, scratch, I/O buffers and index |
| `DHC_PROB_MAX_MIB` | Writer limit | Synthetic benchmark cap in MiB. The effective limit is at most 32,768 for pages and 1,048,576 otherwise. |

The `DhcStats.codec_seconds` field remains available with phase profiling disabled. Set `-DDHC_BUILD_CLI=OFF -DDHC_BUILD_TESTS=OFF` for a library-only build. `Threads::Threads` and the platform math library are handled by CMake.

The [decoder limits](API.md#decoder-limits) are private to the library build. Changing them leaves the encoder and the v0 layout unchanged. A restrictive decoder can reject an archive created by the same build.

MSVC x64 uses the optimized C loop by default. To add the BMI2 assembly loop, configure from an x64 Visual Studio developer shell. The library checks CPU support at runtime. The option leaves the encoder and file format unchanged. It does not require a global `/arch:AVX2` flag. Such a flag can make other code in the binary require AVX2.

```sh
cmake -S . -B build-msvc -G Ninja -DCMAKE_BUILD_TYPE=Release -DDHC_ENABLE_MSVC_BMI2=ON
cmake --build build-msvc --parallel
ctest --test-dir build-msvc --output-on-failure
```

For independent 4 KiB pages, configure a separate build. Each page has its own model. The archive keeps one file header, a packed index of 13-bit block sizes and a file-wide CRC32C. The default writer accepts up to 8,388,608 pages (32 GiB of input).

```sh
cmake -S . -B build4k -G Ninja -DCMAKE_BUILD_TYPE=Release -DDHC_DEFAULT_BLOCK_LOG2=12
cmake --build build4k --parallel
ctest --test-dir build4k --output-on-failure
build4k/dhc prob80 16
```

To test a real 64 MiB block, use a separate build directory. The last command exercises one block. The optional Python 3.9+ test also verifies both directions of cross-build decoding, boundary lengths, and the long stream-size trailer.

```sh
cmake -S . -B build64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DDHC_DEFAULT_BLOCK_LOG2=26
cmake --build build64 --parallel
build64/dhc prob80 64

# Optional cross-build test
python3 tests/check_large_blocks.py build/dhc build64/dhc
```

On Windows pass the two executable paths with their `.exe` extensions. The CMake target and installed header propagate the selected value. When compiling directly, define the macro consistently across all translation units and rebuild the library.

## Install and consume

A stand-alone installation includes all three public C headers, a static library, the CMake package, licenses and optional executable. With `DHC_BUILD_EXAMPLES=ON` the three example sources and their CMake project are installed under the documentation directory. See the [SDK quick start](SDK.md) for the layout of [verified packages](RELEASING.md). Use a prefix writable by the current account.

When redistributing a static library, CLI or application linked with DHC, include the MIT license, [third-party notices](../THIRD_PARTY_NOTICES.md) and applicable license texts. The default stand-alone install places them under `share/doc/dhc`. With `add_subdirectory`, package these materials yourself. For MinGW builds, `third_party/mingw/COPYING.winpthreads` also contains the CRT notices. Check the runtime components of your toolchain, including any DLLs you ship.

**Windows PowerShell**

```powershell
$prefix = Join-Path $env:LOCALAPPDATA "DHC-SDK"
cmake --install build --config Release --prefix "$prefix"
cmake -S tests/consumer -B build/consumer -G Ninja "-DDHC_TEST_PREFIX=$prefix" -DCMAKE_BUILD_TYPE=Release
cmake --build build/consumer --parallel
ctest --test-dir build/consumer --output-on-failure
```

Some MinGW linkers cannot open libraries whose absolute paths contain non-ASCII characters. If the linker fails to locate an existing `libdhc.a`, use an ASCII-only install prefix or the source integration below. A locally built MinGW executable may need the matching thread runtime DLL. To build a standalone MinGW CLI with the thread runtime linked statically, configure with `-DCMAKE_EXE_LINKER_FLAGS=-static`.

**POSIX shell**

```sh
prefix="$PWD/build/sdk"
cmake --install build --prefix "$prefix"
cmake -S tests/consumer -B build/consumer -G Ninja -DDHC_TEST_PREFIX="$prefix" -DCMAKE_BUILD_TYPE=Release
cmake --build build/consumer --parallel
ctest --test-dir build/consumer --output-on-failure
```

The consumer test needs C and C++ compilers. Your application can use C alone.

```cmake
cmake_minimum_required(VERSION 3.16)
project(my_app LANGUAGES C)
find_package(dhc CONFIG REQUIRED)
add_executable(my_app main.c)
target_link_libraries(my_app PRIVATE dhc::dhc)
```

Supply `CMAKE_PREFIX_PATH` when configuring your application. The test-only `DHC_TEST_PREFIX` restricts package discovery to the installation under test. CMake's version search accepts newer patches in the same major/minor line. During beta, pin the exact version you tested with `find_package(dhc ${tested_version} EXACT CONFIG REQUIRED)` and keep its decoder with your archives.

## Use a source checkout

Put the source tree in `vendor/dhc`. Replace the `find_package` line with `add_subdirectory(vendor/dhc)`. The same target exports the include path. CLI, tests and installation rules are disabled by default when incorporated as a subproject. A parent project may turn on tests by enabling CTest at the top level and setting `DHC_BUILD_TESTS=ON`.

## Public header reference

With Doxygen installed, run `.\scripts\build_docs.ps1` on Windows. It stages the input in a temporary directory for Doxygen builds with limited Unicode support. On POSIX, create `build` and run `doxygen docs/Doxyfile`. Open `build/docs/html/files.html` for the file, block and model API references. The documentation build treats missing parameter and return descriptions as errors.
