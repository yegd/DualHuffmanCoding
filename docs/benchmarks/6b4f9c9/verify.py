#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Recalculate the README results from recorded timings, without a corpus."""
import json
from math import isclose
from pathlib import Path
from statistics import median

HERE = Path(__file__).resolve().parent
CODECS = ("dhc", "fse")
HASHES = {n: h for h, n in (line.split() for line in
          (HERE.parents[2] / "tests/silesia.sha256").read_text().splitlines())}


def load(name):
    return json.loads((HERE / (name + ".json")).read_bytes())


def check(ok, name):
    if not ok:
        raise ValueError("Inconsistent results in " + name)


def compare(platform, log, sample):
    name = f"{platform}-{sample}-{log}"
    data = load(name)
    files = data.get("files")
    if files:
        check({n: f["sha256"] for n, f in files.items()} == HASHES, name)
    else:
        files = {"prob80": dict(size=data["input_bytes"], sha256=data["sha256"])}
    sizes = [f["size"] for f in files.values()]
    n = sum(sizes)
    check(n == (211938580 if sample == "silesia" else (64 if log == 26 else 16) << 20), name)
    check(data["block_bytes"] == 1 << log and data["warmups"] == 1 and
          data["runs"] == 18 and len(data["rounds"]) == 19, name)
    output, rates, wins = {}, {}, {}
    for index, c in enumerate(CODECS):
        rounds = [r[c] if sample == "silesia" else [r[c]] for r in data["rounds"]]
        output[c] = [r["bytes"] for r in rounds[0]]
        summary = data["summary"][c]
        check(sum(output[c]) == summary["output" if sample == "silesia" else "bytes"], name)
        for i, run in enumerate(rounds):
            check([r["bytes"] for r in run] == output[c] and len(run) == len(files), name)
            for j, (file, row) in enumerate(zip(files, run)):
                check(row["verified"] and row.get("file", "prob80") == file and
                      row["blocks"] == ((sizes[j] + (1 << log) - 1) >> log), name)
                position = row["position"] if sample == "silesia" else list(data["rounds"][i]).index(c)
                check(position == (i + j + index) % 2, name)
        for op in ("encode", "decode"):
            times = [[r[op + "_ns"] for r in run] for run in rounds[1:]]
            speeds = [n / 2**20 * 1e9 / sum(t) for t in times]
            rates[op, c] = median(speeds)
            for fn in (min, median, max):
                check(isclose(fn(speeds), summary[op + "_MiB_s"][fn.__name__]), name)
            wins[op, c] = [median(size / 2**20 * 1e9 / t[j] for t in times) for j, size in enumerate(sizes)]
    text = " ".join(f"{rates[op,c]:7.1f}" for op in ("encode", "decode") for c in CODECS)
    counts = [sum(x > y for x, y in zip(wins[op, "dhc"], wins[op, "fse"])) for op in ("encode", "decode")]
    print(f'{name:20} {text}  {rates["decode","dhc"]/rates["decode","fse"]:.2f}x',
          *(sum(output[c]) for c in CODECS), "file wins", *counts)
    return files, output, data["exe_sha256"]


def changes(platform, log, inputs, digest):
    name = f"{platform}-pair-{log}"
    groups = [load(name + tag) for tag in ("", "-repeat")]
    check(groups[0]["exe_sha256"] == groups[1]["exe_sha256"], name)
    for g in groups:
        check(g["exe_sha256"][1] == digest and g["block_bytes"] == 1 << log and
              g["order"] == ["before", "after"] and g["runs"] == 12 and g["warmups"] == 1, name)
        for n, row in g["samples"].items():
            check((row["size"], row["sha256"], row["output"]) == inputs[n] and
                  len(row["decode_ns"]) == 13, name)
    for dataset, keys in (("prob80", ["prob80"]), ("Silesia", HASHES)):
        batches = []
        for g in groups:
            times = [[sum(g["samples"][n]["decode_ns"][i][v] for n in keys)
                      for v in range(2)] for i in range(1, 13)]
            batches.append([a / b - 1 for a, b in times])
        all_pairs = batches[0] + batches[1]
        print(name, dataset, *(f"{median(b):+.2%}" for b in batches + [all_pairs]),
              sum(v > 0 for v in all_pairs), "of 24 faster")


def fusion():
    d = load("intel-fusion")
    ref = load("intel-silesia-17")
    check(d["tools"]["merged"] == ref["exe_sha256"] and d["files"] == ref["files"], "fusion")
    raw = [r["bytes"] for r in ref["rounds"][0]["dhc"]]
    speeds = []
    for mode in ("single", "merged"):
        runs = [[s["samples"][mode]["dhc"] for s in group] for group in d["rounds"]]
        check(len(runs) == 9 and all([s["bytes"] for s in r] == raw and
              all(s["verified"] for s in r) for r in runs), "fusion")
        speeds.append([211938580 / 2**20 * 1e9 / sum(s["decode_ns"] for s in r) for r in runs[1:]])
        check(isclose(median(speeds[-1]), d["median_MiB_s"][mode]["dhc"]), mode)
    a, b = map(median, speeds)
    print(f"Fusion {a:.1f} -> {b:.1f} MiB/s, {b/a-1:+.2%}, {sum(y>x for x,y in zip(*speeds))}/8 faster")
    counts = []
    for key in ("intel-count-single", "intel-count"):
        stat = load(key)
        check({n: r["sha256"] for n, r in stat["files"].items()} == HASHES, key)
        hist = [sum(r["counts"][i] for r in stat["files"].values()) for i in range(5)]
        check(hist == stat["counts"] and sum(hist) == stat["lookups"] and
              sum(i * v for i, v in enumerate(hist)) == stat["multi_bytes"], key)
        counts.append(sum(hist))
    print("Lookups", *counts, f"{counts[1]/counts[0]-1:+.2%}",
          f'{stat["multi_bytes"]/counts[1]:.3f} bytes/lookup, {1-hist[1]/stat["multi_bytes"]:.2%} from 2–4')


if __name__ == "__main__":
    print("Rates in MiB/s, DHC then FSE for encode, decode and block bytes")
    for log in (17, 12, 26):
        reference = {}
        for platform in ("intel", "kunpeng"):
            inputs = {}
            for sample in ("prob80", "silesia"):
                files, output, exe = compare(platform, log, sample)
                check(reference.setdefault(sample, (files, output)) == (files, output), platform)
                if sample == "prob80":
                    digest = exe
                check(digest == exe, platform)
                inputs.update({n: (f["size"], f["sha256"], b)
                               for (n, f), b in zip(files.items(), output["dhc"])})
            if log != 26:
                changes(platform, log, inputs, digest)
        archives = load("archives")[str(1 << log)]
        files, output = reference["silesia"]
        check(set(archives) == set(files), "archives")
        overhead = sum(archives.values()) - sum(output["dhc"])
        print("Archive bytes", sum(archives.values()), "outer framing", overhead)
    fusion()
