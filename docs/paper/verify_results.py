#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Recalculate Section 11 from the recorded rounds, without the input corpus."""
import json
from math import isclose
from pathlib import Path
from statistics import median

ROOT = Path(__file__).resolve().parents[2]
DATA = ROOT / "docs/benchmarks"
INTEL = DATA / "cdf4c2e"
CODECS = ("dhc", "fse")


def load(path):
    data = json.loads(path.read_text(encoding="utf8"))
    if "files" in data:
        entries = (ROOT / "tests/silesia.sha256").read_text(encoding="utf8").splitlines()
        hashes = {name: sha for sha, name in (line.split() for line in entries)}
        if {k: v["sha256"] for k, v in data["files"].items()} != hashes:
            raise ValueError(f"Input hashes differ in {path}")
    if "rounds" in data:
        data["rounds"] = data["rounds"][data["warmups"]:]
        if len(data["rounds"]) != data["runs"]:
            raise ValueError(f"Round count differs in {path}")
    return data


def rate(size, samples, phase="decode"):
    if not all(r["verified"] for r in samples):
        raise ValueError("Unverified output")
    return size / 2**20 * 1e9 / sum(r[phase + "_ns"] for r in samples)


def compare(path):
    data = load(path)
    files = data.get("files")
    size = sum(f["size"] for f in files.values()) if files else data["input_bytes"]
    speeds, output, by_file = {}, {}, {}
    for codec in CODECS:
        runs = [row[codec] if files else [row[codec]] for row in data["rounds"]]
        summary = data["summary"][codec]
        output[codec] = summary["output" if files else "bytes"]
        for run in runs:
            if sum(r["bytes"] for r in run) != output[codec]:
                raise ValueError(f"Block bytes differ in {path}")
        for phase in ("encode", "decode"):
            value = median(rate(size, run, phase) for run in runs)
            if not isclose(value, summary[phase + "_MiB_s"]["median"]):
                raise ValueError(f"Median differs in {path}")
            speeds[codec, phase] = value
        if files:
            indexed = [{s["file"]: s for s in run} for run in runs]
            by_file[codec] = {name: median(rate(meta["size"], [run[name]]) for run in indexed)
                              for name, meta in files.items()}
    ratio = speeds["dhc", "decode"] / speeds["fse", "decode"]
    values = " ".join(f"{speeds[c, p]:7.1f}" for p in ("encode", "decode") for c in CODECS)
    print(f"{path.stem:17} {values}  {ratio:4.2f}x  {output['dhc']}/{output['fse']}", end="")
    if files:
        wins = sum(by_file["dhc"][f] > by_file["fse"][f] for f in files)
        print(f"  {wins}/{len(files)} files", end="")
    print()


def paired():
    data = load(INTEL / "ablate17.json")
    size = sum(f["size"] for f in data["files"].values())
    speeds = {"single": [], "merged": []}
    for row in data["rounds"]:
        for sample in row:
            if len({sample["samples"][k]["dhc"]["bytes"] for k in speeds}) != 1:
                raise ValueError("Compressed sizes differ in paired experiment")
        for key, rates in speeds.items():
            rates.append(rate(size, [s["samples"][key]["dhc"] for s in row]))
    control, merged = speeds["single"], speeds["merged"]
    wins = sum(b > a for a, b in zip(control, merged))
    print(f"Fusion: {median(control):.1f} -> {median(merged):.1f} MiB/s, "
          f"{median(merged)/median(control)-1:.1%} gain, {wins}/{len(control)} pairs")
    counts = []
    for name in ("scount17.json", "count17.json"):
        data = load(INTEL / name)
        hist = [sum(col) for col in zip(*(f["counts"] for f in data["files"].values()))]
        n = sum(hist)
        byte_count = sum(k * v for k, v in enumerate(hist))
        if hist != data["counts"] or n != data["lookups"] or byte_count != data["multi_bytes"]:
            raise ValueError(f"Count mismatch in {name}")
        counts.append(n)
        print(f"{n} lookups, {byte_count/n:.4f} B/lookup, "
              f"multi-output share {sum(hist[2:])/n:.2%} of lookups, "
              f"{1-hist[1]/byte_count:.2%} of bytes")
    print(f"Lookup reduction: {1-counts[1]/counts[0]:.2%}")


if __name__ == "__main__":
    print("                  Encode DHC/FSE  Decode DHC/FSE  Ratio  Output bytes DHC/FSE")
    for path in (INTEL / "prob80-gcc.json", INTEL / "prob80-msvc.json", DATA / "prob80-kunpeng.json",
                 INTEL / "block17.json", INTEL / "msvc-block17.json", DATA / "kunpeng-block17.json",
                 INTEL / "block12.json", DATA / "kunpeng-block12.json"):
        compare(path)
    paired()
