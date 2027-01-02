#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Opt-in v0 large-block tests. Pass a stock CLI and a 64 MiB CLI."""
import argparse
from hashlib import sha256
import random
import struct
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "benchmarks"))
from compare_prob80 import prob80


MIB = 1 << 20
BLOCK = 64 * MIB


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def equal(lhs, rhs):
    with lhs.open("rb") as a, rhs.open("rb") as b:
        while True:
            data = a.read(MIB)
            if data != b.read(MIB):
                return False
            if not data:
                return True


def check_prob(work, cli):
    # Keep the published 16 MiB benchmark input and compare the CLI on a
    # partial period, where resetting the state between writes changes entropy.
    sample = prob80(16 * MIB)
    check(sha256(sample).hexdigest() ==
          "739d431a815635ea1b8ab3c4d4eccc4c622058a456b8f4c4add90b2795a9b149",
          "prob80 benchmark input changed")
    source, packed = work / "in", work / "packed"
    source.write_bytes(sample[:MIB])
    subprocess.run([cli, "compress", source, packed], check=True)
    for args in (["prob80", "1"], ["prob", "80", "1"]):
        log = subprocess.check_output([cli, *args], text=True)
        check("entropy 0.9071 bit/byte" in log and
              f"{MIB} B -> {packed.stat().st_size} B" in log and
              "OK (byte comparison)" in log, log)


def cross(work, writer, reader, log):
    source, packed, restored = (work / n for n in ("in", "packed", "out"))
    subprocess.run([writer, "compress", source, packed], check=True)
    size = source.stat().st_size
    with packed.open("rb") as f:
        head = f.read(32)
        count = (size + (1 << log) - 1) >> log
        check(struct.unpack_from("<4sIQI", head) == (b"DHC\0", 0, size, count),
              "unexpected file length or block count")
        check(head[26:28] == bytes([log, log + 1]), "unexpected block parameters")
        f.seek((count * (log + 1) + 7) // 8, 1)
        kind = f.read(1)[0] >> 6
        f.seek(-1, 2)
        tail = f.read(1)[0]
    subprocess.run([reader, "decompress", packed, restored], check=True)
    check(equal(source, restored), "cross-build decode mismatch")
    print(f"{size} bytes, log={log}, {count} blocks, archive={packed.stat().st_size}")
    return kind, tail


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock", type=Path)
    parser.add_argument("large", type=Path)
    args = parser.parse_args()
    stock, large = args.stock.resolve(), args.large.resolve()
    for mib in (64, 128, 129):
        log = subprocess.check_output([large, "prob80", str(mib)], text=True)
        check(f"block=65536 KiB, {(mib + 63) // 64} blocks" in log and
              "OK (byte comparison)" in log, log)
        print(log.strip())
    rng = random.Random(20261229)
    with TemporaryDirectory(prefix="dhc-large-") as folder:
        work = Path(folder)
        check_prob(work, stock)
        src = work / "in"
        with src.open("wb") as out:
            for _ in range(64):
                out.write(rng.randbytes(MIB))
            out.truncate(BLOCK - 1)
        check(cross(work, large, stock, 26)[0] == 0, "expected RAW")
        # Very different stream lengths force the 32-bit escape trailer.
        with src.open("r+b") as out:
            out.seek(BLOCK // 4)
            for _ in range(48):
                out.write(bytes(MIB))
        check(cross(work, large, stock, 26) == (3, 0x80), "expected MULTI, 13-byte trailer")
        cross(work, stock, large, 17)
        with src.open("wb") as out:
            for _ in range(64):
                out.write(bytes(MIB))
            out.write(b"x")
        check(cross(work, large, stock, 26)[0] == 1, "expected RLE")
        # An index longer than 1 TiB / 64 MiB must still be accepted.
        n = 16388
        packed = work / "many.dhc"
        packed.write_bytes(struct.pack("<4sIQIB", b"DHC\0", 0, n, n, 3) +
                           bytes([1, 2, 3, 14, 17, 2]) + b"\xaa" * (n // 4) + b"\x40Z" * n)
        subprocess.run([large, "decompress", packed, work / "out"], check=True)
        check((work / "out").read_bytes() == b"Z" * n, "short-block index mismatch")


if __name__ == "__main__":
    main()
