#!/usr/bin/env python3
# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT
"""Measure DHC transitions with a separate, untimed decoder build."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from compare_blocks import FILES, block_size


def measure(exe, source):
    raw = subprocess.check_output([exe], input=source, timeout=90)
    total, coded, blocks, *hist = map(int, raw.strip().split(b","))
    emitted = sum(i * n for i, n in enumerate(hist))
    if len(hist) != 5 or total != len(source) or emitted != coded or coded > total:
        raise ValueError("Invalid lookup accounting")
    return dict(input_bytes=total, multi_bytes=coded, multi_blocks=blocks,
                counts=hist, sha256=hashlib.sha256(source).hexdigest())


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", type=Path, required=True)
    ap.add_argument("--corpus", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()
    exe = args.exe.resolve(strict=True)
    if args.out.resolve() in {exe, *((args.corpus / name).resolve() for name in FILES)}:
        ap.error("Output must differ from the executable and the corpus")
    rows = {name: measure(exe, (args.corpus / name).read_bytes()) for name in FILES}
    hist = [sum(r["counts"][i] for r in rows.values()) for i in range(5)]
    decoded = sum(r["multi_bytes"] for r in rows.values())
    if not sum(hist) or decoded != sum(i * n for i, n in enumerate(hist)):
        raise ValueError("Inconsistent totals")
    result = dict(author="叶国栋", affiliation="开源软件与实时系统教育部工程研究中心",
                  license="MIT", exe_sha256=hashlib.sha256(exe.read_bytes()).hexdigest(),
                  block_bytes=block_size(exe), files=rows, counts=hist, multi_bytes=decoded,
                  multi_blocks=sum(r["multi_blocks"] for r in rows.values()),
                  lookups=sum(hist), symbols_per_lookup=decoded / sum(hist),
                  multi_output_fraction=sum(hist[2:]) / sum(hist))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
    print(hist, "symbols/lookup", result["symbols_per_lookup"])


if __name__ == "__main__":
    main()
