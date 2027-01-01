# DHC as a local C-Blosc2 codec

This standalone example registers a codec for the current process. It was tested with C-Blosc2 3.10.0. The core DHC build has no Blosc dependency. With an installed Blosc2 CMake package, run from the DHC root

```sh
cmake -S examples/blosc2 -B build-blosc -DBlosc2_DIR=/path/to/directory/containing/Blosc2Config.cmake
cmake --build build-blosc --config Release
ctest --test-dir build-blosc -C Release -V
```

- Register the same unused application ID on both ends. ID 231 is local to this example. The name identifies complete DHC v0 blocks.
- The encoder borrows one context through `codec_params` and requires a single compression worker. For parallel compression give each active call its own scratch. The decoder uses the one-shot API.
- Blosc2 supplies the output limit and reconstructs the original block size. On a short output buffer or when compression saves no space, the encoder returns zero so Blosc2 can store the original bytes. Other errors fail the call.
- The test verifies both compressible and noisy input, including a partial last block. This executable demonstrates registration and round trips. It does not install a shared plugin.
