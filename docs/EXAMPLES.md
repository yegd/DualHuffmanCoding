<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# Examples

[Build instructions](INSTALL.md) · [API contract](API.md) · [Benchmark details](BENCHMARKS.md)

Run the following from the project root after a Ninja build with `DHC_BUILD_EXAMPLES=ON`. In PowerShell, use `.\build\dhc.exe` and `.\build\dhc_example.exe` in place of the POSIX paths.

## Try the in-memory API

Run these examples without any input files.

```sh
./build/dhc_block_example
./build/dhc_model_example
```

[block_roundtrip.c](../examples/block_roundtrip.c) shows the one-shot calls. [block_model.c](../examples/block_model.c) initializes one workspace, transmits a distribution once and compares complete blocks with unframed payloads. The [Blosc2 integration](../examples/blosc2/) builds separately with an installed C-Blosc2 package. See the [block API contract](API.md#independent-blocks) for buffer sizing and ownership.

## Verify a round trip

```sh
./build/dhc compress README.md build/sample.dhc
./build/dhc decompress build/sample.dhc build/decoded.md
cmake -E compare_files README.md build/decoded.md
```

For a C example that reports sizes, see [roundtrip.c](../examples/roundtrip.c). Use three distinct paths, since the example writes both the archive and a restored file.

```sh
./build/dhc_example README.md build/example.dhc build/example.md
cmake -E compare_files README.md build/example.md
```

## Inspect a failure

```sh
./build/dhc decompress tests/vectors/bad-crc.dhc build/decoded.md
```

The command must exit with code 1 and report `CRC32C mismatch`. Repeat the first `compare_files` check to verify that the previous destination survived. A CLI syntax error exits with code 2. The C API returns more specific status codes.

## Benchmark a file or a corpus

```sh
./build/dhc selftest
./build/dhc bench README.md
./build/dhc prob80 16
./build/dhc prob 20 8
./build/dhc silesia data/silesia
```

`bench` uses temporary streams, verifies the CRC32C and compares every byte. The probability commands generate synthetic inputs of the given size in MiB. The default is 16 MiB, reduced when necessary to fit local sample, output, block-count and workspace limits. Explicit sizes over budget fail. The decoder checks the optional expansion limit against the actual archive. Probabilities below 0.5% are clamped to 0.5%. The maximum input is 32,768 MiB in the 4 KiB build and 1,048,576 MiB otherwise. A lower `DHC_PROB_MAX_MIB` takes precedence. Generation uses a 64 KiB buffer. Allow space for the input, archive and restored file in temporary storage.

### Reproduce the synthetic input

`prob80` is shorthand for `prob 80`. For a fraction `p` after clamping, start with 2,048 empty slots. Assign the next symbol `max(1, floor(p × empty_slots))` consecutive slots, using double precision for the product. Start at symbol zero and advance modulo 256 until all slots are assigned. At 80% the six widths are 1,638, 328, 65, 13, 3 and 1.

Start with `x = 1`. For each byte, first compute `x = (3635633 × x + 2869879) mod 2^22`, then emit the symbol in zero-based slot `floor(x / 2048)`. Keep the state across writes. The slot uses only bits 11 through 21, so reducing the recurrence modulo 2²² preserves the [recorded samples](benchmarks/6b4f9c9/README.md). The 16 MiB `prob80` input has SHA-256 `739d431a815635ea1b8ab3c4d4eccc4c622058a456b8f4c4add90b2795a9b149`.

### Run the corpus benchmark

`silesia` expects all 12 named files. Without a directory it uses the parent of the current working directory for compatibility. `--allow-partial` allows missing files, reports the count and labels the aggregate `SUBTOTAL`. Empty sets, empty inputs and read errors fail. Use [the measurement script](../scripts/benchmark.py) and verify the input hashes for comparable results.
