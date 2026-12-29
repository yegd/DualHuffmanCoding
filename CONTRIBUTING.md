<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# Contributing to DHC

Start with the [public header](include/dhc.h), [algorithm](docs/ALGORITHM.md) and [format notes](docs/FORMAT.md). The [development guide](docs/DEVELOPMENT.md) maps implementation files to responsibilities.

## Report a problem

For ordinary bugs, include the output of `dhc --version`, operating system, architecture, compiler, exact command, expected result and actual result. Attach the smallest public input you can share or describe how to generate it. Follow the [security policy](SECURITY.md) for sensitive issues.

## Test your change

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DDHC_BUILD_EXAMPLES=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Repeat in a separate Debug build with `DHC_ENABLE_PROFILING=ON` when changing profiling or the inner loops. With Bash, Ninja, CMake 3.20+ and C and C++ compilers available, `bash scripts/ci.sh` also runs the downstream package and source tests. Set `CI_INSTALL_PREFIX` to an ASCII-only absolute path for MinGW if needed.

## Keep changes reviewable

- Use C11 in the library. Keep the public header usable from C and C++. Document ownership, byte units, errors and any concurrency restrictions for a new API.
- Put file layout changes in `src/lib/format` and test them independently. Never regenerate the fixed inputs to hide a decoder mismatch. Explain intentional changes to the encoder's golden bytes.
- For performance work, include compiler flags, hardware, input hashes, sizes, measured rounds and the timing boundary. Use the same baseline for both versions. Verify restored bytes outside the timed region.
- Keep private test data and local build outputs out of the repository. Only add redistributable fixtures. Preserve upstream notices and record any local changes.
- Include a short description of the problem, the change, tests run and any effect on format compatibility. Update user-facing documentation when behavior changes.
