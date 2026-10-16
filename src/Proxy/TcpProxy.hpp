#pragma once

// TCP proxy: a local listener that forwards every accepted connection to an
// upstream endpoint while capturing, filtering and forwarding traffic.
//
//   client ──▶ ProxySession ──▶ upstream
//   client ◀── ProxySession ◀── upstream
//
// One thread and one Reactor per proxy; sessions never block.

#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Core/EventBus.hpp"
#include "Network/Reactor.hpp"
#include "Network/TcpSocket.hpp"
#include "Proxy/ConnectionManager.hpp"
#include "Proxy/HostRedirector.hpp"
#include "Proxy/PacketFilter.hpp"
#include "Proxy/PacketInterceptor.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

struct ProxySettings {
    std::string bindAddress = "127.0.0.1";
    uint16_t port = 18081;
    std::string upstreamHost;
    uint16_t upstreamPort = 1701;
    bool enabled = false;
    uint32_t connectTimeoutMs = 10000;
    size_t maxConnections = 512;
};

/// One proxied connection.
class ProxySession {
public:
    ProxySession(ConnectionManager::Id id, std::unique_ptr<net::TcpSocket> client,
                 net::Endpoint upstream, PacketInterceptor* capture, PacketFilter* filter,
                 net::Reactor* reactor, ConnectionManager* connections);
    ~ProxySession();

    ProxySession(const ProxySession&) = delete;
    ProxySession& operator=(const ProxySession&) = delete;

    /// Connects the upstream socket and starts pumping both directions.
    core::Status start();
    void stop();

    [[nodiscard]] ConnectionManager::Id id() const noexcept { return id_; }
    [[nodiscard]] net::TcpSocket* clientSocket() { return client_.get(); }
    [[nodiscard]] net::Socket* upstreamSocket() { return upstreamSocket_.get(); }
    [[nodiscard]] bool finished() const noexcept { return finished_.load(); }
    [[nodiscard]] const net::Endpoint& upstream() const noexcept { return upstream_; }

    /// Replaces the upstream socket, used by the HTTPS interception path.
    void adoptUpstream(std::unique_ptr<net::Socket> socket);
    /// Starts raw pumping once both halves exist.
    void beginPumping();

private:
    void onClientReadable();
    void onUpstreamReadable();
    void forward(std::vector<uint8_t>& buffer, Direction direction);
    void finish(const std::string& reason);

    ConnectionManager::Id id_ = 0;
    std::unique_ptr<net::TcpSocket> client_;
    std::unique_ptr<net::Socket> upstreamSocket_;
    net::Endpoint upstream_;
    PacketInterceptor* capture_ = nullptr;
    PacketFilter* filter_ = nullptr;
    ConnectionManager* connections_ = nullptr;
    net::Reactor* reactor_ = nullptr;
    net::Reactor::WatchId clientWatch_ = 0;
    net::Reactor::WatchId upstreamWatch_ = 0;
    std::vector<uint8_t> clientToUpstream_;
    std::vector<uint8_t> upstreamToClient_;
    std::atomic<bool> finished_{false};
    std::mutex mutex_;
};

class TcpProxy {
public:
    TcpProxy(PacketInterceptor* capture, PacketFilter* filter, HostRedirector* redirects,
             ConnectionManager* connections, core::EventBus* bus);
    ~TcpProxy();

    TcpProxy(const TcpProxy&) = delete;
    TcpProxy& operator=(const TcpProxy&) = delete;

    void setSettings(const ProxySettings& settings);
    [[nodiscard]] const ProxySettings& settings() const noexcept { return settings_; }

    core::Status start();
    void stop();
    [[nodiscard]] bool running() const noexcept { return running_.load(); }
    [[nodiscard]] uint16_t boundPort() const noexcept { return boundPort_.load(); }
    [[nodiscard]] size_t sessionCount() const;

    /// Pump helper shared with the HTTP and HTTPS proxies.
    [[nodiscard]] net::Reactor& reactor() noexcept { return reactor_; }
    [[nodiscard]] ConnectionManager* connections() const noexcept { return connections_; }
    [[nodiscard]] PacketInterceptor* capture() const noexcept { return capture_; }
    [[nodiscard]] PacketFilter* filter() const noexcept { return filter_; }
    [[nodiscard]] HostRedirector* redirects() const noexcept { return redirects_; }
    [[nodiscard]] core::EventBus* bus() const noexcept { return bus_; }

    /// Creates a session for an already accepted client socket.
    core::Result<ConnectionManager::Id> adopt(std::unique_ptr<net::TcpSocket> client,
                                              const net::Endpoint& upstream);

    void closeAll();

private:
    void acceptLoop();
    void onAccept();

    ProxySettings settings_;
    PacketInterceptor* capture_ = nullptr;
    PacketFilter* filter_ = nullptr;
    HostRedirector* redirects_ = nullptr;
    ConnectionManager* connections_ = nullptr;
    core::EventBus* bus_ = nullptr;

    std::unique_ptr<net::TcpSocket> listener_;
    net::Reactor reactor_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<uint16_t> boundPort_{0};
    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<ProxySession>> sessions_;
};

} // namespace sylphie::proxy
