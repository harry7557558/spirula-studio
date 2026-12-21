// sha256_test -- FIPS 180-4 vectors, every split of update(), and the x86 SHA
// extension path against the scalar one where the CPU has it.

#include "core/Sha256.h"

#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what.c_str());
    if (!ok) failures++;
}

std::string digest(const std::string& text) {
    spirula::Sha256 sha;
    sha.update(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    return sha.hex();
}

}  // namespace

int main() {
    namespace sd = spirula::sha256_detail;
    std::printf("hardware path: %s\n", sd::hardware() ? "yes" : "no");
    check(digest("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
          "empty message");
    check(digest("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "abc");
    check(digest("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
          "two-block message");
    check(digest(std::string(1000000, 'a')) ==
              "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
          "a million a");

    std::mt19937 rng(7);
    std::vector<uint8_t> data((1u << 18) + 37);
    for (uint8_t& b : data) b = (uint8_t)rng();
    spirula::Sha256 whole;
    whole.update(data.data(), data.size());
    const std::string expected = whole.hex();
    for (size_t step : {1u, 3u, 63u, 64u, 65u, 1000u, 4096u}) {
        spirula::Sha256 sha;
        for (size_t at = 0; at < data.size(); at += step)
            sha.update(data.data() + at, std::min(step, data.size() - at));
        check(sha.hex() == expected, "updates of " + std::to_string(step) + " bytes");
    }

#if defined(__x86_64__) || defined(_M_X64)
    if (sd::hardware())
        for (size_t blocks : {1u, 2u, 5u, 257u}) {
            uint32_t scalar[8], ni[8];
            for (int i = 0; i < 8; ++i) scalar[i] = ni[i] = (uint32_t)rng();
            sd::blocks_scalar(scalar, data.data() + 1, blocks);
            sd::blocks_ni(ni, data.data() + 1, blocks);
            check(std::memcmp(scalar, ni, sizeof scalar) == 0,
                  "SHA extensions match scalar over " + std::to_string(blocks) + " blocks");
        }
#endif

    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
