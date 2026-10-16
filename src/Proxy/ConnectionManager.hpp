#pragma once

// Connection registry for the proxy subsystem.
//
// Every proxied connection gets a stable id, a client endpoint, an optional
// upstream endpoint, byte counters and a lifecycle state. The UI renders this
// table; the proxy pumps use it to look up their own entry.

#include <atomic>
#include <cstdint>
#include <optional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "Core/Error.hpp"
#include "Core/Json.hpp"
#include "Network/NetworkUtils.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

enum class ConnectionState : uint8_t {
    Accepted = 0,
    Connecting,
    Established,
    Closing,
    Closed,
    Failed,
};

const char* toString(ConnectionState state) noexcept;

struct ConnectionInfo {
    uint64_t id = 0;
    net::Endpoint client;
    net::Endpoint upstream;
    std::string upstreamHostOverride;
    ConnectionState state = ConnectionState::Accepted;
    std::string protocol = "TCP";   ///< TCP / HTTP / HTTPS
    uint64_t bytesToClient = 0;
    uint64_t bytesToServer = 0;
    uint64_t packetsToClient = 0;
    uint64_t packetsToServer = 0;
    uint64_t openedAtMs = 0;
    uint64_t closedAtMs = 0;
    std::string error;
    bool encrypted = false;
    bool intercepted = false;

    [[nodiscard]] std::string describe() const;
    [[nodiscard]] core::JsonValue toJson() const;
};

class ConnectionManager {
public:
    using Id = uint64_t;

    /// Registers a new connection and returns its id.
    Id open(const net::Endpoint& client, const std::string& protocol);

    Status update(Id id, ConnectionState state, const std::string& error = {});
    Status setUpstream(Id id, const net::Endpoint& upstream, bool intercepted);
    void count(Id id, bool toClient, size_t bytes);
    void close(Id id, const std::string& error = {});

    [[nodiscard]] std::optional<ConnectionInfo> find(Id id) const;
    [[nodiscard]] std::vector<ConnectionInfo> snapshot() const;
    [[nodiscard]] size_t activeCount() const;
    [[nodiscard]] size_t totalOpened() const noexcept { return totalOpened_.load(); }

    void closeAll();

    [[nodiscard]] core::JsonValue toJson() const;
    [[nodiscard]] core::JsonValue statsJson() const;

private:
    mutable std::mutex mutex_;
    std::map<Id, ConnectionInfo> connections_;
    Id nextId_ = 1;
    std::atomic<uint64_t> totalOpened_{0};
};

} // namespace sylphie::proxy
