<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# How one lookup can decode four symbols

[中文推导](DUALITY.zh-CN.md) · [中文首页](../README.zh-CN.md) · [Block format](BLOCK_FORMAT.md) · [File layout (中文)](FORMAT.md) · [Fixed examples](../tests/vectors/README.md)

Start with a tANS table of `2^B` slots. Each address is a path of `B` bits in a complete binary tree. This is a view of the state address space. A transition can consume a different number of input bits at each step.

DHC assigns variable-depth prefixes to groups of states. The suffix of a short prefix can carry enough information to predict additional symbols. The decoder precomputes these transitions, then reads a single entry at runtime.

![Four transitions and the single entry they produce for the AAAB example](images/lookup.svg)


## Two prefixes per transition

Let `L = 2^B` and let `F` be a symbol's normalized frequency. A subchannel covers `2^j` state positions. Its global prefix `c` has length `k = B − j` and its symbol-side prefix `sigma` has length `ell`. The global prefix identifies the symbol and the subchannel. The symbol-side prefix identifies the subchannel within that symbol.

![Global and symbol-specific prefix trees](images/prefixes.svg)

With `r` the `j`-bit suffix and `u` the next `b = k − ell` input bits, a transition can be written in coordinates with the state offset removed

```text
x = (c << j) + r
y = (((sigma << j) + r) << b) + u
0 <= r < 2^j, 0 <= u < 2^b
```

Decoding identifies the global prefix, preserves the suffix and reads `b` bits. Encoding knows the symbol, finds the symbol-side interval, writes the low `b` bits and restores the global prefix. The implementation adds the state offset and uses its encoder state table for addressing.

In the example, global prefix `10` maps to A's `00` and reads zero bits. Global prefix `00` maps to A's `1` and reads one bit. The full global prefix partition covers `L` states, and the intervals for a symbol cover `F` states.

For `L/2 < F < L`, the subchannel width is at most `L − F`. Thus `j ≤ floor(log₂(L − F))` and `k ≥ ceil(−log₂(1 − F/L))`. At probability 0.8 the minimum global prefix length is three. The number of new bits is still `k − ell` and can be zero. The builder splits the dominant interval and includes every leaf in tree construction.

## Zero-bit transitions

The ideal information of a symbol is `−log₂ p`. The state carries information between steps, allowing the average bit cost over a sequence to be fractional. For a ¾–¼ distribution, `H₀ ≈ 0.8113` bits per symbol. Archive headers, model descriptions and terminal states also occupy space.

A zero-bit transition can change the state in either direction. Detecting a cycle requires following the zero-bit edges. The [skew tests](../tests/test_skew.c) enumerate states for selected models, check zero-bit edges for cycles and search for states reachable from the encoder's initial state. These checks cover the selected models. A proof for every possible histogram remains open.

The decoder advances by the declared output length of each segment. Ordinary entries emit symbols even when they read zero bits. A secondary-table redirect can emit zero bytes before entering a symbol table. The decoder checks the final state and bitstream bounds.

## References

- D. A. Huffman, 1952, [A Method for the Construction of Minimum-Redundancy Codes](https://doi.org/10.1109/JRPROC.1952.273898).
- J. Duda, 2013, [Asymmetric numeral systems](https://arxiv.org/abs/1311.2540).

## A worked example

For `AAAB` repeated 1,024 times, the 14-bit model has 16,384 positions. The [model builder](../src/lib/core/dhc_model.c) assigns three subchannels to A and two to B. The two A leaves `10` and `11` share the prefix `1`. A leaf of depth `k` covers `2^(14 − k)` positions. The prefix is part of the state address, so its length can differ from the number of new bits consumed.

| State prefix | Symbol | Full state slots | Primary indices | New bits for this single step |
| --- | --- | ---: | --- | ---: |
| `00` | A | 4,096 | 0–511 | 1 |
| `010` | B | 2,048 | 512–767 | 2 |
| `011` | B | 2,048 | 768–1,023 | 2 |
| `10` | A | 4,096 | 1,024–1,535 | 0 |
| `11` | A | 4,096 | 1,536–2,047 | 0 |

Consider index `1280 = 10100000000₂`. Let `x` be the next bit in the stream, and let `y` be the value of the following two bits. The four ordinary transitions are

```text
1280         -> A, read 0 bits -> 256
256          -> A, read 1 bit  -> 1536 + x
1536 + x     -> A, read 0 bits -> 512 + x
512 + x      -> B, read 2 bits -> 4x + y
```

All eight possible three-bit inputs produce `AAAB`. The merged entry stores `syms = 0x42414141` in little-endian order, `outLen = 4`, `nbBits = 3` and `newBase = 0`. The decoder writes the bytes and adds the next three bits to zero. The example describes this particular entry. Other states in the same model can emit different sequences.

## When can two steps be combined?

[build_dec_tables](../src/lib/core/dhc_decode_engine.c) first builds single-step entries. Each 8-byte entry describes a successor range. A transition with base `a` and `b` bits still to read can reach any index in `[a, a + 2^b)`. A group of adjacent entries belonging to the same subchannel has a shared output symbol and bit count. Their successor bases increase by a fixed stride.

Suppose the second step consumes `c` bits. For any offset `u` in the first range, the second base is `base₂(a) + u × 2^c`. With new bits `v` the final index becomes

```text
base₂(a) + (u << c) + v = base₂(a) + read_bits(b + c)
```

The builder can append the second symbol and defer the combined read. The code checks `a < main_size` and `sub_run[a] >= b`. Alignment guarantees that the entire candidate range lies within one run. Equal output bytes alone would be insufficient if the bases or the read widths differed. A lookup can combine up to four steps.

Long prefixes use a secondary table. Its entrance in the primary table has zero output and consumes the extra index bits. A known redirect may be folded into the preceding step without appending a symbol. Once the next base points beyond the original primary table, merging stops. At segment ends the decoder writes only the bytes that fit. The [counter](../benchmarks/count_lookups.c) counts actual pointer advances, including zero-byte transitions.

The portable builder processes aligned ranges for skewed blocks. With more than 64 subchannels and at least three payload bits per input byte, it checks entries individually to avoid repeatedly saving and restoring short ranges. The vectorized builder checks eight candidates at a time with masked AVX-512 gathers. All paths use the same fusion rule and the same unmerged primary table. On pages that use the single-symbol table, the builder writes both ends of each run first. A singleton gets the same value twice. All larger runs have an even number of interior entries, which can be filled in pairs.

To check the final state, the decoder replays only the steps that contributed output to the end of the segment. A secondary entry can start a fused lookup. Its original step always emits one byte and returns to the primary table, so its backup needs only the primary base and the bit count. These fit in 16 bits. The active entry still occupies eight bytes. At B = 14, the maximum of 2,560 secondary entries saves 15,360 bytes of scratch space. See the [lookup regression test](../tests/test_lookup.c).

A lookup means **one logical decoder step**. The [x86-64 decoding loop](../src/lib/core/dhc_decode_x86.h) loads fields of that entry separately. Four-stream interleaving schedules independent steps across streams and never combines bytes from different streams into one entry.

## From input bytes to the table

DHC models individual byte frequencies. Two blocks with the same histogram have the same input to the frequency model even if one contains repeated strings and the other is shuffled. This is useful for studying the cost of representing a byte distribution. A dictionary or sequence matcher would use additional information.

### 1. Pick a representation

The [file pipeline](../src/lib/dhc_stream.c) uses 128 KiB blocks by default. One thread performs the actual coding. For larger multi-block jobs, when the memory budget allows, the input and output workers overlap I/O with that work using one-block lookahead. Four ANS streams refer to four states in the codec, independent of the number of worker threads.

The [block encoder](../src/lib/core/dhc_compress.c) immediately stores a single repeated symbol as RLE. Otherwise, it attempts to build an ANS block and compares its complete size against RAW, including prefix, frequency table, payloads and trailer. RAW wins ties and is the fallback when the ANS representation cannot be built. An empty file has no blocks.

### 2. Quantize the histogram

For a block of `N` bytes, let `c[s]` count byte `s`. The default precision is `B = 14`, so the model allocates `L = 2^B = 16,384` states. Each present symbol gets a positive frequency `F[s]`. Absent symbols have zero frequency. The reconstructed frequencies sum to `L`.

The [normalizer](../src/lib/core/dhc_subchannel.c) starts with the integer estimate

```text
target[s] = max(1, floor((c[s] × L + floor(N / 2)) / N))
```

for each present byte. One encoder rule breaks half-state ties downward. At B = 10 on a full 4,096-byte page with at least 128 different symbols and a peak count of at most 1,024, use `floor(N / 4)` in place of `floor(N / 2)`. The decoder reads the resulting levels directly. The encoder maps estimates to a shared set of frequency levels, then adjusts the assignments to remove excess or fill a deficit. Within the interval `(2^s, 2^(s+1)]` the level spacing is `2^k`, with `k = clamp(floor((s + 2 − DHC_QDENS_LOG2) / 2), 0, s)`. The implementation uses `DHC_QDENS_LOG2 = 2`. The archive records level indices rather than the full histogram.

For example, a 4,096-byte block containing 3,072 zero bytes and 1,024 one bytes has targets 12,288 and 4,096. Both occur in the level table. The checked-in [MULTI example](../tests/vectors/multi.dhc) places a one after every three zeros and exercises this distribution.

### 3. Rebuild the same model on both sides

The encoder and decoder share [dhc_build_model](../src/lib/core/dhc_model.c). The encoder also requests symbol transforms used for the state transitions.

1. For each nonzero frequency, the precomputed table supplies subchannels. A subchannel covers `2^j` state entries. Its symbol-side prefix is `sigma` with length `ell`.
2. For a non-power-of-two frequency `F`, let `b = floor(log₂ F)`. Split the count into `M = 2^(b+1) − F` and `H = F − M`. The binary decomposition of each part determines the subchannel sizes. Power-of-two levels use a separate template.
3. For `L/2 < F < L`, cap subchannel width at `2^floor(log₂(L − F))`. The minimum state prefix length is `B − floor(log₂(L − F)) = ceil(−log₂(1 − F/L))`. For `L/2 < F < 3L/4`, both `M = L − F` and `H = 2F − L` are below `L/2`, so the largest power of two in either expansion is at most `L/4`. These templates already meet the two-bit minimum. Starting at `3L/4`, use the following split. Keep the short remainder intervals and split the wide intervals on the zero-bit side into equal pieces. Emit these pieces in ascending `sigma` order, recomputing their ordering keys. Equal buckets preserve input order. A split decreases `j` and increases `ell` by the same amount, preserving the number of bits consumed on that step.
4. All leaves enter the [prefix tree](../src/lib/core/dhc_tree.c) at layer `B − j` and merge to the root. Leaves are stably bucketed by the high four bits. The backward merge compares full keys at the cursors and places a tied parent before its leaf. Tree folding uses `min(DHC_K_CUT, DHC_MAIN_BITS)`. The decoder indexes its primary lookup table with `min(B, DHC_MAIN_BITS)` bits. For the defaults this gives an 11-bit lookup, or 2,048 primary entries. Longer codes use secondary entries.

Changing level spacing, ordering within ties, the width cap or prefix assignment can change the decoder's interpretation of old data. Exercise the fixed test vectors before changing any of these rules.

### 4. Interleave four states

The [encoder](../src/lib/core/dhc_encode_engine.c) splits the source into consecutive segments of at most `ceil(N / 4)` bytes. It processes each segment backward from an initial state `L` and interleaves steps for four streams. For the current symbol transform `t` the core update is

```text
bits = (state + t.deltaNbBits) >> 16
emit the low bits of state
state = state_table[(state >> bits) + t.deltaFindState]
```

Each nonempty stream writes the final state and a bitstream end marker. The encoder can omit leading zero bits in the emitted order. The matching reload path supplies zeros when reaching the physical beginning. The four byte lengths are recoverable from the block length and a compact [trailer](../src/lib/format/dhc_stream_sizes.c).

The [decoder](../src/lib/core/dhc_decode_engine.c) reconstructs the tables, reads each final state and fills each destination segment in forward order. The main loop processes several streams together. Close to a segment end it switches to fewer streams and then a bounded tail. Each segment has an exact output bound.

### Independent 4 KiB pages

The optional page encoder sets B = 10. All 1,024 states fit in one primary table. The decoder skips secondary-table depth propagation at precisions up to the primary table width. For B = 10 and lengths from 64 to 4,096 bytes it can also skip lookahead and emit a single byte on each lookup. This path requires at least 24 subchannels. It uses four-byte entries on ARM64 and eight-byte entries elsewhere.

Short payloads benefit from decoding several symbols at once. The decoder chooses lookahead when the combined four streams use fewer than 1.5 bits per output byte on ARM64 or 2 bits elsewhere. These thresholds are empirical. The choice affects only decoding work. Both paths use the same prefix tree, enforce segment bounds and check the final states and remaining bits. RAW and RLE have their own paths.

## Interpret the entropy comparison

For a block with empirical proportions `p[s] = c[s] / N`, its zero-order entropy is `H₀ = −Σ p[s] log₂ p[s]` over present symbols. The reference fraction of the original file size is

```text
Σ (Nᵢ × H₀ᵢ) / (8 × Σ Nᵢ)
```

This expression assumes that the decoder knows each block's distribution. Actual archives also transmit frequency information, indexes, headers and terminal states. The difference from this reference is measured in **percentage points**. It is not a universal lower bound on the size achievable with other models.

See the [measurement method](BENCHMARKS.md) and the [standalone entropy calculation](../benchmarks/entropy_reference.py). This document explains the implementation. The format guide and test vectors describe v0.
