# Bounded block decoder testing

The standard CTest target `api.block_mutations` covers all precisions with a fixed seed. It checks truncation, single-bit flips, every last byte and appended byte, random data and recovery after errors. Accepted inputs must give the same output through the one-shot, reusable and matching prepared decoders. The test caps decoded data at 4096 bytes. Blocks have no checksum, so a mutation can remain valid.

For coverage-guided testing, build the separate project with Clang and its libFuzzer, ASan and UBSan runtimes. From the repository root run

```sh
cmake -S tests/fuzz -B build-fuzz -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-fuzz --config RelWithDebInfo
python3 tests/fuzz/seeds.py build-fuzz/seeds
build-fuzz/fuzz_block -seed=842175 -runs=1000000 -max_len=8192 build-fuzz/seeds
```

Use a fresh seed directory for a repeatable starting corpus. Omit `-runs` to keep testing. Pass a saved failure file as the only argument to replay it. Multi-configuration generators put the executable under the configuration directory.
