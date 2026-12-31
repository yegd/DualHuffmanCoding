# Dual Huffman Coding

**An asymmetric numeral system based on paired prefix codes**

叶国栋 · 开源软件与实时系统教育部工程研究中心

Technical report · 31 December 2026 · DHC 0.0.0 · Format v0 · Benchmark source `cdf4c2e`

[Project](../../README.md) · [简体中文](DHC.zh-CN.md) · [PDF](DHC.pdf) · [Reproduction materials](README.md)

## Abstract

A byte of probability 3/4 carries about 0.415 bits of information. How can a table decoder exploit this skew while reading only whole bits? Dual Huffman Coding (DHC) partitions the state space of a tabled asymmetric numeral system (tANS) into aligned binary intervals. Each interval pairs a leaf in a global prefix tree with a leaf in a tree for one symbol. Decoding replaces the prefix, keeps the suffix and reads the difference in prefix lengths. When a set of successor states emits the same bytes and advances its base at a fixed stride, the builder can combine several steps into one entry.

We prove a one-step bijection, a sufficient condition for combining entries and the sibling property of both trees under state-count weights. An exact stationary calculation for a fixed binary model gives 23/28 logical bits per independent source symbol. A separate implementation check covers 1,728 global trees and 10,092 symbol-specific trees. On an Intel Core Ultra 5 225H, a GCC build decoded 128 KiB blocks at 5.77 times the throughput of FSE on Proba80 and 1.68 times on Silesia. In a separate paired experiment, table fusion increased median Silesia decode throughput by 21.3%.

**Keywords**　entropy coding, prefix codes, Huffman trees, asymmetric numeral systems, state occupancy, multi-symbol decoding

## 1　Problem and scope

Consider a source that produces A with probability 3/4 and B with probability 1/4. A binary Huffman code for individual symbols spends one bit on each. The entropy is 0.811278 bits per symbol [1, 2]. The gap of 0.188722 bits reflects the integral lengths of the single-symbol code. Grouping symbols into words can narrow it, but a binary word of length $m$ has up to $2^m$ possible values.

DHC retains a finite state. The encoder can carry part of the information forward in this state. The decoder can sometimes emit a byte without consuming a fresh bit. We examine three questions.

1. How can two prefix partitions cover the state space so that a step has an exact inverse?
2. With fixed symbol frequencies, how does the ordering of intervals affect bit cost and successor states?
3. What can the builder infer about future outputs from the current state alone?

The model uses the histogram of individual bytes in each block. It does not search for repeated strings. A fixed trace illustrates transitions, a random source supports an expectation calculation, and file benchmarks measure execution time. Each kind of evidence answers a different question.

## 2　Background and terminology

Huffman's binary construction [2] repeatedly combines the two least-weight nodes to obtain a prefix code of minimum mean length. Gallager [3] gives an equivalent structural criterion. Arithmetic coding represents a sequence by progressively refining an interval. In Duda's ANS [4], an integer state and a stream jointly retain information. The tabled form admits many state arrangements for the same frequencies. Results on redundancy for particular initialization methods [5] depend on their hypotheses. We do not transfer those bounds to DHC.

The reference implementation is the bundled Finite State Entropy (FSE 0.9.0) [6]. It reserves positions for specially marked low-frequency symbols, then spreads the rest with a fixed step. DHC places aligned intervals of consecutive states. Both can use a frequency threshold to determine how many bits to shift out and a table to select the new state. The implementations also differ in frequency precision, block representation and execution paths. Comparing them cannot isolate the effect of state arrangement alone.

“Dual” denotes two descriptions of the same subchannel, one global and one conditional on the symbol. The encoder and decoder exchange the prefixes in opposite directions. There is one global tree and one local tree per present symbol. Section 5 specifies the weights behind the name “Huffman”. The two sides need not have identical access frequencies.

## 3　State partitions and paired prefixes

Let $B$ be the precision and $L=2^B$. Remove the implementation offset $L$ and number states from 0 to $L-1$. Each present byte $s$ has a positive integer frequency $F_s$, with $\sum_s F_s=L$. Write $p_s$ for the source probability and $q_s=F_s/L$ for the model probability.

| Symbol | Meaning |
| --- | --- |
| $i$ | Subchannel index within symbol $s$ |
| $w_{si}=2^j$ | Number of full states in the global interval |
| $G,S$ | Global and local prefixes, also their unsigned integer values |
| $k=B-j,\ \ell$ | Corresponding lengths including leading zeros |
| $b=k-\ell$ | Logical bits consumed by a step |
| $r,u$ | Retained $j$-bit suffix and new $b$-bit integer |

A global leaf covers $[G2^j,(G+1)2^j)$. Global prefixes are prefix-free. For each fixed symbol the local prefixes are prefix-free as well. The coverage conditions are

$$
\sum_{s,i}2^{-k_{si}}=1,\qquad
\sum_i 2^{-\ell_{si}}=1\quad(\text{each }s),\qquad
\sum_i w_{si}=F_s .
$$

The first two identities are Kraft equalities for the global tree and for each local tree. The third fixes the global share of each symbol. The full local interval contains $2^{B-\ell}=w_{si}2^b$ states. The factor between the two interval sizes determines the number of bits to read.

![Figure 1. Each row pairs a global leaf with a leaf local to A or B.](../images/prefixes.svg)

For a block of 3,072 A's and 1,024 B's at $B=14$, the frequencies are $F_A=12{,}288$ and $F_B=4{,}096$. Read Figure 1 from the two outer roots toward the middle.

| Byte | Global | Local | Global states | Local states | Bits |
| --- | --- | --- | ---: | ---: | ---: |
| A | `10` | `00` | 4,096 | 4,096 | 0 |
| A | `11` | `01` | 4,096 | 4,096 | 0 |
| A | `00` | `1` | 4,096 | 8,192 | 1 |
| B | `010` | `0` | 2,048 | 8,192 | 2 |
| B | `011` | `1` | 2,048 | 8,192 | 2 |

Both A and B have a local total of 16,384 states. Only the global column sums over the entire alphabet.

## 4　From a histogram to subchannels

### 4.1　Quantization

For a block of $N$ bytes and a positive count $c_s$, the [normalizer](../../src/lib/core/dhc_subchannel.c) first computes

$$
t_s=\max\left(1,\left\lfloor\frac{c_sL+\lfloor N/2\rfloor}{N}\right\rfloor\right).
$$

The current page encoder changes one tie rule relative to the original benchmark. At $B=10$, $N=4096$, at least 128 distinct bytes and a maximum count at most 1024, it substitutes $N/4$ for $N/2$ in the numerator. This rounds half states down. For example, six occurrences initially receive one state. The transmitted levels fully describe the result.

It maps these targets to predefined levels. The current density parameter is 2. The spacing on $(2^a,2^{a+1}]$ is $2^{\lfloor a/2\rfloor}$. When the sum exceeds $L$, the algorithm selects an occupied level to lower and favors its members with smaller raw counts. It adjusts in the other direction for a deficit. Tie handling contributes to the final model. The block stores level information so the decoder can reconstruct the model directly.

Quantization reduces the number of possible frequencies and introduces model error. The construction below starts with legal $F_s$ and requires no global optimality assumption about quantization.

### 4.2　Two adjacent bit counts

Fix $F$ and let $a=\lfloor\log_2 F\rfloor$ and $D=2^a$. Form two widths

$$
M=2D-F,\qquad H=2F-2D,\qquad M+H=F.
$$

Here $H$ denotes a width. Entropy has an argument, for example $H(S)$. Expand each of $M,H$ into distinct powers $2^j$. Set $\ell=a-j$ for a term of $M$ and $\ell=a+1-j$ for one of $H$. The logical bit counts are $B-a$ and $B-a-1$. Both are nonnegative for a block with more than one symbol.

$$
\sum_i2^{-\ell_i}=\frac{M}{D}+\frac{H}{2D}=1.
$$

Partition the local unit interval at $H/(2D)$. Place the larger pieces first, from the left edge inward for $H$ and from the right edge inward for $M$. Earlier pieces have lengths that are multiples of the next length. Every piece therefore starts at a binary-aligned boundary. Its first $\ell$ address bits give its prefix. Skip empty segments.

For $F=12$, $D=8$, $M=4$ and $H=8$. Each segment initially covers half the local space. With $B=4$, the cap in Section 8 is four. The left piece of weight eight splits into two fours, while the right piece stays at four. This reproduces the A tree in Figure 1 at smaller precision.

For powers of two the current template assigns a single empty local prefix at $F=1,2$. Larger powers split evenly with prefixes `0` and `1`. Halving an interval increases both prefix lengths by one, preserving the bit count.

## 5　The Huffman property on both sides

### 5.1　Weights and ordering

Give each leaf weight $w=2^j$ and each internal node the sum of its descendant leaf weights. The global weight is $L$ and the local weight for symbol $s$ is $F_s$. Divide by the respective totals to obtain probability distributions.

The [builder](../../src/lib/core/dhc_tree.c) places leaves at depth $k=B-j$ and pairs nodes within a layer, starting at the greatest depth. Two nodes at depth $k$ become one parent at depth $k-1$. Each layer has an even number of available nodes because the total space and all shallower nodes occupy even numbers of units of this depth. One node remains at the root.

To resolve ties, the code uses an 8-bit ordering key. With $z=2(2^\ell+S)+1$, the integer expression in `s_calc_code_c` is

$$
m=\operatorname{clip}_{[0,255]}\left(
\left\lfloor \frac{[z(12z-1)-4]\,2^{j+7}}{(12z-1)F}\right\rfloor-256
\right).
$$

The builder uses buckets and within-layer merges. Parent keys are rounded-up means of child keys. The key controls placement. The weight in the Huffman criterion remains $w$. Exchanging equal-weight nodes at a fixed depth can change transitions, so the encoder and decoder must reproduce the same ordering.

The implementation stores each layer in one contiguous array, so adjacent entries are an implicit sibling pair and the parent number follows from the merge order. It keeps node references and keys in separate columns, then reuses the key column for final prefixes. At ordinary levels, a stable bucket pass uses the high four key bits and preserves input order within each bucket. A backward linear pass compares full eight-bit keys at the two cursors. Equal keys place the parent before the leaf. This rule does not require either input to be fully sorted. The maximum folded depth is recovered by primary-table slot instead of being propagated through every node. This removes the explicit child and per-node depth arrays while preserving stable buckets, the strict seam-reversal rule and tie ordering. The [updated workspace bounds](../OPTIMIZATION.zh-CN.md) give 9,783 bytes of tree scratch at $B=14$ and 5,407 bytes at $B=10$. They follow from the fixed sum of frequencies and the minimum frequency needed for each template size.

### 5.2　Proposition 1 and proof

**Proposition 1.** The complete binary trees from Section 4 and their interval-preserving bisections satisfy the sibling property under the state-count weights above. A single-leaf tree is the trivial code.

**Proof.** List non-root nodes in increasing depth and, within each layer, from left to right. Fullness puts siblings next to one another. It suffices to show that the weights in this list never increase [3].

At depth $d$, every global node covers $2^{B-d}$ full states. All nodes on a layer have equal weight and the next layer halves that weight. For a local tree, put a density on the unit interval. Let $t=H/(2D)$. Use density $2D$ on $[0,t)$ and $D$ on $[t,1)$. In either segment the density times the leaf length $2^{-\ell}$ equals $2^j$. By additivity an internal node also has weight equal to the integral over its interval.

The density never increases from left to right, so equal-length intervals at the same depth have nonincreasing weights. Every node at depth $d$ weighs at least $D2^{-d}$. Every node one level deeper weighs at most $2D2^{-(d+1)}=D2^{-d}$. The order therefore holds across layers too. Powers of two use a constant density. Bisection preserves the integral representation. This proves the claim.

The claim concerns two codes with specified subchannel weights. The source and the transition table jointly determine the actual visitation frequencies. Minimizing two weighted lengths separately gives no optimality guarantee for their difference, the block redundancy or execution time.

### 5.3　Independent implementation check

The [checker](verify_trees.c) invokes the project's subchannel and tree builders. It reconstructs the trees independently from the final prefixes and checks for overlap, missing siblings, incorrect total weights, negative bit counts and violations of the stated order. For every available $0<F<L$ at $B=4,\ldots,15$, it gives one symbol weight $F$ and assigns each set bit of $L-F$ to a different symbol.

All 1,728 models passed, covering 1,728 global and 10,092 local trees. The designated symbol had at least 75% of the weight in 252 models. This finite test uses one complement per target level. Failure of a particular ordering alone would not rule out every other ordering.

## 6　State transitions and invertibility

### 6.1　Proposition 2 and inverse

**Proposition 2.** Suppose the global and local prefix codes are complete and each pair satisfies $k\ge\ell$. There is a bijection between a full current state with its required input bits and a symbol with a full successor state.

**Proof.** Given the current state $x$, its global prefix uniquely selects $(s,i)$. Write $x$ as the prefix followed by the retained suffix. Interpret the next $b$ bits in decoder order as an integer $u$. Then

$$
x=G2^j+r,\qquad y=(S2^j+r)2^b+u,
$$

where $0\le r<2^j$ and $0\le u<2^b$. For $b=0$ the bit string is empty and $u=0$. Since $\ell+j+b=B$, the successor $y$ fits exactly in $B$ bits.

Conversely, given $s,y$, the unique local prefix of $y$ in the tree of $s$ determines $G,j,b$. Recover

$$
u=y\bmod 2^b,\qquad
r=\lfloor y/2^b\rfloor\bmod 2^j,\qquad
x=G2^j+r .
$$

Substitution recovers each bit. The subchannels are disjoint and $\sum_i2^{j_i+b_i}=L$ for each $s$, so the mapping covers every $(s,y)$. This proves the claim.

With a known model, initial state, symbol count and stream boundaries, the encoder processes symbols backward. Decoding starts from the stored final encoder state and undoes each step in reverse order. Induction gives recovery of the segment. Parsing, omitted zeros and checksums have additional requirements in the [format specification](../FORMAT.md) and [test vectors](../../tests/vectors/README.md).

### 6.2　Implementing the transition without a tree walk

Set $z=L+y$ and $h=B-a$. The encoder emits $h$ bits, reduced by one when $z<F2^h$. For a non-power-of-two frequency the threshold occurs at local position $F/D-1=H/(2D)$, exactly the segment boundary. For a power of two the threshold is $L$, so no reduction occurs.

Let $C_s=\sum_{t<s}F_t$. The shifted value $\lfloor z/2^b\rfloor$ lies in $[F,2F)$, giving a table index in $[C_s,C_s+F)$. The case $b=h$ covers $[F,2D)$ and $b=h-1$ covers $[2D,2F)$. This is why only $F$ table entries are needed for this symbol.

```text
encode(s, y)
    z = L + y
    b = h[s] - int(z < F[s] * 2^h[s])
    emit_low_bits(z, b)
    return state_table[(z >> b) + C[s] - F[s]] - L

decode(x)
    (s, b, base) = single_step[x]
    return (s, base + read_bits(b))
```

This pseudocode uses full states. The [encoder](../../src/lib/core/dhc_encode_engine.c) folds the condition into `deltaNbBits` and keeps the offset in the register. The [decoder](../../src/lib/core/dhc_decode_engine.c) uses a primary table and secondary tables allocated as needed.

## 7　Ideal information and actual bit costs

### 7.1　Interpreting the difference

In this section $S$ denotes a random symbol and $I$ its subchannel. For any joint event of positive probability, the product rule and the entropy chain rule [1] give

$$
-\log_2 P(s,i)+\log_2 P(i\mid s)=-\log_2 P(s),
$$

$$
H(S,I)-H(I\mid S)=H(S).
$$

These are identities for ideal real-valued lengths under one joint distribution. The implementation uses integer differences $k-\ell$. With actual visit counts $n_{si}$ the logical bit count is exactly $\sum_{s,i}n_{si}(k_{si}-\ell_{si})$. Substituting state widths for visits generally changes the answer.

### 7.2　An exact stationary example

Fix the table in Figure 1. At each encoder step independently draw A or B with probability 3/4 or 1/4. Each row is indexed by the leading pair of bits in the pre-encoding state $y$. Each cell gives the leading pair in the resulting state $x$ and the number of emitted bits. By Proposition 2 no lower bit affects either value. The 16,384 states therefore reduce exactly to four classes for these observables.

| Before | After A | After B | Stationary mass |
| --- | --- | --- | ---: |
| `00` | `10`, 0 bits | `01`, 2 bits | 36/112 |
| `01` | `11`, 0 bits | `01`, 2 bits | 28/112 |
| `10` | `00`, 1 bit | `01`, 2 bits | 27/112 |
| `11` | `00`, 1 bit | `01`, 2 bits | 21/112 |

Write the masses as $v_0,v_1,v_2,v_3$. Encoding B always reaches `01`, so $v_1=1/4$. Using $v_2=3v_0/4$, $v_3=3v_1/4$ and $v_0=3(v_2+v_3)/4$ gives the normalized solution above. All four classes communicate and `01` has a self-loop. The finite chain converges to a unique stationary distribution.

All three A leaves have equal global width. Averaging by width gives 1/3 bit. But encoding A emits one bit only from `10` or `11`. The incoming symbol is independent of the preceding encoder state, so

$$
E[b\mid A]=v_2+v_3=3/7,\qquad
E[b]=\tfrac34\cdot\tfrac37+\tfrac14\cdot2=\tfrac{23}{28}.
$$

The result is **0.821429 bits per symbol**, exceeding the source entropy of 0.811278 by 0.010150. A's conditional mean of 0.428571 differs from its self-information of 0.415037. The [example script](verify_example.py) checks 32,768 inversions and the four-class reduction over both symbols and all 14-bit states, then verifies the balance equations with rational arithmetic. The calculation assumes a fixed model and independent draws. A periodic `AAAB` string does not satisfy that assumption.

### 7.3　Stationary redundancy

Let $Y$ be the state before encoding, $X$ the state after encoding and $U$ the emitted bit string. Assume a fixed table, independent identically distributed symbols, independence of $S$ and $Y$, and stationarity of the state. By Proposition 2, $H(S,Y)=H(X,U)$. Since $H(X)=H(Y)$ we have $H(S)=H(U\mid X)$. The state $X$ determines the length $b(X)$, which bounds the conditional entropy.

$$
E[b]-H(S)=\sum_x P(X=x)\left[b(x)-H(U\mid X=x)\right]\ge 0 .
$$

Sum over states with positive mass. Equality requires all allowed bit strings to be equiprobable given each such state. A finite segment has an additional change in state entropy. File size also includes the model, boundaries, terminal states and index, with some zeros omitted. This equation concerns logical shifts.

## 8　Skewed distributions and zero-bit transitions

### 8.1　Bounding the widest interval

When $L/2<F<L$, put $R=L-F$. DHC caps every subchannel of the dominant symbol at width $R$. Widths are powers of two, so this is equivalent to

$$
j\le\lfloor\log_2 R\rfloor,\qquad
k\ge B-\lfloor\log_2 R\rfloor
=\lceil-\log_2(1-F/L)\rceil .
$$

This lower bound applies to the global prefix. For example, a share of 0.8 calls for at least three global bits. A three-bit local prefix can still pair with a three-bit global prefix and consume zero bits. The implementation tests the quantized share $F/L$.

If $L/2<F<3L/4$, then $M=L-F$ and $H=2F-L<L/2$. The largest power in either expansion is at most $L/4$, while $R>L/4$. Thus the template already satisfies the cap. At $3L/4$ the width $H$ first reaches $L/2$ and special handling becomes necessary. This reconciles the 50% condition with the 75% implementation branch.

Let $W=2^{\lfloor\log_2 R\rfloor}$. The builder divides pieces of $H$ at least as wide as $W$ into equal pieces of width $W$ in ascending local prefix order. It retains smaller pieces, recomputes the ordering keys and includes every leaf in tree construction. Each bisection decreases $j$ by one and increases $k,\ell$ by one. This preserves $b$, although placement can still change successors and visits.

### 8.2　Three separate properties

- **Invertibility.** Do the symbol and successor recover the prior state and bit string? Section 6 proves this for the paired partitions.
- **Reachability.** How many states can the encoder reach from its initial state over all allowed symbols? The effect of unused states depends on the visitation distribution.
- **Zero-bit cycles.** Keep only decoder edges with $b=0$. Each node has at most one successor. Revisiting a node on the same unfinished path detects a cycle. A single decreasing state number is insufficient evidence.

The [skew tests](../../tests/test_skew.c) follow zero-bit edges and traverse the encoder graph for binary models with complementary levels and two selected ternary models. Decoding is bounded by each segment's declared output length. An ordinary zero-bit step emits a symbol. A zero-output redirect consumes secondary index bits. These events need separate counters. We do not prove universal reachability or the absence of zero-bit cycles for every legal histogram.

## 9　Multi-symbol decoding

### 9.1　Proposition 3 and the fusion criterion

Suppose the first step emits a fixed string $v$ and reads $b$ bits as $u$, producing index $a+u$. For every $0\le u<2^b$ suppose the next step emits the same string $w$, reads the same number $c$ of bits and has base $d+u2^c$. Then a single entry can emit $vw$, read $b+c$ bits and use base $d$.

**Proof.** If the second read gives $z$, the two steps end at $d+u2^c+z$. Concatenating the reads in decoder order gives exactly $u2^c+z$ for every suffix. Reapplying this sufficient condition extends the entry. Comparing symbols alone would miss differing bit counts or base strides. This proves the claim.

The builder keeps an unmerged copy of the table and tests aligned runs for this condition. An entry holds up to four bytes. The implementation also handles secondary redirects with no output and limits writes near a segment end. One lookup means one logical entry transition. The processor may load its fields with several instructions.

### 9.2　From 14-bit states to 11-bit primary indices

The default model uses 14-bit addresses. The primary table uses the highest 11 bits, giving 2,048 entries. Each index represents eight full states. Initialization consumes the highest 11 state bits and leaves the other three at the head of the unread sequence. Here the longest prefix is three bits, so the primary table suffices. Longer prefixes can require a secondary table.

![Figure 2. Four steps on one stream read 0, 1, 0 and 2 bits. One fused entry computes the successor.](../images/lookup.svg)

Start at primary index `1280` (`10100000000`). Replacing `10` by `00` gives `256`. Let $x$ be the next bit and $y$ the integer formed by the next two.

| Index | Output | Read | Successor |
| ---: | --- | ---: | ---: |
| 1280 | A | 0 | 256 |
| 256 | A | 1 | $1536+x$ |
| $1536+x$ | A | 0 | $512+x$ |
| $512+x$ | B | 2 | $4x+y$ |

All eight inputs emit `AAAB`. For example, `101` gives index 5. The [table tests](../../tests/test_lookup.c) compile the actual builder with and without fusion and exercise boundary conditions. The three bits in this trace may include deferred low bits of the initial state.

**Fusion and interleaving.** Fusion shortens a serial dependency within one stream. Interleaving maintains up to four independent state chains for separate segments so the processor can overlap work. All four bytes in Figure 2 come from one segment. A fused step leaves the other streams untouched.


## 10　Implementation and resource costs

The [block encoder](../../src/lib/core/dhc_compress.c) stores a repeated byte as RLE. For other blocks it falls back to RAW if the ANS payload and its description save no space. The archive adds a header, a bit-packed block index and a CRC32C over the input. Each nonempty stream carries the final state and an end marker. The decoder can reconstruct a run of zeros emitted early in encoding by padding at the physical boundary.

Let $K$ count subchannels and $A$ count distinct input bytes. The histogram scans $N$ bytes in $O(N)$ time. With a fixed bucket count, the global tree has $2K-1$ nodes and the level counts and merges take $O(K+B)$ work. The encoding table stores $\sum_{s,i}2^{j_{si}}=L$ states. Let $T$ count primary and allocated secondary entries. With lookahead capped at four bytes, filling, copying and combining entries take $O(T)$ work. These costs exclude iterations to adjust frequency levels. For bytes, $A\le256$ and $K\le L$.

| Configuration | Block | Precision | Encoder states | Primary entries | Index bits per block |
| --- | ---: | ---: | ---: | ---: | ---: |
| Default | 128 KiB | 14 | 16,384 | 2,048 | 18 |
| Independent pages | 4 KiB | 10 | 1,024 | 1,024 | 13 |
| Large blocks | 64 MiB | 14 | 16,384 | 2,048 | 27 |

Larger blocks require larger buffers. At fixed precision, the number of states still bounds table sizes. The [workspace calculation](../../src/lib/core/dhc_workspace.h) separates persistent storage from scratch space reused across phases. The in-memory index adds four bytes per block. A tight budget can cause a fallback from double buffering to synchronous I/O. See [memory limits](../API.md#memory).

The optimized x86 build uses AVX2 for four-stream packing, finding present bytes, binding templates and pairing nodes on small pages. A build-time option selects an AVX-512 table path. At 10-bit precision, on pages of 64 to 4,096 bytes with at least 24 subchannels, the [decoder](../../src/lib/core/dhc_decode_engine.h) can skip lookahead. The combined payload threshold for the four streams is 1.5 bits per input byte on ARM64 and 2 bits elsewhere. These are implementation choices.

## 11　Experiments

### 11.1　Protocol and versions

The x86 runs used commit `cdf4c2e` on an Intel Core Ultra 5 225H running Windows x64, pinned to logical CPU 2. GCC 15.2 used `-O3 -march=native` and `DHC_ENABLE_X86_OPT=ON`. MSVC 19.44.35222 used the portable Release build. Both compiler and code path changed, preventing isolated conclusions about register allocation.

The archived Kunpeng 920 runs used a Linux AArch64 QEMU guest, GCC 13.3, `-O3 -mcpu=native` and logical CPU 0. These runs predate the x86 measurements and lack a verifiable source commit. Compare codecs within each row.

The [block harness](../../benchmarks/compare_blocks.c) gives both codecs identical input and block boundaries. It calls the default `FSE_compress`, storing the original bytes on return value 0 and a repeated byte on 1. Both sides receive compressed and output lengths separately. DHC retains its block prefix. Timing includes histograms, modeling and per-block table construction. It excludes allocation, one-time template initialization, file I/O, outer framing, CRC32C and bytewise verification.

After one warm-up, measured rounds alternate codec order. Each corpus rate divides total input MiB by total seconds in a round. The tables show medians in MiB/s and the ratio of the two decode medians. The default block size is 128 KiB.

### 11.2　Proba80

A generator with seed 1 and a 2,048-entry probability table produced 16 MiB. The most frequent symbol occupies 1,638 slots, about 80%. Each build ran 15 measured rounds. The empirical zero-order entropy was 0.904445 bits per byte.

| Platform and build | DHC encode | FSE encode | DHC decode | FSE decode | Decode ratio |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel GCC | 706.0 | 593.3 | 3,913.0 | 678.4 | 5.77× |
| Intel MSVC | 544.4 | 541.4 | 3,390.9 | 640.8 | 5.29× |
| Kunpeng GCC (archived) | 420.4 | 389.6 | 2,594.0 | 366.6 | 7.08× |

DHC produced 1,904,376 block bytes and FSE produced 1,897,928, giving 0.908077 and 0.905003 bits per byte. The difference is 6,448 bytes, about 0.34%. The CLI command `dhc prob80 16` adds 32 fixed bytes and $128\times18/8=288$ index bytes for a complete archive of 1,904,696 bytes.

![Figure 3. Proba80 decode throughput. Kunpeng results are archived.](../images/cdf4c2e/prob80-decode-en.svg)

### 11.3　Silesia

The 12 [files identified by their hashes](../../tests/silesia.sha256) total 211,938,580 bytes. Blocking restarts at each file. Each build ran five measured rounds. Block output totaled 131,255,321 bytes for DHC and 131,310,093 for FSE, or 61.931% and 61.957% of input. The size-weighted zero-order entropy of the individual blocks corresponds to 61.756% if their histograms are known at no cost.

| Platform and build | DHC encode | FSE encode | DHC decode | FSE decode | Decode ratio |
| --- | ---: | ---: | ---: | ---: | ---: |
| Intel GCC | 689.7 | 641.0 | 1,270.0 | 753.8 | 1.68× |
| Intel MSVC | 534.3 | 561.3 | 1,131.4 | 676.1 | 1.67× |
| Kunpeng GCC (archived) | 416.7 | 408.8 | 915.8 | 436.6 | 2.10× |

DHC had the higher median decode rate in all 36 file and build combinations. The three builds share the corpus, so these observations are dependent. On `nci`, Intel GCC reached 2,212.6 versus 674.9 MiB/s. Across the five full-corpus rounds on that build, DHC ranged from 1,165.7 to 1,303.5 MiB/s and FSE from 624.7 to 768.6 MiB/s.

![Figure 4. Silesia decode rates by file on Intel GCC with 128 KiB blocks.](../images/cdf4c2e/silesia-decode-en.svg)

### 11.4　Paired experiment on table fusion

A control build from the same source used `DHC_BENCH_SINGLE_SYMBOL=ON`. Eight measured rounds after warm-up alternated build order and verified restored contents and compressed sizes for each file. Separate instrumented builds counted lookups to keep that cost out of the timings.

| Intel GCC, 128 KiB | Fusion off | Fusion on |
| --- | ---: | ---: |
| Logical lookups | 216,531,227 | 150,055,209 |
| Output bytes per lookup | 0.9721 | 1.4028 |
| Median decode rate (MiB/s) | 1,080.1 | 1,310.3 |

Fusion reduced lookup count by 30.70% and improved throughput in all eight pairs. The ratio of medians gives a 21.3% gain. Section 11.3 and this experiment have independent timings, so the rates for the fused build differ. Counts over the 1,610 ANS blocks include zero-output redirects. Entries emitting two to four bytes accounted for 31.33% of lookups and 53.86% of output bytes.

### 11.5　4 KiB pages

On Intel GCC, DHC and FSE produced 61.406% and 62.724% of input. Median encode rates were 355.1 and 349.6 MiB/s. Decode medians were 457.9 and 502.9 MiB/s, with overlapping ranges of 435.5 to 546.9 and 447.9 to 546.0 MiB/s. The archived Kunpeng decode medians were 444.0 and 338.3 MiB/s. Changing block size also changes local histograms, table construction frequency, precision and decoder paths. The experiment cannot isolate their individual contributions.

## 12　Limitations and testable questions

**State ordering.** Exchanging subtrees of equal depth can preserve both code lengths while changing stationary occupancy. One experiment would hold subchannel widths and input fixed, vary tie order and measure reachable states, longest zero-bit paths, logical bits and lookup counts. The four-state reduction in Section 7 depends on specific prefixes. Other models need separate arguments for grouping states.

**Small blocks.** Modeling and table construction recur for every block. Grouping rare symbols involves a trade-off between group descriptions, exception payloads, extra lookups and construction time. A controlled study could vary the number of rare symbols at fixed block size and entropy, timing construction and encoding separately.

**Scope of evidence.** Measurements cover a deterministic synthetic sample and one file corpus. System load, frequency scaling, compiler and vector paths affect the results. The experiments establish neither a universal speedup nor a redundancy bound for all valid histograms. Pin the source and inputs when reproducing the measurements while the format is in beta.

## 13　Conclusion

DHC describes a tANS transition with two prefixes. State widths supply weights for both trees. The difference in prefix lengths determines bit consumption. The probabilities of visiting those prefixes determine the average cost. In the fixed example, three equal-width A subchannels yield a conditional mean of 3/7 bits. Contiguous intervals also make it possible to predict successive outputs. The paired experiment shows that exploiting this structure reduced lookups and improved decoding speed at equal compressed sizes.

## Appendix　Reproduction and citation

The [reproduction notes](README.md) index the builds, checks and per-round data. To verify the reported rates, use the [raw results](../benchmarks/cdf4c2e/), omit warm-up and aggregate as in Section 11. The [platform notes](../PLATFORMS.md) preserve the ARM configuration and commands. In the source, `code_c` and `sigma` correspond to $G$ and $S$ in Section 3.

Please cite the author, title, date and source commit. This project technical report has not undergone peer review.

## References

1. C. E. Shannon. [A Mathematical Theory of Communication](https://people.math.harvard.edu/~ctm/home/text/others/shannon/entropy/entropy.pdf). *Bell System Technical Journal*, 27, 379–423, 623–656, 1948.
2. D. A. Huffman. [A Method for the Construction of Minimum-Redundancy Codes](https://doi.org/10.1109/JRPROC.1952.273898). *Proceedings of the IRE*, 40(9), 1098–1101, 1952.
3. R. G. Gallager. [Variations on a Theme by Huffman](https://doi.org/10.1109/TIT.1978.1055959). *IEEE Transactions on Information Theory*, 24(6), 668–674, 1978. Theorem 1.
4. J. Duda. [Asymmetric numeral systems: entropy coding combining speed of Huffman coding with compression rate of arithmetic coding](https://arxiv.org/abs/1311.2540). arXiv:1311.2540, 2013.
5. D. Kosolobov. [Efficiency of ANS Entropy Encoders](https://arxiv.org/abs/2201.02514). arXiv:2201.02514, 2022.
6. Y. Collet. [Finite State Entropy](https://github.com/Cyan4973/FiniteStateEntropy). [FSE 0.9.0, FSE_buildCTable_wksp](../../third_party/FiniteStateEntropy/lib/fse_compress.c).
