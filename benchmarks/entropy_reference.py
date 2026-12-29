#!/usr/bin/env python3
# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT
"""Compute the byte-weighted empirical H0 for the inputs of compare_blocks.py."""

from collections import Counter
from hashlib import sha256
from math import log2
from pathlib import Path
import argparse
import json


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--corpus", type=Path, required=True)
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--out", type=Path, help="UTF-8 output file, defaults to stdout")
    args = parser.parse_args()
    doc = json.loads(args.results.read_text("utf-8"))
    size = doc["block_bytes"]
    if type(size) is not int or not 1 <= size <= (1 << 29):
        raise ValueError("Invalid block size")
    stats = {k: doc[k] for k in ("author", "affiliation", "license")}
    stats.update(block_bytes=size, files={})
    total_bytes, total_bits = 0, 0.0
    for name, info in doc["files"].items():
        if name != Path(name).name:
            raise ValueError("Expected a file name")
        bits, digest = 0.0, sha256()
        with (args.corpus / name).open("rb") as src:
            while data := src.read(size):
                digest.update(data)
                bits += sum(n * log2(len(data)/n) for n in Counter(data).values())
        if digest.hexdigest() != info["sha256"]:
            raise ValueError(f"Input differs from benchmark: {name}")
        total_bytes += info["size"]
        total_bits += bits
        stats["files"][name] = bits / info["size"]
    stats["weighted_h0_bits_per_byte"] = total_bits / total_bytes
    stats["reference_percent"] = 100 * total_bits / (8 * total_bytes)
    stats["dhc_block_gap_percentage_points"] = (
        doc["summary"]["dhc"]["output_percent"] - stats["reference_percent"]
    )
    result = json.dumps(stats, ensure_ascii=False, indent=2)
    if args.out:
        inputs = {(args.corpus / name).resolve() for name in doc["files"]}
        if args.out.resolve() in inputs or args.out.resolve() == args.results.resolve():
            parser.error("Output must differ from input data")
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(result + "\n", encoding="utf8")
    else:
        print(result)


if __name__ == "__main__":
    main()
