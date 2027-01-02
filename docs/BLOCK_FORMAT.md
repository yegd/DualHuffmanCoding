<!-- SPDX-License-Identifier: MIT -->

# DHC v0 block format

[简体中文](BLOCK_FORMAT.zh-CN.md) · [File header and index (中文)](FORMAT.md#从索引定位完整块) · [C API](API.md#independent-blocks) · [Flow diagrams](API.md#model-preparation) · [Algorithm](ALGORITHM.md) · [Test vectors](../tests/vectors/README.md)

**To decode a complete block, supply its starting address and exact compressed length in bytes.** The prefix gives the decoded length. The file index or enclosing container supplies the compressed length. The decoder uses the last byte of a MULTI block to locate the four streams, so passing the buffer capacity in place of the block length can change the result.

Start with the [ten-byte example](#ten-byte-example). To implement a decoder, parse the [block prefix](#block-prefix), [frequency segment](#frequency-segment-and-precision) and [stream sizes](#locating-the-four-streams), then [build the state table](#building-the-state-table) and [decode each stream](#reading-bits-and-checking-termination). An encoder can [use the same table in reverse](#encoding-with-the-same-table). Check the implementation against the [fixed vectors](#checking-the-fixed-vectors).

This document describes v0 as implemented in the current beta. Compatibility across releases is not guaranteed. See the [file format (中文)](FORMAT.md). Offsets start at 0. Bit 0 is the least significant bit of a byte. Byte strings are hexadecimal. Lengths and offsets are decimal. The interval `[a,b)` includes a and excludes b. The range `a…b`, written as `a .. b` in pseudocode, includes both endpoints. The operator `^` denotes exponentiation.

## Choosing the input

| Input | Byte layout | What the decoder also needs |
| --- | --- | --- |
| Complete block, `dhc_block_*` | Prefix and the body for that block type | Exact block length and output capacity |
| Standalone frequency segment, `dhc_frequency_read` / `dhc_frequency_write` | From the index of the last symbol with a nonzero level through the padding bits | Exact segment length and templates covering the required precision |
| Shared-model payload, `dhc_payload_*` | Four ANS streams and their size trailer | Exact payload length, exact decoded length and the same model as the encoder |

```text
RAW       [prefix][original bytes]
RLE       [prefix][symbol]
MULTI     [prefix][frequency segment length][frequency segment][payload]
payload   [stream 0][stream 1][stream 2][stream 3][size trailer]
```

Complete blocks written by the independent block API are self-contained. MULTI includes a frequency segment even when the encoder reuses a prepared table. A shared-model payload consists only of the final part of a MULTI block. It has no marker for RAW or RLE fallback. To share a model across processes, store the frequency segment and rebuild the tables. In-memory tables contain native pointers.

To extract a block from a v0 file, first parse the [header and index](FORMAT.md#从索引定位完整块). Block i starts at the total header length (including the index) plus the compressed lengths of the first i blocks. Index entry i gives its compressed length. In [mixed.dhc](../tests/vectors/mixed.dhc), the header occupies 37 bytes and the two entries are 2 and 5. The RLE block occupies `[37,39)` and the RAW block occupies `[39,44)`.

A block has no version, magic number or checksum. The container should identify the format, delimit each block and check integrity as needed. Associate each shared-model payload with its model. An incorrect model or length can sometimes produce output without an error.

Check the decoded length against local limits before allocating memory. The current C API requires a compressed block length between 1 and `INT_MAX` bytes, inclusive. `dhc_block_content_size` checks only the prefix and basic body length constraints. For MULTI, `dhc_block_read_frequency` also parses the frequency segment and size trailer without decoding the streams. Use the output only after a successful decode. Discard any bytes written on failure.

## Byte order and bit order

| Field | How to read it |
| --- | --- |
| Extended decoded length and extended frequency segment length | Unsigned little-endian integers, least significant byte at the lowest address |
| Frequency segment | Increasing byte addresses, bit 7 through bit 0 within each byte |
| Each nonempty ANS stream | Start at the end marker in the last byte, read toward lower bits, then move to lower byte addresses |
| Regular size trailer | Read the entire trailer as one big-endian integer and extract the marker and fields from the low end |
| Extended size trailer | Read three separate little-endian integers in address order, followed by a separate tag byte |

These conventions are independent of host byte order, pointer width and C structure layout.

## Block prefix

In the first byte, bits 7 and 6 give the block type, bit 5 is the extension flag and bits 4 through 0 form the field `a`. Let `n` be the decoded length in bytes.

| Bit 5 | a | Decoded length and prefix size |
| --- | --- | --- |
| 0 | 0…31 | `n = 2^a`, 1 prefix byte |
| 1 | 0 | `n = 0`, 1 prefix byte |
| 1 | 1…4 | The next a bytes hold n as an unsigned little-endian integer, for a total of `1+a` prefix bytes |
| 1 | 5…31 | Reject |

An extended integer must use the fewest possible bytes. Its most significant byte must be nonzero. Reject the extended form if n is a power of 2. Independent blocks require `n ≤ 2^29`. Blocks in a file also require `1 ≤ n ≤ 2^block_log2`. Parse into an unsigned type wide enough for the field before checking the range.

| Type bits | Type | Body constraints | Complete block example |
| --- | --- | --- | --- |
| `00` | RAW | Exactly n bytes | `21 03 61 62 63` decodes to `abc` |
| `01` | RLE | `n > 0`. The body holds exactly one byte. Repeat it n times | `62 AB 0D 5A` decodes to 3,499 copies of `Z` |
| `10` | Reserved | Reject | — |
| `11` | MULTI | `n > 0`. The body holds the frequency segment length, frequency segment and payload | See the [ten-byte example](#ten-byte-example) |

The only encoding of an empty independent block is `20`. An empty file contains no blocks. `00 5A` decodes to the single byte `5A`. Reject `21 01 5A` because it uses the extended form for a power of 2.

The current C encoder uses RAW for empty input. Its normal path selects RLE when it detects a single distinct symbol. The prepared-table path skips that check. When choosing between MULTI and RAW, the encoder selects MULTI only if the complete block is strictly shorter. The decoder follows the type bits without repeating that comparison.

## Frequency segment and precision

The MULTI prefix is followed by the frequency segment length f in bytes. The count excludes the length field itself. If the first length byte is less than `FF`, it gives f directly. Otherwise, read the next two bytes as a little-endian integer and require a value of at least 255. Check `2 ≤ f ≤ 256` before validating the codewords and model. The length fields for 255 and 256 bytes are `FF FF 00` and `FF 00 01` respectively. Shorter segments always use a single length byte.

Let C be the complete block length, h the prefix length and u the width of the frequency segment length field, all in bytes. Check the remaining space before each read and require `C − h − u > f`. The segment occupies `[h+u, h+u+f)`. All remaining bytes through the end of the block form the payload. A standalone frequency segment contains only the bytes in that interval.

1. The first byte, `last`, is the highest symbol index with a nonzero level. The high four bits of the second byte give the Exp-Golomb parameter `k` in the range 0…14. Continue at bit 3 of this byte, reading from high to low bits and advancing in address order.
2. For each symbol from 0 through `last`, count the zero bits z preceding the first 1. Reject if that 1 is missing. Each codeword occupies `2×z+k+1` bits. Reject it if it exceeds 23 bits or runs past the end of the segment. Read the 1 and the next `z+k` bits together as an unsigned integer x. The quantized level is `level[symbol] = x − 2^k`.
3. The level at `last` must be nonzero. Set all higher symbol levels to 0. The remaining 0…7 bits must all be zero. Reject an extra whole byte even if it is zero.
4. Look up each level in the table below to obtain the representative frequency. Level 0 means the model excludes that symbol. A reused model may assign nonzero levels to symbols absent from the current block.

```text
freq = [0, 1]
for s = 0 .. 14:
    step = 2^floor(s / 2)
    for i = 1 .. (2^s / step):
        append (2^s + i × step) to freq
L = sum(freq[level[symbol]] for symbol = 0 .. 255)
```

The full table has 511 entries, with `freq[0…8] = [0, 1, 2, 3, 4, 6, 8, 10, 12]` and `freq[510] = 32768`. Check that each level is in 0…510 before indexing the table. Accumulate L in an unsigned integer at least 32 bits wide.

- **Independent blocks and standalone frequency segments** require at least two nonzero levels. L must be a power of 2 in the range 16…32,768. Set `B = log₂ L`, in the range 4…15. When reusing a decoding table, compare all 256 levels even if both models have the same B.
- **MULTI blocks in a file** use B from the file header and require `L = 2^B`. The current file decoder also accepts some models with only one nonzero level. For example, in a file with B equal to 4, `C0 03 00 4D 00 10 0A` decodes to one `00` byte. The independent block API returns `DHC_INVALID_FORMAT` for the same block. For interoperability, use RLE for a single-symbol model. RAW and RLE require no model.

To write level v, let `x = v + 2^k`. Emit `floor(log₂ x) − k` zeros, then the binary representation of x starting at its highest set bit. The current encoder chooses the k that minimizes the total codeword bit count, breaking ties in favor of the smaller k. The decoder accepts other valid values of k. Each encoder may choose how to round the original histogram. The decoder uses the stored levels directly.

## Locating the four streams

Let P be the payload length in bytes, including the trailer. Require `P > 0`. Read the last byte, tag. For `00` or `80`, use the last two rows of the table directly. Otherwise compute `t = ctz(tag & 0x7F)`, the number of consecutive zeros starting at the least significant bit. The width w is the number of bits per delta field.

| Condition | Trailer length T in bytes | Field width w in bits |
| --- | ---: | ---: |
| t = 0 | 2 | 5 |
| t = 1 | 1 | 2 |
| t = 2 | 3 | 7 |
| t = 3 | 5 | 12 |
| t = 4 | 4 | 9 |
| t = 5 | 6 | 14 |
| t = 6 | 8 | 19 |
| tag = `00` | 10 | 24 |
| tag = `80` | 13 | 32 |

Check `P ≥ T` before reading the trailer. Both forms supply three unsigned values `z[0..2]`.

- **Regular form.** Read the T trailer bytes as a single big-endian unsigned integer V. The last byte, tag, contains the low 8 bits of V. The lowest `t+1` bits form the marker. Extract three consecutive w-bit fields above it using `z[i] = (V >> (t+1+i×w)) & (2^w−1)`. Use unsigned 64-bit arithmetic.
- **Extended form.** Read the three **little-endian** integers preceding tag in increasing address order. Tag `00` uses 3 bytes per field and `80` uses 4. The tag is separate from the fields.

```text
S = P − T
base = floor(S / 4)
for i = 0 .. 2:
    delta = z[i] / 2                  if z[i] is even
            −1 − floor(z[i] / 2)     otherwise
    size[i] = base + delta
size[3] = S − size[0] − size[1] − size[2]
```

Use signed 64-bit intermediates. Reject if any size lies outside `[0,S]`. The four streams are contiguous in order, starting at the beginning of the payload. **Compute the base from the total stream length S alone. Exclude the trailer.**

To write the trailer, compute `delta = size[i] − base` for each of the first three streams. ZigZag encodes a nonnegative delta as `2 × delta` and a negative delta as `−2 × delta − 1`. The current encoder chooses the shortest trailer that fits all three fields. For a regular trailer, start with `V = 2^t` and OR each field into V after shifting it left by `t+1+i×w` bits. The decoder also accepts wider forms that satisfy the other constraints.

With S equal to 16 and trailer `86`, t is 1. The fields (1, 0, 2) give deltas of (−1, 0, 1) and stream sizes of (3, 4, 5, 4). With S equal to 400 and trailer `18 A9`, t is 0. The fields (20, 2, 3) give stream sizes of (110, 101, 98, 91).

Compute the four **output** ranges separately from the decoded length. Let `span = ceil(n / 4)`. Stream i produces `[min(i×span,n), min((i+1)×span,n))` for i in 0…3. A segment is empty if and only if its compressed stream has length zero. For a decoded length of 5, the segment lengths are 2, 2, 1, 0.

When calling `dhc_payload_decompress` directly, supply the model and an exact decoded size in the range `1 ≤ n ≤ 2^29`. This API also checks `P ≤ floor((n×B + 4×(B+8)) / 8) + 13`, the bound returned by `dhc_payload_compress_bound(B, n)`. Compute the bound with 64-bit integers.

## Building the state table

A reference decoder can build a single table with L entries. The steps below use zero-based states `0…L−1` and emit one byte per transition. The C implementation uses multi-symbol lookups, secondary tables and precomputed data structures. Their memory layout has no effect on the encoded bytes.

### Generating subchannels

Process symbols with nonzero frequencies in increasing symbol order. Let F be the representative frequency of the current symbol and `q = floor(log₂ F)`. A subchannel `(j, ell, sigma)` covers `2^j` states and has an ell-bit symbol-side prefix sigma. Preserve the order in which subchannels are generated within each symbol.

- For F equal to 1 or 2, emit `(q, 0, 0)`.
- If F is a power of 2 and F is at least 4, emit `(q−1, 1, 0)` followed by `(q−1, 1, 1)`.
- For all other F, generate the M part first, then the H part. Number set bits from 0 at the least significant bit.

```text
M = 2^(q+1) − F
H = F − M
p = 2^q
for j in set_bits(M), descending:
    p = p − 2^j
    emit (j, q−j, p >> j)
p = H
for j in set_bits(H), ascending:
    p = p − 2^j
    emit (j, q+1−j, p >> j)
```

When `3L/4 ≤ F < L`, the values are `M = L−F` and `H = 2F−L`. Set `d = floor(log₂ M)` to limit each subchannel to at most `2^d` states. From the list just generated for this symbol, remove entries satisfying both `j+ell = B` and `j ≥ d`. Keep the others in their original order. For sigma from 0 through `floor(H / 2^d)−1` in increasing order, append `(d, B−d, sigma)`. This replaces even the H entries whose width already equals the limit. The sum of `2^j` over this symbol's entries must equal F both before and after replacement.

### Ordering and prefix assignment

Each subchannel is a leaf at depth `D = B−j`. Compute an 8-bit key m for each entry after replacement. The division below rounds down. Use unsigned intermediates at least 64 bits wide before shifting and convert to a signed integer before subtracting 256. The clamp function limits the result to the specified inclusive range.

```text
u = 2 × (2^ell + sigma) + 1
a = ((u × (12×u−1) − 4) × 2^(j+7)) // ((12×u−1) × F)
m = clamp(a − 256, 0, 255)
```

At each depth, **use stable buckets** in ascending order of `m >> 4` for the leaves. Preserve generation order within each bucket. Sorting by the full key can change the code table. Work from the deepest level up to depth 0. At depth D, let A be the list of leaves assigned to this depth and R the list of parents formed by pairing adjacent nodes at depth D+1. R is empty at the deepest level.

1. **D greater than 8.** Place R before A. If R is nonempty and A has at least two entries, compare the absolute distances from the last key in R to the first and last keys in A. Reverse all of A only when its last key is strictly closer. Preserve the order of R.
2. **D equal to 8.** Apply the same stable bucketing by the high four key bits to R, then perform the reverse merge below.
3. **D less than 8.** Keep R in pairing order and perform the reverse merge directly.

The reverse merge fills the result from right to left. Compare only the **full keys** of the current last entries in A and R. Place the entry with the larger key in the rightmost open slot, taking A on ties. Once either list is empty, copy the other list into the remaining slots in its original order.

At every depth greater than 0, the number of nodes must be even. Pair entries 0 and 1, then 2 and 3, and so on in the resulting order. The first child in each pair goes on the left and the second on the right. The parent key is `(m_left + m_right + 1) >> 1`. These parents form R for the next shallower level. At depth 0 exactly one root must remain. Start with the empty prefix at the root, appending 0 for a left edge and 1 for a right edge to obtain each leaf's D-bit prefix c.

### One state transition

For each leaf, iterate over `r = 0…2^j−1`. The following indices must cover all L entries exactly once.

```text
x = (c << j) + r
b = B − j − ell
base = ((sigma << j) + r) << b
table[x] = (symbol, base, b)
```

Look up the current state x, emit the indicated symbol and read b bits as an unsigned integer v. The next state is `base + v`. When b is 0, emit the symbol, set v to 0 and leave the bit cursor in place.

## Reading bits and checking termination

All four streams share the state table. Each stream has its own bit cursor and state. Empty streams have neither an initial state nor an end marker. Apply these steps to each nonempty stream independently.

1. The last byte must be nonzero. Its highest set bit is the end marker. Skip the high padding bits and the marker. Read toward the low bits starting immediately below the marker, moving to bit 7 of the preceding byte at a byte boundary. When reading several bits, the first bit read is the most significant bit of the result.
2. For a stream of m bytes with its marker at bit p of the last byte, there are `8×(m−1)+p` stored bits below the marker. Use a 64-bit count. Reject a stream with fewer than B bits. If it has more than B bits, bit 0 of the first byte must be 1. Read exactly B stored bits as the initial state x. Zero extension is forbidden for this read.
3. Perform one transition per byte in the output segment. During transitions, supply zeros for bits beyond the beginning of this stream. Never read from an adjacent stream. Continue to the specified output length even if all stored bits have been consumed.
4. After the transition for the last actual symbol, the state must be 0 and any unused stored bits must all be zero. For a multi-symbol lookup, count only the symbols actually retained. Concatenate the four segments in their original order.

### Encoding with the same table

In the procedure below, state y starts at 0. The [C encoder](../src/lib/core/dhc_encode_engine.c) uses `state = L + y` internally, so its starting value L corresponds to `y = 0` here. Only the low B bits of the state appear in the stream.

For any symbol s with nonzero frequency, collect the entries `table[x] = (s, base, b)`. Their intervals `[base, base + 2^b)` partition `[0,L)` exactly. Given s and the state y after a decoding step, there is a unique preceding state x and a unique bit sequence for that step. Apply the following procedure separately to each nonempty segment.

```text
y = 0
for s in reversed(segment):
    find x with table[x] = (s, base, b) and base ≤ y < base + 2^b
    append_bits(y − base, b)
    y = x
omit_initial_zero_bits()
append_bits(y, B)
append_bits(1, 1)
pad_to_byte_with_zeros()
```

`append_bits(value, count)` writes count bits, least significant bit first, filling the low bits of the lowest-addressed byte first. `omit_initial_zero_bits` removes only the symbol bits before the first 1 in this stream's write order. If all symbol bits are zero, omit them all. Append the full B-bit state and the end marker immediately after the retained bits. If the prepared model lacks an input symbol, the C API returns `DHC_MODEL_MISMATCH`. The caller decides how to retry.

## Ten-byte example

The complete block `E1 05 03 01 3E E0 12 14 14 AA` decodes to `00 01 01 00 01`. This hand-built MULTI block is valid and useful for testing a decoder. With the same model, the current complete-block encoder chooses the shorter RAW block `21 05 00 01 01 00 01`.

| Block offset | Bytes | Interpretation |
| --- | --- | --- |
| 0…1 | `E1 05` | The type bits are `11`. One extra byte gives the decoded length n of 5 |
| 2 | `03` | The frequency segment occupies 3 bytes |
| 3…5 | `01 3E E0` | last is 1 and k is 3. Both binary codewords are `1110`, giving level 6 twice, followed by four zero padding bits |
| 6…8 | `12 14 14` | Three nonempty streams occupy 1 byte each. Their initial states are 2, 4, 4. The fourth stream is empty |
| 9 | `AA` | t is 1, S is 3 and the base is 0. All three fields are 2, so the stream sizes are 1, 1, 1, 0 |

You can also decode the example in two parts. For `[3,6)`, pass `01 3E E0` to `dhc_frequency_read` and build a decoding table from the result. For `[6,10)`, pass `12 14 14 AA` to `dhc_payload_decompress` with a payload length of 4 and a decoded length of 5.

Both levels are 6 and map to frequency 8, giving L equal to 16 and B equal to 4. All four leaves have j equal to 2 and ell equal to 1. In prefix order `00`, `01`, `10`, `11`, the symbols are 0, 1, 0, 1. Each transition reads 1 bit. The three nonempty streams store only a state and a marker, so every transition reads an implicit zero.

| Stream | State sequence | Output bytes |
| --- | --- | --- |
| 0 | `2 → 4 → 0` | `00 01` |
| 1 | `4 → 0 → 0` | `01 00` |
| 2 | `4 → 0` | `01` |
| 3 | No initial state | Empty |

Apply each change below to the original example in isolation. Rejection means that decoding the complete block fails. Reading the decoded length or frequency segment successfully does not establish that the block is valid.

| Change | Expected result |
| --- | --- |
| Replace the final `AA` with `10 85` and pass a block length of 11 | Same output. A two-byte regular trailer can also encode these three deltas |
| Set offset 5 to `E1` | Reject. The frequency segment has nonzero padding |
| Set offset 6 to `08` | Reject. Only 3 bits remain below the marker, too few for the initial state |
| Set offset 6 to `24` | Reject. More than B bits remain below the marker, but bit 0 of the first stream byte is zero |
| Set offset 6 to `13` | The size query returns 5 and frequency inspection succeeds. Full decoding rejects the block because stream 0 ends in state 4 |
| Set offset 9 to `02` | Reject. The inferred stream sizes 0, 0, 0, 3 disagree with the output segments |

Keep the original block and move the two nonzero levels in the decoder table from symbols `00 01` to `02 03`. `dhc_block_decompress_dtable` returns `DHC_MODEL_MISMATCH`. With the same table, decoding the payload `12 14 14 AA` succeeds and returns 5, producing `02 03 03 02 03`. The container must verify model identity and both lengths before decoding. See the [prepared table example](../examples/block_model.c) and [regression test](../tests/test_block_model.c).

## Checking the fixed vectors

Skip the first 35 bytes of the [standard vector](../tests/vectors/multi.dhc) and the first 34 bytes of the [page vector](../tests/vectors/page-multi.dhc) to obtain two complete blocks. These offsets apply only to these two files. Each block occupies 395 bytes and decodes to `00 00 00 01` repeated 1,024 times. The following table specifies every byte of both blocks.

| Block offset | Length | Standard vector | Page vector |
| --- | ---: | --- | --- |
| 0 | 1 | `CC`, MULTI, decoded length 4,096 | Same |
| 1 | 1 | `04` | Same |
| 2 | 4 | `01 62 FC FE` | `01 42 F3 E0` |
| 6, 103, 200, 297 | 97 per stream | For each stream, repeat `6D DB B6` 32 times and append `01` | Same |
| 394 | 1 | `02` | Same |

In both blocks, the payload spans `[6,395)` and occupies 389 bytes. All three fields of trailer `02` are 0, giving a stream size base of `(389−1)/4 = 97`. The standalone frequency segment occupies `[2,6)`. In the standard vector, k is 6, levels 318 and 190 map to 12,288 and 4,096, and B is 14. In the page vector, k is 4, levels 78 and 46 map to 768 and 256, and B is 10. The payload bytes are identical, so they cannot identify the model on their own.

For stream 0 of the standard vector, the prefix tree has the following leaves in prefix order. States and numeric values are decimal. Prefixes and bits read are binary.

| Prefix | Symbol | j | ell | sigma | Sort key m |
| --- | ---: | ---: | ---: | ---: | ---: |
| `00` | 0 | 12 | 1 | 1 | 40 |
| `010` | 1 | 11 | 1 | 0 | 59 |
| `011` | 1 | 11 | 1 | 1 | 188 |
| `10` | 0 | 12 | 2 | 0 | 126 |
| `11` | 0 | 12 | 2 | 1 | 212 |

Reading 14 bits backward from the marker in the last byte `01` gives an initial state of 11,702. The first four steps can help pinpoint errors in bit order or state transitions.

| Current state | Output | Bits read | Next state |
| ---: | ---: | --- | ---: |
| 11,702 | 0 | None | 3,510 |
| 3,510 | 0 | `1` | 15,213 |
| 15,213 | 0 | None | 7,021 |
| 7,021 | 1 | `10` | 11,702 |

See the C implementation of the [prefix](../src/lib/format/dhc_block_format.c), [frequency segment](../src/lib/format/dhc_frequency.c), [trailer](../src/lib/format/dhc_stream_sizes.c), [subchannels](../src/lib/core/dhc_subchannel.c), [prefix tree](../src/lib/core/dhc_tree.c), [bit I/O](../src/lib/core/dhc_bitstream.h), [encoder](../src/lib/core/dhc_encode_engine.c) and [decoder](../src/lib/core/dhc_decode_engine.c).
