#pragma once

// The default license-server endpoint, kept out of plaintext in the binary.
//
// The URL is not a secret in the cryptographic sense -- anyone who watches the
// app's traffic can read it -- but leaving it as a readable string means
// `strings Sylphie.exe | grep http` hands a casual reverse engineer the exact
// host to probe or block. Storing it obfuscated (a per-byte rotate) raises the
// cost of that one trivial step. This is string hiding, not encryption, and it
// is documented as such: it buys nothing against a determined analyst.
//
// One place builds the string; every caller uses defaultLicenseServer().

#include <string>

namespace sylphie::core {

/// The compiled-in default endpoint, decoded on each call. Empty when nothing
/// is compiled in (an unbranded dev build), in which case the caller must have
/// configured `license.activation_url`.
[[nodiscard]] std::string defaultLicenseServer();

} // namespace sylphie::core
