#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exhaust the paired-prefix example and check its stationary bit rate."""
from fractions import Fraction as Q
from math import log2

# Each triple is (symbol, global prefix, symbol-side prefix).
ROWS = (("A", "10", "00"), ("A", "11", "01"), ("A", "00", "1"),
        ("B", "010", "0"), ("B", "011", "1"))
SOURCE = {"A": Q(3, 4), "B": Q(1, 4)}


def only(items):
    row, = items
    return row


def encode(symbol, state):
    _, g, t = only(r for r in ROWS if r[0] == symbol and state.startswith(r[2]))
    combined = g + state[len(t):]
    width = len(state)
    return combined[:width], combined[width:]


def decode(state, stream):
    s, g, t = only(r for r in ROWS if state.startswith(r[1]))
    b = len(g) - len(t)
    if b < 0 or b > len(stream):
        raise ValueError("Invalid step")
    return s, t + state[len(g):] + stream[:b], stream[b:]


def main():
    # Determine whether the two highest bits suffice to model the encoder.
    dest = {}
    for y in range(1 << 14):
        state = format(y, "014b")
        for s in SOURCE:
            x, u = encode(s, state)
            if decode(x, u) != (s, state, ""):
                raise ValueError((s, state))
            key = (int(state[:2], 2), s)
            value = (int(x[:2], 2), len(u))
            if dest.setdefault(key, value) != value:
                raise ValueError("Transition depends on lower bits")
    pi = [Q(n, 112) for n in (36, 28, 27, 21)]
    image = [Q(0)] * 4
    costs = dict.fromkeys(SOURCE, Q(0))
    for i, p in enumerate(pi):
        for s, q in SOURCE.items():
            j, b = dest[i, s]
            image[j] += p * q
            costs[s] += p * b
    rate = sum(SOURCE[s] * costs[s] for s in SOURCE)
    if sum(pi) != 1 or image != pi or costs["A"] != Q(3, 7) or rate != Q(23, 28):
        raise ValueError((pi, image, costs))
    entropy = -sum(p * log2(p) for p in SOURCE.values())
    print(f"32768 inverse checks, A={costs['A']}, B={costs['B']}, "
          f"rate={rate}, entropy={entropy:.6f}, gap={float(rate)-entropy:.6f}")

    # In this example every prefix fits in the primary 11-bit table.
    for suffix in range(8):
        state, stream = format(1280, "011b"), format(suffix, "03b")
        symbols, reads = "", []
        for _ in range(4):
            before = len(stream)
            s, state, stream = decode(state, stream)
            symbols += s
            reads.append(before - len(stream))
        if (symbols, reads, int(state, 2), stream) != ("AAAB", [0, 1, 0, 2], suffix, ""):
            raise ValueError(suffix)
    print("8 of 8 inputs match the fused entry")


if __name__ == "__main__":
    main()
