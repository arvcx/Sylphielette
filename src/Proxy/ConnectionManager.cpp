#include "Proxy/ConnectionManager.hpp"

#include <algorithm>

#include "Core/Logger.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Status;

namespace {
uint64_t nowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}
} // namespace

const char* toString(ConnectionState state) noexcept {
    switch (state) {
    case ConnectionState::Accepted: return "accepted";
    case ConnectionState::Connecting: return "connecting";
    case ConnectionState::Established: return "established";
    case ConnectionState::Closing: return "closing";
    case ConnectionState::Closed: return "closed";
    case ConnectionState::Failed: return "failed";
    }
    return "unknown";
}

std::string ConnectionInfo::describe() const {
    std::string text = "#" + std::to_string(id) + ' ' + client.toString();
    if (upstream.valid()) {
        text += " -> " + upstream.toString();
    }
    text += " [";
    text += toString(state);
    text += ']';
    return text;
}

core::JsonValue ConnectionInfo::toJson() const {
    core::JsonValue root = core::JsonValue::object();
    root.set("id", static_cast<int64_t>(id));
    root.set("client", client.toString());
    root.set("upstream", upstream.toString());
    root.set("state", std::string(toString(state)));
    root.set("protocol", protocol);
    root.set("to_client", static_cast<int64_t>(bytesToClient));
    root.set("to_server", static_cast<int64_t>(bytesToServer));
    root.set("packets_to_client", static_cast<int64_t>(packetsToClient));
    root.set("packets_to_server", static_cast<int64_t>(packetsToServer));
    root.set("encrypted", encrypted);
    root.set("intercepted", intercepted);
    root.set("error", error);
    return root;
}

ConnectionManager::Id ConnectionManager::open(const net::Endpoint& client, const std::string& protocol) {
    std::lock_guard lock(mutex_);
    ConnectionInfo info;
    info.id = nextId_++;
    info.client = client;
    info.protocol = protocol;
    info.state = ConnectionState::Accepted;
    info.openedAtMs = nowMs();
    connections_[info.id] = info;
    ++totalOpened_;
    return info.id;
}

Status ConnectionManager::update(Id id, ConnectionState state, const std::string& error) {
    std::lock_guard lock(mutex_);
    const auto it = connections_.find(id);
    if (it == connections_.end()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "unknown connection").with("id", std::to_string(id));
    }
    it->second.state = state;
    it->second.error = error;
    if (state == ConnectionState::Closed || state == ConnectionState::Failed) {
        it->second.closedAtMs = nowMs();
    }
    return Status::ok();
}

Status ConnectionManager::setUpstream(Id id, const net::Endpoint& upstream, bool intercepted) {
    std::lock_guard lock(mutex_);
    const auto it = connections_.find(id);
    if (it == connections_.end()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "unknown connection").with("id", std::to_string(id));
    }
    it->second.upstream = upstream;
    it->second.intercepted = intercepted;
    return Status::ok();
}

void ConnectionManager::count(Id id, bool toClient, size_t bytes) {
    std::lock_guard lock(mutex_);
    const auto it = connections_.find(id);
    if (it == connections_.end()) {
        return;
    }
    if (toClient) {
        it->second.bytesToClient += bytes;
        ++it->second.packetsToClient;
    } else {
        it->second.bytesToServer += bytes;
        ++it->second.packetsToServer;
    }
}

void ConnectionManager::close(Id id, const std::string& error) {
    std::lock_guard lock(mutex_);
    const auto it = connections_.find(id);
    if (it == connections_.end()) {
        return;
    }
    it->second.state = error.empty() ? ConnectionState::Closed : ConnectionState::Failed;
    it->second.error = error;
    it->second.closedAtMs = nowMs();
}

std::optional<ConnectionInfo> ConnectionManager::find(Id id) const {
    std::lock_guard lock(mutex_);
    const auto it = connections_.find(id);
    if (it == connections_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<ConnectionInfo> ConnectionManager::snapshot() const {
    std::lock_guard lock(mutex_);
    std::vector<ConnectionInfo> out;
    out.reserve(connections_.size());
    for (const auto& [id, info] : connections_) {
        static_cast<void>(id);
        out.push_back(info);
    }
    return out;
}

size_t ConnectionManager::activeCount() const {
    std::lock_guard lock(mutex_);
    size_t count = 0;
    for (const auto& [id, info] : connections_) {
        static_cast<void>(id);
        if (info.state != ConnectionState::Closed && info.state != ConnectionState::Failed) {
            ++count;
        }
    }
    return count;
}

void ConnectionManager::closeAll() {
    std::lock_guard lock(mutex_);
    for (auto& [id, info] : connections_) {
        static_cast<void>(id);
        info.state = ConnectionState::Closed;
        info.closedAtMs = nowMs();
    }
}

core::JsonValue ConnectionManager::toJson() const {
    core::JsonArray entries;
    for (const ConnectionInfo& info : snapshot()) {
        entries.push_back(info.toJson());
    }
    core::JsonValue root = core::JsonValue::object();
    root.set("connections", core::JsonValue::array(std::move(entries)));
    return root;
}

core::JsonValue ConnectionManager::statsJson() const {
    uint64_t toClient = 0;
    uint64_t toServer = 0;
    size_t active = 0;
    {
        std::lock_guard lock(mutex_);
        for (const auto& [id, info] : connections_) {
            static_cast<void>(id);
            toClient += info.bytesToClient;
            toServer += info.bytesToServer;
            if (info.state != ConnectionState::Closed && info.state != ConnectionState::Failed) {
                ++active;
            }
        }
    }
    core::JsonValue root = core::JsonValue::object();
    root.set("active", static_cast<int64_t>(active));
    root.set("total", static_cast<int64_t>(totalOpened_));
    root.set("bytes_to_client", static_cast<int64_t>(toClient));
    root.set("bytes_to_server", static_cast<int64_t>(toServer));
    return root;
}

} // namespace sylphie::proxy
