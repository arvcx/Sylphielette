#include "Core/Config.hpp"

#include "Core/Logger.hpp"
#include "Core/Storage.hpp"
#include "Core/Version.hpp"

namespace sylphie::core {

namespace {

constexpr const char* kSubsystem = "core.config";

JsonValue makeGeneral() {
    JsonValue general = JsonValue::object();
    general.set("language", "en");
    general.set("start_minimized", false);
    general.set("minimize_to_tray", false);
    general.set("confirm_on_exit", true);
    general.set("theme", "dark");
    general.set("first_run", true);
    return general;
}

JsonValue makeAppearance() {
    JsonValue appearance = JsonValue::object();
    appearance.set("ui_scale", 1.0);
    appearance.set("accent", "#D4D4DA");
    appearance.set("font_scale", 1.0);
    // The theme's own metrics are the baseline; these are multipliers on top of
    // them, so 1.0 means "exactly as designed" rather than "ImGui defaults".
    appearance.set("rounding", 8.0);
    // Compact on by default. A table-driven tool shows far more per screen
    // this way, and the theme's own metrics already guarantee legibility.
    appearance.set("compact_rows", true);
    return appearance;
}

/// Points the renderer at the game's own files.
///
/// `game_asset_root` is empty by default, which means "detect it". The client
/// puts `cache/items.dat` and `cache/game/*.rttex` in its install directory.
/// `items.dat` is still never bundled or downloaded -- the running client's own
/// copy is the only honest source for it. The common tile atlases are compiled
/// into the executable (see vs/SylphieAtlases.rc), so a machine with no install
/// and no network still draws real sprites; nothing is fetched at run time.
JsonValue makeAssets() {
    JsonValue assets = JsonValue::object();
    assets.set("game_asset_root", "");
    assets.set("auto_detect", true);
    assets.set("atlas_load_budget", 2);
    // Must match UIManager's fallback (512). A small cap evicts and re-uploads
    // atlases mid-frame, which is what made the world canvas blink: the cache is
    // keyed per composite sprite, not per file, so a single tile can hold several
    // entries and 24 thrashed on any real world.
    assets.set("atlas_cache_size", 512);
    return assets;
}

JsonValue makeNetwork() {
    JsonValue network = JsonValue::object();
    // No host or port: the address comes from the server_data handshake, and a
    // value offered here would be a guess that quietly sends a bot to the wrong
    // machine.
    network.set("http_port", 80);
    network.set("connect_timeout_ms", 10000);
    network.set("read_timeout_ms", 15000);
    network.set("keepalive_ms", 4000);
    network.set("socks5_host", "");
    network.set("socks5_port", 1080);
    network.set("socks5_user", "");
    network.set("enable_tcp_nodelay", true);
    return network;
}

JsonValue makeProxy() {
    JsonValue proxy = JsonValue::object();
    // SOCKS5 outbound pool (PRD2 §7.6). The pool itself lives under proxy.pool;
    // these keys configure the health check that keeps its status fresh. The local
    // MITM listeners that used to be configured here are gone: every bot's traffic
    // goes through its own SOCKS5 proxy.
    proxy.set("health_check_enabled", true);
    proxy.set("health_interval_seconds", 15);
    proxy.set("health_max_concurrent", 8);
    // Failover policy: "stop" (default) leaves a bot whose proxy went down
    // stopped with a "proxy down" status; "failover" moves it to a healthy pool
    // entry. There is never a silent fallback to a direct connection.
    proxy.set("failover", "stop");
    return proxy;
}

JsonValue makeBots() {
    JsonValue bots = JsonValue::object();
    bots.set("tick_rate_ms", 50);
    bots.set("max_bots", 16);
    bots.set("auto_reconnect", true);
    // Saved bots are restored on launch and left stopped. Every launch is a
    // login, and the dashboard counts logins per account rather than per
    // intention — this is what got the test account soft-limited. Set it to true
    // for the old "connect everything as soon as the app opens" behaviour.
    bots.set("auto_start", false);
    bots.set("reconnect_delay_ms", 5000);
    bots.set("reconnect_max_delay_ms", 60000);
    bots.set("default_world", "FARM");
    bots.set("remember_credentials", true);
    bots.set("pathfinding_max_nodes", 20000);
    return bots;
}

JsonValue makeScripts() {
    JsonValue scripts = JsonValue::object();
    scripts.set("autorun", false);
    scripts.set("instruction_budget", 2000000);
    scripts.set("allow_file_io", true);
    scripts.set("allow_http", true);
    scripts.set("allow_console", true);
    scripts.set("script_root", "scripts");
    return scripts;
}

JsonValue makeLogging() {
    JsonValue logging = JsonValue::object();
    logging.set("level", "info");
    logging.set("file_logging", true);
    logging.set("file_name", "sylphie.log");
    logging.set("max_file_bytes", 4194304);
    logging.set("max_files", 5);
    logging.set("console_sink", true);
    logging.set("ui_sink", true);
    // The Console page's ring buffer. 4096 was small enough that a long session
    // lost the log leading up to a disconnect; 5000 is the default and the page
    // floors it at 100 so a hand-edited config cannot turn the ring off.
    logging.set("ui_capacity", 5000);
    return logging;
}

JsonValue makeDiscord() {
    // Presence is always on and its identity is compiled in
    // (Core/DiscordConstants.hpp), so nothing here can turn it off or point it
    // at another application. Only the party display is user-tunable.
    JsonValue discord = JsonValue::object();
    discord.set("show_party", true);
    return discord;
}

JsonValue makeStorage() {
    JsonValue storage = JsonValue::object();
    storage.set("root", "");
    storage.set("keep_days", 14);
    return storage;
}

JsonValue makeAdvanced() {
    JsonValue advanced = JsonValue::object();
    advanced.set("verbose_protocol", false);
    advanced.set("packet_capture_raw", true);
    advanced.set("thread_count", 0);
    advanced.set("assert_on_error", false);
    return advanced;
}

JsonValue makeUpdates() {
    JsonValue updates = JsonValue::object();
    // Empty manifest disables the checker; the app never contacts a server on
    // its own unless the user fills this in or turns the startup check on.
    updates.set("manifest_url", "");
    updates.set("check_on_startup", false);
    updates.set("minimum_interval_hours", 6);
    return updates;
}

JsonValue makeLicense() {
    JsonValue license = JsonValue::object();
    // Only the server URL is configuration. The license itself is a signed
    // envelope in SecureStorage, never a config key, so there is no plaintext
    // license field here to leak into a synced config file.
    license.set("activation_url", "");
    return license;
}

/// Deep equality for the diff below. JsonValue has no operator==; the
/// alternative (comparing dumps) would also work but re-encodes both subtrees.
bool jsonValueEqual(const JsonValue& a, const JsonValue& b) {
    using Type = JsonValue::Type;
    if (a.type() != b.type()) {
        return false;
    }
    switch (a.type()) {
    case Type::Null:
        return true;
    case Type::Bool:
        return a.asBool() == b.asBool();
    case Type::Int:
    case Type::Double:
        return a.asDouble() == b.asDouble();
    case Type::String:
        return a.asString() == b.asString();
    case Type::Array: {
        const auto& left = a.asArray();
        const auto& right = b.asArray();
        if (left.size() != right.size()) {
            return false;
        }
        for (std::size_t i = 0; i < left.size(); ++i) {
            if (!jsonValueEqual(left[i], right[i])) {
                return false;
            }
        }
        return true;
    }
    case Type::Object: {
        const auto& left = a.asObject();
        const auto& right = b.asObject();
        if (left.size() != right.size()) {
            return false;
        }
        for (const auto& [key, value] : left) {
            const auto it = right.find(key);
            if (it == right.end() || !jsonValueEqual(value, it->second)) {
                return false;
            }
        }
        return true;
    }
    }
    return false;
}

/// The curated copy written to disk: everything that differs from the compiled
/// defaults, plus the leaves the loaded file named (pinned), plus any key the
/// defaults do not know at all (a section a newer or older build wrote stays
/// intact rather than being silently dropped). Returns Null when a subtree is
/// identical to the defaults and nothing inside it is pinned.
JsonValue diffConfig(const JsonValue& node, const JsonValue& base,
                     const std::set<std::string>& pinned, const std::string& path) {
    if (!node.isObject() || !base.isObject()) {
        return jsonValueEqual(node, base) ? JsonValue() : node;
    }
    JsonValue out = JsonValue::object();
    for (const auto& [key, value] : node.asObject()) {
        const std::string childPath = path.empty() ? key : path + "." + key;
        if (!base.contains(key)) {
            out.set(key, value);
            continue;
        }
        JsonValue sub = diffConfig(value, base[key], pinned, childPath);
        if (!sub.isNull()) {
            out.set(key, std::move(sub));
        } else if (pinned.contains(childPath)) {
            out.set(key, value);
        }
    }
    // An unchanged object contributes nothing; returning it would print
    // `"discord": {}` for every untouched section.
    return out.asObject().empty() ? JsonValue() : out;
}

/// Records every leaf path of a parsed document, so a line the user left at
/// its default value is still written back on the next save.
void collectLeafPaths(const JsonValue& node, const std::string& path,
                      std::set<std::string>& out) {
    if (node.isObject()) {
        for (const auto& [key, value] : node.asObject()) {
            collectLeafPaths(value, path.empty() ? key : path + "." + key, out);
        }
        return;
    }
    out.insert(path);
}

} // namespace

const char* toString(ConfigCategory category) noexcept {
    switch (category) {
    case ConfigCategory::General: return "general";
    case ConfigCategory::Appearance: return "appearance";
    case ConfigCategory::Network: return "network";
    case ConfigCategory::Proxy: return "proxy";
    case ConfigCategory::Bots: return "bots";
    case ConfigCategory::Scripts: return "scripts";
    case ConfigCategory::Logging: return "logging";
    case ConfigCategory::Storage: return "storage";
    case ConfigCategory::Advanced: return "advanced";
    case ConfigCategory::License: return "license";
    case ConfigCategory::Updates: return "updates";
    case ConfigCategory::Assets: return "assets";
    case ConfigCategory::Count: break;
    }
    return "general";
}

const char* Config::sectionName(ConfigCategory category) noexcept {
    return toString(category);
}

Config::Config() {
    applyDefaultsLocked();
    defaults_ = root_;
}

void Config::applyDefaultsLocked() {
    root_ = JsonValue::object();
    root_.set("version", SYLPHIE_VERSION_STRING);
    root_.set("general", makeGeneral());
    root_.set("appearance", makeAppearance());
    root_.set("network", makeNetwork());
    root_.set("proxy", makeProxy());
    root_.set("bots", makeBots());
    root_.set("scripts", makeScripts());
    root_.set("logging", makeLogging());
    root_.set("storage", makeStorage());
    root_.set("discord", makeDiscord());
    root_.set("advanced", makeAdvanced());
    root_.set("license", makeLicense());
    root_.set("updates", makeUpdates());
    root_.set("assets", makeAssets());

    // Unknown sections from future versions are preserved rather than dropped.
    for (size_t i = 0; i < static_cast<size_t>(ConfigCategory::Count); ++i) {
        const auto category = static_cast<ConfigCategory>(i);
        if (!root_.contains(sectionName(category))) {
            root_.set(sectionName(category), JsonValue::object());
        }
    }
}

void Config::resetToDefaults() {
    {
        std::lock_guard lock(mutex_);
        applyDefaultsLocked();
        dirty_ = true;
    }
    notify("reset", JsonValue(true));
}

Status Config::loadFromString(std::string_view json) {
    Result<JsonValue> parsed = JsonValue::parse(json);
    if (parsed.hasError()) {
        return parsed.error();
    }
    if (!parsed.value().isObject()) {
        return Error(ErrorCode::CONFIG_LOAD_FAILED, "configuration root must be a JSON object");
    }

    {
        std::lock_guard lock(mutex_);
        // The pins come from the file as written, before the merge over
        // defaults, so lines the user deliberately left at default values stay
        // in the file across saves.
        pinnedPaths_.clear();
        collectLeafPaths(parsed.value(), "", pinnedPaths_);
        JsonValue defaults = root_;
        // Merge file over defaults so partial files stay valid.
        for (const auto& [key, value] : parsed.value().asObject()) {
            if (value.isObject() && defaults[key].isObject()) {
                JsonValue merged = defaults[key];
                for (const auto& [memberKey, memberValue] : value.asObject()) {
                    merged.set(memberKey, memberValue);
                }
                defaults.set(key, std::move(merged));
            } else {
                defaults.set(key, value);
            }
        }
        root_ = std::move(defaults);
        for (const auto& [key, value] : overrides_) {
            setLocked(key, value);
        }
    }
    return Status::ok();
}

void Config::setLocked(std::string_view key, const JsonValue& value) {
    // Dotted keys address nested sections, e.g. "network.socks5_host".
    const size_t dot = key.find('.');
    if (dot == std::string_view::npos) {
        root_.set(std::string(key), value);
        return;
    }
    const std::string section(key.substr(0, dot));
    if (!root_[section].isObject()) {
        root_.set(section, JsonValue::object());
    }
    root_[section].set(std::string(key.substr(dot + 1)), value);
}

Status Config::load(const std::string& path) {
    std::string text;
    Storage storage(Storage::defaultRoot());
    if (!storage.exists(path)) {
        LUM_INFO(kSubsystem, "configuration file not found, using defaults: %s", path.c_str());
        return Status::ok();
    }
    Status read = storage.readFile(path, text);
    if (!read.isOk()) {
        return read.error();
    }
    Status status = loadFromString(text);
    if (!status.isOk()) {
        LUM_ERROR(kSubsystem, "failed to load configuration: %s", status.error().toString().c_str());
    }
    return status;
}

Status Config::save(const std::string& path) const {
    Storage storage(Storage::defaultRoot());
    Status status = storage.writeFileAtomic(path, serialize());
    if (!status.isOk()) {
        return status;
    }
    std::lock_guard lock(mutex_);
    dirty_ = false;
    return Status::ok();
}

std::string Config::serialize() const {
    std::lock_guard lock(mutex_);
    // Diff against the compiled schema: the file only ever holds what differs
    // from the defaults plus the lines the user's own file named. Hardcoded
    // values (version, presence identity, protocol constants) never appear.
    return diffConfig(root_, defaults_, pinnedPaths_, "").dump(2) + "\n";
}

std::string freshInstallConfigText() {
    // Written beside the executable on a machine that has never run Sylphie
    // (AppContext::configPath). Everything is at its default value on purpose:
    // the knobs exist to be found and edited, and `Config::serialize` keeps
    // them (pinned) instead of emptying the file on the first save. Anything
    // not listed here -- Discord presence (compiled in via
    // Core/DiscordConstants.hpp), the version, protocol identity, internal
    // limits -- stays hardcoded and is deliberately absent.
    return R"JSON(// Sylphie configuration.
//
// Only the knobs you are likely to change are listed. Every other value
// (Discord presence, the version, protocol constants, internal limits) is a
// compiled-in default and is deliberately not written here. Deleting a line
// means "use the default".
{
  "general": {
    "language": "en",
    "theme": "dark"
  },
  "appearance": {
    "accent": "#D4D4DA",
    "ui_scale": 1.0
  },
  "bots": {
    "tick_rate_ms": 50,
    "max_bots": 16,
    "auto_start": false,
    "reconnect_delay_ms": 5000,
    "reconnect_max_delay_ms": 60000,
    "default_world": "FARM",
    "pathfinding_max_nodes": 20000
  },
  "proxy": {
    "health_interval_seconds": 15,
    "failover": "stop"
  },
  "network": {
    "connect_timeout_ms": 10000,
    "read_timeout_ms": 15000
  },
  "assets": {
    "game_asset_root": "",
    "auto_detect": true
  },
  "logging": {
    "level": "info"
  }
}
)JSON";
}

Status Config::applyOverrides(const std::vector<std::pair<std::string, std::string>>& overrides) {
    {
        std::lock_guard lock(mutex_);
        overrides_.assign(overrides.begin(), overrides.end());
        for (const auto& [key, value] : overrides_) {
            // Command line values are strings; infer the intended type from the
            // currently stored default so `--network.login_port 1702` works.
            JsonValue typed(value);
            const JsonValue& existing = getValueLocked(key);
            if (existing.isBool()) {
                typed = JsonValue(value == "1" || value == "true" || value == "yes" || value == "on");
            } else if (existing.isNumber()) {
                try {
                    if (existing.asDouble() != static_cast<double>(static_cast<int64_t>(existing.asDouble()))) {
                        typed = JsonValue(std::stod(value));
                    } else {
                        typed = JsonValue(static_cast<int64_t>(std::stoll(value)));
                    }
                } catch (const std::exception&) {
                    typed = JsonValue(value);
                }
            }
            setLocked(key, typed);
        }
    }
    return Status::ok();
}

const JsonValue& Config::getValueLocked(std::string_view key) const {
    const size_t dot = key.find('.');
    if (dot == std::string_view::npos) {
        return root_[key];
    }
    return root_[key.substr(0, dot)][key.substr(dot + 1)];
}

JsonValue Config::getValue(std::string_view key) const {
    std::lock_guard lock(mutex_);
    return getValueLocked(key);
}

bool Config::getBool(std::string_view key, bool fallback) const {
    std::lock_guard lock(mutex_);
    return getValueLocked(key).asBool(fallback);
}

int64_t Config::getInt(std::string_view key, int64_t fallback) const {
    std::lock_guard lock(mutex_);
    return getValueLocked(key).asInt(fallback);
}

double Config::getDouble(std::string_view key, double fallback) const {
    std::lock_guard lock(mutex_);
    return getValueLocked(key).asDouble(fallback);
}

std::string Config::getString(std::string_view key, std::string fallback) const {
    std::lock_guard lock(mutex_);
    return getValueLocked(key).asString(std::move(fallback));
}

void Config::set(std::string_view key, const JsonValue& value) {
    {
        std::lock_guard lock(mutex_);
        setLocked(key, value);
        dirty_ = true;
    }
    notify(key, value);
}

void Config::setBool(std::string_view key, bool value) { set(key, JsonValue(value)); }
void Config::setInt(std::string_view key, int64_t value) { set(key, JsonValue(value)); }
void Config::setDouble(std::string_view key, double value) { set(key, JsonValue(value)); }
void Config::setString(std::string_view key, std::string value) { set(key, JsonValue(std::move(value))); }

void Config::remove(std::string_view key) {
    {
        std::lock_guard lock(mutex_);
        const size_t dot = key.find('.');
        if (dot == std::string_view::npos) {
            root_.erase(key);
        } else {
            root_[key.substr(0, dot)].erase(key.substr(dot + 1));
        }
        dirty_ = true;
    }
    notify(key, JsonValue());
}

JsonValue Config::section(ConfigCategory category) const {
    std::lock_guard lock(mutex_);
    return root_[sectionName(category)];
}

void Config::setSection(ConfigCategory category, const JsonValue& value) {
    set(sectionName(category), value);
}

std::vector<std::string> Config::keys() const {
    std::lock_guard lock(mutex_);
    std::vector<std::string> out;
    for (const auto& [key, section] : root_.asObject()) {
        if (!section.isObject()) {
            out.push_back(key);
            continue;
        }
        for (const auto& [memberKey, value] : section.asObject()) {
            out.push_back(key + "." + memberKey);
        }
    }
    return out;
}

void Config::setListener(Listener listener) {
    std::lock_guard lock(mutex_);
    listener_ = std::move(listener);
}

void Config::notify(std::string_view key, const JsonValue& value) {
    Listener listener;
    {
        std::lock_guard lock(mutex_);
        listener = listener_;
    }
    if (listener) {
        listener(key, value);
    }
}

bool Config::dirty() const {
    std::lock_guard lock(mutex_);
    return dirty_;
}

void Config::markClean() {
    std::lock_guard lock(mutex_);
    dirty_ = false;
}

} // namespace sylphie::core
