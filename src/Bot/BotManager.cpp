#include "Bot/BotManager.hpp"

#include <algorithm>
#include <charconv>
#include <limits>

#include "Bot/ActionPacer.hpp"
#include "Bot/Automation/AutomationManager.hpp"
#include "Bot/Automation/CollectModule.hpp"
#include "Bot/Automation/SpreadModule.hpp"
#include "Bot/BotEvents.hpp"
#include "Bot/ProviderToken.hpp"
#include "Core/Json.hpp"
#include "Core/Logger.hpp"
#include "Core/SecurityIntegrity.hpp"
#include "Core/Storage.hpp"

namespace zephyr::bot {

namespace {

constexpr const char* kSubsystem = "bot.manager";

uint64_t nowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

} // namespace

BotManager::BotManager(core::EventBus* bus, core::Config* config, const game::ItemDatabase* items)
    : bus_(bus), config_(config), items_(items) {}

BotManager::~BotManager() {
    stopTicking();
    removeAll();
}

void BotManager::setSecureStorage(core::SecureStorage* storage) { secureStorage_ = storage; }

void BotManager::attach(Bot& bot) {
    bot.setEventBus(bus_);
    bot.setSecureStorage(secureStorage_);
    bot.setFeatures(features_);
    // Every bot sees the same fleet registry, and gets the native fleet-aware
    // automation modules. They are inert until the config enables them for this
    // bot, so attaching them all is free.
    bot.setFleet(fleet_);
    bot.addFleetModule(std::make_unique<CollectModule>());
    bot.addFleetModule(std::make_unique<SpreadModule>());
}

core::Result<uint32_t> BotManager::create(const BotConfig& config) {
    // Functional gate, independent of the UI: a process that failed the
    // integrity check cannot create bots, whether or not the license gate was
    // patched to hide itself. Same fact, enforced where the work happens.
    if (core::SecurityIntegrity::tampered()) {
        return Error(ErrorCode::PERMISSION_DENIED, "this build failed its integrity check")
            .with("reason", core::SecurityIntegrity::reason());
    }
    if (features_ != nullptr && !features_->has(core::Feature::SingleBot)) {
        return Error(ErrorCode::PERMISSION_DENIED, "this edition does not include bots")
            .with("feature", "single_bot");
    }

    // Two independent caps, and the stricter one wins. bots.max_bots is the
    // user's own guard rail; the license cap is what they paid for, and it must
    // not be raised by editing the config file. A license with max_bots 0 means
    // unlimited, which is what a payload from before the field existed means.
    const int64_t configCap = config_ != nullptr ? config_->getInt("bots.max_bots", 16) : 16;
    const int64_t licenseCap =
        license_ != nullptr && license_->isActive() ? static_cast<int64_t>(license_->maxBots()) : 0;
    const int64_t maxBots = licenseCap > 0
                                ? std::min(configCap > 0 ? configCap : licenseCap, licenseCap)
                                : (configCap > 0 ? configCap : std::numeric_limits<int64_t>::max());
    {
        std::lock_guard lock(mutex_);
        if (static_cast<int64_t>(bots_.size()) >= maxBots) {
            // Say which cap stopped them. "bot limit reached" against a paid
            // license is the worst possible answer, because the fix is to buy
            // more rather than to edit a number in a text file.
            const bool licenseLimited = licenseCap > 0 && maxBots == licenseCap;
            return Error(licenseLimited ? ErrorCode::LICENSE_BOT_LIMIT_EXCEEDED
                                        : ErrorCode::PROXY_LIMIT_EXCEEDED,
                         licenseLimited ? "this license covers " + std::to_string(licenseCap) +
                                              " bot(s); ask the seller for more"
                                        : "bot limit reached")
                .with("limit", std::to_string(maxBots))
                .with("config_limit", std::to_string(configCap))
                .with("license_limit",
                      licenseCap > 0 ? std::to_string(licenseCap) : "unlimited");
        }
        if (!config.name.empty()) {
            for (const auto& existing : bots_) {
                if (existing->name() == config.name) {
                    return Error(ErrorCode::BOT_EXISTS, "a bot with that name already exists")
                        .with("name", config.name);
                }
            }
        }
    }

    const uint32_t id = nextId_.fetch_add(1);
    BotConfig effective = config;
    if (effective.name.empty()) {
        effective.name = effective.username.empty() ? ("bot-" + std::to_string(id)) : effective.username;
    }
    // One device identity per bot, for the whole life of the bot. Generated here
    // rather than inside the login so a bot that never logs in still has one to
    // save, and so a second login of the same bot reuses it.
    ensureClientIdentity(effective);

    // A bot that names no proxy takes one from the pool (PRD2 F-23). An empty
    // pool is not a failure: it means no proxies are configured and the bot runs
    // direct, which is the normal case for a single-user install.
    //
    // Routing "none" is also not a failure: it says "do not hand out proxies",
    // and asking assign() under it is what used to make every direct bot
    // uncreatable when the pool happened to hold an entry (the assign refusal
    // "proxy mode is 'none'" was returned as the create error). Only an explicit
    // per-bot or single routing pulls from the pool.
    if (!effective.hasProxy() && !proxyPool_.empty() &&
        proxyPool_.routing() != ProxyMode::None) {
        const auto assigned = proxyPool_.assign(id, proxyPool_.mode());
        if (assigned.hasError()) {
            // Every proxy in the pool has failed repeatedly. Fail-closed
            // (F-24) means the bot does not silently go direct here.
            return assigned.error();
        }
        effective.proxyHost = assigned.value().host;
        effective.proxyPort = assigned.value().port;
        effective.proxyUser = assigned.value().user;
        if (secureStorage_ != nullptr && !assigned.value().credentialKey.empty()) {
            const auto password = secureStorage_->load(assigned.value().credentialKey);
            if (password.hasValue()) {
                effective.proxyPassword = password.value();
            } else {
                LUM_WARN(kSubsystem,
                         "bot %u was given %s but there is no stored password for it; it will "
                         "fail to authenticate",
                         id, assigned.value().describe().c_str());
            }
        }
        LUM_INFO(kSubsystem, "bot %u assigned proxy %s from the pool", id,
                 assigned.value().describe().c_str());
    }
    if (config_ != nullptr) {
        effective.autoReconnect = config_->getBool("bots.auto_reconnect", effective.autoReconnect);
        effective.tickRateMs = static_cast<uint32_t>(
            config_->getInt("bots.tick_rate_ms", static_cast<int64_t>(effective.tickRateMs)));
    }

    auto bot = std::make_shared<Bot>(id, effective, bus_, items_);
    attach(*bot);

    {
        std::lock_guard lock(mutex_);
        bots_.push_back(bot);
    }

    // Store the password in SecureStorage so the bot can retrieve it on start or
    // reconnect without needing the env var again. If the command provided it via
    // env var, it gets stored here; if it was loaded from disk, it stays there.
    if (secureStorage_ != nullptr && !effective.password.empty() &&
        !effective.credentialKey.empty()) {
        secureStorage_->store(effective.credentialKey, effective.password);
    }

    LUM_INFO(kSubsystem, "created bot %u '%s'", id, bot->name().c_str());
    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<core::StatusEvent>("bot.created", bot->name()));
    }
    return id;
}

core::Result<uint32_t> BotManager::createFromToken(std::string username, const std::string& ltoken,
                                                   BotConfig config) {
    if (username.empty()) {
        return core::Error(core::ErrorCode::BOT_CREDENTIALS_MISSING,
                           "a token login needs the Grow ID to name the bot and key its token");
    }
    if (ltoken.empty()) {
        return core::Error(core::ErrorCode::BOT_CREDENTIALS_MISSING, "the ltoken is empty");
    }
    if (secureStorage_ == nullptr) {
        return core::Error(core::ErrorCode::BOT_CREDENTIALS_MISSING,
                           "no secure storage is available to hold the token");
    }

    config.username = std::move(username);
    if (config.name.empty()) {
        config.name = config.username;
    }
    if (config.credentialKey.empty()) {
        config.credentialKey = "bot." + config.username;
    }
    config.ltokenKey = "ltoken.bot." + config.username;
    // Auto-normalize on save: a messy provider record is stored canonical so
    // the next load/connect never has to guess its shape. Only unambiguous
    // provider shapes are touched — a 4-part TOKEN|RID|MAC|WK is also a valid
    // bare-ltoken bundle and keeps the ltoken login path (see
    // looksLikeProviderToken).
    std::string storedToken = ltoken;
    if (looksLikeProviderToken(storedToken)) {
        BotCredentials creds;
        creds.ltoken = storedToken;
        std::string note;
        if (normalizeProviderToken(creds, &note)) {
            if (creds.ltoken != storedToken) {
                LUM_INFO(kSubsystem, "auto-normalized provider record to canonical (%s)",
                         note.c_str());
            }
            storedToken = creds.ltoken;
        }
    }
    const core::Status stored = secureStorage_->store(config.ltokenKey, storedToken);
    if (!stored.isOk()) {
        return stored.error();
    }
    // The password is deliberately left empty: this bot signs in with the token.
    config.password.clear();
    return create(config);
}

core::Status BotManager::loadProxyPool() {
    if (config_ == nullptr) {
        return Status::ok();
    }
    const core::Status status = proxyPool_.loadFromJson(config_->getValue("proxy.pool"));
    if (!status.isOk()) {
        return status;
    }
    const size_t size = proxyPool_.size();
    LUM_INFO(kSubsystem, "proxy pool: %zu entr%s (%s)", size, size == 1 ? "y" : "ies",
             toString(proxyPool_.mode()));
    return Status::ok();
}

core::Status BotManager::saveProxyPool() const {
    if (config_ == nullptr) {
        return Status::ok();
    }
    config_->set("proxy.pool", proxyPool_.toJson());
    return Status::ok();
}

core::Status BotManager::remove(uint32_t botId) {
    BotPtr removed;
    {
        std::lock_guard lock(mutex_);
        const auto it = std::find_if(bots_.begin(), bots_.end(),
                                     [botId](const BotPtr& bot) { return bot->id() == botId; });
        if (it == bots_.end()) {
            return Error(ErrorCode::BOT_NOT_FOUND, "no bot with that id").with("id", std::to_string(botId));
        }
        removed = *it;
        bots_.erase(it);
    }
    removed->stop(DisconnectReason::UserRequest);
    fleet_->erase(botId);
    LUM_INFO(kSubsystem, "removed bot %u", botId);
    return Status::ok();
}

core::Status BotManager::removeAll() {
    std::vector<BotPtr> bots;
    {
        std::lock_guard lock(mutex_);
        bots.swap(bots_);
    }
    for (const auto& bot : bots) {
        bot->stop(DisconnectReason::UserRequest);
        fleet_->erase(bot->id());
    }
    return Status::ok();
}

Bot* BotManager::find(uint32_t botId) const {
    std::lock_guard lock(mutex_);
    for (const auto& bot : bots_) {
        if (bot->id() == botId) {
            return bot.get();
        }
    }
    return nullptr;
}

Bot* BotManager::find(std::string_view name) const {
    std::lock_guard lock(mutex_);
    for (const auto& bot : bots_) {
        if (bot->name() == name) {
            return bot.get();
        }
    }
    return nullptr;
}

std::string BotManager::uniqueTokenBotName() const {
    // The default name for a token bot whose owner supplied none. The first is
    // "token_bot1", the next "token_bot2", and so on past every name already
    // in use — including names a user gave their own bots. Before the suffix a
    // second unnamed token bot also stole the first one's credential key
    // ("bot.token_bot"), which SecureStorage cannot distinguish.
    std::lock_guard lock(mutex_);
    for (uint32_t n = 1;; ++n) {
        const std::string candidate = "token_bot" + std::to_string(n);
        const bool taken = std::any_of(bots_.begin(), bots_.end(),
                                       [&candidate](const BotPtr& bot) {
                                           return bot->name() == candidate;
                                       });
        if (!taken) {
            return candidate;
        }
    }
}

std::vector<Bot*> BotManager::all() const {
    std::lock_guard lock(mutex_);
    std::vector<Bot*> out;
    out.reserve(bots_.size());
    for (const auto& bot : bots_) {
        out.push_back(bot.get());
    }
    return out;
}

size_t BotManager::count() const {
    std::lock_guard lock(mutex_);
    return bots_.size();
}

core::Status BotManager::start(uint32_t botId) {
    Bot* bot = find(botId);
    if (bot == nullptr) {
        return Error(ErrorCode::BOT_NOT_FOUND, "no bot with that id").with("id", std::to_string(botId));
    }
    // Failover (PRD2 §7.6): if the policy is "failover" and this bot's proxy is
    // known to be down, hand it a healthy entry before connecting. The default
    // policy is "stop", under which the bot keeps its proxy and the connect
    // fails closed -- there is no silent fallback to a direct connection either
    // way.
    failoverIfNeeded(*bot);
    return bot->start();
}

void BotManager::failoverIfNeeded(Bot& bot) {
    if (config_ == nullptr) {
        return;
    }
    if (config_->getString("proxy.failover", "stop") != "failover") {
        return;
    }
    const BotConfig config = bot.config();
    if (!config.hasProxy()) {
        return;
    }
    // Only act when the proxy this bot holds is actually down. A healthy proxy
    // is left alone: moving a bot off a working address invalidates the
    // server's session for that address for no reason.
    const auto current = proxyPool_.find(config.proxyHost, config.proxyPort);
    if (current.hasError() || !current.value().isDown()) {
        return;
    }

    // Draw a fresh assignment, but only if the pool has one that is not down.
    proxyPool_.release(bot.id());
    const auto replacement = proxyPool_.assign(bot.id(), proxyPool_.mode());
    if (replacement.hasError()) {
        // Nothing healthy to move to. Leave the bot on its dead proxy so the
        // connect fails closed and reports "proxy down" rather than going
        // direct.
        LUM_WARN(kSubsystem, "bot %u: no healthy proxy to fail over to", bot.id());
        return;
    }

    BotConfig updated = config;
    updated.proxyHost = replacement.value().host;
    updated.proxyPort = replacement.value().port;
    updated.proxyUser = replacement.value().user;
    updated.proxyPassword.clear();
    if (secureStorage_ != nullptr && !replacement.value().credentialKey.empty()) {
        const auto password = secureStorage_->load(replacement.value().credentialKey);
        if (password.hasValue()) {
            updated.proxyPassword = password.value();
        }
    }
    bot.updateConfig(std::move(updated));
    LUM_INFO(kSubsystem, "bot %u failed over from %s to %s", bot.id(),
             config.proxyHost.c_str(), replacement.value().describe().c_str());
}

core::Status BotManager::setProxy(uint32_t botId, std::string host, std::string portText,
                                  std::string user, std::string password) {
    Bot* bot = find(botId);
    if (bot == nullptr) {
        return Error(ErrorCode::BOT_NOT_FOUND, "no bot with that id").with("id", std::to_string(botId));
    }

    uint16_t port = 0;
    if (!host.empty()) {
        const char* first = portText.data();
        const char* last = first + portText.size();
        const std::from_chars_result parsed = std::from_chars(first, last, port);
        if (parsed.ec != std::errc() || parsed.ptr != last || port == 0) {
            return Error(ErrorCode::INVALID_ARGUMENT, "a proxy needs a host and a port (1-65535)")
                .with("host", host)
                .with("port", portText);
        }
    }

    BotConfig updated = bot->config();
    updated.proxyHost = std::move(host);
    // Going direct clears the whole spec, not just the host: a leftover port or
    // user would be re-applied the moment a host is typed back in, so the saved
    // "no proxy" state has to be actually empty.
    updated.proxyPort = updated.proxyHost.empty() ? 0 : port;
    updated.proxyUser = updated.proxyHost.empty() ? std::string() : std::move(user);
    updated.proxyPassword = updated.proxyHost.empty() ? std::string() : std::move(password);

    // Written before the bot is told, so a reconnect that follows cannot land on
    // credentials that were never stored. The key matches BotManager::save()'s,
    // which is what makes the change survive a restart.
    if (!updated.proxyHost.empty() && !updated.proxyPassword.empty() &&
        secureStorage_ != nullptr) {
        const std::string key =
            "proxy." + (updated.credentialKey.empty() ? updated.name : updated.credentialKey);
        const core::Status stored = secureStorage_->store(key, updated.proxyPassword);
        if (!stored.isOk()) {
            return stored;
        }
    }

    const bool wasOnline = isOnline(bot->state());
    // An explicit choice replaces a pool assignment. Leaving the assignment in
    // place would let failover hand this bot back the address the user just moved
    // it off.
    proxyPool_.release(botId);
    bot->updateConfig(std::move(updated));

    const core::Status saved = save();
    if (!saved.isOk()) {
        // The live bot is what the user is watching, so the change stands and the
        // failed write is reported rather than silently dropping the edit.
        LUM_WARN(kSubsystem, "bot %u: proxy applied but bots.json could not be written: %s", botId,
                 saved.error().toString().c_str());
    }

    if (!wasOnline) {
        return Status::ok();
    }
    LUM_INFO(kSubsystem, "bot %u: proxy changed, reconnecting so the session moves with it", botId);
    const core::Status reconnected = bot->reconnect();
    if (!reconnected.isOk()) {
        // The apply itself worked and is on disk; what failed is the session that
        // was supposed to move onto it. Reporting the bare reconnect error would
        // read as "the proxy was not applied", which is the opposite of the
        // truth, so the message states both facts.
        return Error(reconnected.error().code(),
                     "the proxy was changed and saved, but reconnecting failed: " +
                         reconnected.error().toString())
            .with("bot", std::to_string(botId));
    }
    return Status::ok();
}

core::Status BotManager::stop(uint32_t botId) {
    Bot* bot = find(botId);
    if (bot == nullptr) {
        return Error(ErrorCode::BOT_NOT_FOUND, "no bot with that id").with("id", std::to_string(botId));
    }
    return bot->stop();
}

core::Status BotManager::stopAll() {
    for (Bot* bot : all()) {
        static_cast<void>(bot->stop());
    }
    return Status::ok();
}

core::Status BotManager::preflightStartAll(bool includePaused) const {
    // A bot with no proxy leaves from this machine's address, and every account
    // that logs in from one IP in the same minute is the pattern the ban report
    // describes: on 2026-10-22 eight accounts were auto-banned from one address
    // with `proxy.pool.routing` "none", each within 0.4-2 s of spawning. One
    // message here costs nothing; starting them costs the accounts.
    //
    // The test is `hasProxy()` and not the routing mode, because the mode is a
    // setting and the socket is the fact: an existing bot keeps whatever proxy it
    // was created with, and nothing hands it a pool entry at start time.
    //
    // `includePaused` is the caller's own set. `startAll` skips a paused bot and
    // passes false; the UI's Start all starts every bot and passes true, because
    // a paused bot it starts anyway is a login the count must include.
    //
    // A bot already online, or one already in a world, is not about to spend a
    // login and never counts.
    size_t direct = 0;
    for (Bot* bot : all()) {
        if ((!includePaused && bot->config().startPaused) || bot->connection().connected() ||
            bot->state() == BotState::InWorld) {
            continue;
        }
        if (!bot->config().hasProxy()) {
            ++direct;
        }
    }
    if (direct > 1) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "refusing to start " + std::to_string(direct) +
                         " bots with no proxy: they would log in from this machine's IP at once. "
                         "Give each bot a proxy, or start one at a time")
            .with("bots", std::to_string(direct));
    }
    return Status::ok();
}

core::Status BotManager::startAll() {
    const core::Status preflight = preflightStartAll(false);
    if (!preflight.isOk()) {
        LUM_WARN(kSubsystem, "%s", std::string(preflight.error().message()).c_str());
        return preflight;
    }
    core::Status result = Status::ok();
    for (Bot* bot : all()) {
        // `start_paused` means "do not auto-start on launch". Starting it here
        // anyway logged the account in on every process launch — four debug
        // runs in an hour soft-limited the test account — while the only
        // thing the flag actually gated was the tick, so the bot read as
        // paused while it had already burned a login.
        if (bot->config().startPaused) {
            continue;
        }
        core::Status status = bot->start();
        if (!status.isOk()) {
            result = status;
        }
    }
    return result;
}

core::Status BotManager::reconnect(uint32_t botId) {
    Bot* bot = find(botId);
    if (bot == nullptr) {
        return Error(ErrorCode::BOT_NOT_FOUND, "no bot with that id").with("id", std::to_string(botId));
    }
    failoverIfNeeded(*bot);
    return bot->reconnect();
}

core::Status BotManager::warp(uint32_t botId, std::string_view worldName, bool remember) {
    Bot* bot = find(botId);
    if (bot == nullptr) {
        return Error(ErrorCode::BOT_NOT_FOUND, "no bot with that id").with("id", std::to_string(botId));
    }
    return bot->warp(worldName, remember);
}

core::Status BotManager::warpAll(std::string_view worldName) {
    core::Status firstFailure = Status::ok();
    size_t moved = 0;
    // all() is id-ordered and each bot is asked in turn rather than all at once.
    // The per-bot Warp clock does the actual spacing; this loop just refuses to
    // stack the requests.
    for (Bot* bot : all()) {
        if (bot == nullptr) {
            continue;
        }
        const core::Status status = bot->warp(worldName, true);
        if (status.isOk()) {
            ++moved;
        } else if (firstFailure.isOk()) {
            firstFailure = status;
        }
    }
    if (moved == 0 && !firstFailure.isOk()) {
        // Nothing moved and something failed: report the reason rather than a
        // bare success, which is what "warped 0 bots" would read as.
        return firstFailure;
    }
    return Status::ok();
}

void BotManager::startTicking() {
    bool expected = false;
    if (!ticking_.compare_exchange_strong(expected, true)) {
        return;
    }
    stopTicking_.store(false);
    const uint32_t interval = config_ != nullptr
                                  ? static_cast<uint32_t>(config_->getInt("bots.tick_rate_ms", 50))
                                  : 50;
    ticker_ = std::thread([this, interval] {
        while (!stopTicking_.load()) {
            tickOnce();
            std::this_thread::sleep_for(std::chrono::milliseconds(interval));
        }
    });
    LUM_INFO(kSubsystem, "bot tick loop started (%u ms)", interval);
}

void BotManager::stopTicking() {
    if (!ticking_.exchange(false)) {
        return;
    }
    stopTicking_.store(true);
    if (ticker_.joinable()) {
        ticker_.join();
    }
}

void BotManager::tickOnce() {
    const uint64_t now = nowMs();
    ticks_.fetch_add(1);
    for (Bot* bot : all()) {
        bot->tick(now);
        // A token bot is created under a placeholder ("token_bot", "token_bot2").
        // Once the server reports the account's real GrowID, the bot takes that
        // name: the table, logs and Lua all read the same name. Scoped to the
        // generated placeholder only -- a name the user typed is theirs. The
        // credential keys live in the persisted config (credential_key /
        // ltoken_key in bots.json), not under the name, so renaming orphans
        // nothing. Once-only by construction: after the rename the username
        // equals the GrowID and this never fires again.
        {
            const std::string real = bot->growId();
            const std::string placeholder = bot->config().username;
            if (!real.empty() && real != placeholder && bot->name() == placeholder &&
                placeholder.rfind("token_bot", 0) == 0 && find(real) == nullptr) {
                bot::BotConfig renamed = bot->config();
                renamed.username = real;
                renamed.name = real;
                bot->updateConfig(renamed);
                LUM_INFO(kSubsystem, "bot %u renamed '%s' -> '%s' (real account name)",
                         bot->id(), placeholder.c_str(), real.c_str());
                static_cast<void>(save());
            }
        }
        const BotState state = bot->state();
        if (isOnline(state) || state == BotState::Disconnected || state == BotState::Banned) {
            reconnectAttempts_.erase(bot->id());
            continue;
        }
        if (state != BotState::Error || !bot->config().autoReconnect || tasks_ == nullptr) {
            continue;
        }
        const BotSnapshot snapshot = bot->snapshot();
        const auto reason = snapshot.disconnectReason;
        const bool lostSession = reason == DisconnectReason::NetworkError ||
                                 reason == DisconnectReason::ServerClosed;
        if (!lostSession && !reconnectAttempts_.contains(bot->id())) continue;
        ReconnectAttempt& attempt = reconnectAttempts_[bot->id()];
        if (attempt.dueMs == 0) {
            const uint32_t seconds = std::clamp(bot->config().autoReconnectDelaySeconds, 5u, 300u);
            attempt.dueMs = now + static_cast<uint64_t>(seconds) * 1000u;
        }
        if (attempt.submitted || now < attempt.dueMs) continue;
        // Keep a shared owner while the task runs. A removed bot must not be
        // revived by a retry that was queued just before the removal.
        BotPtr retained;
        {
            const std::lock_guard lock(mutex_);
            for (const BotPtr& candidate : bots_) {
                if (candidate->id() == bot->id()) { retained = candidate; break; }
            }
        }
        if (retained == nullptr) continue;
        attempt.submitted = true;
        const core::Status queued = tasks_->submit([this, retained] {
            if (stopTicking_.load() || retained->state() != BotState::Error) return;
            {
                const std::lock_guard lock(mutex_);
                if (std::find(bots_.begin(), bots_.end(), retained) == bots_.end()) return;
            }
            const core::Status result = retained->reconnect();
            if (!result.isOk()) {
                LUM_WARN(kSubsystem, "automatic reconnect stopped for bot %u: %s",
                         retained->id(), result.error().toString().c_str());
            }
        });
        if (!queued.isOk()) {
            attempt.submitted = false;
            attempt.dueMs = now + 60000;
        }
    }
}

std::vector<BotSnapshot> BotManager::snapshots() const {
    std::vector<BotSnapshot> out;
    for (Bot* bot : all()) {
        out.push_back(bot->snapshot());
    }
    return out;
}

ManagerStats BotManager::stats() const {
    ManagerStats out;
    for (Bot* bot : all()) {
        ++out.total;
        if (bot->connection().connected()) {
            ++out.online;
        }
        if (bot->state() == BotState::InWorld) {
            ++out.inWorld;
        }
        if (bot->automation() != nullptr && !bot->automation()->idle()) {
            ++out.runningTasks;
        }
        out.bytesSentTotal += bot->connection().stats().bytesSent;
        out.loginsLastHour += bot->loginsLastHour();
    }
    out.ticks = ticks_.load();
    return out;
}


core::Status BotManager::save() const {
    // Existing bots.json entries: their token lives in SecureStorage, not in
    // the file, so normalize there on save — a messy record written before
    // auto-normalize existed is rewritten canonical on the next save.
    if (secureStorage_ != nullptr) {
        for (Bot* bot : all()) {
            const BotConfig& cfg = bot->config();
            if (cfg.ltokenKey.empty()) continue;
            const auto loaded = secureStorage_->load(cfg.ltokenKey);
            if (loaded.hasError() || !looksLikeProviderToken(loaded.value())) continue;
            BotCredentials creds;
            creds.ltoken = loaded.value();
            std::string note;
            if (normalizeProviderToken(creds, &note) && creds.ltoken != loaded.value()) {
                LUM_INFO(kSubsystem, "auto-normalized provider record to canonical (%s)",
                         note.c_str());
                static_cast<void>(secureStorage_->store(cfg.ltokenKey, creds.ltoken));
            }
        }
    }
    core::JsonArray entries;
    for (Bot* bot : all()) {
        const BotConfig& config = bot->config();
        core::JsonValue entry = core::JsonValue::object();
        entry.set("name", config.name);
        entry.set("username", config.username);
        entry.set("world", config.world);
        entry.set("script", config.scriptName);
        entry.set("server_override", config.serverOverride);
        entry.set("auto_reconnect", config.autoReconnect);
        entry.set("auto_reconnect_delay_seconds", config.autoReconnectDelaySeconds);
        entry.set("start_paused", config.startPaused);
        entry.set("auto_leave_on_mod", config.autoLeaveOnMod);
        entry.set("auto_disconnect_mod_threshold", config.autoDisconnectModThreshold);
        // Play the tutorial when the server puts a fresh session in one. A
        // setting, not a task: whether it is running is session state, the same
        // rule as the farm and the chat spammer.
        entry.set("auto_tutorial", config.autoTutorial);
        // The password is never written here: it lives in SecureStorage.
        entry.set("credential_key", config.credentialKey);
        // The SecureStorage key for a browser-obtained ltoken, not the token
        // itself. Empty when the bot uses the password handshake.
        entry.set("ltoken_key", config.ltokenKey);
        // The proxy host, port and user are not secret and are stored plainly so
        // a bot keeps its address across restarts. The password is not: it goes
        // to SecureStorage under its own key, the same way the bot's grow id
        // password does.
        entry.set("proxy_host", config.proxyHost);
        entry.set("proxy_port", static_cast<int64_t>(config.proxyPort));
        entry.set("proxy_user", config.proxyUser);
        // Pacing is per bot: a user who needs one bot slower must not have to
        // slow the rest of the fleet down.
        entry.set("pacing", ActionPacer::toJson(config.pacing));
        // Chat spammer content is per bot: the lines are the user's text, and a
        // global key would broadcast one bot's lines onto every other bot.
        // Whether it is running is not stored — opening the app must not start a
        // spam loop, the same reason `bots.auto_start` defaults to false.
        {
            core::JsonValue spam = core::JsonValue::object();
            spam.set("interval_ms", static_cast<int64_t>(config.chatSpam.intervalMs));
            spam.set("random_interval", config.chatSpam.randomInterval);
            core::JsonValue lines = core::JsonValue::array();
            for (const std::string& line : config.chatSpam.messages) {
                lines.push(line);
            }
            spam.set("messages", std::move(lines));
            entry.set("chat_spam", std::move(spam));
        }
        // Auto-collect radius in tiles, and the place-and-break cell mask.
        // Both are stored plainly: neither is a credential.
        entry.set("collect_range_tiles", static_cast<int64_t>(config.collectRangeTiles));
        // The AutoFarm switches. One object so the three travel together and a
        // fourth is additive; whether the farm is *running* is not stored, the
        // same rule as the chat spammer.
        {
            core::JsonValue farm = core::JsonValue::object();
            farm.set("auto_collect", config.autoFarm.autoCollect);
            farm.set("ignore_gems", config.autoFarm.ignoreGems);
            farm.set("ignore_essences", config.autoFarm.ignoreEssences);
            entry.set("auto_farm", std::move(farm));
        }
        // Auto-fishing: the bait to throw and the water tile to throw it at.
        // Whether the task is *running* is session state, the same rule as the
        // farm and the chat spammer.
        {
            core::JsonValue fish = core::JsonValue::object();
            fish.set("bait_item", static_cast<int64_t>(config.autoFish.baitItem));
            fish.set("tile_x", static_cast<int64_t>(config.autoFish.tileX));
            fish.set("tile_y", static_cast<int64_t>(config.autoFish.tileY));
            entry.set("auto_fish", std::move(fish));
        }
        // A 9-bit mask replaced the single-cell `place_break_x`/`place_break_y`
        // pair (and before that the one-number `place_break_up_tiles`). Both old
        // keys are still read on load so a bots.json written before this change
        // keeps its bot instead of resetting the selection.
        entry.set("place_break_mask", static_cast<int64_t>(config.placeBreakMask));
        // The block the place-and-break task puts on those cells, by item id.
        // Beside the mask because the two are one setting: a shape and what to
        // farm on it.
        entry.set("place_break_item", static_cast<int64_t>(config.placeBreakItem));
        entry.set("chat_owner", config.chatOwner);
        entry.set("pnb_punch_ms", static_cast<int64_t>(config.pnbPunchMs));
        entry.set("pnb_place_ms", static_cast<int64_t>(config.pnbPlaceMs));
        // Auto-buy world lock: one switch, one gem floor and two warp targets.
        // Plain values, not credentials. An empty vending world means the
        // preset refuses; an empty drop world means drop where it was bought.
        entry.set("auto_buy_wl", config.autoBuyWl);
        entry.set("auto_buy_wl_gems", static_cast<int64_t>(config.autoBuyWlGems));
        entry.set("auto_buy_wl_vending_world", config.autoBuyWlVendingWorld);
        entry.set("auto_buy_wl_drop", config.autoBuyWlDrop);
        // The auto-warp-loop world list. An array because the order is the
        // rotation order and the names are the user's own.
        {
            core::JsonValue worlds = core::JsonValue::array();
            for (const std::string& name : config.rotationWorlds) {
                worlds.push(name);
            }
            entry.set("rotation_worlds", std::move(worlds));
        }
        entry.set("rotation_home_world", config.rotationHomeWorld);
        entry.set("rotation_seed_storage_world", config.rotationSeedStorageWorld);
        entry.set("rotation_block_id", static_cast<int64_t>(config.rotationBlockId));
        entry.set("rotation_seed_id", static_cast<int64_t>(config.rotationSeedId));
        entry.set("rotation_farm_seconds", static_cast<int64_t>(config.rotationFarmSeconds));
        entry.set("rotation_home_seconds", static_cast<int64_t>(config.rotationHomeSeconds));
        entry.set("rotation_seed_drop_amount", static_cast<int64_t>(config.rotationSeedDropAmount));
        // Which frames the bot's own wire view keeps. One object so the five
        // gates travel together and a sixth is additive; a missing object means
        // every gate keeps its default.
        {
            core::JsonValue wire = core::JsonValue::object();
            wire.set("variant_list", config.packetLog.variantList);
            wire.set("generic_text", config.packetLog.genericText);
            wire.set("game_message", config.packetLog.gameMessage);
            wire.set("update_packet", config.packetLog.updatePacket);
            wire.set("track_packet", config.packetLog.trackPacket);
            entry.set("wire_log", std::move(wire));
        }
        entry.set("proxy_credential_key", config.proxyHost.empty()
                                             ? std::string()
                                             : ("proxy." + (config.credentialKey.empty()
                                                                ? config.name
                                                                : config.credentialKey)));
        // The device identity this bot presents to the web handshake. Plain
        // values, not a credential: the client owns them, and the server only
        // compares them. Written so the *same* bot looks like the same machine
        // at its next login instead of a new one every session.
        entry.set("client_rid", config.clientRid);
        entry.set("client_mac", config.clientMac);
        entry.set("client_wk", config.clientWk);
        entries.push_back(std::move(entry));
    }
    core::JsonValue root = core::JsonValue::object();
    root.set("bots", core::JsonValue::array(std::move(entries)));

    const core::Storage storage(core::Storage::defaultRoot());
    static_cast<void>(storage.ensureLayout());
    return storage.writeJson(storage.path("bots/bots.json"), root);
}

core::Status BotManager::load() {
    const core::Storage storage(core::Storage::defaultRoot());
    const std::string path = storage.path("bots/bots.json");
    if (!storage.exists(path)) {
        return Status::ok(); // nothing saved yet
    }
    Result<core::JsonValue> document = storage.readJson(path);
    if (document.hasError()) {
        return document.error();
    }
    const core::JsonValue& entries = document.value()["bots"];
    if (!entries.isArray()) {
        return Error(ErrorCode::CONFIG_LOAD_FAILED, "bot file has no 'bots' array").with("path", path);
    }

    bool identitiesMissing = false;
    for (const core::JsonValue& entry : entries.asArray()) {
        BotConfig config;
        config.name = entry.getString("name", "");
        config.username = entry.getString("username", "");
        config.world = entry.getString("world", "FARM");
        config.scriptName = entry.getString("script", "");
        config.serverOverride = entry.getString("server_override", "");
        config.credentialKey = entry.getString("credential_key", "");
        config.ltokenKey = entry.getString("ltoken_key", "");
        // A bots.json written before this existed has none of the three, and the
        // bot keeps the old behaviour (a fresh identity per login) until `create`
        // fills them; the identity generated there is saved by the migration pass
        // at the end of this loop.
        config.clientRid = entry.getString("client_rid", "");
        config.clientMac = entry.getString("client_mac", "");
        config.clientWk = entry.getString("client_wk", "");
        if (config.clientRid.empty() || config.clientMac.empty() || config.clientWk.empty()) {
            identitiesMissing = true;
        }
        config.proxyHost = entry.getString("proxy_host", "");
        config.proxyPort = static_cast<uint16_t>(entry.getInt("proxy_port", 0));
        config.proxyUser = entry.getString("proxy_user", "");
        config.autoReconnect = entry.getBool("auto_reconnect", true);
        config.autoReconnectDelaySeconds = static_cast<uint32_t>(std::clamp<int64_t>(
            entry.getInt("auto_reconnect_delay_seconds", 10), 5, 300));
        config.startPaused = entry.getBool("start_paused", false);
        config.autoLeaveOnMod = entry.getBool("auto_leave_on_mod", false);
        config.autoDisconnectModThreshold = static_cast<uint32_t>(std::clamp<int64_t>(
            entry.getInt("auto_disconnect_mod_threshold", 0), 0, 64));
        config.autoTutorial = entry.getBool("auto_tutorial", false);
        config.pacing = ActionPacer::settingsFromJson(entry["pacing"]);
        // The chat spammer. A missing object keeps the defaults, so an old
        // bots.json loads unchanged; the interval is clamped because a hand-edited
        // zero would otherwise mean "every tick".
        if (const core::JsonValue& spam = entry["chat_spam"]; spam.isObject()) {
            const int64_t interval =
                spam.getInt("interval_ms", static_cast<int64_t>(config.chatSpam.intervalMs));
            config.chatSpam.intervalMs = static_cast<uint32_t>(std::clamp<int64_t>(interval, 500, 60000));
            config.chatSpam.randomInterval = spam.getBool("random_interval", false);
            config.chatSpam.messages.clear();
            if (const core::JsonValue& lines = spam["messages"]; lines.isArray()) {
                for (const core::JsonValue& line : lines.asArray()) {
                    std::string text = line.asString();
                    // 200 is `Bot::say`'s own ceiling; a longer line would be
                    // refused at send time, so it is not worth keeping.
                    if (!text.empty() && text.size() <= 200) {
                        config.chatSpam.messages.push_back(std::move(text));
                    }
                }
            }
        }
        // Defaults (3 and 2) apply when the key is absent, so an old bots.json
        // loads unchanged. A string or null falls back too; the BotConfig clamp
        // is the backstop against an out-of-range hand-edit.
        config.collectRangeTiles = static_cast<int32_t>(entry.getInt("collect_range_tiles", 3));
        // The AutoFarm switches. A missing object keeps the defaults (collect
        // gems and essences, no auto-collect), so every bots.json written
        // before this existed loads unchanged.
        if (const core::JsonValue& farm = entry["auto_farm"]; farm.isObject()) {
            config.autoFarm.autoCollect = farm.getBool("auto_collect", false);
            config.autoFarm.ignoreGems = farm.getBool("ignore_gems", false);
            config.autoFarm.ignoreEssences = farm.getBool("ignore_essences", false);
        }
        // Auto-fishing. A missing object leaves the task unconfigured (-1 tile,
        // no bait), which is what makes the preset say what it needs instead of
        // fishing at a tile nobody chose.
        if (const core::JsonValue& fish = entry["auto_fish"]; fish.isObject()) {
            const int64_t bait = fish.getInt("bait_item", 0);
            config.autoFish.baitItem =
                (bait > 0 && bait <= 0xFFFF) ? static_cast<uint16_t>(bait) : 0;
            config.autoFish.tileX = static_cast<int32_t>(fish.getInt("tile_x", -1));
            config.autoFish.tileY = static_cast<int32_t>(fish.getInt("tile_y", -1));
        }
        // The auto-warp-loop world list. Missing means empty, which is not an
        // error: the preset then says how many worlds it needs instead of the bot
        // failing to load.
        config.rotationWorlds.clear();
        config.rotationHomeWorld = entry.getString("rotation_home_world", "");
        config.rotationSeedStorageWorld = entry.getString("rotation_seed_storage_world", "");
        config.rotationBlockId = static_cast<uint16_t>(std::clamp<int64_t>(
            entry.getInt("rotation_block_id", 0), 0, 65535));
        config.rotationSeedId = static_cast<uint16_t>(std::clamp<int64_t>(
            entry.getInt("rotation_seed_id", 0), 0, 65535));
        config.rotationFarmSeconds = static_cast<uint32_t>(std::clamp<int64_t>(
            entry.getInt("rotation_farm_seconds", 120), 30, 3600));
        config.rotationHomeSeconds = static_cast<uint32_t>(std::clamp<int64_t>(
            entry.getInt("rotation_home_seconds", 30), 10, 3600));
        config.rotationSeedDropAmount = static_cast<uint32_t>(std::clamp<int64_t>(
            entry.getInt("rotation_seed_drop_amount", 100), 1, 200));
        if (const core::JsonValue& worlds = entry["rotation_worlds"]; worlds.isArray()) {
            for (const core::JsonValue& name : worlds.asArray()) {
                const std::string text = name.asString();
                if (!text.empty()) {
                    config.rotationWorlds.push_back(text);
                }
            }
        }
        // The wire gates. A missing object leaves every default in place, so a
        // bots.json written before this existed loads unchanged.
        if (const core::JsonValue& wire = entry["wire_log"]; wire.isObject()) {
            config.packetLog.variantList = wire.getBool("variant_list", true);
            config.packetLog.genericText = wire.getBool("generic_text", true);
            config.packetLog.gameMessage = wire.getBool("game_message", true);
            config.packetLog.updatePacket = wire.getBool("update_packet", true);
            config.packetLog.trackPacket = wire.getBool("track_packet", true);
        }
        // The mask. Older files carry either a single cell (`place_break_x`/`_y`)
        // or the older still one-number `place_break_up_tiles` reach; both map to
        // one bit so an existing bot lands on a sensible selection rather than an
        // empty grid. A new file's key wins when present.
        if (entry.contains("place_break_mask")) {
            config.placeBreakMask =
                static_cast<uint16_t>(entry.getInt("place_break_mask", 0) & BotConfig::kPlaceBreakMaskBits);
        } else if (entry.contains("place_break_x") || entry.contains("place_break_y")) {
            const int32_t x = std::clamp(static_cast<int32_t>(entry.getInt("place_break_x", 1)), 0, 2);
            const int32_t y = std::clamp(static_cast<int32_t>(entry.getInt("place_break_y", 1)), 0, 2);
            config.placeBreakMask = static_cast<uint16_t>(1u << (y * 3 + x));
        } else {
            const int32_t oldReach = std::clamp(static_cast<int32_t>(entry.getInt("place_break_up_tiles", 1)), 0, 2);
            config.placeBreakMask = static_cast<uint16_t>(1u << ((2 - oldReach) * 3 + 1));
        }
        // The block id. Zero when the file predates it or the user has not
        // chosen one, and the task refuses that rather than guessing an id.
        config.placeBreakItem = static_cast<uint16_t>(
            std::clamp<int64_t>(entry.getInt("place_break_item", 0), 0, 0xFFFF));
        config.chatOwner = entry.getString("chat_owner", "");
        config.pnbPunchMs = static_cast<uint32_t>(
            std::clamp<int64_t>(entry.getInt("pnb_punch_ms", 110), 10, 60000));
        config.pnbPlaceMs = static_cast<uint32_t>(
            std::clamp<int64_t>(entry.getInt("pnb_place_ms", 110), 10, 60000));
        // Auto-buy world lock. A missing key keeps the defaults (off, 2000
        // gems, no worlds), so every bots.json written before this existed
        // loads unchanged and the preset refuses for lack of a vending world.
        config.autoBuyWl = entry.getBool("auto_buy_wl", false);
        config.autoBuyWlGems = static_cast<uint64_t>(
            std::max<int64_t>(0, entry.getInt("auto_buy_wl_gems", 2000)));
        config.autoBuyWlVendingWorld = entry.getString("auto_buy_wl_vending_world", "");
        config.autoBuyWlDrop = entry.getString("auto_buy_wl_drop", "");

        // The proxy password lives in SecureStorage under its own key, so it is
        // never in bots.json. A missing entry is not an error: a bot with a proxy
        // that needs no password, or one whose store was cleared, still loads and
        // simply fails authentication at connect time with a message saying so.
        const std::string proxyKey = entry.getString("proxy_credential_key", "");
        if (!proxyKey.empty() && secureStorage_ != nullptr) {
            Result<std::string> proxyPassword = secureStorage_->load(proxyKey);
            if (!proxyPassword.hasError()) {
                config.proxyPassword = proxyPassword.value();
            } else {
                LUM_WARN(kSubsystem,
                         "bot '%s' has a proxy but no stored proxy password; it will fail to "
                         "authenticate until one is entered",
                         config.name.c_str());
            }
        }

        Result<uint32_t> created = create(config);
        if (created.hasError()) {
            LUM_WARN(kSubsystem, "skipping stored bot '%s': %s", config.name.c_str(),
                     created.error().toString().c_str());
        }
    }
    if (identitiesMissing) {
        // `create` generated the missing identities; write them once so the next
        // launch reuses them instead of minting a new set per start. A failure is
        // not fatal: the bots still run, they just keep the old behaviour.
        const core::Status saved = save();
        if (!saved.isOk()) {
            LUM_WARN(kSubsystem, "generated client identities could not be saved: %s",
                     saved.error().toString().c_str());
        }
    }
    return Status::ok();
}

} // namespace zephyr::bot
