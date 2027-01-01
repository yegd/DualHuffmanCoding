#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Pair two compare_blocks executables and record DHC decode times in ns."""
import argparse
import json
from hashlib import sha256
from pathlib import Path
from statistics import median
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "benchmarks"))
from compare_blocks import FILES, block_size, measure, pin
from compare_prob80 import prob80


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("before", "after", "corpus", "out"):
        p.add_argument("--" + key, type=Path, required=True)
    p.add_argument("--pin", type=int, required=True)
    args = p.parse_args()
    exe = [args.before.resolve(strict=True), args.after.resolve(strict=True)]
    inputs = [(args.corpus / name).resolve(strict=True) for name in FILES]
    if args.out.resolve() in exe + inputs:
        p.error("Choose a separate output file")
    pin(args.pin)
    hashes = [sha256(path.read_bytes()).hexdigest() for path in exe]
    if hashes[0] == hashes[1] or block_size(exe[0]) != block_size(exe[1]):
        p.error("Use distinct executables with matching block sizes")
    report = dict(exe_sha256=hashes, cpu_index=args.pin, block_bytes=block_size(exe[0]),
                  order=["before", "after"], warmups=1, runs=12, samples={})
    data = {"prob80": prob80(16 << 20)}
    data.update({file: path.read_bytes() for file, path in zip(FILES, inputs)})
    for name, src in data.items():
        report["samples"][name] = dict(size=len(src), sha256=sha256(src).hexdigest(), decode_ns=[])
    for i in range(report["runs"] + 1):
        for j, (name, src) in enumerate(data.items()):
            row = report["samples"][name]
            pair = [0, 0]
            # Alternate revision order independently of the DHC/FSE order.
            first = (i + j) % 2
            for version in (first, 1 - first):
                stats = measure(exe[version], src, (i // 2 + j) % 2)["dhc"]
                if row.setdefault("output", stats["bytes"]) != stats["bytes"]:
                    raise ValueError("DHC block output length changed for " + name)
                pair[version] = stats["decode_ns"]
            row["decode_ns"].append(pair)
        print("Warm-up" if not i else f"Pair {i}/12", flush=True)
    for label, names in (("prob80", ["prob80"]), ("Silesia", FILES)):
        rounds = [[sum(report["samples"][n]["decode_ns"][i][v] for n in names)
                   for v in range(2)] for i in range(1, 13)]
        print(label, "median paired change (%)", median(100 * (a / b - 1) for a, b in rounds))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")


if __name__ == "__main__":
    main()
