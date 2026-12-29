#!/usr/bin/env bash
# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

set -euo pipefail
cd "$(dirname "$0")/.."

build_dir="${BUILD_DIR:-build}"
config="${CONFIG:-Release}"
cmake -S . -B "$build_dir" -DCMAKE_BUILD_TYPE="$config" "$@"
cmake --build "$build_dir" --config "$config" --parallel
