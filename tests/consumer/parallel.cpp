/* SPDX-License-Identifier: MIT */
/* Exercise the public sharing contract without linking to private headers. */
#include <dhc_block_model.h>
#include <algorithm>
#include <cstdio>
#include <thread>
#include <vector>

using Buffer = std::vector<unsigned char>;
constexpr unsigned bits = 10;
constexpr size_t limit = 8193;

static bool worker(const DhcCTable *ct, const DhcDTable *dt, unsigned id)
{
    Buffer scratch(dhc_ctable_scratch_size(bits, limit));
    Buffer block(dhc_block_compress_bound(limit));
    Buffer payload(dhc_payload_compress_bound(bits, limit));
    Buffer input(limit), output(limit);
    for (unsigned pass = 0; pass < 32; ++pass) {
        const size_t n = limit - pass * 17 - id;
        for (size_t i = 0; i < n; ++i)
            input[i] = static_cast<unsigned char>((i + id + pass) % 4 == 0);
        const size_t k = dhc_block_compress_ctable(ct, block.data(), block.size(), input.data(), n,
                                                   scratch.data(), scratch.size());
        if (dhc_block_status(k) != DHC_OK || k >= n ||
            dhc_block_decompress_dtable(dt, output.data(), n, block.data(), k) != n ||
            !std::equal(input.begin(), input.begin() + n, output.begin())) return false;
        std::fill(output.begin(), output.end(), 0xff);
        const size_t p = dhc_payload_compress(ct, payload.data(), payload.size(), input.data(), n,
                                              scratch.data(), scratch.size());
        if (dhc_block_status(p) != DHC_OK ||
            dhc_payload_decompress(dt, output.data(), n, payload.data(), p) != n ||
            !std::equal(input.begin(), input.begin() + n, output.begin())) return false;
    }
    return true;
}

int main()
{
    Buffer encoder(dhc_ctable_size(bits)), decoder(dhc_dtable_size(bits));
    const DhcCTable *ct = nullptr;
    const DhcDTable *dt = nullptr;
    {
        Buffer storage(dhc_block_context_size(bits, limit));
        DhcBlockContext ctx{};
        const uint32_t counts[256] = {3, 1};
        DhcFrequency freq{};
        if (dhc_block_context_init(&ctx, storage.data(), storage.size(), bits, limit) != DHC_OK ||
            dhc_frequency_normalize(&freq, ctx.tables, counts, bits) != DHC_OK ||
            dhc_ctable_build(&ct, encoder.data(), encoder.size(), &ctx, &freq) != DHC_OK ||
            dhc_dtable_build(&dt, decoder.data(), decoder.size(), &ctx, &freq) != DHC_OK)
            return 1;
    } // Both tables must outlive the build context.
    const Buffer saved_c = encoder, saved_d = decoder;
    bool ok[4] = {};
    std::thread threads[4];
    for (unsigned i = 0; i < 4; ++i)
        threads[i] = std::thread([&, i] { ok[i] = worker(ct, dt, i); });
    for (auto &t : threads) t.join();
    for (bool passed : ok) {
        if (!passed) {
            std::fputs("Shared model round trip failed\n", stderr);
            return 1;
        }
    }
    return encoder == saved_c && decoder == saved_d ? 0 : 1;
}
