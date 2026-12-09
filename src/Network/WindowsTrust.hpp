#pragma once
#include <openssl/types.h>

namespace zephyr::net::detail {
#if defined(_WIN32)
// OpenSSL certificate-verification callback. An optional isolated Windows chain
// engine is used by local tests; production uses the default Windows engine.
int verifyWithWindowsTrust(X509_STORE_CTX* context, void* chainEngine = nullptr) noexcept;
#endif
}
