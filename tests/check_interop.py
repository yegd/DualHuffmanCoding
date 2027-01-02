#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exchange v0 archives between two CLI builds without an external corpus."""
import argparse
from pathlib import Path
import random
import struct
import subprocess
from tempfile import TemporaryDirectory


def samples():
    rng = random.Random(20270102)
    yield "empty", b""
    yield "single", b"A"
    yield "raw", rng.randbytes(4096)
    yield "repeat", b"B" * 131073
    for size in (4095, 4096, 4097, 131071, 131072, 131073):
        yield str(size), bytes(i % 4 == 3 for i in range(size))
    yield "mixed", (rng.randbytes(131072) + bytes(131072) +
                    b"abracadabra" * 12000 + bytes(range(256)))


def check(left, right, left_log, right_log):
    with TemporaryDirectory(prefix="dhc-interop-") as folder:
        work = Path(folder)
        source, archive, output = (work / n for n in ("sample.bin", "sample.dhc", "restored.bin"))
        count = 0
        for name, data in samples():
            source.write_bytes(data)
            encoded = []
            for writer, reader, log in ((left, right, left_log), (right, left, right_log)):
                subprocess.run([writer, "compress", source, archive], check=True)
                wire = archive.read_bytes()
                encoded.append(wire)
                blocks = (len(data) + (1 << log) - 1) >> log
                if (struct.unpack_from("<4sIQI", wire) != (b"DHC\0", 0, len(data), blocks)
                        or wire[26:28] != bytes([log, log + 1])):
                    raise ValueError(f"{writer} produced an unexpected header for {name}")
                output.write_bytes(b"replace me")
                subprocess.run([reader, "decompress", archive, output], check=True)
                if output.read_bytes() != data:
                    raise ValueError(f"{reader} restored incorrect bytes for {name}")
                count += 1
            if left_log == right_log and encoded[0] != encoded[1]:
                raise ValueError(f"Encoded bytes differ at log={left_log} for {name}")
        print(f"{count} cross-build decodes passed for block exponents {left_log} and {right_log}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("left", type=Path)
    parser.add_argument("right", type=Path)
    parser.add_argument("--left-log", type=int, default=17)
    parser.add_argument("--right-log", type=int, default=17)
    args = parser.parse_args()
    check(args.left.resolve(), args.right.resolve(), args.left_log, args.right_log)
