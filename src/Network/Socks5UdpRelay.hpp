#pragma once

// SOCKS5 UDP ASSOCIATE relay, so ENet can be pointed at a proxy.
//
// The problem this solves: ENet speaks raw UDP, and a SOCKS5 proxy that only
// speaks TCP cannot carry it. Most proxies that do carry it expose it through
// UDP ASSOCIATE (RFC 1928), which is a separate control connection: the client
// asks the proxy for the address of a UDP relay, then wraps every datagram in a
// small header naming the real destination.
//
// The relay here is local. A UDP socket is bound on loopback, ENet is pointed at
// it, and a pump thread moves datagrams between ENet and the proxy's relay,
// wrapping on the way out and unwrapping on the way in. ENet is unaware of any
// of it: it still believes it is talking to the game server. That is what makes
// this work with the existing EnetSocket rather than a rewrite.
//
// The alternative, which GTBot-JS also uses, is to hand the association to
// gtenet/rusty_enet. Neither is available here, and the local relay has the
// advantage that the whole SOCKS5 surface lives in one file.
//
// The control TCP socket is held open for the life of the relay. Closing it
// tears the association down at the proxy, and every ENet packet after that goes
// nowhere. It is the single easiest way to get a session that connects and then
// silently stops moving.
//
// Every failure path returns false plus lastError() and never throws, because the
// caller's only correct response is to refuse to start the bot (F-24). Silently
// continuing without the proxy would leak the real IP to the game server, which
// is the entire thing a per-bot proxy exists to prevent.

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "Core/Error.hpp"
#include "Network/NetworkUtils.hpp"
#include "Network/Socks5.hpp"
#include "Network/TcpSocket.hpp"

namespace sylphie::net {

/// A raw UDP descriptor. Held in an optional rather than as a bare integer
/// because descriptor 0 is valid: `NativeUdp = 0` cannot mean "no socket".
using NativeUdpSocket = uintptr_t;
inline constexpr NativeUdpSocket kInvalidUdpSocket = static_cast<NativeUdpSocket>(~0ULL);

/// Why a proxy is or is not usable for the game connection.
enum class ProxyCapability : uint8_t {
    /// Not tested yet.
    Unknown = 0,
    /// The handshake completed, UDP ASSOCIATE was granted, **and** a datagram
    /// round-tripped to a high port. The only state that can carry ENet.
    UdpCapable,
    /// The proxy answered but refused the association (REP != 0). It works for
    /// HTTP and cannot carry ENet.
    NoUdpAssociation,
    /// The association was granted, but a probe datagram to a high port never
    /// came back. Measured on a real proxy (2026-10-30): DNS (53) and NTP
    /// (123) are relayed, a high port is silently dropped — so the game port
    /// (170xx) is dropped too and ENet receives zero packets. Granting the
    /// association alone proves nothing; this is the "bought a proxy and
    /// Growtopia times out" class.
    UdpFiltered,
    /// Credentials rejected (RFC 1929 reply != 0). A credential problem, not a
    /// capability one, and worth saying so: it looks identical to a dead proxy
    /// otherwise.
    AuthenticationFailed,
    /// Could not reach the proxy at all.
    Unreachable,
};

[[nodiscard]] const char* toString(ProxyCapability capability) noexcept;

/// What a probe learned. Returned by value so a caller can show it without
/// holding the relay open.
struct ProxyProbeResult {
    ProxyCapability capability = ProxyCapability::Unknown;
    std::string detail;

    /// True when ENet can be routed through this proxy.
    [[nodiscard]] bool usableForEnet() const noexcept {
        return capability == ProxyCapability::UdpCapable;
    }
};

/// Tests whether a proxy can carry the game connection, without keeping anything
/// open. Blocks for up to `options.timeoutMs`; call it from a network thread.
[[nodiscard]] ProxyProbeResult probeProxyUdp(const Socks5Options& options);

/// Owns a UDP ASSOCIATE association and the loopback socket ENet is pointed at.
class Socks5UdpRelay {
public:
    Socks5UdpRelay() = default;
    ~Socks5UdpRelay();

    Socks5UdpRelay(const Socks5UdpRelay&) = delete;
    Socks5UdpRelay& operator=(const Socks5UdpRelay&) = delete;

    /// Opens the association and binds the loopback relay.
    ///
    /// `destination` is the game server the traffic is for. It is written into
    /// every outgoing header, because ENet only ever sends to the relay and the
    /// relay has to say on its behalf where the packet is going.
    ///
    /// Returns false without throwing on any failure; read lastError().
    bool start(const Socks5Options& options, const Endpoint& destination);

    /// Tears the relay down and joins the pump. Safe to call twice.
    void stop();

    [[nodiscard]] bool running() const noexcept { return running_.load(); }
    /// The loopback endpoint ENet should be pointed at. Zero while stopped.
    [[nodiscard]] Endpoint localEndpoint() const noexcept { return localEndpoint_; }
    [[nodiscard]] const std::string& lastError() const noexcept { return lastError_; }
    [[nodiscard]] ProxyProbeResult probe() const noexcept { return probe_; }

    /// Datagram counters, for the connection panel and for tests.
    [[nodiscard]] uint64_t packetsToProxy() const noexcept { return toProxy_.load(); }
    [[nodiscard]] uint64_t packetsFromProxy() const noexcept { return fromProxy_.load(); }
    [[nodiscard]] uint64_t bytesToProxy() const noexcept { return bytesToProxy_.load(); }
    [[nodiscard]] uint64_t bytesFromProxy() const noexcept { return bytesFromProxy_.load(); }

    /// How long the pump waits on its three sockets before re-checking the stop
    /// flag. Short enough that stopping is prompt, long enough not to spin.
    static constexpr int kPollTimeoutMs = 200;

private:
    bool handshakeControl();
    bool bindRelaySocket();
    bool bindReplySocket();
    void pump();
    void closeAll() noexcept;

    [[nodiscard]] bool hasRelay() const noexcept {
        return relay_ != kInvalidUdpSocket;
    }

    Socks5Options options_;
    Endpoint destination_;
    Endpoint localEndpoint_{};
    /// The proxy's UDP relay, as it named it in the associate reply.
    Endpoint proxyRelay_{};
    /// The control TCP socket, held open for the life of the association.
    ///
    /// Typed as a pointer-to-TcpSocket rather than a void*: the pump needs the
    /// base Socket, and a bare `void*` handle for a native descriptor is a trap
    /// waiting to happen, because a null pointer converts to descriptor 0, which
    /// is a perfectly valid open file. Teardown would then close stdin.
    std::unique_ptr<net::TcpSocket> control_;
    /// The loopback UDP socket ENet sends to. An optional because the "no
    /// socket" state has to be distinguishable from descriptor 0.
    NativeUdpSocket relay_ = kInvalidUdpSocket;
    /// The loopback UDP socket the proxy's relay answers on. Separate from
    /// `relay_` so a datagram's direction is decided by which socket it arrived
    /// on; sharing one socket makes every reply look like a packet from ENet.
    NativeUdpSocket reply_ = kInvalidUdpSocket;
    std::atomic<bool> running_{false};
    std::thread pumpThread_;
    std::string lastError_;
    ProxyProbeResult probe_{};
    std::atomic<uint64_t> toProxy_{0};
    std::atomic<uint64_t> fromProxy_{0};
    std::atomic<uint64_t> bytesToProxy_{0};
    std::atomic<uint64_t> bytesFromProxy_{0};
};

} // namespace sylphie::net
