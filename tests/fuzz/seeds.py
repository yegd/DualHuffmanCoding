# SPDX-License-Identifier: MIT
"""Extract full blocks, standalone frequencies and payloads from golden vectors."""
from pathlib import Path
import sys


def main(output):
    output.mkdir(parents=True, exist_ok=True)
    vectors = Path(__file__).resolve().parents[1] / "vectors"
    for name, offset in (("page-multi", 34), ("multi", 35)):
        block = (vectors / (name + ".dhc")).read_bytes()[offset:]
        if len(block) != 395 or block[0] != 0xCC or not 0 < block[1] < 255:
            raise ValueError("unexpected golden block layout")
        end = 2 + block[1]
        (output / name).write_bytes(block)
        (output / (name + ".freq")).write_bytes(block[2:end])
        (output / (name + ".payload")).write_bytes(block[end:])


if __name__ == "__main__":
    main(Path(sys.argv[1]))
