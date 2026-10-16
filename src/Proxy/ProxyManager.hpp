#pragma once

// Proxy subsystem facade.
//
// Owns the capture ring, the filter chain, the host redirector, the connection
// registry, the MITM authority and the three listeners. The UI talks to this
// object only; it never touches a socket.

#include <atomic>
#include <memory>
#include <string>

#include "Core/Config.hpp"
#include "Core/EventBus.hpp"
#include "Core/Json.hpp"
#include "Proxy/ConnectionManager.hpp"
#include "Proxy/HostRedirector.hpp"
#include "Proxy/HttpProxy.hpp"
#include "Proxy/HttpsProxy.hpp"
#include "Proxy/MitmManager.hpp"
#include "Proxy/PacketFilter.hpp"
#include "Proxy/PacketInterceptor.hpp"
#include "Proxy/TcpProxy.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

struct ProxyRuntimeStatus {
    bool tcpRunning = false;
    bool httpRunning = false;
    bool httpsRunning = false;
    uint16_t tcpPort = 0;
    uint16_t httpPort = 0;
    uint16_t httpsPort = 0;
    size_t activeConnections = 0;
    uint64_t packetsCaptured = 0;
    uint64_t packetsDropped = 0;
    double packetsPerSecond = 0.0;
    bool mitmEnabled = false;
    bool caReady = false;
    size_t issuedCertificates = 0;
};

class ProxyManager {
public:
    ProxyManager(core::EventBus* bus, core::Config* config, const std::string& certificateDirectory);
    ~ProxyManager();

    ProxyManager(const ProxyManager&) = delete;
    ProxyManager& operator=(const ProxyManager&) = delete;

    /// Reads the proxy.* section of the configuration.
    void applyConfig(const core::Config& config);

    core::Status start();
    core::Status startTcp();
    core::Status startHttp();
    core::Status startHttps();
    void stop();
    void stopAll();

    [[nodiscard]] bool running() const;
    [[nodiscard]] ProxyRuntimeStatus status() const;

    [[nodiscard]] PacketInterceptor& capture() noexcept { return *capture_; }
    [[nodiscard]] PacketFilter& filter() noexcept { return *filter_; }
    [[nodiscard]] HostRedirector& redirects() noexcept { return *redirects_; }
    [[nodiscard]] ConnectionManager& connections() noexcept { return *connections_; }
    [[nodiscard]] MitmManager& mitm() noexcept { return *mitm_; }
    [[nodiscard]] HttpProxy& http() noexcept { return *http_; }
    [[nodiscard]] HttpsProxy& https() noexcept { return *https_; }
    [[nodiscard]] TcpProxy& tcp() noexcept { return *tcp_; }

    /// Persists filters, redirects and settings to the configuration.
    Status saveTo(core::Config& config) const;

    /// Called once per UI frame to refresh the packet rate.
    void tick();

    [[nodiscard]] core::JsonValue toJson() const;

private:
    core::EventBus* bus_ = nullptr;
    core::Config* config_ = nullptr;

    std::unique_ptr<PacketInterceptor> capture_;
    std::unique_ptr<PacketFilter> filter_;
    std::unique_ptr<HostRedirector> redirects_;
    std::unique_ptr<ConnectionManager> connections_;
    std::unique_ptr<MitmManager> mitm_;
    std::unique_ptr<TcpProxy> tcp_;
    std::unique_ptr<HttpProxy> http_;
    std::unique_ptr<HttpsProxy> https_;

    ProxySettings tcpSettings_;
    ProxySettings httpSettings_;
    ProxySettings httpsSettings_;
    std::atomic<bool> mitmEnabled_{false};
};

} // namespace sylphie::proxy
