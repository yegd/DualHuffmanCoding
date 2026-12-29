#!/usr/bin/env python3
# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT
"""Run the single-thread DHC and FSE block benchmark on the 12 Silesia files."""

from datetime import datetime
from functools import lru_cache
from hashlib import sha256
from pathlib import Path
from statistics import median
import argparse
import json
import os
import platform
import subprocess

FILES = "dickens mozilla mr nci ooffice osdb reymont samba sao webster xml x-ray".split()
CODECS = ("dhc", "fse")


@lru_cache(maxsize=None)
def block_size(exe):
    size = int(subprocess.check_output([exe, "--block-size"], timeout=10))
    if size & (size - 1) or not (size == 4096 or (1 << 17) <= size <= (1 << 29)):
        raise ValueError("Invalid block size")
    return size


def pin(cpu):
    if cpu is None:
        return
    if cpu < 0 or cpu >= (os.cpu_count() or 1):
        raise ValueError("CPU index out of range")
    if os.name == "nt":
        import ctypes as ct
        kernel = ct.WinDLL("kernel32", use_last_error=True)
        kernel.GetCurrentProcess.restype = ct.c_void_p
        kernel.SetProcessAffinityMask.argtypes = [ct.c_void_p, ct.c_size_t]
        if cpu >= 64 or not kernel.SetProcessAffinityMask(kernel.GetCurrentProcess(), 1 << cpu):
            raise OSError("Unable to pin the benchmark to this logical CPU")
    else:
        os.sched_setaffinity(0, {cpu})


def measure(exe, src, first):
    block = block_size(exe)
    result = subprocess.run([exe, str(len(src)), str(first)], input=src, stdout=subprocess.PIPE,
                            check=True, timeout=120)
    rows = {}
    for line in result.stdout.decode("ascii").splitlines():
        name, count, size, enc, dec = line.split(",")
        if int(count) != (len(src) + block - 1) // block or min(int(size), int(enc), int(dec)) <= 0:
            raise ValueError("Invalid benchmark sample: " + line)
        rows[name] = dict(blocks=int(count), bytes=int(size), encode_ns=int(enc),
                          decode_ns=int(dec), verified=True)
    if tuple(rows) != CODECS[first:] + CODECS[:first]:
        raise ValueError("Missing or out-of-order results")
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--corpus", type=Path, required=True)
    parser.add_argument("--out", type=Path, default=Path("build/comparison/silesia-blocks.json"))
    parser.add_argument("--cpu", default=platform.processor() or platform.machine())
    parser.add_argument("--build", default="Local build")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--pin", type=int, help="Run both codecs on this logical CPU")
    args = parser.parse_args()
    pin(args.pin)
    exe = args.exe.resolve(strict=True)
    inputs = [(args.corpus / file).resolve(strict=True) for file in FILES]
    if args.runs < 1 or args.out.resolve() in [exe, *inputs]:
        parser.error("Use a positive round count and a separate output file.")
    versions = subprocess.check_output([exe, "--version"], text=True).strip().split(",")
    if len(versions) != len(CODECS):
        raise ValueError("Missing library versions")
    report = dict(author="叶国栋", affiliation="开源软件与实时系统教育部工程研究中心", license="MIT",
                  when=datetime.now().astimezone().isoformat(timespec="seconds"),
                  cpu=args.cpu, cpu_index=args.pin, os=platform.platform(), build=args.build, block_bytes=block_size(exe),
                  versions=dict(zip(CODECS, versions)), exe_sha256=sha256(exe.read_bytes()).hexdigest(),
                  warmups=1, runs=args.runs, files={}, rounds=[], summary={})
    for i in range(args.runs + 1):
        records = {codec: [] for codec in CODECS}
        for j, (name, path) in enumerate(zip(FILES, inputs)):
            src = path.read_bytes()
            info = dict(size=len(src), sha256=sha256(src).hexdigest())
            if info != report["files"].setdefault(name, info):
                raise RuntimeError("Corpus changed during run: " + name)
            first = (i + j) % len(CODECS)
            for pos, (codec, row) in enumerate(measure(exe, src, first).items()):
                records[codec].append(dict(file=name, position=pos, **row))
        report["rounds"].append(records)
        print("Warm-up" if i == 0 else f"Round {i}/{args.runs}", flush=True)
    total = sum(item["size"] for item in report["files"].values())
    for codec in CODECS:
        rounds = [row[codec] for row in report["rounds"][1:]]
        sizes = [[r["bytes"] for r in run] for run in rounds]
        if any(row != sizes[0] for row in sizes):
            raise ValueError("Output length varied for " + codec)
        stored = sum(sizes[0])
        stats = dict(input=total, output=stored, output_percent=100.0 * stored / total)
        for key in ("encode", "decode"):
            rates = [(total / 2**20) * 1e9 / sum(r[key+"_ns"] for r in run) for run in rounds]
            stats[key+"_MiB_s"] = dict(min=min(rates), median=median(rates), max=max(rates))
        report["summary"][codec] = stats
        print(codec, stats)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf8")


if __name__ == "__main__":
    main()
