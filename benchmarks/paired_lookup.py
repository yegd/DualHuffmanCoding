#!/usr/bin/env python3
# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT
"""Compare two DHC builds in alternating order, with the same FSE run in each process."""
import argparse
from datetime import datetime
from hashlib import sha256
import json
from pathlib import Path
from statistics import median

from compare_blocks import FILES, block_size, measure, pin


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--merged", type=Path, required=True)
    parser.add_argument("--single", type=Path, required=True)
    parser.add_argument("--corpus", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--pin", type=int)
    args = parser.parse_args()
    pin(args.pin)
    tools = {"merged": args.merged.resolve(strict=True), "single": args.single.resolve(strict=True)}
    if args.out.resolve() in {*tools.values(), *((args.corpus / name).resolve() for name in FILES)}:
        parser.error("Output must differ from the executables and the corpus")
    if block_size(tools["merged"]) != block_size(tools["single"]):
        parser.error("Use matching block sizes for both tools")
    fingerprints = {k: sha256(p.read_bytes()).hexdigest() for k, p in tools.items()}
    if len(set(fingerprints.values())) != 2:
        raise ValueError("Two distinct builds are required")
    result = dict(author="叶国栋", affiliation="开源软件与实时系统教育部工程研究中心", license="MIT",
                  date=datetime.now().astimezone().isoformat(timespec="seconds"), cpu_index=args.pin,
                  tools=fingerprints, block_bytes=block_size(tools["merged"]), files={}, warmups=1, runs=8, rounds=[])
    for i in range(9):
        group = []
        for j, name in enumerate(FILES):
            raw = (args.corpus / name).read_bytes()
            desc = dict(size=len(raw), sha256=sha256(raw).hexdigest())
            if result["files"].setdefault(name, desc) != desc:
                raise ValueError("Dataset changed")
            order = list(tools)
            if (i+j) % 2:
                order.reverse()
            # Alternate which codec runs first independently of the build order.
            first = (i//2+j) % 2
            pair = {mode: measure(tools[mode], raw, first) for mode in order}
            if pair["merged"]["dhc"]["bytes"] != pair["single"]["dhc"]["bytes"]:
                raise ValueError("Block sizes differ")
            group.append(dict(file=name, first=first, order=order, samples=pair))
        result["rounds"].append(group)
    mib = sum(x["size"] for x in result["files"].values()) / 2**20
    result["median_MiB_s"] = {
        mode: {codec: median(mib * 1e9 / sum(r["samples"][mode][codec]["decode_ns"] for r in group)
                             for group in result["rounds"][1:]) for codec in ("dhc", "fse")}
        for mode in tools}
    print(result["median_MiB_s"])
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf8")


if __name__ == "__main__":
    main()
