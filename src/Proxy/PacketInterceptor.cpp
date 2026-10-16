#include "Proxy/PacketInterceptor.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>

#include "Core/Encoding.hpp"
#include "Core/Logger.hpp"

namespace sylphie::proxy {

namespace {
constexpr const char* kSubsystem = "proxy.capture";
}

std::string CapturedPacket::timestampText() const {
    const auto seconds = static_cast<std::time_t>(timestampUs / 1000000ULL);
    const auto micros = timestampUs % 1000000ULL;
    std::tm tmValue{};
#if defined(_WIN32)
    localtime_s(&tmValue, &seconds);
#else
    localtime_r(&seconds, &tmValue);
#endif
    char buffer[32] = {};
    std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &tmValue);
    char out[48];
    std::snprintf(out, sizeof(out), "%s.%06llu", buffer, static_cast<unsigned long long>(micros));
    return out;
}

core::JsonValue CapturedPacket::toJson(bool includeRaw) const {
    core::JsonValue root = core::JsonValue::object();
    root.set("id", static_cast<int64_t>(id));
    root.set("timestamp", timestampText());
    root.set("connection", static_cast<int64_t>(connectionId));
    root.set("peer", peer);
    root.set("direction", std::string(toString(direction)));
    root.set("net_id", static_cast<int64_t>(netId));
    root.set("type", typeName);
    root.set("message", messageType);
    root.set("size", static_cast<int64_t>(size));
    root.set("status", status);
    root.set("summary", summary);
    root.set("dropped", droppedByFilter);
    if (includeRaw && !raw.empty()) {
        root.set("hex", core::toHex(raw));
    }
    return root;
}

void PacketInterceptor::setLimits(const CaptureLimits& limits) {
    std::lock_guard lock(mutex_);
    limits_ = limits;
    if (limits_.retention != 0 && buffer_.size() > limits_.retention) {
        while (buffer_.size() > limits_.retention) {
            buffer_.pop_back();
        }
    }
    if (limits_.retention == 0 && limits_.maxRawBytes == 0) {
        LUM_WARN(kSubsystem,
                 "packet retention is unlimited; memory growth is bounded only by available RAM");
    }
}

CaptureLimits PacketInterceptor::limits() const {
    std::lock_guard lock(mutex_);
    return limits_;
}

void PacketInterceptor::setEnabled(bool enabled) { enabled_.store(enabled); }

FilterDecision PacketInterceptor::record(Direction direction, uint64_t connectionId, std::string peer,
                                         ::sylphie::protocol::NetId netId, std::string typeName,
                                         const std::string& messageType, size_t size,
                                         const std::string& summary, std::span<const uint8_t> raw) {
    FilterDecision decision;
    if (filter_ != nullptr) {
        FilterInput input;
        input.direction = direction;
        input.netIdName = messageType;
        input.connectionId = connectionId;
        input.size = size;
        input.text = summary;
        input.netId = netId;
        decision = filter_->evaluate(input);
    }

    if (!enabled_.load()) {
        return decision;
    }

    CapturedPacket packet;
    packet.id = nextPacketId_.fetch_add(1);
    packet.connectionId = connectionId;
    packet.timestampUs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
    packet.direction = direction;
    packet.peer = std::move(peer);
    packet.netId = netId;
    packet.typeName = std::move(typeName);
    packet.messageType = std::move(messageType);
    packet.size = size;
    packet.status = decision.drop ? "filtered" : "ok";
    packet.summary = summary;
    packet.droppedByFilter = decision.drop;
    if (!decision.reason.empty()) {
        packet.summary += " {" + decision.reason + '}';
    }

    {
        CaptureLimits limits;
        std::lock_guard lock(mutex_);
        limits = limits_;
        if (limits.captureRaw && !raw.empty()) {
            const size_t take = std::min(raw.size(), limits.rawBytesPerPacket);
            packet.raw.assign(raw.begin(), raw.begin() + static_cast<ptrdiff_t>(take));
        }
        buffer_.push_back(packet);
        if (limits.retention != 0) {
            while (buffer_.size() > limits.retention) {
                buffer_.pop_front();
            }
        }
    }

    captured_.fetch_add(1);
    bytes_.fetch_add(size);
    rateCount_.fetch_add(1);
    if (decision.drop) {
        dropped_.fetch_add(1);
    }
    notify(packet);
    return decision;
}

std::vector<CapturedPacket> PacketInterceptor::snapshot(size_t limit) const {
    std::lock_guard lock(mutex_);
    std::vector<CapturedPacket> out;
    const size_t count = limit == 0 || limit > buffer_.size() ? buffer_.size() : limit;
    out.reserve(count);
    for (auto it = buffer_.rbegin(); it != buffer_.rend() && out.size() < count; ++it) {
        out.push_back(*it);
    }
    return out;
}

std::optional<CapturedPacket> PacketInterceptor::find(uint64_t id) const {
    std::lock_guard lock(mutex_);
    for (auto it = buffer_.rbegin(); it != buffer_.rend(); ++it) {
        if (it->id == id) {
            return *it;
        }
    }
    return std::nullopt;
}

void PacketInterceptor::clear() {
    std::lock_guard lock(mutex_);
    buffer_.clear();
}

uint64_t PacketInterceptor::addListener(Listener listener) {
    std::lock_guard lock(mutex_);
    const uint64_t id = nextListenerId_++;
    listeners_.emplace_back(id, std::move(listener));
    return id;
}

void PacketInterceptor::removeListener(uint64_t id) {
    std::lock_guard lock(mutex_);
    listeners_.erase(std::remove_if(listeners_.begin(), listeners_.end(),
                                    [id](const std::pair<uint64_t, Listener>& entry) {
                                        return entry.first == id;
                                    }),
                     listeners_.end());
}

void PacketInterceptor::notify(const CapturedPacket& packet) {
    std::vector<Listener> snapshot;
    {
        std::lock_guard lock(mutex_);
        snapshot.reserve(listeners_.size());
        for (const auto& [id, listener] : listeners_) {
            static_cast<void>(id);
            snapshot.push_back(listener);
        }
    }
    for (const Listener& listener : snapshot) {
        if (!listener) {
            continue;
        }
        try {
            listener(packet);
        } catch (const std::exception&) {
            // A misbehaving listener must never break the capture path.
        } catch (...) {
        }
    }
}

size_t PacketInterceptor::buffered() const {
    std::lock_guard lock(mutex_);
    return buffer_.size();
}

void PacketInterceptor::updateRate() {
    const uint64_t now = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
    uint64_t previous = rateWindow_.load();
    if (now - previous < 1000) {
        return;
    }
    if (!rateWindow_.compare_exchange_strong(previous, now)) {
        return;
    }
    const uint64_t count = rateCount_.exchange(0);
    packetsPerSecond_.store(static_cast<double>(count) * 1000.0 /
                            static_cast<double>(std::max<uint64_t>(1, now - previous)));
}

double PacketInterceptor::packetsPerSecond() const { return packetsPerSecond_.load(); }

core::JsonValue PacketInterceptor::statsJson() const {
    core::JsonValue root = core::JsonValue::object();
    root.set("captured", static_cast<int64_t>(captured_.load()));
    root.set("dropped", static_cast<int64_t>(dropped_.load()));
    root.set("bytes", static_cast<int64_t>(bytes_.load()));
    root.set("buffered", static_cast<int64_t>(buffered()));
    root.set("packets_per_second", packetsPerSecond());
    root.set("enabled", enabled_.load());
    const CaptureLimits limits = this->limits();
    root.set("retention", static_cast<int64_t>(limits.retention));
    return root;
}

} // namespace sylphie::proxy
