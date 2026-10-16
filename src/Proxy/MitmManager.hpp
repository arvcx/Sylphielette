#pragma once

// TLS interception support.
//
// Sylphie can generate a local certificate authority and per host leaf
// certificates so an explicitly enabled HTTPS connection can be inspected. This
// is only used for traffic the operator controls: interception is off by default,
// limited to an allow list of hosts, and the CA never leaves the machine.
//
//   ca.key / ca.crt      local authority (created on first use)
//   hosts/<host>.pem     generated leaf certificate + key
//
// The CA private key is stored inside the certificate directory with owner only
// permissions, and the UI states clearly that interception is active.

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "Core/Error.hpp"
#include "Core/Storage.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

struct MitmStatus {
    bool enabled = false;
    bool caReady = false;
    bool intercepting = false;
    size_t issuedCertificates = 0;
    std::string caPath;
    std::string caSubject = "Sylphie Local CA";
    std::string currentHost;
    std::string lastError;
    std::vector<std::string> allowedHosts;
};

class MitmManager {
public:
    explicit MitmManager(std::string certificateDirectory);
    ~MitmManager();

    MitmManager(const MitmManager&) = delete;
    MitmManager& operator=(const MitmManager&) = delete;

    /// Creates or loads the local authority. Safe to call repeatedly.
    core::Status ensureAuthority();

    /// Enables interception for the given host allow list (empty = all hosts,
    /// which the UI warns about).
    void setEnabled(bool enabled, std::vector<std::string> allowedHosts = {});
    [[nodiscard]] bool enabled() const noexcept { return enabled_.load(); }
    [[nodiscard]] bool shouldIntercept(const std::string& host) const;

    /// Issues (or returns a cached) leaf certificate for a host.
    ///
    /// `pemOut` receives certificate + private key in one PEM bundle, which is
    /// what an SSL_CTX needs. `fingerprint` receives the SHA-256 fingerprint for
    /// the UI.
    core::Result<std::string> certificateForHost(const std::string& host, std::string& fingerprint);

    [[nodiscard]] MitmStatus status() const;
    [[nodiscard]] std::string authorityPath() const;
    [[nodiscard]] std::string authorityCertificatePath() const;

    /// Removes generated host certificates. The CA is kept.
    void clearCertificates();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string directory_;
    std::atomic<bool> enabled_{false};
    mutable std::mutex mutex_;
    std::vector<std::string> allowedHosts_;
    std::atomic<size_t> issued_{0};
    std::string lastError_;
    std::string currentHost_;
    bool caReady_ = false;
};

} // namespace sylphie::proxy
