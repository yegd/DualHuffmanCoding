#!/usr/bin/env bash
# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

set -euo pipefail
cd "$(dirname "$0")/.."
config="${CONFIG:-Release}"
root="${CI_BUILD_DIR:-build/ci}"
mkdir -p "$root"
root=$(cd "$root" && pwd)
prefix="${CI_INSTALL_PREFIX:-$root/sdk}"

build_and_test() {
    local src="$1" dest="$2"
    shift 2
    cmake -S "$src" -B "$dest" -G Ninja -DCMAKE_BUILD_TYPE="$config" "$@"
    cmake --build "$dest" --parallel
    ctest --test-dir "$dest" --no-tests=error --output-on-failure --timeout 60
}

build_and_test . "$root/library" -DDHC_BUILD_EXAMPLES=ON
build_and_test . "$root/pages" -DDHC_DEFAULT_BLOCK_LOG2=12
cmake --install "$root/library" --prefix "$prefix"
build_and_test tests/consumer "$root/installed" -Udhc_DIR \
    -DCMAKE_PREFIX_PATH="$prefix" -DDHC_EXPECT_BLOCK_LOG2=17
cmake --install "$root/pages" --prefix "$root/pages-sdk"
build_and_test tests/consumer "$root/installed-pages" -Udhc_DIR \
    -DCMAKE_PREFIX_PATH="$root/pages-sdk" -DDHC_EXPECT_BLOCK_LOG2=12
build_and_test tests/consumer "$root/vendored" -DDHC_SOURCE_DIR="$PWD"
