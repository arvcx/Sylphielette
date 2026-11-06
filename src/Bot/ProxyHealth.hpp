#pragma once

// Periodic proxy health check (PRD2 §7.6).
//
// What it does: every `intervalMs` it probes each pool entry -- a SOCKS5 TCP
// handshake plus a UDP ASSOCIATE -- records the outcome on the pool, and marks
// an entry down after the configured number of consecutive failures. It is the
// thing that turns the pool's "probed" fields from "whatever the user clicked
// once" into a live health signal.
//
// What it deliberately does NOT do every tick: an ENet handshake to the game
// server. That is the `gt` column, and running it for a whole pool on a 15 s
// cadence is exactly the burst-login pattern the login gate (AGENTS 5.11) exists
// to prevent -- a hundred proxies each opening a game session every 15 s is a
// lot of sessions. The GT reachability test is on demand (the panel's Test
// button), and this header's `tick` never touches it.
//
// Probes run on the task pool, capped at `maxConcurrent` in flight, so a pool of
// a hundred entries does not open a hundred sockets at once and a slow proxy
// cannot stall the scheduler.

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "Bot/ProxyPool.hpp"

namespace zephyr::core {
class TaskManager;
}

namespace zephyr::bot {

/// Looks up a proxy's password by its credential key. Supplied by the caller so
/// this class never has to know about SecureStorage -- which also keeps it
/// testable without a real OS keyring. Returns an empty string when there is
/// none, which is correct for a proxy with no auth.
using PasswordLookup = std::function<std::string(const std::string& credentialKey)>;

/// What a single proxy check produced, for the scheduler's own bookkeeping and
/// for a caller that wants the last result without re-probing.
struct ProxyCheckOutcome {
    std::string host;
    uint16_t port = 0;
    std::string user;
    bool tcpOk = false;
    bool udpOk = false;
    /// The proxy carried a plain HTTP(S) request to a neutral host. This is a
    /// stronger statement than `tcpOk`: it proves the tunnel actually forwards
    /// application data, not merely that the handshake completed.
    bool httpOk = false;
    /// Growtopia's `server_data.php` answered through the proxy. This is the one
    /// that matters for a bot: a proxy that passes HTTP but whose exit IP
    /// Growtopia refuses (a 403 from the edge) cannot log a bot in. Kept apart
    /// from `httpOk` precisely because the two disagree in the case users hit
    /// most -- a shadowbanned exit.
    bool gtOk = false;
    /// Growtopia host that answered server_data ("www.growtopia1.com" or
    /// "www.growtopia2.com"), empty when gtOk is false. Carried so the panel's
    /// Test can reuse the body checkOne already paid for instead of fetching
    /// server_data again.
    std::string gtHost;
    /// Server/port parsed from that same server_data body (via parseServerData).
    /// Empty/0 when gtOk is false.
    std::string gtServer;
    uint16_t gtPort = 0;
    uint32_t latencyMs = 0;
    std::string detail;
};

class ProxyHealth {
public:
    ProxyHealth() = default;

    ProxyHealth(const ProxyHealth&) = delete;
    ProxyHealth& operator=(const ProxyHealth&) = delete;

    /// Enables periodic checking. `intervalSeconds` is floored at the documented
    /// minimum (5 s); the default is 15 s (PRD2 §7.6).
    void setEnabled(bool enabled) { enabled_ = enabled; }
    [[nodiscard]] bool enabled() const noexcept { return enabled_; }

    void setIntervalSeconds(uint32_t seconds);
    [[nodiscard]] uint32_t intervalSeconds() const noexcept { return intervalSeconds_; }

    /// How many probes may be in flight at once. A pool larger than this is
    /// checked over several ticks rather than all at once.
    void setMaxConcurrent(uint32_t count) { maxConcurrent_ = count == 0 ? 1 : count; }
    [[nodiscard]] uint32_t maxConcurrent() const noexcept { return maxConcurrent_; }

    /// Called once per frame. Submits probes when the interval has elapsed and
    /// there is room under the concurrency cap. Safe to call every frame.
    void tick(ProxyPool& pool, core::TaskManager& tasks, uint64_t nowMs,
              const PasswordLookup& passwords);

    /// Probes one proxy now, ignoring the interval, and returns the outcome.
    /// Used by the panel's per-row Test button. Blocking: call it from a worker,
    /// never from the frame.
    static ProxyCheckOutcome checkOne(const ProxyEntry& entry, const std::string& password);

    [[nodiscard]] uint64_t checksRun() const noexcept { return checksRun_; }
    [[nodiscard]] int64_t lastSweepUnix() const noexcept { return lastSweepUnix_; }

private:
    bool inFlight(const ProxyEntry& entry) const;
    void noteStarted(const ProxyEntry& entry);
    void noteFinished(const ProxyEntry& entry);

    bool enabled_ = false;
    uint32_t intervalSeconds_ = 15;
    uint32_t maxConcurrent_ = 8;

    mutable std::mutex mutex_;
    uint64_t lastSweepMs_ = 0;
    /// Keys currently being probed, as `host:port:user`, so a slow entry is not
    /// submitted twice while its first probe is still running.
    std::vector<std::string> inFlight_;
    uint64_t checksRun_ = 0;
    int64_t lastSweepUnix_ = 0;
};

} // namespace zephyr::bot
