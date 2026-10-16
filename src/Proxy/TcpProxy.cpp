#include "Proxy/TcpProxy.hpp"

#include <algorithm>
#include <array>

#include "Core/Logger.hpp"
#include "Network/NetworkUtils.hpp"
#include "Protocol/GamePacket.hpp"
#include "Protocol/PacketTypes.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Status;

namespace {
constexpr const char* kSubsystem = "proxy.tcp";
constexpr size_t kMaxPendingBytes = 4u * 1024u * 1024u;
} // namespace

// ---------------------------------------------------------------------------
// ProxySession
// ---------------------------------------------------------------------------

ProxySession::ProxySession(ConnectionManager::Id id, std::unique_ptr<net::TcpSocket> client,
                           net::Endpoint upstream, PacketInterceptor* capture, PacketFilter* filter,
                           net::Reactor* reactor, ConnectionManager* connections)
    : id_(id), client_(std::move(client)), upstream_(upstream), capture_(capture), filter_(filter),
      connections_(connections), reactor_(reactor) {}

ProxySession::~ProxySession() { stop(); }

Status ProxySession::start() {
    if (upstream_.host.empty()) {
        const Status status = Error(ErrorCode::PROXY_UPSTREAM_FAILED, "no upstream target");
        finish(status.error().toString());
        return status;
    }

    net::Endpoint target = upstream_;
    if (connections_ != nullptr) {
        static_cast<void>(connections_->setUpstream(id_, target, false));
        static_cast<void>(connections_->update(id_, ConnectionState::Connecting));
    }

    auto socket = std::make_unique<net::TcpSocket>();
    net::SocketOptions options;
    options.connectTimeoutMs = 10000;
    Status status = socket->connectBlocking(target, options);
    if (!status.isOk()) {
        finish("upstream connect failed: " + status.error().toString());
        return status;
    }
    upstream_ = target;
    // The session has to own the socket: a local here would close the
    // connection as soon as start() returned.
    upstreamSocket_ = std::move(socket);
    if (connections_ != nullptr) {
        static_cast<void>(connections_->update(id_, ConnectionState::Established));
    }
    beginPumping();
    return Status::ok();
}

void ProxySession::adoptUpstream(std::unique_ptr<net::Socket> socket) {
    upstreamSocket_ = std::move(socket);
    beginPumping();
}

void ProxySession::beginPumping() {
    if (client_ == nullptr || upstreamSocket_ == nullptr || finished_.load()) {
        return;
    }
    std::lock_guard lock(mutex_);
    if (clientWatch_ != 0) {
        return;
    }
    clientWatch_ = reactor_->watch(client_.get(), [this](net::Socket& socket) {
        static_cast<void>(socket);
        onClientReadable();
    });
    upstreamWatch_ = reactor_->watch(upstreamSocket_.get(), [this](net::Socket& socket) {
        static_cast<void>(socket);
        onUpstreamReadable();
    });
}

void ProxySession::onClientReadable() {
    std::array<uint8_t, 16384> buffer{};
    Result<size_t> read = client_->receive(buffer);
    if (read.hasError()) {
        finish(read.error().toString());
        return;
    }
    if (read.value() == 0) {
        if (client_->peerClosed()) {
            finish("client closed");
        }
        return;
    }
    clientToUpstream_.insert(clientToUpstream_.end(), buffer.begin(), buffer.begin() + read.value());
    forward(clientToUpstream_, Direction::ClientToServer);
}

void ProxySession::onUpstreamReadable() {
    std::array<uint8_t, 16384> buffer{};
    Result<size_t> read = upstreamSocket_->receive(buffer);
    if (read.hasError()) {
        finish(read.error().toString());
        return;
    }
    if (read.value() == 0) {
        finish("upstream closed");
        return;
    }
    upstreamToClient_.insert(upstreamToClient_.end(), buffer.begin(), buffer.begin() + read.value());
    forward(upstreamToClient_, Direction::ServerToClient);
}

void ProxySession::forward(std::vector<uint8_t>& buffer, Direction direction) {
    if (buffer.empty()) {
        return;
    }

    // Try to interpret the buffer as game packets so the inspector can show
    // decoded types; a stream that does not parse is forwarded untouched.
    if (capture_ != nullptr && capture_->enabled()) {
        protocol::GamePacket::Deframer deframer;
        deframer.append(std::span<const uint8_t>(buffer.data(), buffer.size()));
        protocol::GamePacket packet;
        while (deframer.next(packet)) {
            const std::string typeName = protocol::netIdName(packet.netId());
            const std::string span(reinterpret_cast<const char*>(buffer.data()), buffer.size());
            const FilterDecision decision = capture_->record(
                direction, id_, client_->peerDescription(), packet.netId(), "GAME", typeName,
                packet.size(), typeName + ' ' + packet.describe(), packet.payload());
            if (decision.drop) {
                // The whole buffer is dropped; the inspector already recorded it.
                buffer.clear();
                return;
            }
        }
    }

    net::Socket* destination =
        direction == Direction::ClientToServer ? upstreamSocket_.get() : client_.get();
    size_t written = 0;
    while (written < buffer.size()) {
        Result<size_t> sent = destination->send(
            std::span<const uint8_t>(buffer.data() + written, buffer.size() - written));
        if (sent.hasError()) {
            finish(sent.error().toString());
            return;
        }
        if (sent.value() == 0) {
            break; // socket buffer is full; the readable watch will retry
        }
        written += sent.value();
    }
    if (connections_ != nullptr) {
        connections_->count(id_, direction == Direction::ServerToClient, written);
    }
    if (written >= buffer.size()) {
        buffer.clear();
    } else {
        buffer.erase(buffer.begin(), buffer.begin() + static_cast<ptrdiff_t>(written));
    }
    if (buffer.size() > kMaxPendingBytes) {
        LUM_WARN(kSubsystem, "connection #%llu exceeded the pending buffer, closing",
                 static_cast<unsigned long long>(id_));
        finish("pending buffer overflow");
    }
}

void ProxySession::stop() {
    if (finished_.exchange(true)) {
        return;
    }
    if (reactor_ != nullptr) {
        if (clientWatch_ != 0) {
            reactor_->cancel(clientWatch_);
        }
        if (upstreamWatch_ != 0) {
            reactor_->cancel(upstreamWatch_);
        }
    }
    if (client_) {
        client_->close();
    }
    if (upstreamSocket_) {
        upstreamSocket_->close();
    }
    if (connections_ != nullptr) {
        connections_->close(id_);
    }
}

void ProxySession::finish(const std::string& reason) {
    if (finished_.exchange(true)) {
        return;
    }
    if (connections_ != nullptr) {
        connections_->close(id_, reason);
    }
    if (client_) {
        client_->close();
    }
    if (upstreamSocket_) {
        upstreamSocket_->close();
    }
    LUM_DEBUG(kSubsystem, "connection #%llu closed: %s", static_cast<unsigned long long>(id_),
              reason.c_str());
}

// ---------------------------------------------------------------------------
// TcpProxy
// ---------------------------------------------------------------------------

TcpProxy::TcpProxy(PacketInterceptor* capture, PacketFilter* filter, HostRedirector* redirects,
                   ConnectionManager* connections, core::EventBus* bus)
    : capture_(capture), filter_(filter), redirects_(redirects), connections_(connections), bus_(bus) {}

TcpProxy::~TcpProxy() { stop(); }

void TcpProxy::setSettings(const ProxySettings& settings) { settings_ = settings; }

Status TcpProxy::start() {
    if (running_.exchange(true)) {
        return Error(ErrorCode::ALREADY_RUNNING, "TCP proxy is already running");
    }

    listener_ = std::make_unique<net::TcpSocket>();
    Status status = listener_->listen(settings_.bindAddress, settings_.port);
    if (!status.isOk()) {
        running_.store(false);
        LUM_ERROR(kSubsystem, "cannot bind %s:%u: %s", settings_.bindAddress.c_str(), settings_.port,
                  status.error().toString().c_str());
        if (bus_ != nullptr) {
            bus_->publish(std::make_shared<core::ErrorEvent>(status.error(), "proxy.tcp"));
        }
        return status;
    }

    boundPort_.store(listener_->localPort());
    if (settings_.port == 0) {
        settings_.port = boundPort_.load();
    }
    LUM_INFO(kSubsystem, "TCP proxy listening on %s:%u -> %s:%u", settings_.bindAddress.c_str(),
             boundPort_.load(), settings_.upstreamHost.c_str(), settings_.upstreamPort);

    thread_ = std::thread([this] {
        reactor_.addTimer(20, 20, [this] { onAccept(); });
        reactor_.run();
    });

    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<core::StatusEvent>("proxy.tcp", "running"));
    }
    return Status::ok();
}

void TcpProxy::stop() {
    if (!running_.exchange(false)) {
        return;
    }
    reactor_.stop();
    if (thread_.joinable()) {
        thread_.join();
    }
    reactor_.cancelAll();
    closeAll();
    if (listener_) {
        listener_->close();
        listener_.reset();
    }
    boundPort_.store(0);
    LUM_INFO(kSubsystem, "TCP proxy stopped");
    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<core::StatusEvent>("proxy.tcp", "stopped"));
    }
}

size_t TcpProxy::sessionCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    size_t count = 0;
    for (const auto& session : sessions_) {
        if (!session->finished()) {
            ++count;
        }
    }
    return count;
}

void TcpProxy::onAccept() {
    if (!listener_) {
        return;
    }
    for (;;) {
        Result<net::TcpSocketPtr> accepted = listener_->accept();
        if (accepted.hasError() || !accepted.value()) {
            return;
        }
        std::unique_ptr<net::TcpSocket> client = std::move(accepted.value());

        net::Endpoint upstream{settings_.upstreamHost, settings_.upstreamPort};
        if (redirects_ != nullptr) {
            upstream = redirects_->effectiveTarget(upstream);
        }
        const ConnectionManager::Id id =
            connections_ != nullptr
                ? connections_->open(net::Endpoint{settings_.bindAddress, boundPort_.load()},
                                      "TCP")
                : 0;
        Result<ConnectionManager::Id> sessionId = adopt(std::move(client), upstream);
        if (sessionId.hasError()) {
            if (connections_ != nullptr) {
                connections_->close(sessionId.error().code() == ErrorCode::PROXY_LIMIT_EXCEEDED ? 0 : id,
                                   sessionId.error().toString());
            }
        }
    }
}

Result<ConnectionManager::Id> TcpProxy::adopt(std::unique_ptr<net::TcpSocket> client,
                                              const net::Endpoint& upstream) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t active = 0;
        for (const auto& session : sessions_) {
            if (!session->finished()) {
                ++active;
            }
        }
        if (settings_.maxConnections != 0 && active >= settings_.maxConnections) {
            return Error(ErrorCode::PROXY_LIMIT_EXCEEDED, "connection limit reached")
                .with("limit", std::to_string(settings_.maxConnections));
        }
    }

    const net::Endpoint peer{client->peerDescription(), 0};
    const ConnectionManager::Id id =
        connections_ != nullptr ? connections_->open(peer, "TCP") : 0;
    if (connections_ != nullptr) {
        static_cast<void>(connections_->setUpstream(id, upstream, false));
    }

    auto session = std::make_shared<ProxySession>(id, std::move(client), upstream, capture_, filter_,
                                                  &reactor_, connections_);
    Status status = session->start();
    if (!status.isOk()) {
        if (connections_ != nullptr) {
            connections_->close(id, status.error().toString());
        }
        return status.error();
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        sessions_.push_back(session);
        // Reap finished sessions.
        sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(),
                                       [](const std::shared_ptr<ProxySession>& candidate) {
                                           return candidate->finished();
                                       }),
                        sessions_.end());
    }

    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<core::ConnectionEvent>(core::EventType::ProxyConnectionOpened,
                                                              id, peer.toString()));
    }
    return id;
}

void TcpProxy::closeAll() {
    std::vector<std::shared_ptr<ProxySession>> sessions;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sessions.swap(sessions_);
    }
    for (const auto& session : sessions) {
        session->stop();
    }
    if (connections_ != nullptr) {
        connections_->closeAll();
    }
}

} // namespace sylphie::proxy
