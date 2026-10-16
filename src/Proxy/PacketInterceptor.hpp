#pragma once

// Packet capture with a bounded retention ring.
//
// Capture happens on proxy network threads; the UI reads immutable snapshots.
// The retention limit is configurable (1k / 10k / 100k / unlimited) and an
// unlimited ring logs a warning, as required by the memory budget.

#include <atomic>
#include <optional>
#include <span>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "Core/Error.hpp"
#include "Core/Json.hpp"
#include "Protocol/PacketTypes.hpp"

#include "Proxy/PacketFilter.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

struct CapturedPacket {
    uint64_t id = 0;
    uint64_t connectionId = 0;
    uint64_t timestampUs = 0;
    Direction direction = Direction::ClientToServer;
    std::string peer;
    protocol::NetId netId = 0;
    std::string typeName;        ///< "GAME", "HTTP", "TLS", "RAW"
    std::string messageType;     ///< netIdName
    size_t size = 0;
    std::string status = "ok";
    std::string summary;
    std::vector<uint8_t> raw;    ///< first bytes of the payload
    bool droppedByFilter = false;

    [[nodiscard]] std::string timestampText() const;
    [[nodiscard]] core::JsonValue toJson(bool includeRaw = false) const;
};

struct CaptureLimits {
    /// 0 means unlimited, which the UI marks with a warning.
    size_t retention = 10000;
    size_t rawBytesPerPacket = 512;
    size_t maxRawBytes = 4u * 1024u * 1024u;
    bool captureRaw = true;
    bool captureDecoded = true;
};

class PacketInterceptor {
public:
    using Listener = std::function<void(const CapturedPacket&)>;

    PacketInterceptor() = default;

    void setLimits(const CaptureLimits& limits);
    [[nodiscard]] CaptureLimits limits() const;

    /// Starts/stops capture without dropping the current buffer.
    void setEnabled(bool enabled);
    [[nodiscard]] bool enabled() const noexcept { return enabled_.load(); }

    /// Registers the filter chain used for the Inspect → Filter → Modify stage.
    void setFilter(PacketFilter* filter) { filter_ = filter; }
    [[nodiscard]] PacketFilter* filter() const noexcept { return filter_; }

    /// Records a packet. Returns the filter decision that was applied.
    FilterDecision record(Direction direction, uint64_t connectionId, std::string peer, protocol::NetId netId,
                          std::string typeName, const std::string& messageType, size_t size,
                          const std::string& summary, std::span<const uint8_t> raw);

    /// Latest packets, newest first. `limit` of 0 returns the whole buffer.
    [[nodiscard]] std::vector<CapturedPacket> snapshot(size_t limit = 0) const;
    [[nodiscard]] std::optional<CapturedPacket> find(uint64_t id) const;
    void clear();

    /// Subscribes to new packets (used by the packet panel to stream rows).
    uint64_t addListener(Listener listener);
    void removeListener(uint64_t id);

    [[nodiscard]] uint64_t totalCaptured() const noexcept { return captured_.load(); }
    [[nodiscard]] uint64_t totalDropped() const noexcept { return dropped_.load(); }
    [[nodiscard]] uint64_t totalBytes() const noexcept { return bytes_.load(); }
    [[nodiscard]] size_t buffered() const;
    [[nodiscard]] double packetsPerSecond() const;
    [[nodiscard]] core::JsonValue statsJson() const;

    /// Rolling per-second packet rate, refreshed by the owner.
    void updateRate();

private:
    void notify(const CapturedPacket& packet);

    mutable std::mutex mutex_;
    std::deque<CapturedPacket> buffer_;
    CaptureLimits limits_;
    PacketFilter* filter_ = nullptr;
    std::vector<std::pair<uint64_t, Listener>> listeners_;
    uint64_t nextListenerId_ = 1;
    std::atomic<uint64_t> nextPacketId_{1};
    std::atomic<uint64_t> captured_{0};
    std::atomic<uint64_t> dropped_{0};
    std::atomic<uint64_t> bytes_{0};
    std::atomic<bool> enabled_{true};
    std::atomic<uint64_t> rateWindow_{0};
    std::atomic<uint64_t> rateCount_{0};
    std::atomic<double> packetsPerSecond_{0.0};
};

} // namespace sylphie::proxy
