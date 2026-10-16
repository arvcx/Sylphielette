#pragma once

// Bot network session.
//
// Owns the TCP login socket, the ENet game socket, the de-framer and the packet
// dispatch table. Everything runs on the bot's own network thread through a
// Reactor, so no connection logic ever executes on the UI thread.

#include <atomic>
#include <span>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "Bot/BotCredentials.hpp"
#include "Bot/BotState.hpp"
#include "Core/Error.hpp"
#include "Core/EventBus.hpp"
#include "Core/Logger.hpp"
#include "Game/Net/GrowtopiaLogin.hpp"
#include "Network/ENetEventWrapper.hpp"
#include "Network/Reactor.hpp"
#include "Network/Socket.hpp"
#include "Network/Socks5.hpp"
#include "Network/Socks5UdpRelay.hpp"
#include "Protocol/GamePacket.hpp"
#include "Protocol/GameUpdatePacket.hpp"
#include "Protocol/VariantList.hpp"

namespace sylphie::bot {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

class Bot;
class LoginGate;

/// The process-wide login gate. Every bot's web handshake goes through it, so
/// the account is never hit by concurrent logins (F-02b).
///
/// Exposed so a settings screen can show why a bot is not logging in, and so a
/// test can reset it between cases. Callers do not create their own: a second
/// gate would defeat the serialisation, which is the whole point.
LoginGate& sharedLoginGate();

struct ConnectionSettings {
    std::string loginHost = "growtopia1.com";
    uint16_t gamePort = 1702;
    uint32_t connectTimeoutMs = 10000;
    uint32_t keepAliveMs = 4000;
    uint32_t reconnectDelayMs = 5000;
    uint32_t reconnectMaxDelayMs = 60000;
    bool autoReconnect = true;
    bool useSocks5 = false;
    net::Socks5Options socks5{};
};

struct ConnectionStats {
    uint64_t packetsSent = 0;
    uint64_t packetsReceived = 0;
    uint64_t bytesSent = 0;
    uint64_t bytesReceived = 0;
    uint64_t reconnects = 0;
    uint32_t pingMs = 0;
    std::string serverHost;
    uint16_t serverPort = 0;
};

/// Handles one CallFunction. The name is the game's own string, taken from the
/// first variant of the call; the payload is the rest of the variant list.
///
/// CallFunction is where gameplay events actually live: "a player joined", "the
/// local player's data changed" and so on all arrive as a GameUpdatePacket of
/// type kCallFunction whose first variant is the function name. They are not
/// outer frame types, and treating them as such is what the old Sylphie code
/// did.
using CallFunctionHandler = std::function<void(std::string_view name,
                                                const protocol::VariantList& payload)>;

/// Handles a decoded GameUpdatePacket. These carry their own binary header, so
/// they need the whole packet rather than just the object data.
using GameUpdateHandler = std::function<void(const protocol::GameUpdatePacket& update)>;

class BotConnection {
public:
    BotConnection(Bot* owner, uint32_t botId);
    ~BotConnection();

    BotConnection(const BotConnection&) = delete;
    BotConnection& operator=(const BotConnection&) = delete;

    void setEventBus(core::EventBus* bus) { bus_ = bus; }
    void setCallFunctionHandler(CallFunctionHandler handler) {
        callFunctionHandler_ = std::move(handler);
    }
    void setGameUpdateHandler(GameUpdateHandler handler) { gameUpdateHandler_ = std::move(handler); }

    /// Where this connection's own progress messages go. The owning Bot routes
    /// them into its per-bot log and the shared logger; with no sink set (a bare
    /// connection in a test) they fall back to the shared logger alone. It is a
    /// callback rather than a Bot* so the connection can be exercised without an
    /// owner.
    using LogSink = std::function<void(core::LogLevel, const std::string&)>;
    void setLogSink(LogSink sink) { logSink_ = std::move(sink); }
    void applySettings(const ConnectionSettings& settings);
    [[nodiscard]] const ConnectionSettings& settings() const noexcept { return settings_; }

    /// Performs login + game connect. Blocks until the session is established
    /// or the attempt fails; called from the bot's network thread.
    Status connect(const BotCredentials& credentials);

    /// Closes both sockets and stops the reactor thread.
    void disconnect(DisconnectReason reason, std::string detail = {});

    [[nodiscard]] bool connected() const noexcept { return connected_.load(); }
    [[nodiscard]] bool connecting() const noexcept { return connecting_.load(); }
    [[nodiscard]] Error lastError() const;

    /// The cooldown the last game-server refusal asked for. Zero when the last
    /// connect did not hit a refusal. Bot::start reads this to set its own
    /// category-aware cooldown (Mori bot/core.rs::logon_fail).
    [[nodiscard]] game::LoginCooldown refusalCooldown() const;
    void clearRefusalCooldown();
    [[nodiscard]] const Session& session() const noexcept { return session_; }
    [[nodiscard]] ConnectionStats stats() const;

    /// The persistent ENet wrapper. Observers can subscribe before connect() so
    /// lifecycle and packet events from the initial handshake are not missed.
    [[nodiscard]] net::ENetEventWrapper* eventWrapper() noexcept {
        return &gameSocket_;
    }
    [[nodiscard]] const net::ENetEventWrapper* eventWrapper() const noexcept {
        return &gameSocket_;
    }

    /// Sends a variant payload as the given outer message type.
    core::Status send(protocol::NetId netId, const protocol::VariantList& payload);
    /// Sends NUL terminated pipe format text as a Text or GameMessage frame.
    /// This is how the login and the redirect answers are put on the wire.
    core::Status sendText(protocol::NetId netId, std::string_view body);
    core::Status sendPacket(const protocol::GamePacket& packet);
    /// Sends a pre-built update packet (the common case for actions).
    core::Status sendUpdate(const protocol::GameUpdatePacket& update);

    /// Requests a world join. The world payload arrives asynchronously.
    core::Status joinWorld(std::string_view worldName);

    /// Scheduled work, run on the network thread: ping, keep alive, reconnect.
    void start();
    void stop();

    /// Drives one iteration of the network loop. Used by the reactor thread and
    /// directly in tests.
    void pumpOnce();

    void setBotPointer(Bot* owner) { owner_ = owner; }

    /// Milliseconds since the session was established. The server stamps its
    /// PingRequest with its own counter; comparing the two is how the game
    /// itself derives latency, so this must start at the same point the
    /// session does.
    [[nodiscard]] uint32_t elapsedMs() const noexcept;

    /// Records a latency sample, smoothed so the readout does not flicker.
    void recordPingSample(uint32_t milliseconds) noexcept;

    [[nodiscard]] net::Reactor& reactor() { return reactor_; }

    /// A pending `OnSendToServer` redirect. The server sends one instead of
    /// accepting the login when the account has to be moved to a door server,
    /// and the answer is a different, much longer text packet than the login.
    struct PendingRedirect {
        std::string server;
        uint16_t port = 0;
        std::string token;
        std::string user;
        std::string doorId;
        std::string uuid;
        int32_t lmode = 0;
        std::string tankIdName;
        /// The ltoken fields, split out of the `token|rid|mac|wk` string the
        /// checktoken step returns. The redirect echoes all four.
        std::string ltoken;
        std::string rid;
        std::string mac;
        std::string wk;
        int32_t hash = 0;
        int32_t hash2 = 0;
        std::string country;
        std::string meta;
    };

    /// Builds the answer to a redirect. This is not the login text: the
    /// protocol number drops to 211 and roughly thirty fields are added, all of
    /// them echoing values the web handshake already established.
    [[nodiscard]] std::string buildRedirectPacket(const PendingRedirect& redirect) const;

    /// Splits `token|rid|mac|wk` and stores the pieces on `redirect`, plus the
    /// per session identity from the authenticator.
    void applyRedirectIdentity(PendingRedirect& redirect) const;

    /// Consumes a CallFunction named `OnSendToServer`. `data` is the whole
    /// object list, so the function name is still variant 0 and the arguments
    /// are 1 to 6. Returns true when a redirect was stored, so the caller knows
    /// the login loop should keep waiting for the ServerHello on the new host.
    bool handleSendToServer(const protocol::VariantList& data);

    /// Reconnects the ENet socket to `host:port` and waits for its ServerHello,
    /// then answers it with `text`. The whole handshake, because the redirect
    /// only works if the answer arrives after that host's own ServerHello.
    /// Answers the logon-accepted CallFunction with `action|enter_game`.
    /// Idempotent: the login state machine and the packet dispatcher can both
    /// reach it, and answering twice would send the action twice.
    core::Status acknowledgeLogon();

    /// Moves the socket to a redirect target. It does not greet: the caller
    /// owns the ServerHello exchange on the single deframer it is already
    /// reading.
    core::Status reconnectTo(const std::string& host, uint16_t port);

    /// Follows an `OnSendToServer` that arrives *after* the login is accepted.
    /// A world join can be answered with a redirect to the sub-server that hosts
    /// the world (the retail client captured in GTProxy is redirected exactly
    /// this way when joining GM1AL). GTBot-JS and SylphieJS handle
    /// `OnSendToServer` at any moment, not only during the ltoken exchange;
    /// performLogin only covers the login phase, so this is the reactive path.
    /// Safest on the reactor thread: it closes and reopens the game socket.
    core::Status followRedirect(const protocol::VariantList& data);

private:
    core::Status performLogin(const BotCredentials& credentials);
    void onGameReadable();
    void scheduleReconnect();
    void publishError(const core::Error& error);
    /// Formats one progress message and sends it to the owner's sink (the bot's
    /// per-bot log), or to the shared logger when there is no sink.
    void log(core::LogLevel level, const char* fmt, ...)
#if defined(__GNUC__)
        __attribute__((format(printf, 3, 4)))
#endif
        ;
    bool dispatch(const protocol::GamePacket& packet);

    Bot* owner_ = nullptr;
    uint32_t botId_ = 0;
    core::EventBus* bus_ = nullptr;
    LogSink logSink_;
    uint64_t pumpCount_ = 0;
    CallFunctionHandler callFunctionHandler_;
    GameUpdateHandler gameUpdateHandler_;

    ConnectionSettings settings_;
    Session session_;
    /// The id the server assigns in its ServerHello; the session is keyed on it.
    core::Error lastError_;
    /// The cooldown the last game-server refusal asked for, set when a refusal
    /// text is parsed during the login. Read once by Bot::start after a failed
    /// connect so the next attempt waits the right amount. Guarded because the
    /// login thread writes it while the tick/UI thread reads it.
    mutable std::mutex refusalMutex_;
    game::LoginCooldown lastRefusal_{};

    /// Only the game socket is used now. The ltoken handshake happens over HTTP
    /// before the socket is opened, so there is no separate login socket left.
    net::ENetEventWrapper gameSocket_;
    protocol::GamePacket::Deframer gameDeframer_;
    /// The SOCKS5 UDP association ENet is pointed at, when a proxy is
    /// configured. Empty otherwise, and ENet talks to the game server directly.
    net::Socks5UdpRelay relay_;

    net::Reactor reactor_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    std::atomic<bool> connecting_{false};
    std::atomic<bool> stopRequested_{false};
    /// steady_clock ticks of the session start, 0 when there is no session.
    std::atomic<int64_t> sessionStartTicks_{0};

    /// Set when the server asked for a door, consumed by the next ServerHello.
    std::optional<PendingRedirect> pendingRedirect_;
    /// Set by followRedirect when a redirect arrives after login. The next
    /// ServerHello belongs to the new host and must be answered with the redirect
    /// packet instead of the ltoken login; performLogin only owns the login-phase
    /// exchange, so the reactor needs this flag to know to greet.
    std::atomic<bool> answerRedirectOnHello_{false};
    std::atomic<bool> enterGameSent_{false};
    // The last redirect token and uuid, carried across hops because the server
    // sends a negative token and an empty uuid to mean "reuse the previous one".
    std::string lastRedirectToken_;
    std::string lastRedirectUuid_;
    /// server_data's meta, needed to build a redirect answer.
    std::string meta_;

    mutable std::mutex mutex_;
    std::atomic<uint64_t> packetsSent_{0};
    std::atomic<uint64_t> packetsReceived_{0};
    std::atomic<uint64_t> bytesSent_{0};
    std::atomic<uint64_t> bytesReceived_{0};
    std::atomic<uint64_t> reconnects_{0};
    std::atomic<uint32_t> pingMs_{0};
    std::atomic<uint32_t> reconnectDelayMs_{0};
};

} // namespace sylphie::bot
