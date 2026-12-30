// SHA-256 (FIPS 180-4): the ROM check's fingerprint (in place of CommonCrypto).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace sha256 {

struct Ctx {
    uint32_t h[8];
    uint64_t len = 0;        // bytes so far
    uint8_t buf[64];
    size_t nbuf = 0;
    Ctx();
    void update(const void *data, size_t n);
    void final(uint8_t out[32]);
};
std::string hex(const uint8_t md[32]);   // lowercase

}  // namespace sha256
