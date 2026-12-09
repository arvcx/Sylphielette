#include "Network/TlsSocket.hpp"
#include "Network/WindowsTrust.hpp"

#include <chrono>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/evp.h>
#include <openssl/x509v3.h>

#if defined(_WIN32)
#include <windows.h>
#include <wincrypt.h>
#endif

#include "Core/Logger.hpp"

namespace zephyr::net {

namespace {

constexpr const char* kSubsystem = "net.tls";

std::once_flag g_sslInit;

void initializeSsl() {
    std::call_once(g_sslInit, [] {
        SSL_library_init();
        SSL_load_error_strings();
        OpenSSL_add_all_algorithms();
    });
}

std::string sslError() {
    const unsigned long code = ERR_get_error();
    if (code == 0) {
        return "unknown TLS error";
    }
    char buffer[256] = {};
    ERR_error_string_n(code, buffer, sizeof(buffer));
    return buffer;
}

#if defined(_WIN32)
// OpenSSL on Windows has no compiled-in path to a trust store, so the chain
// check has no anchors and every certificate fails with "unable to get local
// issuer certificate". The OS root store is the machine's own answer to this:
// populate the context from cached roots as the fast path. The native chain
// fallback below can retrieve missing roots/intermediates when Windows permits
// it. A configured CA file remains an exclusive, explicit override.
bool loadWindowsSystemRoots(SSL_CTX* context) {
    HCERTSTORE store = CertOpenSystemStoreW(0, L"ROOT");
    if (store == nullptr) {
        return false;
    }
    X509_STORE* targets = SSL_CTX_get_cert_store(context);
    size_t added = 0;
    PCCERT_CONTEXT current = nullptr;
    while ((current = CertEnumCertificatesInStore(store, current)) != nullptr) {
        const unsigned char* encoded = current->pbCertEncoded;
        X509* certificate =
            d2i_X509(nullptr, &encoded, static_cast<long>(current->cbCertEncoded));
        if (certificate != nullptr) {
            if (X509_STORE_add_cert(targets, certificate) == 1) {
                ++added;
            }
            X509_free(certificate);
        }
    }
    CertCloseStore(store, 0);
    return added != 0;
}
#endif

} // namespace

TlsSocket::~TlsSocket() { close(); }

Status TlsSocket::handshake() {
    initializeSsl();
    auto* ssl = static_cast<SSL*>(ssl_);
    if (ssl == nullptr) {
        return Error(ErrorCode::TLS_HANDSHAKE_FAILED, "TLS context is not initialised");
    }

    const std::string serverName =
        tlsOptions_.serverName.empty() ? tcp_->endpoint().host : tlsOptions_.serverName;
    if (!serverName.empty()) {
        SSL_set_tlsext_host_name(ssl, serverName.c_str());
        if (tlsOptions_.verifyHost) {
            X509_VERIFY_PARAM* parameters = SSL_get0_param(ssl);
            X509_VERIFY_PARAM_set_hostflags(parameters, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
            X509_VERIFY_PARAM_set1_host(parameters, serverName.c_str(), 0);
        }
    }

    // The socket is non blocking, so drive the handshake through WANT_READ /
    // WANT_WRITE instead of blocking a thread inside SSL_connect.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(15000);
    for (;;) {
        ERR_clear_error();
        const int result = SSL_connect(ssl);
        if (result == 1) {
            handshakeDone_ = true;
            return verifyPinnedKey();
        }
        const int error = SSL_get_error(ssl, result);
        if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
            if (std::chrono::steady_clock::now() > deadline) {
                return Error(ErrorCode::TLS_HANDSHAKE_FAILED, "TLS handshake timed out")
                    .with("host", serverName);
            }
            const bool waitingForRead = error == SSL_ERROR_WANT_READ;
            if (waitingForRead ? tcp_->readable() : tcp_->writable()) {
                continue;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        const long verify = SSL_get_verify_result(ssl);
        if (verify != X509_V_OK) {
            return Error(ErrorCode::TLS_CERTIFICATE_ERROR,
                         std::string("certificate verification failed: ") +
                             X509_verify_cert_error_string(verify))
                .with("host", serverName);
        }
        return Error(ErrorCode::TLS_HANDSHAKE_FAILED, sslError()).with("host", serverName);
    }
}

Status TlsSocket::verifyPinnedKey() {
    if (tlsOptions_.pinnedSpki.empty()) {
        return Status::ok();
    }
    const std::string fingerprint = peerSpkiSha256();
    if (fingerprint.empty()) {
        return Error(ErrorCode::TLS_CERTIFICATE_ERROR,
                     "connection is pinned but the peer presented no certificate");
    }
    const auto pinned = std::find(tlsOptions_.pinnedSpki.begin(), tlsOptions_.pinnedSpki.end(),
                                  fingerprint);
    if (pinned == tlsOptions_.pinnedSpki.end()) {
        // The chain verified, so this is not a broken connection: it is a
        // different key. Saying so is the difference between a user who updates
        // the pin and a user who thinks the app is broken.
        return Error(ErrorCode::TLS_CERTIFICATE_ERROR,
                     "the server's public key is not one of the pinned keys")
            .with("host", tlsOptions_.serverName)
            .with("spki_sha256", fingerprint)
            .with("pinned_count", std::to_string(tlsOptions_.pinnedSpki.size()));
    }
    LUM_DEBUG(kSubsystem, "pinned key accepted (SPKI %s)", fingerprint.c_str());
    return Status::ok();
}

namespace {

/// Lowercase hex of a digest, which is the form a pin is written in.
std::string toHex(const unsigned char* bytes, unsigned length) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(static_cast<size_t>(length) * 2);
    for (unsigned i = 0; i < length; ++i) {
        out.push_back(kDigits[bytes[i] >> 4]);
        out.push_back(kDigits[bytes[i] & 0x0F]);
    }
    return out;
}

/// SHA-256 over a DER-encoded SubjectPublicKeyInfo, hex encoded.
///
/// The SPKI rather than the whole certificate is deliberate. A leaf certificate
/// is reissued every few months, so pinning one turns an ordinary renewal into
/// an outage the user cannot diagnose; the public key behind it is stable, and
/// rotating the key is a deliberate act on the operator's side. This is what
/// HPKP did and what the CA/B Forum's HPHP draft settled on.
std::string spkiSha256(X509* certificate) {
    unsigned char* der = nullptr;
    const int length = i2d_X509_PUBKEY(X509_get_X509_PUBKEY(certificate), &der);
    if (length <= 0 || der == nullptr) {
        return {};
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned digestLength = 0;
    EVP_MD_CTX* context = EVP_MD_CTX_new();
    if (context == nullptr) {
        OPENSSL_free(der);
        return {};
    }
    const bool hashed =
        EVP_DigestInit_ex(context, EVP_sha256(), nullptr) == 1 &&
        EVP_DigestUpdate(context, der, static_cast<size_t>(length)) == 1 &&
        EVP_DigestFinal_ex(context, digest, &digestLength) == 1;
    EVP_MD_CTX_free(context);
    OPENSSL_free(der);
    return hashed ? toHex(digest, digestLength) : std::string();
}

/// Strips the separators a user copies along with a fingerprint.
std::string normaliseFingerprint(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (const char c : value) {
        if (c == ':' || c == ' ' || c == '-') {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

} // namespace

std::string TlsSocket::peerSpkiSha256() const {
    if (ssl_ == nullptr || !handshakeDone_) {
        return {};
    }
    auto* ssl = static_cast<SSL*>(ssl_);
    X509* certificate = SSL_get1_peer_certificate(ssl);
    if (certificate == nullptr) {
        return {};
    }
    const std::string fingerprint = spkiSha256(certificate);
    X509_free(certificate);
    return fingerprint;
}

Status TlsSocket::pinSpkiSha256(std::string fingerprint) {
    const std::string normalised = normaliseFingerprint(fingerprint);
    const bool hexOnly = !normalised.empty() && normalised.size() == 64 &&
                         normalised.find_first_not_of("0123456789abcdef") == std::string::npos;
    if (!hexOnly) {
        // Storing a pin that can never match is worse than refusing it: the
        // connection would then fail at handshake with no way to tell why.
        return Error(ErrorCode::TLS_CERTIFICATE_ERROR,
                     "a pinned key must be 64 hex characters (SHA-256 of the SPKI)")
            .with("got", normalised.substr(0, 80))
            .with("hint", "openssl s_client -connect host:443 -servername host | "
                          "openssl x509 -pubkey -noout | openssl pkey -pubin -outform der | "
                          "openssl dgst -sha256");
    }
    const auto existing = std::find(tlsOptions_.pinnedSpki.begin(), tlsOptions_.pinnedSpki.end(),
                                    normalised);
    if (existing == tlsOptions_.pinnedSpki.end()) {
        tlsOptions_.pinnedSpki.push_back(normalised);
    }
    return Status::ok();
}

Status TlsSocket::connect(const Endpoint& endpoint, const SocketOptions& options) {
    initializeSsl();
    auto tcp = std::unique_ptr<TcpSocket>(new TcpSocket());
    // The handshake below is synchronous, so the TCP connect has to be too.
    Status status = tcp->connectBlocking(endpoint, options);
    if (!status.isOk()) {
        return status;
    }
    return adopt(std::move(tcp), tlsOptions_);
}

Status TlsSocket::adopt(std::unique_ptr<TcpSocket> socket, const TlsOptions& options) {
    initializeSsl();
    tcp_ = std::move(socket);
    tlsOptions_ = options;
    handshakeDone_ = false;

    auto* context = SSL_CTX_new(TLS_client_method());
    if (context == nullptr) {
        return Error(ErrorCode::TLS_HANDSHAKE_FAILED, "cannot create a TLS context: " + sslError());
    }
    SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION);
    SSL_CTX_set_mode(context, SSL_MODE_ENABLE_PARTIAL_WRITE);
    if (!tlsOptions_.caFile.empty()) {
        if (SSL_CTX_load_verify_locations(context, tlsOptions_.caFile.c_str(), nullptr) != 1) {
            SSL_CTX_free(context);
            return Error(ErrorCode::TLS_CERTIFICATE_ERROR, "cannot load CA bundle: " + tlsOptions_.caFile)
                .with("ca", tlsOptions_.caFile);
        }
    }
#if defined(_WIN32)
    else {
        // Cached roots are a fast path. Missing roots/intermediates are resolved
        // by Windows on demand rather than requiring a bulk admin import.
        static_cast<void>(loadWindowsSystemRoots(context));
        ERR_clear_error();
        if(tlsOptions_.verifyPeer)
            SSL_CTX_set_cert_verify_callback(context,detail::verifyWithWindowsTrust,nullptr);
    }
#else
    else if (SSL_CTX_set_default_verify_paths(context) != 1) {
        // Without this the context has no trust anchors at all and every
        // certificate fails, even a perfectly valid one. The default paths are
        // where OpenSSL finds the system bundle and the SSL_CERT_FILE /
        // SSL_CERT_DIR overrides.
        SSL_CTX_free(context);
        return Error(ErrorCode::TLS_CERTIFICATE_ERROR,
                     "no system CA bundle could be loaded for certificate verification")
            .with("hint", "set SSL_CERT_FILE or pass an explicit CA path");
    }
#endif
    if (tlsOptions_.verifyPeer) {
        SSL_CTX_set_verify(context, SSL_VERIFY_PEER, nullptr);
    } else {
        SSL_CTX_set_verify(context, SSL_VERIFY_NONE, nullptr);
    }

    auto* ssl = SSL_new(context);
    if (ssl == nullptr) {
        SSL_CTX_free(context);
        return Error(ErrorCode::TLS_HANDSHAKE_FAILED, "cannot create a TLS session: " + sslError());
    }
    if (SSL_set_fd(ssl, static_cast<int>(tcp_->nativeHandle())) != 1) {
        SSL_free(ssl);
        SSL_CTX_free(context);
        return Error(ErrorCode::TLS_HANDSHAKE_FAILED, "cannot attach the socket: " + sslError());
    }

    ssl_ = ssl;
    context_ = context;
    state_ = SocketState::Connected;

    Status status = handshake();
    if (!status.isOk()) {
        lastError_ = status.error().toString();
        close();
        return status;
    }
    LUM_DEBUG(kSubsystem, "TLS session established with %s (%s)", tcp_->endpoint().toString().c_str(),
              cipherName().c_str());
    return Status::ok();
}

void TlsSocket::close() {
    if (ssl_ != nullptr) {
        auto* ssl = static_cast<SSL*>(ssl_);
        if (handshakeDone_) {
            SSL_shutdown(ssl);
        }
        SSL_free(ssl);
        ssl_ = nullptr;
    }
    if (context_ != nullptr) {
        SSL_CTX_free(static_cast<SSL_CTX*>(context_));
        context_ = nullptr;
    }
    if (tcp_) {
        tcp_->close();
        tcp_.reset();
    }
    handshakeDone_ = false;
    state_ = SocketState::Closed;
}

Result<size_t> TlsSocket::send(std::span<const uint8_t> data) {
    if (ssl_ == nullptr) {
        return Error(ErrorCode::SOCKET_CLOSED, "TLS session is not open");
    }
    if (data.empty()) {
        return static_cast<size_t>(0);
    }
    auto* ssl = static_cast<SSL*>(ssl_);
    ERR_clear_error();
    const int result = SSL_write(ssl, data.data(), static_cast<int>(data.size()));
    if (result > 0) {
        accountSent(static_cast<size_t>(result));
        return static_cast<size_t>(result);
    }
    const int error = SSL_get_error(ssl, result);
    if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
        return static_cast<size_t>(0);
    }
    const auto failure =
        Error(ErrorCode::SOCKET_CLOSED, "TLS write failed: " + sslError());
    lastError_ = failure.toString();
    return failure;
}

Result<size_t> TlsSocket::receive(std::span<uint8_t> buffer) {
    if (ssl_ == nullptr) {
        return Error(ErrorCode::SOCKET_CLOSED, "TLS session is not open");
    }
    if (buffer.empty()) {
        return static_cast<size_t>(0);
    }
    auto* ssl = static_cast<SSL*>(ssl_);
    ERR_clear_error();
    const int result = SSL_read(ssl, buffer.data(), static_cast<int>(buffer.size()));
    if (result > 0) {
        accountReceived(static_cast<size_t>(result));
        return static_cast<size_t>(result);
    }
    const int error = SSL_get_error(ssl, result);
    if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
        return static_cast<size_t>(0);
    }
    if (error == SSL_ERROR_ZERO_RETURN) {
        state_ = SocketState::Closed;
        return static_cast<size_t>(0);
    }
    // "unexpected eof while reading" is a **close**, not a failure.
    //
    // Plenty of servers simply drop the TCP connection instead of sending
    // close_notify, which is a protocol violation and an extremely common one.
    // OpenSSL 3 reports it as SSL_ERROR_SYSCALL with reason
    // SSL_R_UNEXPECTED_EOF_WHILE_READING, so a strict reading turns every one of
    // those into a hard error.
    //
    // It matters here because Growtopia's load balancer does exactly this: the
    // dashboard POST comes back 302 with a complete body, and then the connection
    // is torn down without close_notify. Reading that as an error discarded a
    // response that had already arrived in full, and reported "the dashboard
    // could not be reached" for a request that had been answered.
    //
    // Matched on the reason rather than on SSL_ERROR_SYSCALL, because a syscall
    // that genuinely failed (a reset, a broken pipe) has to keep reporting an
    // error. Substring rather than the constant: the reason string is stable
    // across OpenSSL 1.1 and 3.x, the constant's name is not.
    {
        const unsigned long queued = ERR_peek_error();
        const std::string reason = queued == 0 ? std::string() : std::string(ERR_reason_error_string(queued));
        if (reason.find("unexpected eof") != std::string::npos) {
            state_ = SocketState::Closed;
            return static_cast<size_t>(0);
        }
    }
    const auto failure = Error(ErrorCode::SOCKET_CLOSED, "TLS read failed: " + sslError());
    lastError_ = failure.toString();
    return failure;
}

Result<size_t> TlsSocket::sendBlocking(std::span<const uint8_t> data, int timeoutMs) {
    if (ssl_ == nullptr) {
        return Error(ErrorCode::SOCKET_CLOSED, "TLS session is not open");
    }
    if (data.empty()) {
        return static_cast<size_t>(0);
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   deadline - std::chrono::steady_clock::now())
                                   .count();
        if (remaining <= 0) {
            return Error(ErrorCode::SOCKET_TIMEOUT, "timed out while writing");
        }
        ERR_clear_error();
        auto* ssl = static_cast<SSL*>(ssl_);
        const int result = SSL_write(ssl, data.data(), static_cast<int>(data.size()));
        if (result > 0) {
            accountSent(static_cast<size_t>(result));
            return static_cast<size_t>(result);
        }
        const int error = SSL_get_error(ssl, result);
        if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
            if (tcp_ != nullptr && !tcp_->waitWritable(static_cast<int>(remaining))) {
                return Error(ErrorCode::SOCKET_TIMEOUT, "timed out while writing");
            }
            continue;
        }
        const auto failure = Error(ErrorCode::SOCKET_CLOSED, "TLS write failed: " + sslError());
        lastError_ = failure.toString();
        return failure;
    }
}

Result<size_t> TlsSocket::receiveBlocking(std::span<uint8_t> buffer, int timeoutMs) {
    if (ssl_ == nullptr) {
        return Error(ErrorCode::SOCKET_CLOSED, "TLS session is not open");
    }
    if (buffer.empty()) {
        return static_cast<size_t>(0);
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   deadline - std::chrono::steady_clock::now())
                                   .count();
        if (remaining <= 0) {
            return Error(ErrorCode::SOCKET_TIMEOUT, "timed out waiting for TLS data");
        }
        if (tcp_ != nullptr && !tcp_->waitReadable(static_cast<int>(remaining))) {
            return Error(ErrorCode::SOCKET_TIMEOUT, "timed out waiting for TLS data");
        }
        ERR_clear_error();
        auto* ssl = static_cast<SSL*>(ssl_);
        const int result = SSL_read(ssl, buffer.data(), static_cast<int>(buffer.size()));
        if (result > 0) {
            accountReceived(static_cast<size_t>(result));
            return static_cast<size_t>(result);
        }
        const int error = SSL_get_error(ssl, result);
        if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
            continue;
        }
        if (error == SSL_ERROR_ZERO_RETURN) {
            return static_cast<size_t>(0);
        }
        const auto failure = Error(ErrorCode::SOCKET_CLOSED, "TLS read failed: " + sslError());
        lastError_ = failure.toString();
        return failure;
    }
}

bool TlsSocket::readable() const { return tcp_ && tcp_->readable(); }
bool TlsSocket::writable() const { return tcp_ && tcp_->writable(); }

std::string TlsSocket::peerCertificateSubject() const {
    if (ssl_ == nullptr) {
        return {};
    }
    auto* ssl = static_cast<SSL*>(ssl_);
    X509* certificate = SSL_get1_peer_certificate(ssl);
    if (certificate == nullptr) {
        return {};
    }
    char buffer[512] = {};
    X509_NAME_oneline(X509_get_subject_name(certificate), buffer, sizeof(buffer));
    X509_free(certificate);
    return buffer;
}

std::string TlsSocket::cipherName() const {
    if (ssl_ == nullptr) {
        return {};
    }
    const SSL_CIPHER* cipher = SSL_get_current_cipher(static_cast<SSL*>(ssl_));
    return cipher == nullptr ? std::string("none") : SSL_CIPHER_get_name(cipher);
}

} // namespace zephyr::net
