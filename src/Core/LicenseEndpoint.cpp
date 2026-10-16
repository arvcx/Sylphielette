#include "Core/LicenseEndpoint.hpp"

#include <array>
#include <cstddef>

namespace sylphie::core {

namespace {

// The default endpoint, XOR-masked. To change the host: recompute each byte as
// `plain ^ kKey[i % n]` and paste the array. The mask is a fixed constant and
// is not a secret; it only stops the URL appearing in `strings`.
//
// Plaintext: "http://127.0.0.1:8787"
constexpr std::array<unsigned char, 21> kMasked = {
    0x12, 0x0f, 0x08, 0x0d, 0x44, 0x50, 0x5f, 0x40, 0x48, 0x4c, 0x52,
    0x4d, 0x50, 0x4f, 0x5e, 0x40, 0x40, 0x43, 0x4b, 0x45, 0x49,
};
constexpr unsigned char kKey[] = {0x7a, 0x7b, 0x7c, 0x7d, 0x7e, 0x7f, 0x70, 0x71};

} // namespace

std::string defaultLicenseServer() {
    std::string out;
    out.reserve(kMasked.size());
    for (size_t i = 0; i < kMasked.size(); ++i) {
        out.push_back(static_cast<char>(kMasked[i] ^ kKey[i % (sizeof(kKey))]));
    }
    return out;
}

} // namespace sylphie::core
