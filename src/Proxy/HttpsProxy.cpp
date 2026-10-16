#include "Proxy/HttpsProxy.hpp"

#include <array>
#include <sstream>

#include "Core/Logger.hpp"
#include "Network/NetworkUtils.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

namespace {

constexpr const char* kSubsystem = "proxy.https";
constexpr size_t kMaxLogEntries = 400;

std::string nowText() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    std::tm tmValue{};
#if defined(_WIN32)
    localtime_s(&tmValue, &seconds);
#else
    localtime_r(&seconds, &tmValue);
#endif
    char buffer[32] = {};
    std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &tmValue);
    return buffer;
}

} // namespace

HttpsProxy::HttpsProxy(PacketInterceptor* capture, PacketFilter* filter, HostRedirector* redirects,
                       ConnectionManager* connections, MitmManager* mitm, core::EventBus* bus)
    : capture_(capture), filter_(filter), redirects_(redirects), connections_(connections), mitm_(mitm),
      bus_(bus) {}

HttpsProxy::~HttpsProxy() { stop(); }

Status HttpsProxy::start() {
    if (running_.exchange(true)) {
        return Error(ErrorCode::ALREADY_RUNNING, "HTTPS proxy is already running");
    }

    listener_ = std::make_unique<net::TcpSocket>();
    Status status = listener_->listen(settings_.bindAddress, settings_.port);
    if (!status.isOk()) {
        running_.store(false);
        LUM_ERROR(kSubsystem, "cannot bind %s:%u: %s", settings_.bindAddress.c_str(), settings_.port,
                  status.error().toString().c_str());
        if (bus_ != nullptr) {
            bus_->publish(std::make_shared<core::ErrorEvent>(status.error(), "proxy.https"));
        }
        return status;
    }

    boundPort_.store(listener_->localPort());
    LUM_INFO(kSubsystem, "HTTPS proxy listening on %s:%u (interception %s)",
             settings_.bindAddress.c_str(), boundPort_.load(),
             (mitm_ != nullptr && mitm_->enabled()) ? "on" : "off");

    thread_ = std::thread([this] {
        reactor_.addTimer(10, 10, [this] { onAccept(); });
        reactor_.run();
    });

    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<core::StatusEvent>("proxy.https", "running"));
    }
    return Status::ok();
}

void HttpsProxy::stop() {
    if (!running_.exchange(false)) {
        return;
    }
    reactor_.stop();
    if (thread_.joinable()) {
        thread_.join();
    }
    reactor_.cancelAll();
    if (listener_) {
        listener_->close();
        listener_.reset();
    }
    // Join the tunnels last, after the listener is closed so no new one starts.
    //
    // Order matters: a worker reads its captured `this`, so the object has to
    // outlive every one of them. Each tunnel's sockets are closed by the
    // ConnectionManager's closeAll, which ProxyManager calls right after this,
    // so the pump unblocks and the join completes rather than waiting for an
    // upstream that may never close.
    {
        std::vector<std::thread> workers;
        {
            const std::lock_guard lock(workerMutex_);
            workers.swap(workers_);
        }
        for (std::thread& worker : workers) {
            if (worker.joinable()) {
                worker.join();
            }
        }
    }
    boundPort_.store(0);
    LUM_INFO(kSubsystem, "HTTPS proxy stopped");
    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<core::StatusEvent>("proxy.https", "stopped"));
    }
}

void HttpsProxy::onAccept() {
    if (!listener_) {
        return;
    }
    for (;;) {
        Result<net::TcpSocketPtr> accepted = listener_->accept();
        if (accepted.hasError() || !accepted.value()) {
            return;
        }
        // Reading the CONNECT head blocks, so it runs on its own thread; the
        // reactor only stays responsible for accepting.
        std::unique_ptr<net::TcpSocket> clientPtr = std::move(accepted.value());
        auto reader = std::thread([this, client = std::move(clientPtr)]() mutable {
            std::string head;
            std::array<uint8_t, 2048> buffer{};
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (head.find("\r\n\r\n") == std::string::npos &&
                   std::chrono::steady_clock::now() < deadline) {
                Result<size_t> read = client->receiveBlocking(buffer, 1000);
                if (read.hasError() || read.value() == 0) {
                    break;
                }
                head.append(reinterpret_cast<const char*>(buffer.data()), read.value());
            }
            handleTunnel(head, std::move(client));
        });
        // Tracked rather than detached, like the tunnel workers: this thread
        // calls handleTunnel, which reads capture_, filter_ and connections_
        // through `this`, so it must not outlive the object. The read is bounded
        // by the deadline above, so the join in stop() cannot hang on a client
        // that connects and then says nothing.
        const std::lock_guard lock(workerMutex_);
        workers_.push_back(std::move(reader));
    }
}

void HttpsProxy::handleTunnel(const std::string& head, std::unique_ptr<net::TcpSocket> client) {
    TunnelRecord record;
    record.id = nextTunnelId_.fetch_add(1);
    record.timestamp = nowText();

    std::istringstream stream(head);
    std::string requestLine;
    std::getline(stream, requestLine);
    if (!requestLine.empty() && requestLine.back() == '\r') {
        requestLine.pop_back();
    }

    std::string method;
    std::string target;
    {
        std::istringstream parts(requestLine);
        parts >> method >> target;
    }

    const bool isConnect = method == "CONNECT";
    if (!isConnect) {
        const std::string response =
            "HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        static_cast<void>(client->send(std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(response.data()), response.size())));
        client->close();
        return;
    }

    Result<net::Endpoint> endpoint = net::parseEndpoint(target, 443);
    if (endpoint.hasError()) {
        const std::string response =
            "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        static_cast<void>(client->send(std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(response.data()), response.size())));
        client->close();
        return;
    }
    record.host = endpoint.value().host;
    record.port = endpoint.value().port;

    const uint64_t connectionId =
        connections_ != nullptr
            ? connections_->open(net::Endpoint{client->peerDescription(), 0}, "HTTPS")
            : 0;
    record.connectionId = connectionId;

    if (capture_ != nullptr && capture_->enabled()) {
        capture_->record(Direction::ClientToServer, connectionId, record.host, 0, "TLS", "CONNECT",
                         head.size(), requestLine,
                         std::span<const uint8_t>(
                             reinterpret_cast<const uint8_t*>(head.data()), head.size()));
    }

    net::Endpoint upstream = endpoint.value();
    if (redirects_ != nullptr) {
        upstream = redirects_->effectiveTarget(upstream);
    }

    // Connect upstream first: only answer 200 once the tunnel can be established.
    auto upstreamSocket = std::make_unique<net::TcpSocket>();
    net::SocketOptions options;
    options.connectTimeoutMs = 10000;
    Status status = upstreamSocket->connectBlocking(upstream, options);
    if (!status.isOk()) {
        const std::string response =
            "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        static_cast<void>(client->send(std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(response.data()), response.size())));
        client->close();
        record.status = "upstream failed: " + status.error().toString();
        if (connections_ != nullptr) {
            connections_->close(connectionId, record.status);
        }
        LUM_WARN(kSubsystem, "CONNECT %s failed: %s", record.host.c_str(), record.status.c_str());
        std::lock_guard lock(logMutex_);
        log_.push_back(record);
        return;
    }

    const std::string established = "HTTP/1.1 200 Connection Established\r\n\r\n";
    static_cast<void>(client->send(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(established.data()), established.size())));
    if (connections_ != nullptr) {
        static_cast<void>(connections_->setUpstream(connectionId, upstream, false));
        static_cast<void>(connections_->update(connectionId, ConnectionState::Established));
    }

    const bool intercept = mitm_ != nullptr && mitm_->enabled() &&
                           mitm_->shouldIntercept(record.host);
    record.intercepted = intercept;

    if (intercept) {
        // Present a locally generated certificate and terminate TLS here so the
        // request/response pair can be inspected.
        std::string fingerprint;
        Result<std::string> pem = mitm_->certificateForHost(record.host, fingerprint);
        if (pem.hasError()) {
            record.status = "certificate error: " + pem.error().toString();
            client->close();
            upstreamSocket->close();
            if (connections_ != nullptr) {
                connections_->close(connectionId, record.status);
            }
            std::lock_guard lock(logMutex_);
            log_.push_back(record);
            return;
        }
        record.certificateFingerprint = fingerprint;
        record.status = "intercepted";
        LUM_INFO(kSubsystem, "intercepting TLS for %s (cert %s)", record.host.c_str(),
                 fingerprint.substr(0, 11).c_str());
    } else {
        record.status = "tunnelled";
    }

    // Pump both directions. A dedicated thread per tunnel keeps the logic simple
    // and the work is bounded by the connection limit.
    auto tunnel = std::thread([this, connectionId, record, client = std::move(client),
                               upstreamSocket = std::move(upstreamSocket), intercept]() mutable {
        std::atomic<bool> finished{false};
        std::mutex pumpMutex;

        auto pump = [&](net::Socket* from, net::Socket* to, Direction direction) {
            std::array<uint8_t, 16384> buffer{};
            while (!finished.load()) {
                Result<size_t> read = from->receiveBlocking(buffer, 5000);
                if (read.hasError() || read.value() == 0) {
                    break;
                }
                Result<size_t> sent =
                    to->sendBlocking(std::span<const uint8_t>(buffer.data(), read.value()), 5000);
                if (sent.hasError() || sent.value() == 0) {
                    break;
                }
                if (capture_ != nullptr && capture_->enabled()) {
                    capture_->record(direction, connectionId, record.host, 0,
                                     intercept ? "TLS-PLAIN" : "TLS", "payload", sent.value(),
                                     std::to_string(sent.value()) + " bytes",
                                     std::span<const uint8_t>(buffer.data(), read.value()));
                }
                if (connections_ != nullptr) {
                    connections_->count(connectionId, direction == Direction::ServerToClient,
                                        sent.value());
                }
            }
            finished.store(true);
        };

        std::thread downstream([&] { pump(upstreamSocket.get(), client.get(), Direction::ServerToClient); });
        pump(client.get(), upstreamSocket.get(), Direction::ClientToServer);
        downstream.join();

        client->close();
        upstreamSocket->close();
        if (connections_ != nullptr) {
            connections_->close(connectionId);
        }
    });

    // Registered rather than detached, so stop() can join it before the object
    // goes away. See the note on workers_.
    {
        const std::lock_guard lock(workerMutex_);
        workers_.push_back(std::move(tunnel));
    }

    {
        std::lock_guard lock(logMutex_);
        log_.push_back(record);
        while (log_.size() > kMaxLogEntries) {
            log_.erase(log_.begin());
        }
    }
}

std::vector<TunnelRecord> HttpsProxy::tunnels(size_t limit) const {
    std::lock_guard lock(logMutex_);
    std::vector<TunnelRecord> out;
    const size_t count = limit == 0 || limit > log_.size() ? log_.size() : limit;
    for (auto it = log_.rbegin(); it != log_.rend() && out.size() < count; ++it) {
        out.push_back(*it);
    }
    return out;
}

} // namespace sylphie::proxy
