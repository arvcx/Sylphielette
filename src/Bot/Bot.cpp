#include "Bot/Bot.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstddef>

#include "Bot/Automation/AutomationManager.hpp"
#include "Bot/Automation/FleetModule.hpp"
#include "Bot/BotEvents.hpp"
#include "Bot/FleetState.hpp"
#include "Bot/ProviderToken.hpp"
#include "Core/Logger.hpp"
#include "Core/Storage.hpp"
#include "Protocol/GameUpdatePacket.hpp"
#include "Protocol/Serialization.hpp"

namespace sylphie::bot {

namespace {

constexpr const char* kSubsystem = "bot";

uint64_t nowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

/// Wall-clock milliseconds, for a hold deadline the UI compares against its own
/// clock. Steady clock is right for durations; a hold is shown as "ends at", so
/// it needs the same clock the rest of the interface uses.
uint64_t wallNowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

std::string lower(std::string text) {
    for (char& ch : text) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return text;
}

/// Action identifiers the server understands for tile interactions.
constexpr int32_t kActionPunch = 0;
constexpr int32_t kActionPlace = 1;
constexpr int32_t kActionWalk = 3;

int32_t directionToward(int32_t fromX, int32_t toX) {
    return toX >= fromX ? 0 : 1;
}

bool parsePosition(std::string_view text, float& x, float& y) noexcept {
    const size_t bar = text.find('|');
    if (bar == std::string_view::npos) {
        return false;
    }
    try {
        x = std::stof(std::string(text.substr(0, bar)));
        y = std::stof(std::string(text.substr(bar + 1)));
    } catch (...) {
        return false;
    }
    return std::isfinite(x) && std::isfinite(y);
}

} // namespace

Bot::Bot(uint32_t id, BotConfig config, core::EventBus* bus, const game::ItemDatabase* items)
    : id_(id), config_(std::move(config)), bus_(bus), items_(items), connection_(this, id),
      actions_(this) {
    name_ = config_.name.empty() ? (config_.username.empty() ? ("bot-" + std::to_string(id))
                                                             : config_.username)
                                 : config_.name;
    config_.name = name_;
    automation_ = std::make_unique<AutomationManager>(this);
    applyConfiguration();

    connection_.setEventBus(bus);
    // Route the connection's own progress into this bot's log, so the four web
    // login steps, the ENet handshake and the redirect show up on the bot's own
    // page and not only in the shared console.
    connection_.setLogSink([this](core::LogLevel level, const std::string& message) {
        log(level, "%s", message.c_str());
    });
    // One handler, not two. A CallFunction used to be delivered to a second
    // callback that matched a different, invented set of names, so the same
    // packet could be acted on twice or not at all depending on which list it
    // was in. dispatchGameUpdate -> applyCallFunction is the verified path.
    connection_.setGameUpdateHandler([this](const protocol::GameUpdatePacket& update) {
        dispatchGameUpdate(update);
    });
}

Bot::~Bot() {
    // Stop routing the connection's messages into this object before teardown
    // begins: disconnect() logs, and this destructor runs before the log's own
    // members are reached. Clearing the sink first keeps that teardown out of a
    // half-destroyed Bot; the messages still reach the shared logger.
    connection_.setLogSink({});
    stop(DisconnectReason::UserRequest);
}

void Bot::applyConfiguration() {
    ConnectionSettings settings;
    settings.loginHost = "growtopia1.com";
    settings.gamePort = 1702;
    settings.autoReconnect = config_.autoReconnect;
    settings.reconnectDelayMs = 5000;
    settings.reconnectMaxDelayMs = 60000;

    // The proxy is copied by value because ConnectionSettings outlives this
    // scope and must not hold a view into a config another thread may edit.
    settings.useSocks5 = config_.hasProxy();
    if (settings.useSocks5) {
        settings.socks5.host = config_.proxyHost;
        settings.socks5.port = config_.proxyPort;
        settings.socks5.username = config_.proxyUser;
        settings.socks5.password = config_.proxyPassword;
    }
    connection_.applySettings(settings);
    pacer_.setSettings(config_.pacing);
}

void Bot::updateConfig(BotConfig config) {
    {
        std::lock_guard lock(mutex_);
        if (!config.name.empty()) {
            name_ = config.name;
        }
        config.name = name_;
        config_ = std::move(config);
    }
    // The user changed something: clear a permanent login stop so the fix can be
    // tried, and drop any cooldown. A wrong password corrected here must not
    // leave the bot stuck refusing to start.
    startStopped_.store(false);
    startCooldownUntilMs_.store(0);
    startFailures_.store(0);
    applyConfiguration();
}

void Bot::setName(std::string value) {
    std::lock_guard lock(mutex_);
    name_ = std::move(value);
    config_.name = name_;
}

void Bot::setState(BotState state) {
    const BotState previous = state_.exchange(state);
    if (previous == state) {
        return;
    }
    publishState(previous, state);
}

void Bot::setActivity(ActivityState activity) {
    const ActivityState previous = activity_.exchange(activity);
    if (previous == activity) {
        return;
    }
    const game::Player* player = players_.local();
    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<BotActivityEvent>(id_, activity, player != nullptr ? player->x : 0,
                                                         player != nullptr ? player->y : 0, 0));
    }
}

void Bot::publishState(BotState from, BotState to) {
    stateEnteredAtMs_.store(nowMs());
    log(core::LogLevel::Debug, "bot %u (%s): %s -> %s", id_, name_.c_str(), toString(from),
        toString(to));
    if (bus_ == nullptr) {
        return;
    }
    bus_->publish(std::make_shared<BotStateChangedEvent>(id_, name_, from, to));
}

void Bot::setLoginHold(std::string kind, std::string reason, uint64_t untilWallMs) {
    const std::lock_guard lock(holdMutex_);
    loginHoldKind_ = std::move(kind);
    loginHoldReason_ = std::move(reason);
    loginHoldUntilMs_ = untilWallMs;
}

void Bot::clearLoginHold() {
    const std::lock_guard lock(holdMutex_);
    loginHoldKind_.clear();
    loginHoldReason_.clear();
    loginHoldUntilMs_ = 0;
}

void Bot::log(core::LogLevel level, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    std::string message = core::detail::formatMessageV(fmt, args);
    va_end(args);

    const std::chrono::system_clock::time_point now = std::chrono::system_clock::now();
    {
        std::lock_guard lock(logMutex_);
        // Halve the buffer when it fills, the console's own policy: a bot that
        // runs for hours must not grow its log without bound, and dropping the
        // oldest half keeps the recent steps that matter.
        if (logRecords_.size() >= kMaxLogRecords) {
            logRecords_.erase(logRecords_.begin(),
                              logRecords_.begin() +
                                  static_cast<std::ptrdiff_t>(logRecords_.size() / 2));
        }
        logRecords_.push_back(BotLogRecord{level, message, now});
    }

    core::Logger& logger = core::Logger::instance();
    if (logger.isEnabled(level)) {
        core::LogRecord record;
        record.level = level;
        record.subsystem = kSubsystem;
        record.source = "bot";
        record.message = std::move(message);
        record.time = now;
        // PRD C-3: the Console tags and colours by bot, so the identity travels
        // on the record rather than being parsed back out of the message.
        record.botId = id_;
        record.botName = name_;
        logger.submit(record);
    }
}

std::vector<BotLogRecord> Bot::logRecords() const {
    std::lock_guard lock(logMutex_);
    return {logRecords_.begin(), logRecords_.end()};
}

void Bot::clearLog() {
    std::lock_guard lock(logMutex_);
    logRecords_.clear();
}

core::Status Bot::resolveCredentials(BotCredentials& out) const {
    out.username = config_.username;
    out.password = config_.password;
    out.serverOverride = config_.serverOverride;

    // A browser-obtained ltoken takes precedence: the Google flow never sees the
    // password, so when one is stored this bot does not need credentials at all.
    if (!config_.ltokenKey.empty() && secureStorage_ != nullptr) {
        const Result<std::string> storedToken = secureStorage_->load(config_.ltokenKey);
        if (!storedToken.hasError()) {
            out.ltoken = storedToken.value();
        }
    }

    // A stored token can be a bare ltoken, a `token|rid|mac|wk` record, or a
    // keyed provider record. Recognising the provider shape here is what selects
    // the checktoken-first path in BotConnection::connect; a bare token stays a
    // plain ltoken login.
    if (!out.ltoken.empty()) {
        if (looksLikeProviderToken(out.ltoken)) {
            static_cast<void>(parseProviderToken(out.ltoken, out));
        } else {
            // A bare token (the Google flow) must be marked as such. Without
            // this the kind stayed the default `Credentials`, tokenOnly() was
            // false, and the bot fell through to the password check and failed
            // with "bot has no password" even though a token was loaded.
            out.kind = BotCredentials::Kind::Ltoken;
        }
    }

    if (out.tokenOnly()) {
        return Status::ok();
    }

    if (out.password.empty() && secureStorage_ != nullptr) {
        const std::string key = config_.credentialKey.empty()
                                    ? ("bot." + (out.username.empty() ? std::string("default")
                                                                       : out.username))
                                    : config_.credentialKey;
        Result<std::string> stored = secureStorage_->load(key);
        if (!stored.hasError()) {
            out.password = stored.value();
        }
    }
    if (out.username.empty()) {
        return Error(ErrorCode::BOT_CREDENTIALS_MISSING, "bot has no username")
            .with("bot", name_);
    }
    if (out.password.empty()) {
        return Error(ErrorCode::BOT_CREDENTIALS_MISSING, "bot has no password (and none is stored)")
            .with("bot", name_);
    }
    return Status::ok();
}

core::Status Bot::start() {
    log(core::LogLevel::Info, "bot %u (%s) start() called", id_, name_.c_str());
    // A fresh session: whatever the previous logon did, this one starts from
    // "nothing has answered the logon yet".
    logonHandled_.store(false);
    worldRetryCount_ = 0;
    if (state_.load() == BotState::InWorld || connection_.connected()) {
        return Error(ErrorCode::ALREADY_RUNNING, "bot is already running").with("bot", name_);
    }
    if (startStopped_.load()) {
        return Error(ErrorCode::BOT_LOGIN_FAILED,
                     "this bot was refused permanently; fix its credentials or configuration "
                     "before starting it again")
            .with("bot", name_);
    }

    // Cooldown after a failed login. Growtopia soft-limits an account that logs
    // in too often, and the failure it produces ("the server never accepted the
    // login") is easy to hit by hammering Reconnect: each try resets nothing on
    // the server side and the window never closes. Refusing inside the cooldown
    // is what breaks the loop, and it says how long is left rather than looking
    // like another silent failure.
    const uint64_t now = nowMs();
    const uint64_t allowedAt = startCooldownUntilMs_.load();
    if (allowedAt != 0 && now < allowedAt) {
        const uint64_t secondsLeft = (allowedAt - now + 999) / 1000;
        return Error(ErrorCode::BOT_ACTION_RATE_LIMITED, "login is cooling down")
            .with("retry_after_ms", std::to_string(allowedAt - now))
            .with("bot", name_)
            .with("message", "wait " + std::to_string(secondsLeft) +
                                 "s before trying to log in again");
    }

    BotCredentials credentials;
    core::Status status = resolveCredentials(credentials);
    if (!status.isOk()) {
        {
            std::lock_guard lock(mutex_);
            lastError_ = status.error().toString();
        }
        setState(BotState::Error);
        log(core::LogLevel::Error, "bot %u (%s) has no usable credentials: %s", id_, name_.c_str(),
            status.error().toString().c_str());
        if (bus_ != nullptr) {
            bus_->publish(std::make_shared<BotErrorEvent>(id_, name_, status.error()));
        }
        return status;
    }

    startedAtMs_.store(nowMs());
    setState(BotState::Connecting);
    setState(BotState::Authenticating);

    status = connection_.connect(credentials);
    if (!status.isOk()) {
        {
            std::lock_guard lock(mutex_);
            lastError_ = status.error().toString();
        }
        setState(BotState::Error);
        // A failed login starts a cooldown. The server soft-limits an account
        // that retries immediately, and the failure looks identical whether the
        // account is rate limited or the network blipped, so the safe answer is
        // to wait.
        //
        // When the game server named a reason (Mori's logon_fail categories), the
        // wait is that reason's: 2FA 120 s, overload 30 s, too-many-logins 5 s,
        // maintenance 600 s, and an update / wrong password stops the bot
        // outright. Otherwise the wait grows on each consecutive failure up to a
        // cap, which is the generic backoff for an unnamed failure.
        const game::LoginCooldown refusal = connection_.refusalCooldown();
        // The kind shown in the UI. A named game-server refusal carries its own;
        // an unnamed failure is classified from the error text so a dead proxy
        // reads as "proxy" rather than a bare "error".
        std::string holdKind = refusal.kind;
        std::string holdReason = refusal.reason;
        if (holdKind.empty()) {
            const std::string text = lower(status.error().toString());
            if (text.find("socks5") != std::string::npos || text.find("proxy") != std::string::npos) {
                holdKind = "proxy";
                holdReason = "the proxy could not carry the login";
            } else if (text.find("server_data") != std::string::npos ||
                       text.find("could not be reached") != std::string::npos ||
                       text.find("network") != std::string::npos) {
                holdKind = "network";
                holdReason = "the login server could not be reached";
            } else {
                holdKind = "rate_limited";
                holdReason = "login failed; backing off";
            }
        }
        if (refusal.stop) {
            startCooldownUntilMs_.store(0);
            startStopped_.store(true);
            setLoginHold(holdKind, holdReason, 0);
            log(core::LogLevel::Error, "bot %u (%s) login refused permanently: %s", id_,
                name_.c_str(), refusal.reason.c_str());
            if (bus_ != nullptr) {
                bus_->publish(std::make_shared<BotErrorEvent>(id_, name_, status.error()));
            }
            return Error(ErrorCode::BOT_LOGIN_FAILED, refusal.reason);
        }
        uint64_t cooldown = 0;
        if (refusal.seconds > 0) {
            cooldown = static_cast<uint64_t>(refusal.seconds) * 1000;
            startFailures_.store(0);  // a named refusal is not a generic streak
            log(core::LogLevel::Warn, "bot %u (%s) login failed (%s); next attempt in %u s", id_,
                name_.c_str(), refusal.reason.c_str(), refusal.seconds);
        } else {
            startFailures_.fetch_add(1);
            const uint64_t shift = std::min<uint64_t>(startFailures_.load() - 1, 5);  // cap 32x
            cooldown = std::min<uint64_t>(kStartCooldownBaseMs << shift, kStartCooldownMaxMs);
            log(core::LogLevel::Warn,
                "bot %u (%s) login failed; next attempt allowed in %llu s: %s", id_, name_.c_str(),
                static_cast<unsigned long long>(cooldown / 1000),
                status.error().toString().c_str());
        }
        startCooldownUntilMs_.store(nowMs() + cooldown);
        setLoginHold(holdKind, holdReason, cooldown == 0 ? 0 : wallNowMs() + cooldown);
        // The reason is logged here rather than only stored in `lastError_`.
        //
        // Without it the log showed "authenticating -> error" and stopped, with
        // no indication of why. Every login failure looks identical from the
        // outside: a wrong password, a refused proxy and a dead endpoint all
        // produce the same two lines, and the one thing needed to act on it is
        // missing. `lastError_` is still set — this is in addition, not instead.
        log(core::LogLevel::Error, "bot %u (%s) failed to start: %s", id_, name_.c_str(),
            status.error().toString().c_str());
        if (bus_ != nullptr) {
            bus_->publish(std::make_shared<BotErrorEvent>(id_, name_, status.error()));
        }
        return status;
    }

    // A login that got through resets the failure streak, so an occasional blip
    // does not leave a long cooldown behind it.
    startFailures_.store(0);
    startCooldownUntilMs_.store(0);
    startStopped_.store(false);
    clearLoginHold();

    if (players_.localNetId() == 0) {
        // The local net id arrives with SetLocalPlayerData; until then use a
        // provisional negative id so packets can still be correlated.
        players_.setLocalPlayer(-1);
    }

    setState(BotState::Connected);

    // A refreshed ltoken supersedes the stored one: the server renewed it during
    // connect, so the session token is the live one and the stored one is stale.
    // Persisting it stops the next start from refreshing from an already-rotated
    // token. Only for token-login bots; a password bot stores nothing here.
    if (!config_.ltokenKey.empty() && secureStorage_ != nullptr) {
        const std::string liveToken = connection_.session().token;
        if (!liveToken.empty() && liveToken != credentials.ltoken) {
            const core::Status saved = secureStorage_->store(config_.ltokenKey, liveToken);
            if (saved.isOk()) {
                log(core::LogLevel::Debug, "bot %u stored the refreshed ltoken", id_);
            }
        }
    }

    // After enter_game the server needs a join_request to start the world
    // flow. Without it the session sits authenticated and silent forever —
    // verified live: with the join the server answers with inventory and the
    // world select menu ~2s later, without it nothing arrives at all.
    // A second join_request is sent when the menu arrives (see
    // kOnRequestWorldSelectMenu below), because that is the moment GTBot-JS
    // and Mori consider a warp valid.
    //
    // acceptLogon() has already sent the enter_game + join pair when the logon
    // was accepted inside connect() (a redirect lands the session on a second
    // host whose logon is answered there). Sending a second join to the same
    // host here is a duplicate the server can answer with a world-load it then
    // discards, which is what left the redirected session silent until the
    // EnteringWorld timeout. Only send the initial join when nothing has.
    if (!config_.world.empty() && !logonHandled_.load()) {
        log(core::LogLevel::Info, "bot %u: requesting world '%s'", id_, config_.world.c_str());
        setState(BotState::EnteringWorld);
        const core::Status joined = joinWorld(config_.world);
        if (!joined.isOk()) {
            log(core::LogLevel::Error, "bot %u: join_request failed: %s", id_,
                joined.error().toString().c_str());
            connection_.disconnect(DisconnectReason::NetworkError,
                                   "initial join_request failed: " + joined.error().toString());
            setState(BotState::Error);
            return joined;
        }
    } else if (config_.world.empty()) {
        log(core::LogLevel::Info, "bot %u: no auto-join world configured", id_);
    }

    // Do not start the ENet service thread until the initial join request has
    // been queued. ENet host/peer operations are not thread-safe; starting the
    // reactor first races enet_host_service() against enet_peer_send() here.
    connection_.start();
    return Status::ok();
}

core::Status Bot::stop(DisconnectReason reason) {
    actions_.cancelAll();
    if (automation_) {
        automation_->cancelAll();
    }
    connection_.disconnect(reason);
    world_.reset("");
    players_.clear();
    setState(BotState::Disconnected);
    disconnectReason_.store(reason);
    return Status::ok();
}

core::Status Bot::reconnect() {
    const BotState previous = state_.load();
    stop(DisconnectReason::UserRequest);
    // The pacing deadlines belong to the session that just died. Carrying them
    // over would make the first action after a reconnect refused for a delay
    // that has no reason to still apply.
    pacer_.reset(nowMs());
    setState(previous == BotState::Error ? BotState::Created : previous);
    return start();
}

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------

core::Status Bot::executeAction(const ActionRequest& request, ActionResult& result) {
    switch (request.type) {
    case ActionType::Move:
    case ActionType::Walk:
        return walkTo(request.x, request.y);
    case ActionType::Punch:
        return punch(request.x, request.y);
    case ActionType::Place:
        return place(request.x, request.y, static_cast<uint16_t>(request.value));
    case ActionType::Collect: {
        // Walking onto a tile collects the item that sits on it.
        core::Status status = walkTo(request.x, request.y);
        if (status.isOk()) {
            result.detail = "collected by walking onto the tile";
        }
        return status;
    }
    case ActionType::Drop:
        return drop(static_cast<uint16_t>(request.value));
    case ActionType::Wear:
        return wear(static_cast<uint16_t>(request.value), 0);
    case ActionType::Say:
        return say(request.text);
    case ActionType::JoinWorld:
        return joinWorld(request.text);
    case ActionType::LeaveWorld:
        return leaveWorld();
    }
    return Error(ErrorCode::NOT_IMPLEMENTED, "unsupported action type");
}

core::Status Bot::gate(ActionKind kind) {
    const uint64_t now = nowMs();
    if (pacer_.allow(kind, now)) {
        return Status::ok();
    }
    const uint64_t wait = pacer_.readyAt(kind) > now ? pacer_.readyAt(kind) - now : 0;
    return Error(ErrorCode::BOT_ACTION_RATE_LIMITED,
                 std::string("action paced: ") + toString(kind) + " is not due yet")
        .with("kind", toString(kind))
        .with("retry_after_ms", std::to_string(wait));
}

core::Status Bot::moveTo(int32_t x, int32_t y) {
    if (!hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "bot has no world loaded");
    }
    // Pacing first, before anything is sent: a refused action must not have
    // half-happened. The same gate is in sendTileAction, say, drop and wear, so
    // every verb the server rate limits goes through exactly one check.
    const core::Status paced = gate(ActionKind::Walk);
    if (!paced.isOk()) {
        return paced;
    }
    const game::Player* player = players_.local();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
    }
    const int32_t dx = x - player->x;
    const int32_t dy = y - player->y;
    if (dx == 0 && dy == 0) {
        return Status::ok();
    }

    setActivity(ActivityState::Moving);
    const protocol::GameUpdatePacket update = protocol::GameUpdatePacket::playerUpdate(
        localPlayerNetId(), static_cast<float>(x) * 32.0f, static_cast<float>(y) * 32.0f, dx + dy);
    core::Status status = connection_.sendUpdate(update);
    if (status.isOk()) {
        static_cast<void>(players_.updatePosition(localPlayerNetId(), x, y,
                                                  directionToward(player->x, x), 0,
                                                  game::PlayerState::Walking));
    }
    return status;
}

core::Status Bot::walkTo(int32_t x, int32_t y, uint16_t avoidItem) {
    if (!hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "bot has no world loaded");
    }
    const game::Player* player = players_.local();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
    }
    if (player->x == x && player->y == y) {
        return Status::ok();
    }

    PathRequest request;
    request.startX = player->x;
    request.startY = player->y;
    request.goalX = x;
    request.goalY = y;
    if (avoidItem != 0) {
        request.avoidTilesWithItems = true;
        request.itemToAvoid = avoidItem;
    }
    Result<PathResult> path = Pathfinder::find(world_.world(), request);
    if (path.hasError()) {
        return path.error();
    }
    if (path.value().empty()) {
        return Error(ErrorCode::PATHFIND_FAILED, "path to the target is empty");
    }

    // The path includes the start tile; skip it.
    //
    // A paced-out step ends the walk with BOT_ACTION_RATE_LIMITED rather than
    // an error the caller has to interpret. Progress is not lost: the player's
    // position advanced, so the caller's retry recomputes the path from where
    // the bot actually is and only walks what is left.
    for (size_t i = 1; i < path.value().nodes.size(); ++i) {
        core::Status status = moveTo(path.value().nodes[i].x, path.value().nodes[i].y);
        if (!status.isOk()) {
            if (status.error().code() == ErrorCode::BOT_ACTION_RATE_LIMITED) {
                setActivity(ActivityState::Moving);
                return status;
            }
            return status;
        }
    }
    setActivity(ActivityState::Idle);
    return Status::ok();
}

core::Status Bot::walkPath(int32_t x, int32_t y) {
    if (!hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "bot has no world loaded");
    }
    const game::Player* start = players_.local();
    if (start == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
    }
    if (start->x == x && start->y == y) {
        return Status::ok();
    }

    // Recompute the path after every step from where the bot actually is, the
    // way Mori does. A single precomputed path is wrong the moment a tile
    // update lands mid-walk or a step is refused; recomputing keeps the route
    // valid and lets a paced-out step resume rather than abort.
    setActivity(ActivityState::Moving);
    for (int guard = 0; guard < 4096; ++guard) {
        const game::Player* player = players_.local();
        if (player == nullptr) {
            return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
        }
        if (player->x == x && player->y == y) {
            setActivity(ActivityState::Idle);
            return Status::ok();
        }

        Result<PathResult> path =
            Pathfinder::findDirectional(world_.world(), player->x, player->y, x, y);
        if (path.hasError()) {
            setActivity(ActivityState::Idle);
            return path.error();
        }
        if (path.value().nodes.size() < 2) {
            setActivity(ActivityState::Idle);
            return Error(ErrorCode::PATHFIND_FAILED, "path to the target is empty");
        }

        // Step to the first tile after the current one, then loop: the path is
        // recomputed from the new position on the next iteration.
        const PathNode& step = path.value().nodes[1];
        const core::Status status = moveTo(step.x, step.y);
        if (!status.isOk()) {
            if (status.error().code() == ErrorCode::BOT_ACTION_RATE_LIMITED) {
                return status; // paced: retry, the target is still valid
            }
            setActivity(ActivityState::Idle);
            return status;
        }
    }
    setActivity(ActivityState::Idle);
    return Error(ErrorCode::PATHFIND_FAILED, "path did not terminate");
}

namespace {
// The item id the client sends for a bare-handed punch. It is the wrench, which
// the server treats as "use the tool in this slot", not a block to place.
constexpr int32_t kWrenchItemId = 18;
// How far from the player's own tile a target may be. The server rejects
// anything further, so sending it would only waste a packet and a slot of
// cooldown; GrowNest clamps to the same four tiles (core.rs::place).
constexpr int32_t kTileReach = 4;
} // namespace

core::Status Bot::sendTileAction(int32_t fromX, int32_t fromY, int32_t tileX, int32_t tileY,
                                 int32_t itemId, bool punch) {
    const core::Status paced = gate(ActionKind::Tile);
    if (!paced.isOk()) {
        return paced;
    }
    // The reach is measured in tiles from the player's own tile, and both
    // packets carry the player's world pixel position alongside the absolute
    // target tile, because the server only trusts the pair together.
    if (tileX > fromX + kTileReach || tileX < fromX - kTileReach || tileY > fromY + kTileReach ||
        tileY < fromY - kTileReach) {
        return Error(ErrorCode::INVALID_ARGUMENT, "target tile is out of reach")
            .with("reach", std::to_string(kTileReach))
            .with("tile", std::to_string(tileX) + "," + std::to_string(tileY));
    }

    const game::Player* player = players_.local();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
    }
    const float worldX = player->worldX;
    const float worldY = player->worldY;

    const std::vector<protocol::GameUpdatePacket> packets =
        protocol::GameUpdatePacket::tileAction(worldX, worldY, tileX, tileY, itemId, punch);
    for (const protocol::GameUpdatePacket& packet : packets) {
        const core::Status status = connection_.sendUpdate(packet);
        if (!status.isOk()) {
            return status;
        }
    }
    return core::Status::ok();
}

core::Status Bot::punch(int32_t x, int32_t y) {
    if (!hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "bot has no world loaded");
    }
    const game::Player* player = players_.local();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
    }
    if (!Pathfinder::isAdjacent(world_.world(), player->x, player->y, x, y)) {
        // Walk next to the target first, then punch.
        core::Status status = walkTo(x + (x >= player->x ? -1 : 1), y);
        if (!status.isOk()) {
            return status;
        }
    }

    setActivity(ActivityState::Punching);
    const core::Status status = sendTileAction(player->x, player->y, x, y, kWrenchItemId, true);
    setActivity(ActivityState::Idle);
    return status;
}

core::Status Bot::place(int32_t x, int32_t y, uint16_t itemId) {
    if (itemId == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT, "place requires an item id");
    }
    if (!inventory_.has(itemId)) {
        return Error(ErrorCode::ITEM_NOT_FOUND, "the bot does not carry that item")
            .with("item", std::to_string(itemId));
    }
    const game::Player* player = players_.local();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
    }
    if (!Pathfinder::isAdjacent(world_.world(), player->x, player->y, x, y)) {
        core::Status status = walkTo(x + (x >= player->x ? -1 : 1), y);
        if (!status.isOk()) {
            return status;
        }
    }

    inventory_.setSelectedItem(itemId);
    setActivity(ActivityState::Placing);
    const core::Status status =
        sendTileAction(player->x, player->y, x, y, static_cast<int32_t>(itemId), false);
    setActivity(ActivityState::Idle);
    return status;
}

core::Status Bot::drop(uint16_t itemId) {
    if (itemId == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT, "drop requires an item id");
    }
    const size_t slot = inventory_.firstSlotOf(itemId);
    if (slot == game::kEmptySlot) {
        return Error(ErrorCode::ITEM_NOT_FOUND, "the bot does not carry that item")
            .with("item", std::to_string(itemId));
    }
    const game::Player* player = players_.local();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
    }
    const core::Status paced = gate(ActionKind::Inventory);
    if (!paced.isOk()) {
        return paced;
    }
    // A drop is a text action, not a tile change: there is no tile to point at,
    // it just drops whatever is in the selected slot at the player's feet.
    return connection_.sendText(protocol::netid::GameMessage,
                                "action|drop\n|itemID|" + std::to_string(itemId) + "\n");
}

core::Status Bot::collectObject(float objectX, float objectY, uint32_t uid) {
    if (uid == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT, "collect requires an object id");
    }
    if (!hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "bot has no world loaded");
    }
    // Collection rides the tile clock: it is a tile request in the eyes of the
    // server, and sharing a clock with place/punch is what stops a farm from
    // collecting and planting at the same instant.
    const core::Status paced = gate(ActionKind::Tile);
    if (!paced.isOk()) {
        return paced;
    }
    return connection_.sendUpdate(protocol::GameUpdatePacket::objectActivate(objectX, objectY, uid));
}

core::Status Bot::wear(uint16_t itemId, size_t slot) {
    if (slot >= game::kEquipmentSlots) {
        return Error(ErrorCode::INVALID_ARGUMENT, "equipment slot must be 0..6")
            .with("slot", std::to_string(slot));
    }
    if (!inventory_.has(itemId)) {
        return Error(ErrorCode::ITEM_NOT_FOUND, "the bot does not carry that item")
            .with("item", std::to_string(itemId));
    }
    const core::Status equipStatus = inventory_.equip(slot, itemId);
    if (!equipStatus.isOk()) {
        return equipStatus;
    }
    // Wearing is a packet, not a text action. Growtopia has no `action|equip`
    // verb: the client sends an ItemActivateRequest carrying just the item id,
    // and the server works out the slot itself (GrowNest src/bot/core.rs::wear).
    // Sending invented text here is what the old code did and the server drops
    // it on the floor.
    const core::Status paced = gate(ActionKind::Inventory);
    if (!paced.isOk()) {
        return paced;
    }
    return connection_.sendUpdate(protocol::GameUpdatePacket::itemActivate(itemId));
}

core::Status Bot::unwear(uint16_t itemId) {
    if (itemId == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT, "unwear requires an item id");
    }
    // The same ItemActivateRequest the wear path sends; the server toggles the
    // slot off (Mori core.rs::unwear).
    const core::Status paced = gate(ActionKind::Inventory);
    if (!paced.isOk()) {
        return paced;
    }
    return connection_.sendUpdate(protocol::GameUpdatePacket::itemActivate(itemId));
}

core::Status Bot::trash(uint16_t itemId) {
    if (itemId == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT, "trash requires an item id");
    }
    if (!inventory_.has(itemId)) {
        return Error(ErrorCode::ITEM_NOT_FOUND, "the bot does not carry that item")
            .with("item", std::to_string(itemId));
    }
    const core::Status paced = gate(ActionKind::Inventory);
    if (!paced.isOk()) {
        return paced;
    }
    return connection_.sendText(protocol::netid::GameMessage,
                                "action|trash\n|itemID|" + std::to_string(itemId) + "\n");
}

core::Status Bot::wrench(int32_t x, int32_t y) {
    if (!hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "bot has no world loaded");
    }
    const game::Player* player = players_.local();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
    }
    if (!Pathfinder::isAdjacent(world_.world(), player->x, player->y, x, y)) {
        const core::Status status = walkTo(x + (x >= player->x ? -1 : 1), y);
        if (!status.isOk()) {
            return status;
        }
    }
    // A wrench is the wrench item placed with the punch flag unset
    // (Mori core.rs::wrench / wrench_at). sendTileAction owns the pacer.
    return sendTileAction(player->x, player->y, x, y, kWrenchItemId, false);
}

core::Status Bot::wrenchPlayer(uint32_t netId) {
    if (netId == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT, "wrenchPlayer requires a net id");
    }
    const core::Status paced = gate(ActionKind::Tile);
    if (!paced.isOk()) {
        return paced;
    }
    return connection_.sendText(protocol::netid::GameMessage,
                                "action|wrench\n|netid|" + std::to_string(netId) + "\n");
}

core::Status Bot::respawn() {
    const core::Status paced = gate(ActionKind::Tile);
    if (!paced.isOk()) {
        return paced;
    }
    return connection_.sendText(protocol::netid::GameMessage, "action|respawn\n");
}

core::Status Bot::buy(std::string_view item) {
    if (item.empty() || item.size() > 64) {
        return Error(ErrorCode::INVALID_ARGUMENT, "buy needs a store item id");
    }
    const core::Status paced = gate(ActionKind::Inventory);
    if (!paced.isOk()) {
        return paced;
    }
    return connection_.sendText(protocol::netid::GameMessage,
                                "action|buy\nitem|" + std::string(item) + "\n");
}

core::Status Bot::activateTile(int32_t x, int32_t y) {
    if (!hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "bot has no world loaded");
    }
    const game::Player* player = players_.local();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
    }
    const core::Status paced = gate(ActionKind::Tile);
    if (!paced.isOk()) {
        return paced;
    }
    return connection_.sendUpdate(
        protocol::GameUpdatePacket::tileActivate(player->worldX, player->worldY, x, y));
}

core::Status Bot::setDirection(bool facingLeft) {
    const game::Player* player = players_.local();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "bot has no local player");
    }
    // A State packet that only changes the facing flag, with no movement
    // (Mori core.rs::set_direction).
    protocol::GameUpdatePacket packet =
        protocol::GameUpdatePacket::playerUpdate(static_cast<int32_t>(localPlayerNetId()),
                                                 player->worldX, player->worldY, -1);
    uint32_t flags = protocol::updateFlags::kSync;
    if (facingLeft) {
        flags |= protocol::updateFlags::kFacingLeft;
    }
    packet.setFlags(flags);
    return connection_.sendUpdate(packet);
}

core::Status Bot::say(std::string_view message) {
    if (message.empty() || message.size() > 200) {
        return Error(ErrorCode::INVALID_ARGUMENT, "chat message must be 1..200 characters");
    }
    const core::Status paced = gate(ActionKind::Chat);
    if (!paced.isOk()) {
        return paced;
    }
    return connection_.sendUpdate(protocol::GameUpdatePacket::say(message, localPlayerNetId()));
}

core::Status Bot::joinWorld(std::string_view worldName) {
    if (worldName.empty() || worldName.size() > 32) {
        return Error(ErrorCode::INVALID_ARGUMENT, "world name must be 1..32 characters");
    }
    log(core::LogLevel::Info, "bot %u: sending join_request for world '%.*s'", id_,
        static_cast<int>(worldName.size()), worldName.data());
    core::Status status = connection_.joinWorld(worldName);
    if (!status.isOk()) {
        log(core::LogLevel::Error, "bot %u: join_request failed: %s", id_,
            status.error().toString().c_str());
        return status;
    }
    log(core::LogLevel::Info, "bot %u: join_request sent successfully", id_);
    setState(BotState::EnteringWorld);
    return status;
}

core::Status Bot::leaveWorld() {
    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<BotWorldEvent>(core::EventType::WorldLeft, id_, world_.name(),
                                                      world_.width(), world_.height()));
    }
    // Leaving is a GameMessage action, not a packet with its own type.
    core::Status status = connection_.sendText(protocol::netid::GameMessage, "action|quit_to_exit\n");
    world_.reset("");
    setState(BotState::Connected);
    return status;
}

core::Status Bot::canWarp(std::string_view worldName) const {
    // --- validation ---------------------------------------------------------
    // The length check is joinWorld's; the character check is added here
    // because a world name travels inside a newline-delimited pipe packet
    // ("action|join_request\nWORLD\n"). A name containing \n does not arrive as
    // a world, it arrives as a second action line, and the caller has just
    // gained the ability to send arbitrary verbs. That is an injection, not a
    // validation nit, and it is cheap to refuse.
    if (worldName.empty() || worldName.size() > 32) {
        return Error(ErrorCode::INVALID_ARGUMENT, "world name must be 1..32 characters");
    }
    for (const char character : worldName) {
        const auto byte = static_cast<unsigned char>(character);
        // Printable ASCII only: the game's world names are uppercase letters,
        // digits and a handful of punctuation, and nothing else is legitimate.
        if (byte < 0x20 || byte > 0x7E) {
            return Error(ErrorCode::INVALID_ARGUMENT,
                         "world name may only contain printable ASCII")
                .with("world", std::string(worldName));
        }
    }

    // --- state --------------------------------------------------------------
    // isOnline() is exactly the set of states a world transition can be asked
    // for from: a session exists, so a join_request has something to answer it.
    const BotState state = this->state();
    if (!isOnline(state)) {
        return Error(ErrorCode::BOT_INVALID_STATE,
                     std::string("cannot warp from state ") + toString(state))
            .with("state", toString(state))
            .with("world", std::string(worldName));
    }

    // --- no-op --------------------------------------------------------------
    // Already there. The server would do a full world load and answer with the
    // world we are standing in, which costs seconds and resets the local player
    // to the spawn point for nothing.
    if (!world_.name().empty() && world_.name() == worldName) {
        return Error(ErrorCode::BOT_ALREADY_IN_WORLD,
                     std::string("already in '") + std::string(worldName) + "'")
            .with("world", std::string(worldName));
    }

    // --- pacing, peeked ------------------------------------------------------
    // readyAt() is the same deadline allow() would consult, read without
    // consuming the slot. That is what makes this safe to call from draw(): a
    // probe that took the slot would throttle the bot just by looking at it.
    const uint64_t now = nowMs();
    const uint64_t readyAt = pacer_.readyAt(ActionKind::Warp);
    if (now < readyAt) {
        return Error(ErrorCode::BOT_ACTION_RATE_LIMITED,
                     "action paced: warp is not due yet")
            .with("kind", "warp")
            .with("retry_after_ms", std::to_string(readyAt - now));
    }
    return Status::ok();
}

core::Status Bot::warp(std::string_view worldName, bool remember) {
    // Every refusal happens here, before anything is sent, so a refused warp
    // never half-happens.
    const core::Status allowed = canWarp(worldName);
    if (!allowed.isOk()) {
        return allowed;
    }
    // Consume the slot. canWarp only peeked at it.
    const core::Status paced = gate(ActionKind::Warp);
    if (!paced.isOk()) {
        return paced;
    }

    // --- cancel what the old world made stale --------------------------------
    // Every automation task caches tile lists and player positions from the
    // world it started in. Leaving them running means the task farms tile
    // coordinates in a world that no longer exists, which is worse than not
    // running at all: it looks like a working bot doing nothing.
    actions_.cancelAll();
    if (automation_ != nullptr) {
        automation_->cancelAll();
    }

    // --- go -----------------------------------------------------------------
    const core::Status joined = joinWorld(worldName);
    if (!joined.isOk()) {
        return joined;
    }
    if (remember) {
        // Only on success. Writing the config before the request went out would
        // persist a world the bot never reached if the send failed.
        config_.world = std::string(worldName);
    }
    return Status::ok();
}

std::vector<std::string> Bot::warpSuggestions() const {
    std::vector<std::string> worlds;
    const auto add = [&worlds](std::string_view name) {
        if (name.empty() || name.size() > 32) {
            return;
        }
        if (std::find(worlds.begin(), worlds.end(), name) == worlds.end()) {
            worlds.emplace_back(name);
        }
    };
    // The current world first: it is the most likely thing a user wants to
    // return to, and combo boxes are usually opened to go back.
    add(world_.name());
    add(config_.world);
    for (const char* name : {"FARM", "BLAZE", "PENJORY"}) {
        add(name);
    }
    return worlds;
}

core::Status Bot::loadWorldData(std::span<const uint8_t> data) {
    // A new world replaces the old one outright: joining another world must not
    // leave the previous tiles visible.
    world_.setItems(items_);
    core::Status status = world_.parse(data, bus_, id_);
    if (!status.isOk()) {
        log(core::LogLevel::Error, "bot %u world load failed (%zu bytes): %s", id_, data.size(),
            status.error().toString().c_str());
        world_.reset(config_.world);
        return status;
    }
    log(core::LogLevel::Info, "bot %u entered world '%s' (%dx%d)", id_, world_.name().c_str(),
        world_.world().width(), world_.world().height());
    worldRetryCount_ = 0;
    setState(BotState::InWorld);
    return status;
}

void Bot::handleTileUpdate(int32_t x, int32_t y, const game::Tile& tile) {
    world_.applyTileUpdate(x, y, tile);
    if (bus_ != nullptr) {
        // One event for the world view the UI redraws from, one for the tile
        // itself: a script watching a single coordinate should not have to
        // diff world snapshots to notice a block was placed.
        bus_->publish(std::make_shared<BotWorldEvent>(core::EventType::WorldUpdated, id_, world_.name(),
                                                      world_.width(), world_.height()));
        bus_->publish(std::make_shared<BotTileEvent>(id_, x, y, tile.foreground, tile.background));
    }
}

// ---------------------------------------------------------------------------
// Packet handling
// ---------------------------------------------------------------------------

void Bot::dispatchPacket(const protocol::GameUpdatePacket& update) {
    dispatchGameUpdate(update);
}

void Bot::applyInventoryState(std::span<const uint8_t> data) {
    // SendInventoryState (packet type 0x09) does not carry a variant list. Its
    // extra_data is a small binary blob:
    //
    //   u8   unknown, always 0
    //   u32  backpack size
    //   u16  item count
    //   per item: u16 id, u8 amount, u8 flag
    //
    // The old code parsed this as a variant list of pipe maps with `invType` and
    // `itemId` keys, which is what some other engine sends. Nothing in this
    // block is negotiated, so a wrong guess here means the bot never learns what
    // it is carrying and every farming action is refused.
    protocol::ByteReader reader(data);
    if (reader.remaining() < 7) {
        log(core::LogLevel::Warn, "bot %u inventory state is too short (%zu bytes)", id_,
            reader.remaining());
        return;
    }
    static_cast<void>(reader.readU8());
    const uint32_t size = reader.readU32();
    const uint16_t itemCount = reader.readU16();

    // The wire sends pairs, not slots: there is no slot number anywhere in the
    // blob. The game fills the hotbar first and then the backpack, so that is
    // the order they are laid out in here, which is also the only order the
    // farming code can rely on when it picks a free slot.
    inventory_.clear();
    size_t slot = 0;
    for (uint16_t i = 0; i < itemCount; ++i) {
        if (reader.remaining() < 4) {
            log(core::LogLevel::Warn, "bot %u inventory truncated at item %u of %u", id_, i,
                itemCount);
            break;
        }
        const uint16_t itemId = reader.readU16();
        const uint8_t amount = reader.readU8();
        static_cast<void>(reader.readU8());   // flag, unused
        if (itemId == 0) {
            continue;   // 0 is the empty sentinel, not an item
        }
        if (slot >= game::kTotalSlots) {
            log(core::LogLevel::Warn, "bot %u inventory has more items than slots (%u)", id_,
                itemCount);
            break;
        }
        static_cast<void>(inventory_.setItem(slot, itemId));
        inventory_.applyUpdate(slot, itemId, amount);
        ++slot;
    }

    log(core::LogLevel::Debug, "bot %u inventory: %u items, server reports %u slots, laid out from 0",
        id_, static_cast<unsigned>(itemCount), static_cast<unsigned>(size));
    if (bus_ != nullptr) {
        core::BotEvent event(core::EventType::InventoryChanged, id_, name_);
        event.detail = std::to_string(inventory_.usedSlots()) + '/' +
                       std::to_string(game::kTotalSlots);
        bus_->publish(std::make_shared<core::BotEvent>(std::move(event)));
    }
}

void Bot::applyModifyItemInventory(const protocol::GameUpdatePacket& update) {
    // ModifyItemInventory is a plain GameUpdatePacket, not the SendInventoryState
    // blob: `value` is the item id and `jumpCount` is the amount, with
    // `jumpCount != 0` meaning the item was removed. Feeding it to
    // applyInventoryState (as this used to) read a 7 byte blob header out of
    // fields that are not one, so every pickup and drop scrambled the inventory.
    // Reference: Mori src/bot/core.rs `on_modify_item_inventory`.
    const uint16_t itemId = static_cast<uint16_t>(update.value() & 0xFFFF);
    const uint8_t amount = update.jumpCount();
    if (itemId == 0) {
        return;
    }

    size_t slot = inventory_.firstSlotOf(itemId);
    if (amount != 0) {
        // A removal. `amount` is how many left.
        const size_t found = inventory_.firstSlotOf(itemId);
        if (found != game::kEmptySlot) {
            const uint32_t have = inventory_.countAt(found);
            const uint32_t left = have > amount ? have - static_cast<uint32_t>(amount) : 0;
            inventory_.applyUpdate(found, itemId, left);
        }
    } else {
        // An addition. Append to the item's existing stack, or take a free slot.
        if (slot == game::kEmptySlot) {
            slot = inventory_.usedSlots();
        }
        if (slot < game::kTotalSlots) {
            const uint32_t have = inventory_.countAt(slot);
            inventory_.applyUpdate(slot, itemId, have + 1);
        }
    }

    if (bus_ != nullptr) {
        core::BotEvent event(core::EventType::InventoryChanged, id_, name_);
        event.detail = std::to_string(inventory_.usedSlots()) + '/' +
                       std::to_string(game::kTotalSlots);
        bus_->publish(std::make_shared<core::BotEvent>(std::move(event)));
    }
}

void Bot::dispatchGameUpdate(const protocol::GameUpdatePacket& update) {
    // Until the world arrives, name every packet's type: a login that reaches
    // "connected" but never "in world" is otherwise indistinguishable from one
    // where SendMapData never came or came malformed, because the packets after
    // login are only counted, not identified, by the transport.
    if (state_.load() != BotState::InWorld) {
        log(core::LogLevel::Debug, "bot %u packet type %u (%zu bytes) while not in world", id_,
            static_cast<unsigned>(update.packetType()), update.extraData().size());
    }
    switch (update.packetType()) {
    case protocol::packetType::kMapData:
        static_cast<void>(loadWorldData(update.extraData()));
        break;
    case protocol::packetType::kState: {
        // Player movement, local or remote, in world pixels.
        const int32_t actor = update.innerNetId();
        const int32_t tileX = static_cast<int32_t>(std::floor(update.vectorX() / 32.0f));
        const int32_t tileY = static_cast<int32_t>(std::floor(update.vectorY() / 32.0f));
        const int32_t movingFrame = static_cast<int32_t>(update.value());
        game::PlayerState state =
            movingFrame == 0 ? game::PlayerState::Idle : game::PlayerState::Walking;
        if (!players_.updatePosition(actor, tileX, tileY, 0, movingFrame, state)) {
            return;
        }
        if (actor == localPlayerNetId()) {
            updateLocalPosition(update.vectorX(), update.vectorY());
            setActivity(state == game::PlayerState::Idle ? ActivityState::Idle
                                                        : ActivityState::Moving);
        }
        if (bus_ != nullptr) {
            bus_->publish(std::make_shared<BotPlayerEvent>(core::EventType::PlayerUpdated, id_,
                                                           actor, std::string()));
        }
        break;
    }
    case protocol::packetType::kCallFunction:
        applyCallFunction(update);
        break;
    case protocol::packetType::kSendInventoryState:
        applyInventoryState(update.extraData());
        break;
    case protocol::packetType::kModifyItemInventory:
        applyModifyItemInventory(update);
        break;
    case protocol::packetType::kTileUpdate:
        applyTileUpdatePayload(update);
        break;
    case protocol::packetType::kTileUpdateMultiple:
        applyTileUpdatesMultiple(update);
        break;
    case protocol::packetType::kItemChangeObject:
        applyItemChangeObject(update);
        break;
    case protocol::packetType::kNpc:
        applyNpcPacket(update);
        break;
    case protocol::packetType::kPingRequest:
        answerPingRequest(update);
        break;
    case protocol::packetType::kTileApplyDamage:
    case protocol::packetType::kTileTreeState:
        // Both carry a full tile record in their extra data, decoded the same
        // way as a tile update.
        applyTileUpdatePayload(update);
        break;
    case protocol::packetType::kSetCharacterState:
        // jump_count / animation_type carry the tile the character stands on.
        if (hasWorld()) {
            updateLocalPosition(static_cast<float>(update.jumpCount()) * 32.0f,
                                static_cast<float>(update.animationType()) * 32.0f);
        }
        break;
    default:
        break;
    }
}

void Bot::answerPingRequest(const protocol::GameUpdatePacket& update) {
    // The server stamps each request with its own elapsed millisecond counter.
    // Answering with ours makes the difference a latency estimate, which is
    // how the game itself derives ping.
    const uint32_t stamp = connection_.elapsedMs();
    if (stamp == 0) {
        return;
    }
    float x = 0.0f;
    float y = 0.0f;
    if (const game::Player* local = players_.local(); local != nullptr) {
        x = static_cast<float>(local->x) * 32.0f;
        y = static_cast<float>(local->y) * 32.0f;
    }
    static_cast<void>(connection_.sendUpdate(
        protocol::GameUpdatePacket::pingReply(localPlayerNetId(), stamp, x, y)));

    const int64_t delta = static_cast<int64_t>(stamp) - static_cast<int64_t>(update.value());
    if (delta >= 0 && delta <= 60000) {
        connection_.recordPingSample(static_cast<uint32_t>(delta));
    }
}

void Bot::applyCallFunction(const protocol::GameUpdatePacket& update) {
    const std::string function = update.functionName();
    const protocol::PipeMap payload = update.functionPayload();

    if (function == protocol::callFunction::kOnSendToServer) {
        // A world join can be answered with a redirect to the sub-server that
        // hosts the world: the retail client, captured in GTProxy, is redirected
        // exactly this way when it joins GM1AL. GTBot-JS and SylphieJS follow it
        // from a generic OnSendToServer handler that works during login and
        // in-game alike; performLogin only covers the login phase, so before this
        // the bot dropped the redirect and the session went silent until the
        // EnteringWorld timeout fired.
        log(core::LogLevel::Info, "bot %u: server redirected the session, following", id_);
        world_.reset("");
        players_.clear();
        setState(BotState::Authenticating);
        const core::Status followed = connection_.followRedirect(update.objectData());
        if (!followed.isOk()) {
            log(core::LogLevel::Error, "bot %u: redirect failed: %s", id_,
                followed.error().toString().c_str());
            connection_.disconnect(DisconnectReason::NetworkError,
                                   "redirect failed: " + followed.error().toString());
            setState(BotState::Error);
            return;
        }
        // The new host accepts the logon again and then wants enter_game + a
        // join_request; acceptLogon answers the first, and the second is sent
        // there too (matching GTBot-JS's OnSuperMainStartAcceptLogon handler).
        setState(BotState::EnteringWorld);
        return;
    }

    if (function == protocol::callFunction::kOnSpawn) {
        const int32_t netId = protocol::pipeInt(payload, "netID");
        // The server marks the player this client controls by putting a `type`
        // key in the spawn payload (Mori core.rs::OnSpawn treats the presence of
        // `type` as "this is us"). Requiring the literal value "local" missed
        // it, so the local player was never registered, `players_.local()`
        // stayed null, and every walk/punch failed with PLAYER_NOT_FOUND.
        const bool isLocal = [&payload] {
            for (const auto& [key, value] : payload) {
                (void)value;
                if (key == "type") {
                    return true;
                }
            }
            return false;
        }();
        if (netId == 0) {
            return;
        }
        if (isLocal) {
            players_.setLocalPlayer(netId);
            log(core::LogLevel::Debug, "bot %u local player spawn netID=%d userID=%d name='%s'", id_,
                netId, protocol::pipeInt(payload, "userID"),
                protocol::pipeValue(payload, "name").c_str());
        }

        game::Player player;
        player.netId = netId;
        player.userId = protocol::pipeInt(payload, "userID");
        player.name = protocol::pipeValue(payload, "name");
        player.country = protocol::pipeValue(payload, "country");
        player.invisible = protocol::pipeInt(payload, "invis") != 0;
        player.modState = static_cast<uint32_t>(protocol::pipeInt(payload, "mstate"));
        player.superModState = static_cast<uint32_t>(protocol::pipeInt(payload, "smstate"));
        player.collisionRect = protocol::pipeValue(payload, "colrect");
        player.titleIcon = protocol::pipeValue(payload, "titleIcon");
        player.isLocal = isLocal;

        const std::string position = protocol::pipeValue(payload, "posXY");
        if (parsePosition(position, player.worldX, player.worldY)) {
            player.x = static_cast<int32_t>(std::floor(player.worldX / 32.0f));
            player.y = static_cast<int32_t>(std::floor(player.worldY / 32.0f));
        }
        parseAvatar(protocol::pipeValue(payload, "avatar"), player);
        players_.add(player);

        if (isLocal) {
            updateLocalPosition(player.worldX, player.worldY);
        }
        if (bus_ != nullptr) {
            bus_->publish(std::make_shared<BotPlayerEvent>(core::EventType::PlayerJoined, id_, netId,
                                                           player.name, player.x, player.y));
        }
        return;
    }

    if (function == protocol::callFunction::kOnRemove) {
        const int32_t netId = protocol::pipeInt(payload, "netID");
        if (netId == 0) {
            return;
        }
        // Read the name before the registry drops the player, so a script can
        // say goodbye by name the way GTBot-JS's onPlayerLeave does.
        std::string name;
        if (const game::Player* leaving = players_.find(netId); leaving != nullptr) {
            name = leaving->name;
        }
        players_.remove(netId);
        if (bus_ != nullptr) {
            bus_->publish(
                std::make_shared<BotPlayerEvent>(core::EventType::PlayerLeft, id_, netId,
                                                 std::move(name)));
        }
        return;
    }

    if (function == protocol::callFunction::kOnSetPos) {
        const protocol::VariantList& data = update.objectData();
        if (data.size() >= 2) {
            const std::string text = data.at(1).asString();
            float x = 0.0f;
            float y = 0.0f;
            if (parsePosition(text, x, y)) {
                updateLocalPosition(x, y);
            }
        }
        return;
    }

    if (function == protocol::callFunction::kLogonAccepted) {
        acceptLogon();
        return;
    }

    if (function == protocol::callFunction::kOnSetBux) {
        // Coins and gems. They are real state the farming loops gate on, so they
        // are recorded rather than logged and dropped.
        const int32_t coins = protocol::pipeInt(payload, "coins", -1);
        if (coins >= 0) {
            coins_ = static_cast<uint64_t>(coins);
        }
        const int32_t gems = protocol::pipeInt(payload, "gems", -1);
        if (gems >= 0) {
            gems_ = static_cast<uint64_t>(gems);
        }
        balanceKnown_.store(true);
        log(core::LogLevel::Debug, "bot %u balance: %lld coins, %lld gems", id_,
                  static_cast<long long>(coins_), static_cast<long long>(gems_));
        if (bus_ != nullptr) {
            core::BotEvent event(core::EventType::BotStateChanged, id_, name_);
            event.detail = "coins=" + std::to_string(coins_) + " gems=" + std::to_string(gems_);
            bus_->publish(std::make_shared<core::BotEvent>(std::move(event)));
        }
        return;
    }

    if (function == protocol::callFunction::kOnSetClothing) {
        // A player's appearance, including the local player's. The avatar pipe
        // map carries clothing0..9; handled rather than dropped, because the
        // world renderer draws it.
        const int32_t netId = protocol::pipeInt(payload, "netID");
        if (netId != 0) {
            std::array<uint32_t, game::clothingSlot::kCount> clothing{};
            for (size_t slot = 0; slot < game::clothingSlot::kCount; ++slot) {
                clothing[slot] = static_cast<uint32_t>(
                    protocol::pipeInt(payload, "clothing" + std::to_string(slot)));
            }
            players_.updateAppearance(netId, clothing);
        }
        return;
    }

    if (function == protocol::callFunction::kOnTalkBubble) {
        const std::string text = protocol::pipeValue(payload, "text");
        if (!text.empty() && bus_ != nullptr) {
            bus_->publish(std::make_shared<core::ConsoleEvent>("bubble", text));
        }
        return;
    }

    if (function == protocol::callFunction::kOnNameChanged) {
        const int32_t netId = protocol::pipeInt(payload, "netID");
        const std::string name = protocol::pipeValue(payload, "name");
        if (netId != 0 && !name.empty()) {
            if (game::Player* player = players_.find(netId); player != nullptr) {
                player->name = name;
            }
        }
        return;
    }

    if (function == protocol::callFunction::kOnCountryState ||
        function == protocol::callFunction::kOnSetPearl ||
        function == protocol::callFunction::kOnSetVouchers) {
        // Country flag, pearls, vouchers: cosmetic or not tracked. Named so the
        // log stays quiet about the frames that arrive on every world entry.
        return;
    }

    if (function == protocol::callFunction::kOnConsoleMessage) {
        // A console message arrives in two shapes: a pipe map, which is how
        // say() sends it (`action|say\nmsg|...`), or the raw line the server
        // broadcasts. Chat is the raw kind — `action|input\n|text|<name>|<msg>`
        // has no `msg|` key, and parsePipeMap would cut it at the very newline
        // that separates the wrapper from the speaker, so fall back to the
        // variant string when there is no `msg|` value to read.
        std::string text = protocol::pipeValue(payload, "msg");
        if (text.empty()) {
            const protocol::VariantList& data = update.objectData();
            if (data.size() >= 2) {
                text = data.at(1).asString();
            }
        }
        if (bus_ != nullptr && !text.empty()) {
            bus_->publish(std::make_shared<core::ConsoleEvent>("chat", text));
            // Player chat rides inside OnConsoleMessage wrapped in
            // `action|input`; a server line never carries that wrapper, so it
            // stays a console entry and never reaches a script's chat listener.
            std::string speaker;
            std::string message;
            if (protocol::parseChatInput(text, speaker, message)) {
                bus_->publish(std::make_shared<BotChatEvent>(id_, speaker, message));
            }
        }
        return;
    }

    if (function == protocol::callFunction::kOnRequestWorldSelectMenu) {
        // The server is asking which world to enter. The old code answered
        // `quit_to_exit` here, which told the server we wanted to LEAVE — the
        // exact opposite — and the session then sat on the menu forever.
        // The correct answer (GTBot-JS client.js::_onLeaveWorld, Mori
        // core.rs::warp) is a join_request for the world we want.
        log(core::LogLevel::Info, "bot %u: server asked for a world", id_);
        world_.reset("");
        players_.clear();

        if (!config_.world.empty()) {
            log(core::LogLevel::Info, "bot %u: answering with world '%s'", id_,
                config_.world.c_str());
            const core::Status joined = joinWorld(config_.world);
            if (!joined.isOk()) {
                log(core::LogLevel::Error, "bot %u: join_request failed: %s", id_,
                    joined.error().toString().c_str());
            }
        }
        return;
    }

    // Anything else is named, not silently dropped. A login that reaches the
    // server but never enters a world is diagnosed from exactly this: which
    // CallFunction arrived and was not one the engine knows. Without it the log
    // shows only "packet type 1 (N bytes) while not in world" and the function
    // that mattered is invisible.
    //
    // A short list of purely cosmetic server pushes is logged at Trace instead of
    // Debug. They arrive on every session and carry nothing the engine can act on
    // (a date, a chat-privacy toggle, role skins), so at Debug they buried the
    // one CallFunction that did matter. A name not on this list still logs at
    // Debug, which is the point: a new one stands out.
    static const char* const kBenignFunctions[] = {
        // Client UI/telemetry pushes with nothing the engine acts on. They
        // arrive on every world entry and would otherwise bury the one function
        // that mattered. Grouped here so Debug stays readable.
        "OnTodaysDate",
        "SetShowChatOnlyFromFriends",
        "OnRequestHoustonPricing",
        "OnSetRoleSkinsAndTitles",
        "OnOverrideGDPRFromServer",
        "OnClearItemTransforms",
        "OnEventButtonDataSet",
        "OnFtueButtonDataSet",
        "OnEmoticonDataChanged",
        "HidePearlCurrency",
        "OnFlagMay2019",
        "OnSetFriendOfWorldOwner",
        "OnDisabledParticleList",
        "OnSetRoleSkinsAndIcons",
        "OnMagicCompassTrackingItemIDChanged",
        "OnDailyChallengeRequest",
        "OnActiveAuctionUpdate",
        "OnSetFeatureEnableFlags",
        "SetHasGrowID",
        "SetHasAccountSecured",
        "SetTapjoyTags",
        "OnAuctionPageTimeoutLogon",
        "OnZoomCamera",
        "OnSetFreezeState",
        "OnPlayPositioned",
        "SetRespawnPos",
        "OnBillboardChange",
        "OnTransmutateLinkDataModified",
        "OnAddNotification",
        "OnTextOverlay",
        "OnSetSpikeCheck",
        "OnForceTradeEnd",
        "OnSetPearl",
        "OnSetVouchers",
        "OnCountryState",
    };
    bool benign = false;
    for (const char* name : kBenignFunctions) {
        if (function == name) {
            benign = true;
            break;
        }
    }
    log(benign ? core::LogLevel::Trace : core::LogLevel::Debug,
        "bot %u: unhandled call function '%s'", id_, function.c_str());
}

void Bot::acceptLogon() {
    // The server has accepted the ltoken. The only thing it wants back is
    // `action|enter_game`, and until that is sent it sends nothing else: no
    // map, no inventory, no spawn. The old code only flipped a state flag here,
    // so the session was authenticated and then sat silent, which reads exactly
    // like a login that hung.
    log(core::LogLevel::Info, "bot %u logon accepted", id_);
    const core::Status entered = connection_.acknowledgeLogon();
    if (!entered.isOk()) {
        // Refusing to move on is deliberate. Reporting the login as successful
        // without having told the server we are ready is how a session ends up
        // connected and permanently stuck on the world select menu.
        log(core::LogLevel::Warn, "bot %u could not send enter_game: %s", id_,
            entered.error().toString().c_str());
        connection_.disconnect(DisconnectReason::NetworkError,
                               "enter_game could not be sent: " + entered.error().toString());
        return;
    }
    setState(BotState::EnteringWorld);
    // GTBot-JS and SylphieJS send enter_game and the join_request together inside
    // their OnSuperMainStartAcceptLogon handler. Bot::start queues the same pair
    // for the first host, but a world join the server answers with a redirect
    // lands on a *second* host whose logon is accepted here — and nothing else
    // would ask it for the world. Sending it here is what makes the redirected
    // case reach the same place as the first.
    logonHandled_.store(true);
    if (!config_.world.empty()) {
        const core::Status joined = joinWorld(config_.world);
        if (!joined.isOk()) {
            log(core::LogLevel::Warn, "bot %u: join_request after logon failed: %s", id_,
                joined.error().toString().c_str());
        }
    }
}

void Bot::parseAvatar(const std::string& avatar, game::Player& player) const {
    player.rawAvatar = avatar;
    if (avatar.empty()) {
        return;
    }
    // The avatar payload is itself a pipe map of `clothing0` .. `clothing9`
    // plus the skin and hair colours.
    const protocol::PipeMap map = protocol::parsePipeMap(avatar);
    for (size_t slot = 0; slot < game::clothingSlot::kCount; ++slot) {
        const int32_t value = protocol::pipeInt(map, "clothing" + std::to_string(slot), -1);
        if (value > 0) {
            player.clothing[slot] = static_cast<uint32_t>(value);
        }
    }
    player.skinColor = static_cast<uint32_t>(protocol::pipeInt(map, "skinColor", -1)) > 0
                           ? static_cast<uint32_t>(protocol::pipeInt(map, "skinColor", 0))
                           : 0xFFFFFFFF;
    const int32_t hair = protocol::pipeInt(map, "hairColor", -1);
    if (hair > 0) {
        player.hairColor = static_cast<uint32_t>(hair);
    }
}

void Bot::applyTileUpdatePayload(const protocol::GameUpdatePacket& update) {
    if (!hasWorld()) {
        return;
    }
    const std::vector<uint8_t>& payload = update.extraData();
    if (payload.empty()) {
        return;
    }
    protocol::ByteReader reader(payload);
    game::Tile tile;
    const core::Error failure = game::World::readTile(reader, update.intX(), update.intY(),
                                                     world_.world().version(), tile);
    if (failure.hasError()) {
        log(core::LogLevel::Debug, "bot %u: tile update at (%d,%d) failed: %s", id_, update.intX(),
            update.intY(), failure.toString().c_str());
        return;
    }
    handleTileUpdate(update.intX(), update.intY(), tile);
}

void Bot::applyTileUpdatesMultiple(const protocol::GameUpdatePacket& update) {
    if (!hasWorld()) {
        return;
    }
    // A run of records, each prefixed by the tile position. An x of 0xFFFFFFFF
    // terminates the run.
    const std::vector<uint8_t>& payload = update.extraData();
    protocol::ByteReader reader(payload);
    const uint16_t version = world_.world().version();
    int32_t applied = 0;
    while (reader.remaining() >= 16) {
        const uint32_t rawX = reader.readU32();
        if (rawX == 0xFFFFFFFFu) {
            break;
        }
        const uint32_t rawY = reader.readU32();
        if (reader.overflowed()) {
            break;
        }
        game::Tile tile;
        const core::Error failure = game::World::readTile(reader, static_cast<int32_t>(rawX),
                                                         static_cast<int32_t>(rawY), version, tile);
        if (failure.hasError()) {
            log(core::LogLevel::Debug, "bot %u: bulk tile update failed: %s", id_,
                failure.toString().c_str());
            return;
        }
        handleTileUpdate(static_cast<int32_t>(rawX), static_cast<int32_t>(rawY), tile);
        ++applied;
    }
    if (applied > 0) {
        log(core::LogLevel::Trace, "bot %u: applied %d tile update(s)", id_, applied);
    }
}

void Bot::applyItemChangeObject(const protocol::GameUpdatePacket& update) {
    if (!hasWorld()) {
        return;
    }
    // net_id 0xFFFFFFFF is a new drop, 0xFFFFFFFD updates a stack count, and
    // anything smaller is the uid of the drop that was collected.
    const int32_t netId = update.innerNetId();
    game::DroppedItem item;
    item.itemId = static_cast<uint16_t>(update.value());
    item.x = std::ceil(update.vectorX());
    item.y = std::ceil(update.vectorY());
    item.count = static_cast<uint8_t>(update.floatVariable());
    item.flags = update.objectType();

    if (netId == -1) {
        world_.world().addDroppedItem(item);
    } else if (netId == -3) {
        for (const game::DroppedItem& existing : world_.world().droppedItems()) {
            if (existing.itemId == item.itemId && existing.x == item.x && existing.y == item.y) {
                world_.world().setDroppedItemCount(existing.uid, item.count);
                break;
            }
        }
    } else if (netId > 0) {
        world_.world().removeDroppedItem(static_cast<uint32_t>(netId));
    }
}

void Bot::applyNpcPacket(const protocol::GameUpdatePacket& update) {
    if (!hasWorld()) {
        return;
    }
    game::World& world = world_.world();
    const std::vector<uint8_t>& payload = update.extraData();
    if (!payload.empty()) {
        // Bulk form: a count followed by 30 byte records.
        const size_t count = payload[0];
        constexpr size_t kEntrySize = 30;
        for (size_t i = 0; i < count; ++i) {
            const size_t offset = 1 + i * kEntrySize;
            if (offset + kEntrySize > payload.size()) {
                break;
            }
            protocol::ByteReader reader(payload);
            reader.seek(offset);
            game::Npc npc;
            npc.type = reader.readU8();
            npc.id = reader.readU8();
            npc.x = reader.readF32();
            npc.y = reader.readF32();
            npc.destX = reader.readF32();
            npc.destY = reader.readF32();
            npc.unk1 = reader.readF32();
            npc.unk2 = reader.readF32();
            npc.variant = reader.readF32();
            world.setNpc(npc);
        }
        return;
    }

    // Single form: animation_type carries the action, jump_count the npc index.
    game::Npc npc;
    npc.id = update.jumpCount();
    npc.type = update.objectType();
    switch (update.animationType()) {
    case protocol::npcAction::kAdd:
    case protocol::npcAction::kMoveTo:
    case protocol::npcAction::kFullState:
        npc.x = update.vectorX();
        npc.y = update.vectorY();
        npc.destX = update.vectorX2();
        npc.destY = update.vectorY2();
        npc.variant = update.floatVariable();
        world.setNpc(npc);
        break;
    case protocol::npcAction::kDelete:
    case protocol::npcAction::kSucked:
    case protocol::npcAction::kDie:
        world.removeNpc(npc.id);
        break;
    default:
        break;
    }
}

void Bot::updateLocalPosition(float x, float y) {
    static_cast<void>(players_.updatePosition(localPlayerNetId(), x, y, 0, 0,
                                               game::PlayerState::Idle));
}

void Bot::tick(uint64_t now) {
    // The world-entry timeout runs even for a paused bot: it is a connection
    // health check, not automation, and a paused session must not be able to
    // sit in EnteringWorld forever either.
    constexpr uint64_t kEnteringWorldTimeoutMs = 30000;
    if (state_.load() == BotState::EnteringWorld) {
        const uint64_t enteredAt = stateEnteredAtMs_.load();
        // Re-ask for the world if the first join went unanswered. On a
        // redirected session the join can race the second host's logon, and the
        // server then keeps the join and sends nothing back — the same silence
        // that reads as a hang. A couple of retries, spaced, recover it without
        // turning into a join flood (the server rate-limits world loads).
        if (enteredAt != 0 && !config_.world.empty()) {
            const uint64_t elapsed = now > enteredAt ? now - enteredAt : 0;
            const uint64_t attempt = elapsed / 6000;  // one retry window per 6 s
            if (attempt > worldRetryCount_ && attempt <= 3) {
                worldRetryCount_ = attempt;
                log(core::LogLevel::Info, "bot %u: re-sending join_request for '%s' (attempt %llu)",
                    id_, config_.world.c_str(), static_cast<unsigned long long>(attempt + 1));
                static_cast<void>(joinWorld(config_.world));
            }
        }
        if (enteredAt != 0 && now > enteredAt && now - enteredAt > kEnteringWorldTimeoutMs) {
            log(core::LogLevel::Warn, "bot %u timed out waiting for world data (%.1f s)", id_,
                (now - enteredAt) / 1000.0);
            connection_.disconnect(DisconnectReason::NetworkError,
                                   "timeout waiting for world data");
            disconnectReason_.store(DisconnectReason::NetworkError);
            // Leave EnteringWorld, or this fires again on every tick: the
            // disconnect does not change the state, so the bot would keep
            // logging the timeout and re-disconnecting until something else
            // stopped it. The old code did exactly that, once per tick.
            setState(BotState::Error);
            return;
        }
    }

    if (config_.startPaused) {
        return;
    }
    actions_.tick(now);
    if (automation_) {
        automation_->tick(now);
    }

    // Publish this bot's view for the rest of the fleet, then run the enabled
    // fleet modules. Publishing is a small copy under a shared lock; the modules
    // read the others and claim their targets.
    if (fleet_ != nullptr) {
        FleetBotView view;
        view.id = id_;
        view.name = name_;
        view.online = isOnline(state_.load());
        view.inWorld = hasWorld();
        view.worldName = world_.name();
        if (const game::Player* player = players_.local(); player != nullptr) {
            view.x = player->x;
            view.y = player->y;
        }
        view.updatedAtMs = now;
        fleet_->upsert(view);

        if (hasWorld() && isOnline(state_.load())) {
            const AutomationConfig config = fleet_->config();
            for (const auto& module : fleetModules_) {
                if (config.isEnabledFor(std::string(module->name()), id_)) {
                    module->tick(*this, *fleet_);
                }
            }
        }
    }
}

void Bot::setFleet(FleetHandle fleet) { fleet_ = std::move(fleet); }

void Bot::addFleetModule(std::unique_ptr<FleetModule> module) {
    if (module != nullptr) {
        fleetModules_.push_back(std::move(module));
    }
}

std::vector<std::string> Bot::fleetModuleNames() const {
    std::vector<std::string> names;
    names.reserve(fleetModules_.size());
    for (const auto& module : fleetModules_) {
        names.emplace_back(module->name());
    }
    return names;
}

uint64_t Bot::uptimeMs() const {
    const uint64_t started = startedAtMs_.load();
    return started == 0 ? 0 : nowMs() - started;
}

BotSnapshot Bot::snapshot() const {
    BotSnapshot out;
    out.id = id_;
    out.name = name_;
    out.username = config_.username;
    out.state = state_.load();
    out.activity = activity_.load();
    out.disconnectReason = disconnectReason_.load();
    out.worldName = world_.name();
    out.worldWidth = world_.width();
    out.worldHeight = world_.height();

    const game::Player* player = players_.local();
    if (player != nullptr) {
        out.x = player->x;
        out.y = player->y;
    }
    const ConnectionStats stats = connection_.stats();
    out.pingMs = stats.pingMs;
    out.packetsSent = stats.packetsSent;
    out.packetsReceived = stats.packetsReceived;
    out.uptimeMs = uptimeMs();
    out.actionsCompleted = actions_.completed();
    out.actionsFailed = actions_.failed();
    out.playersInWorld = players_.size();
    out.inventoryUsed = inventory_.usedSlots();
    out.scriptName = config_.scriptName;
    if (config_.hasProxy()) {
        out.proxy = config_.proxyHost + ':' + std::to_string(config_.proxyPort);
    }
    {
        // The live connection's own settings, not the config: this is the path a
        // connected session is actually using, which is what the Switch column
        // reports. Read without the bot mutex because the connection owns them
        // and only writes them from applyConfiguration, which is not racing a
        // UI snapshot in practice; matching the existing reads above.
        const ConnectionSettings& settings = connection_.settings();
        out.socks5 = settings.useSocks5;
        if (settings.useSocks5) {
            out.activeProxy = settings.socks5.host + ':' + std::to_string(settings.socks5.port);
        }
    }
    if (automation_ != nullptr) {
        out.taskName = automation_->currentTaskName();
        out.taskState = automation_->currentTaskState();
    }
    {
        std::lock_guard lock(mutex_);
        out.lastError = lastError_;
    }
    {
        const std::lock_guard lock(holdMutex_);
        out.loginHoldKind = loginHoldKind_;
        out.loginHoldReason = loginHoldReason_;
        out.loginHoldUntilMs = loginHoldUntilMs_;
    }
    return out;
}

core::JsonValue Bot::toJson() const {
    const BotSnapshot snap = snapshot();
    core::JsonValue root = core::JsonValue::object();
    root.set("id", static_cast<int64_t>(snap.id));
    root.set("name", snap.name);
    root.set("username", snap.username);
    root.set("state", std::string(toString(snap.state)));
    root.set("activity", std::string(toString(snap.activity)));
    root.set("world", snap.worldName);
    root.set("x", static_cast<int64_t>(snap.x));
    root.set("y", static_cast<int64_t>(snap.y));
    root.set("ping", static_cast<int64_t>(snap.pingMs));
    root.set("actions", actions_.toJson());
    if (automation_ != nullptr) {
        root.set("automation", automation_->toJson());
    }
    return root;
}

} // namespace sylphie::bot
