#pragma once

// HTTP proxy.
//
// Handles absolute form requests ("GET http://host/path HTTP/1.1") by opening
// an upstream session through the shared TcpProxy machinery, so capture,
// filtering and statistics behave exactly like the TCP path.

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Core/EventBus.hpp"
#include "Network/HttpClient.hpp"
#include "Network/Reactor.hpp"
#include "Proxy/TcpProxy.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

struct HttpRequestRecord {
    uint64_t id = 0;
    uint64_t connectionId = 0;
    std::string method;
    std::string url;
    std::string host;
    uint16_t port = 80;
    int statusCode = 0;
    size_t requestBytes = 0;
    size_t responseBytes = 0;
    std::string timestamp;
    bool failed = false;
    std::string error;
};

class HttpProxy {
public:
    HttpProxy(PacketInterceptor* capture, PacketFilter* filter, HostRedirector* redirects,
              ConnectionManager* connections, core::EventBus* bus);
    ~HttpProxy();

    HttpProxy(const HttpProxy&) = delete;
    HttpProxy& operator=(const HttpProxy&) = delete;

    void setSettings(const ProxySettings& settings) { settings_ = settings; }
    [[nodiscard]] const ProxySettings& settings() const noexcept { return settings_; }

    core::Status start();
    void stop();
    [[nodiscard]] bool running() const noexcept { return running_.load(); }
    [[nodiscard]] uint16_t boundPort() const noexcept { return boundPort_.load(); }

    /// Parsed request log, newest first.
    [[nodiscard]] std::vector<HttpRequestRecord> log(size_t limit = 200) const;
    void clearLog();
    [[nodiscard]] size_t requestCount() const noexcept { return requestCount_.load(); }
    [[nodiscard]] size_t failureCount() const noexcept { return failureCount_.load(); }

private:
    void onAccept();
    void handleClient(uint64_t connectionId, std::shared_ptr<net::TcpSocket> client);
    void handleRequest(uint64_t connectionId, const std::string& head, std::shared_ptr<net::TcpSocket> client);

    ProxySettings settings_;
    PacketInterceptor* capture_ = nullptr;
    PacketFilter* filter_ = nullptr;
    HostRedirector* redirects_ = nullptr;
    ConnectionManager* connections_ = nullptr;
    core::EventBus* bus_ = nullptr;

    std::unique_ptr<net::TcpSocket> listener_;
    net::Reactor reactor_;
    std::thread thread_;
    /// Per-client worker threads, joined by stop() rather than detached. Each
    /// one reads capture_, filter_ and connections_ through `this`, so a worker
    /// that outlives the proxy is a use-after-free and not merely a leak.
    std::mutex workerMutex_;
    std::vector<std::thread> workers_;
    std::atomic<bool> running_{false};
    std::atomic<uint16_t> boundPort_{0};
    std::atomic<uint64_t> nextRequestId_{1};
    std::atomic<size_t> requestCount_{0};
    std::atomic<size_t> failureCount_{0};
    mutable std::mutex logMutex_;
    std::vector<HttpRequestRecord> log_;
};

} // namespace sylphie::proxy
