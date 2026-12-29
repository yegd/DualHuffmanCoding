#!/usr/bin/env python3
# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT
"""Run a complete Silesia benchmark with the DHC CLI. Only Python 3.9+ is required."""

import argparse
from collections import Counter
from datetime import datetime
from hashlib import sha256
import json
from pathlib import Path
import platform
import re
import struct
import subprocess
from tempfile import TemporaryDirectory

FILES = "dickens mozilla mr nci ooffice osdb reymont samba sao webster xml x-ray".split()
CREDIT = {"author": "叶国栋", "affiliation": "开源软件与实时系统教育部工程研究中心",
          "license": "MIT"}


def run(exe, cwd, *args, expected_error=None):
    result = subprocess.run([exe, *args], cwd=cwd, capture_output=True, timeout=180)
    if expected_error is not None:
        if result.returncode != 1 or expected_error not in result.stderr:
            raise RuntimeError(f"Expected {expected_error!r}, got {result.stderr!r}")
    elif result.returncode:
        raise RuntimeError(f"DHC failed ({result.returncode}): {result.stderr!r}")
    return result.stdout.decode("ascii", errors="replace")


def bench(exe, folder, name):
    """Keep the numbers printed by the CLI, including separate wall times."""
    log = run(exe, folder, "bench", name)
    if "OK (byte comparison)" not in log:
        raise ValueError(f"{name}: round-trip verification missing")
    metrics = {}
    for op in ("Encode", "Decode"):
        match = re.search(op + r"\s*:\s*([\d.]+) ms \(([\d.]+) MiB/s\)\s+wall:\s*([\d.]+) ms", log)
        if not match:
            raise ValueError(f"Unexpected {op} output: {log}")
        metrics[op.lower()] = dict(zip(("codec_ms", "mib_s", "wall_ms"), map(float, match.groups())))
    sizes = re.search(r"Bench\s*:\s*(\d+) B -> (\d+) B", log)
    if not sizes:
        raise ValueError(f"Missing sizes for {name}")
    return tuple(map(int, sizes.groups())), metrics


def block_counts(data, original_bytes):
    """Read v0 writer parameters and indexed block prefixes."""
    magic, version, length, count = struct.unpack_from("<4sIQI", data)
    if (magic, version, length) != (b"DHC\0", 0, original_bytes):
        raise ValueError("Unexpected archive header")
    if len(data) < 32 or data[20:25] != bytes([4, 1, 2, 3, 7]):
        raise ValueError("Expected a DHC v0 archive with CRC32C")
    log, bits = data[26:28]
    if not ((log == 12 and data[25] == 10) or (17 <= log <= 29 and data[25] == 14)):
        raise ValueError("Unexpected writer precision or block size")
    if bits != log + 1 or count != (length + (1 << log) - 1) >> log:
        raise ValueError("Unexpected block size or count")
    position = 32 + (bits * count + 7) // 8
    table = int.from_bytes(data[32:position], "little")
    kinds = Counter()
    for _ in range(count):
        size = table & ((1 << bits) - 1)
        if not size or position + size > len(data):
            raise ValueError("Invalid block index")
        tag = data[position] >> 6
        if tag == 2:
            raise ValueError("Reserved block type")
        kinds[{0: "RAW", 1: "RLE", 3: "MULTI"}[tag]] += 1
        position += size
        table >>= bits
    if position != len(data) or table:
        raise ValueError("Trailing data or nonzero index padding")
    return {key: kinds[key] for key in ("MULTI", "RAW", "RLE")}


def check_archive(exe, folder, name, temp):
    """Test path-based calls and two damaged copies outside timed runs."""
    archive, restored = temp / "sample.dhc", temp / "output.bin"
    run(exe, folder, "compress", name, archive)
    data = archive.read_bytes()
    source = (folder / name).read_bytes()
    kinds = block_counts(data, len(source))
    run(exe, folder, "decompress", archive, restored)
    if restored.read_bytes() != source:
        raise ValueError(f"{name}: output differs")
    # Offset 28 is the CRC32C field for the default layout checked above.
    sentinel = b"existing output must survive"
    restored.write_bytes(sentinel)
    for error in (b"CRC32C mismatch", b"Invalid, truncated or unsupported DHC file"):
        archive.write_bytes(data[:28] + bytes([data[28] ^ 1]) + data[29:]
                            if error.startswith(b"CRC") else data[:-1])
        run(exe, folder, "decompress", archive, restored, expected_error=error)
        if restored.read_bytes() != sentinel or list(temp.glob("*.dhc-tmp-*")):
            raise ValueError(f"{name}: failed decode changed the destination or left temporary files")
    return dict(file=name, block_bytes=1 << data[26], precision_bits=data[25],
                source_sha256=sha256(source).hexdigest(), input_bytes=len(source),
                output_bytes=len(data), blocks=kinds, verified=True, crc_rejected=True,
                truncation_rejected=True, destination_preserved=True, measurements=[])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--corpus", type=Path, required=True, help="Directory with all 12 unpacked files")
    parser.add_argument("--out", type=Path, default=Path("build/benchmarks/silesia.json"))
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--cpu", default=platform.processor() or platform.machine())
    parser.add_argument("--build", default="user build", help="Compiler, flags and configuration")
    args = parser.parse_args()
    folder, exe = args.corpus.resolve(), args.exe.resolve()
    if not exe.is_file() or args.runs < 1:
        parser.error("Provide a built CLI and a positive run count.")
    missing = [name for name in FILES if not (folder / name).is_file()]
    if missing:
        parser.error("Missing Silesia files: " + ", ".join(missing))
    if args.out.resolve() in [exe, *((folder / f).resolve() for f in FILES)]:
        parser.error("Output must be distinct from executable and corpus files.")
    report = dict(**CREDIT, version=run(exe, folder, "--version").strip(), date=datetime.now().astimezone().isoformat(timespec="seconds"),
                  system=platform.system(), os_version=platform.version(), arch=platform.machine(),
                  cpu=args.cpu, build=args.build, exe_sha256=sha256(exe.read_bytes()).hexdigest(),
                  warmups=1, runs=args.runs, files=[])
    with TemporaryDirectory(prefix="dhc-benchmark-") as work:
        for name in FILES:
            report["files"].append(check_archive(exe, folder, name, Path(work)))
    sizes = {(entry.pop("block_bytes"), entry.pop("precision_bits")) for entry in report["files"]}
    if len(sizes) != 1:
        raise ValueError("Block size changed between files")
    report["block_bytes"], report["precision_bits"] = sizes.pop()
    report["footer"] = f"DHC v0     •     B = {report['precision_bits']}     •     {report['block_bytes'] >> 10} KiB"
    for i in range(args.runs+1):
        print("Warm-up" if not i else f"Round {i}/{args.runs}", flush=True)
        for entry in report["files"]:
            sizes, record = bench(exe, folder, entry["file"])
            if sizes != (entry["input_bytes"], entry["output_bytes"]):
                raise ValueError("Size changed between runs")
            if i:
                entry["measurements"].append(record)
            else:
                entry["warmup"] = record
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf8")
    print(f"Saved measurements for {len(FILES)} files to {args.out}")


if __name__ == "__main__":
    main()
