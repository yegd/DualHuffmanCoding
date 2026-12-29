#!/usr/bin/env python3
# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT
"""Compare DHC and FSE on the deterministic CLI prob80 distribution."""
import argparse
from collections import Counter
from hashlib import sha256
import json
import math
from pathlib import Path
import platform
import subprocess
from statistics import median

from compare_blocks import block_size, measure, pin


def prob80(size):
    # Match prob_gen() and its unsigned 32-bit generator in src/cli/dhc_bench.c.
    table = bytearray()
    remaining, symbol = 2048, 0
    while remaining:
        n = max(1, int(remaining * 0.8))
        table.extend([symbol & 255] * n)
        remaining -= n
        symbol += 1
    seed = 1
    data = bytearray(size)
    for i in range(size):
        seed = (seed * 2654435761 + 2246822519) & 0xffffffff
        data[i] = table[(seed >> 11) & 2047]
    return bytes(data)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--exe", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--mib", type=int, default=16)
    p.add_argument("--runs", type=int, default=15)
    p.add_argument("--pin", type=int)
    p.add_argument("--cpu", default=platform.machine())
    p.add_argument("--build", default="Local build")
    a = p.parse_args()
    if not 1 <= a.mib <= 256 or a.runs < 1:
        p.error("Use 1 to 256 MiB and at least one measured run.")
    exe = a.exe.resolve(strict=True)
    if a.out.resolve() == exe:
        p.error("Output must differ from the executable.")
    pin(a.pin)
    data = prob80(a.mib << 20)
    counts = Counter(data)
    entropy = -sum((n / len(data)) * math.log2(n / len(data)) for n in counts.values())
    rounds = []
    for i in range(a.runs + 1):
        rounds.append(measure(exe, data, i % 2))
    summary = {}
    for codec in ("dhc", "fse"):
        samples = [r[codec] for r in rounds[1:]]
        sizes = {r["bytes"] for r in samples}
        if len(sizes) != 1:
            raise ValueError("Inconsistent output size")
        summary[codec] = dict(bytes=sizes.pop())
        for metric in ("encode", "decode"):
            rates = [(len(data) / 2**20) * 1e9 / r[metric + "_ns"] for r in samples]
            summary[codec][metric + "_MiB_s"] = dict(min=min(rates), median=median(rates), max=max(rates))
    report = dict(generator="CLI prob80, seed 1, table size 2048", input_bytes=len(data),
                  sha256=sha256(data).hexdigest(), entropy_bits_per_byte=entropy,
                  block_bytes=block_size(exe), cpu=a.cpu, cpu_index=a.pin, build=a.build,
                  exe_sha256=sha256(exe.read_bytes()).hexdigest(),
                  versions=subprocess.check_output([exe, "--version"], text=True).strip().split(","),
                  warmups=1, runs=a.runs, rounds=rounds, summary=summary)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")
    print(json.dumps(summary))


if __name__ == "__main__":
    main()
