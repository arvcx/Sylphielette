#include "Bot/BotManager.hpp"

#include <algorithm>
#include <limits>

#include "Bot/ActionPacer.hpp"
#include "Bot/Automation/AutomationManager.hpp"
#include "Bot/Automation/CollectModule.hpp"
#include "Bot/Automation/SpreadModule.hpp"
#include "Bot/BotEvents.hpp"
#include "Core/Json.hpp"
#include "Core/Logger.hpp"
#include "Core/SecurityIntegrity.hpp"
#include "Core/Storage.hpp"

namespace sylphie::bot {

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
    const core::Status stored = secureStorage_->store(config.ltokenKey, ltoken);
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

core::Status BotManager::startAll() {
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
    }
    out.ticks = ticks_.load();
    return out;
}

core::JsonValue BotManager::toJson() const {
    core::JsonArray entries;
    for (Bot* bot : all()) {
        entries.push_back(bot->toJson());
    }
    core::JsonValue root = core::JsonValue::object();
    root.set("bots", core::JsonValue::array(std::move(entries)));
    const ManagerStats snapshot = stats();
    root.set("total", static_cast<int64_t>(snapshot.total));
    root.set("online", static_cast<int64_t>(snapshot.online));
    return root;
}

core::Status BotManager::save() const {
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
        entry.set("start_paused", config.startPaused);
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
        entry.set("proxy_credential_key", config.proxyHost.empty()
                                             ? std::string()
                                             : ("proxy." + (config.credentialKey.empty()
                                                                ? config.name
                                                                : config.credentialKey)));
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

    for (const core::JsonValue& entry : entries.asArray()) {
        BotConfig config;
        config.name = entry.getString("name", "");
        config.username = entry.getString("username", "");
        config.world = entry.getString("world", "FARM");
        config.scriptName = entry.getString("script", "");
        config.serverOverride = entry.getString("server_override", "");
        config.credentialKey = entry.getString("credential_key", "");
        config.ltokenKey = entry.getString("ltoken_key", "");
        config.proxyHost = entry.getString("proxy_host", "");
        config.proxyPort = static_cast<uint16_t>(entry.getInt("proxy_port", 0));
        config.proxyUser = entry.getString("proxy_user", "");
        config.autoReconnect = entry.getBool("auto_reconnect", true);
        config.startPaused = entry.getBool("start_paused", false);
        config.pacing = ActionPacer::settingsFromJson(entry["pacing"]);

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
    return Status::ok();
}

} // namespace sylphie::bot
