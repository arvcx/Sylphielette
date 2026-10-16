#pragma once

// HTTPS proxy.
//
//   CONNECT host:443 → tunnel (passthrough)
//                 → intercepted (local certificate, plaintext inspection)
//
// Interception is driven by MitmManager and only applies to hosts the user
// explicitly allowed. Tunnelled traffic is still captured at the frame level so
// the inspector shows sizes and timing even when the payload stays encrypted.

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Core/EventBus.hpp"
#include "Network/Reactor.hpp"
#include "Network/TcpSocket.hpp"
#include "Network/TlsSocket.hpp"
#include "Proxy/ConnectionManager.hpp"
#include "Proxy/HostRedirector.hpp"
#include "Proxy/MitmManager.hpp"
#include "Proxy/PacketFilter.hpp"
#include "Proxy/PacketInterceptor.hpp"
#include "Proxy/TcpProxy.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

struct TunnelRecord {
    uint64_t id = 0;
    uint64_t connectionId = 0;
    std::string host;
    uint16_t port = 443;
    bool intercepted = false;
    std::string certificateFingerprint;
    std::string status;
    size_t bytes = 0;
    std::string timestamp;
};

class HttpsProxy {
public:
    HttpsProxy(PacketInterceptor* capture, PacketFilter* filter, HostRedirector* redirects,
               ConnectionManager* connections, MitmManager* mitm, core::EventBus* bus);
    ~HttpsProxy();

    HttpsProxy(const HttpsProxy&) = delete;
    HttpsProxy& operator=(const HttpsProxy&) = delete;

    void setSettings(const ProxySettings& settings) { settings_ = settings; }
    [[nodiscard]] const ProxySettings& settings() const noexcept { return settings_; }

    core::Status start();
    void stop();
    [[nodiscard]] bool running() const noexcept { return running_.load(); }
    [[nodiscard]] uint16_t boundPort() const noexcept { return boundPort_.load(); }
    [[nodiscard]] std::vector<TunnelRecord> tunnels(size_t limit = 200) const;

private:
    void onAccept();
    void handleTunnel(const std::string& head, std::unique_ptr<net::TcpSocket> client);

    ProxySettings settings_;
    PacketInterceptor* capture_ = nullptr;
    PacketFilter* filter_ = nullptr;
    HostRedirector* redirects_ = nullptr;
    ConnectionManager* connections_ = nullptr;
    MitmManager* mitm_ = nullptr;
    core::EventBus* bus_ = nullptr;

    std::unique_ptr<net::TcpSocket> listener_;
    net::Reactor reactor_;
    std::thread thread_;
    /// Per-tunnel worker threads.
    ///
    /// Tracked rather than detached. A tunnel thread captures `this` for the
    /// capture, filter and connection pointers, so a detached one outliving the
    /// object is a use-after-free rather than a leak: ProxyManager's destructor
    /// deletes the HttpsProxy while a tunnel is still pumping. stop() joins
    /// them, which is why shutting the proxy down is a bounded operation.
    std::mutex workerMutex_;
    std::vector<std::thread> workers_;
    std::atomic<bool> running_{false};
    std::atomic<uint16_t> boundPort_{0};
    std::atomic<uint64_t> nextTunnelId_{1};
    mutable std::mutex logMutex_;
    std::vector<TunnelRecord> log_;
};

} // namespace sylphie::proxy
