<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# Third-party notices · 第三方代码与许可

DHC's own code and documentation use the [MIT license](LICENSE). DHC selects the BSD option wherever the bundled Zstandard and FiniteStateEntropy (FSE) code offers a choice. Preserve upstream notices in source distributions. For binaries, including applications statically linked with DHC, ship the MIT text, these notices, the [Zstandard BSD-3-Clause text](third_party/zstd/LICENSE) and the [FSE BSD-2-Clause text](third_party/zstd/LICENSE.FSE), including the disclaimers. Check the runtime notices below. Respect the restrictions on endorsement.

DHC 自有代码与文档采用 [MIT 许可](LICENSE)。随附的 Zstandard 和 FSE 代码允许选择授权时，DHC 选择 BSD。分发源码时请保留上游声明。分发二进制文件（含静态链接 DHC 的应用）时请随附 MIT 全文、本声明、[Zstandard BSD 三条款](third_party/zstd/LICENSE)及 [FSE BSD 两条款](third_party/zstd/LICENSE.FSE)，包括免责声明。请同时核对下方运行库条款，并遵守禁止未经许可使用相关名称背书的规定。

## Library and CLI · 核心库与命令行

The three headers under `third_party/zstd/` are internal. No additional Zstandard or FSE library is required. The original import revisions were not recorded. The following pinned revisions are comparison baselines verified against the bundled files.

这三个内部头文件无需应用另行链接 Zstandard 或 FSE。原始引入提交未记录。下表使用已逐项比对的固定上游版本，列出与本地文件的差异。

| File / 文件 | Upstream / 比对版本 | Local changes / 本地差异 |
| --- | --- | --- |
| `bits.h` | [Zstandard 30281d8](https://github.com/facebook/zstd/blob/30281d889ff3217bd62d906d550f24c9303c651c/lib/common/bits.h) | Retains only helpers for counting leading and trailing zeros. 仅保留前导零和尾随零相关函数。 |
| `mem.h` | [FSE 9f30e09](https://github.com/Cyan4973/FiniteStateEntropy/blob/9f30e0918f87bd835fa040d922a208d7b219e50b/lib/mem.h) | Adds `<assert.h>`. 增加断言头文件。 |
| `bitstream.h` | [FSE 9f30e09](https://github.com/Cyan4973/FiniteStateEntropy/blob/9f30e0918f87bd835fa040d922a208d7b219e50b/lib/bitstream.h) | Uses `<assert.h>` and `mem.h`, returns `(size_t)-1` for four errors and drops a branch hint. 简化依赖，统一四处错误返回并去掉分支提示。 |

The following copyrights also cover the indicated upstream portions in DHC source files. DHC's modifications are MIT-licensed. 下列声明同时适用于所列源码中的上游部分，DHC 自有修改采用 MIT 许可。

- Zstandard `bits.h` and the 32-bit De Bruijn table in `src/lib/common/dhc_util.h` ([license](https://github.com/facebook/zstd/blob/30281d889ff3217bd62d906d550f24c9303c651c/LICENSE))

      Copyright (c) Meta Platforms, Inc. and affiliates.
      All rights reserved.

- FSE `mem.h` and branch hints corresponding to [compiler.h](https://github.com/Cyan4973/FiniteStateEntropy/blob/9f30e0918f87bd835fa040d922a208d7b219e50b/lib/compiler.h) in `src/lib/common/dhc_util.h` ([license](https://github.com/Cyan4973/FiniteStateEntropy/blob/9f30e0918f87bd835fa040d922a208d7b219e50b/LICENSE))

      Copyright (c) 2016-2020, Yann Collet, Facebook, Inc.
      All rights reserved.

- FSE `bitstream.h`, the bit stream operations in `src/lib/core/dhc_bitstream.h` and `dhc_reloadDStream` in `src/lib/core/dhc_decode_engine.c` ([license](https://github.com/Cyan4973/FiniteStateEntropy/blob/9f30e0918f87bd835fa040d922a208d7b219e50b/LICENSE))

      Copyright (c) 2013-2020, Yann Collet, Facebook, Inc.

### Bundled header checksums · 随附头文件校验值

| 文件 | SHA-256 |
| --- | --- |
| bits.h | 942617ccaebf79b3f9e1d2c607a46fcb725af804dc116af66b5e9ce94a89a7b8 |
| bitstream.h | cb060fa5b304b746dc9aa3011dcb032b07501bddef1d538243e3b0a264aa7d15 |
| mem.h | 852ece98bcc2fefea678b1f752735f75409a655edbeba9df4ff54fbd5304b2a1 |

## Benchmarks and examples · 基准测试与示例

The source distribution includes FSE 0.9.0 at `9f30e0918f87bd835fa040d922a208d7b219e50b` under `third_party/FiniteStateEntropy/`. The bundled subset contains the upstream library sources and LICENSE. The latter matches the installed [FSE text](third_party/zstd/LICENSE.FSE). The standard DHC library and CLI do not link this reference library. 源码包随附该版本 FSE 的 `lib/` 和 LICENSE，仅独立基准工程链接该对比库。

- `compare_blocks`, `compare_blocks_12` and `switch_codec` link `fse_compress.c`, `fse_decompress.c`, `entropy_common.c` and `hist.c`. The optional `switch_codec` also builds Huff0's `huf_compress.c` and `huf_decompress.c`. For these binaries retain the FSE notices above and the following notices for `error_private.h` and `error_public.h`. 这三个程序均使用 FSE，`switch_codec` 还使用 Huff0。分发时请保留上述 FSE 声明和下列错误处理头文件声明。

      Copyright (C) 2013-2016, Yann Collet
      Copyright (C) 2016, Yann Collet

      BSD 2-Clause License (http://www.opensource.org/licenses/bsd-license.php)

      Redistribution and use in source and binary forms, with or without
      modification, are permitted provided that the following conditions are
      met:

          * Redistributions of source code must retain the above copyright
      notice, this list of conditions and the following disclaimer.
          * Redistributions in binary form must reproduce the above
      copyright notice, this list of conditions and the following disclaimer
      in the documentation and/or other materials provided with the
      distribution.

      THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
      "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
      LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
      A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
      OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
      SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
      LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
      DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
      THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
      (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
      OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

- The upstream programs [fullbench.c](https://github.com/Cyan4973/FiniteStateEntropy/blob/9f30e0918f87bd835fa040d922a208d7b219e50b/programs/fullbench.c), [probaGenerator.c](https://github.com/Cyan4973/FiniteStateEntropy/blob/9f30e0918f87bd835fa040d922a208d7b219e50b/programs/probaGenerator.c) and [fuzzerHuff0.c](https://github.com/Cyan4973/FiniteStateEntropy/blob/9f30e0918f87bd835fa040d922a208d7b219e50b/programs/fuzzerHuff0.c) are GPL-2.0-or-later. DHC does not ship or build those files. The DHC `prob` and `prob80` generators use the sample specification in `docs/EXAMPLES.md`. 上述三个上游程序采用 GPL 第 2 版或更新版本，未随包分发或参与构建。DHC 依据样本规则生成输入。
- `examples/blosc2` uses an external [C-Blosc2](https://github.com/Blosc/c-blosc2/blob/v3.10.0/LICENSE.txt) installation. Check the actual version and bundled codecs before redistribution. 该示例由用户另行安装 C-Blosc2，打包时需核对所用版本及其编解码器。Silesia corpus files are excluded. 仓库不分发 Silesia 语料。

## MinGW-w64 builds · Windows 工具链

For MinGW builds the install includes the following materials in `third_party/mingw/`. Check the actual runtime versions, static objects and any DLLs you distribute. MinGW 安装包在该目录提供以下文本。请按实际工具链核对静态链接的组件和另行分发的 DLL。

- `COPYING.winpthreads` contains the [winpthreads notices](https://github.com/mingw-w64/mingw-w64/blob/v14.0.0/mingw-w64-libraries/winpthreads/COPYING) followed by the [MinGW-w64 v14 CRT notices](https://github.com/mingw-w64/mingw-w64/blob/v14.0.0/COPYING.MinGW-w64-runtime/COPYING.MinGW-w64-runtime.txt), including gdtoa. 该文件合并线程库和 C 运行库声明，保留了 v13 的条款。
- `COPYING3` and `COPYING.RUNTIME` cover GCC runtime components carrying the GCC Runtime Library Exception 3.1. GCC 运行库例外适用于带有相应声明且满足例外条件的组件。源码包不含预编译程序或运行库 DLL。
