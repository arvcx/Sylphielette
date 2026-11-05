#include "Core/AppContext.hpp"

#include <filesystem>
#include <system_error>

#include "Bot/BotManager.hpp"
#include "Bot/ProxyHealth.hpp"
#include "Core/LicenseEndpoint.hpp"
#include "Core/Logger.hpp"
#include "Network/LicenseService.hpp"
#include "Scripting/LuaManager.hpp"

namespace zephyr::core {

namespace {
constexpr const char* kSubsystem = "core.app";
} // namespace

AppContext::AppContext(std::string root)
    : storage(std::move(root)), tasks(0), secrets(storage.path("config/secrets.json")) {}


void AppContext::setStorageRoot(std::string root) {
    storage.setRoot(std::move(root));
    secrets.setPath(storage.path("config/secrets.json"));
}

std::string AppContext::configPath() const {
    // A `config.json` beside the executable is this layout's user-facing config
    // (the `zephyrlette` folder: exe + items.dat + scripts/ + config.json). When
    // it is there it wins, and it is also the file the app writes back to, so an
    // edit in it cannot be shadowed by a stale copy in the profile above.
    const std::string exeDir = Storage::executableDirectory();
    if (!exeDir.empty()) {
        std::error_code error;
        const std::filesystem::path beside = std::filesystem::path(exeDir) / "config.json";
        if (std::filesystem::is_regular_file(beside, error)) {
            return beside.string();
        }
        error.clear();
        const std::filesystem::path profile =
            std::filesystem::path(storage.path("config/zephyr.json"));
        if (!std::filesystem::is_regular_file(profile, error)) {
            // Fresh machine: nothing is configured anywhere yet, so the first
            // launch writes the curated template beside the exe and the folder
            // stays self-contained from the start (a clean VPS ships exe +
            // items.dat + scripts/ + config.json, no AppData spelunking). An
            // existing profile keeps winning as it always has, and an exe
            // directory that is not writable falls back to the profile path
            // with the same defaults in memory.
            if (storage.writeFileAtomic(beside.string(), freshInstallConfigText()).isOk()) {
                return beside.string();
            }
        }
    }
    return storage.path("config/zephyr.json");
}

std::string AppContext::logPath() const {
    return storage.path("logs/" + config.getString("logging.file_name", "zephyr.log"));
}

void AppContext::createManagers() {
    bots = std::make_shared<bot::BotManager>(&events, &config, &items);
    bots->setFeatures(&features);
    bots->setLicense(&license);
    bots->setSecureStorage(&secrets);
    bots->setTaskManager(&tasks);
    // Before any bot is created: a bot that names no proxy draws one from the
    // pool at construction time, so an empty pool would mean twenty bots all
    // went direct (PRD2 F-23).
    static_cast<void>(bots->loadProxyPool());

    // Periodic proxy health check (PRD2 §7.6). Off unless the pool has something
    // to check; the interval is floored at 5 s inside the setter.
    proxyHealth = std::make_unique<bot::ProxyHealth>();
    proxyHealth->setIntervalSeconds(static_cast<uint32_t>(
        config.getInt("proxy.health_interval_seconds", 15)));
    proxyHealth->setMaxConcurrent(
        static_cast<uint32_t>(config.getInt("proxy.health_max_concurrent", 8)));
    proxyHealth->setEnabled(config.getBool("proxy.health_check_enabled", true));
    scripts = std::make_unique<scripting::LuaManager>(&events, &config, &tasks, &http, bots.get(),
                                                 &storage);
    scripts->setItemDatabase(&items);
    scripts->attachToBus();
}

Status AppContext::saveAll() const {
    Status result = config.save(configPath());
    if (bots != nullptr) {
        const Status botsStatus = bots->save();
        if (!botsStatus.isOk() && result.isOk()) {
            result = botsStatus;
        }
    }
    return result;
}

void AppContext::noteLicenseRefused(std::string reason) {
    {
        const std::lock_guard lock(licenseReasonMutex_);
        licenseRefusalReason_ = std::move(reason);
    }
    licenseRefused_.store(true);
}

void AppContext::restoreLicense() {
    const std::string server =
        config.getString("license.activation_url", core::defaultLicenseServer());
    net::LicenseService service(license, secrets, http, server);
    const net::LicenseState state = service.restoreStored();
    // A license refused at startup is a lock, not a soft state: there is nothing
    // to verify offline if the server already said no.
    if (!state.active && state.reason != "none" && state.reason != "network") {
        noteLicenseRefused(state.reason + ": " + state.message);
    }
    if (state.active) {
        LUM_INFO("app.license", "license verified: %s (%s, max %d bot(s))", state.licensee.c_str(),
                 state.edition.c_str(), state.maxBots);
    } else {
        LUM_INFO("app.license", "no usable license on this PC: %s", state.reason.c_str());
    }
}

void AppContext::loadItems() {
    // The asset root wins when it has a real items.dat: it is the game's own
    // catalogue, 16k records, where the bundled fallback is a short list. Only
    // if neither is readable does the built-in catalogue get used, so an absent
    // game install degrades to fewer item names rather than to a crash.
    const std::string bundled = storage.path("data/items.dat");
    const std::string preferred = !assets.itemsPath.empty() ? assets.itemsPath : bundled;

    Status status = Error(ErrorCode::CONFIG_LOAD_FAILED, "no items.dat was found");
    if (storage.exists(preferred)) {
        status = items.loadFromFile(preferred);
        if (!status.isOk()) {
            LUM_WARN(kSubsystem, "items.dat could not be read (%s); trying the next source",
                     status.error().toString().c_str());
        }
    }
    if (!status.isOk() && preferred != bundled && storage.exists(bundled)) {
        // The configured install had a broken file; the bundled one is still
        // better than nothing, so it is tried before giving up.
        status = items.loadFromFile(bundled);
    }
    if (!items.loaded()) {
        items.loadBuiltIn();
    }
    assets.itemCount = items.loaded() ? items.size() : 0;

    LUM_INFO(kSubsystem, "item database ready: %zu item(s) from %s (v%u)", items.size(),
             items.source().c_str(), static_cast<unsigned>(items.version()));
}

void AppContext::refreshGameAssets() {
    // An explicit path is always honoured. Auto-detection only runs when
    // nothing is configured and the switch is on, so a user can either pin one
    // install or turn discovery off entirely.
    const std::string configured = config.getString("assets.game_asset_root", {});
    const bool autoDetect = config.getBool("assets.auto_detect", true);
    if (!configured.empty()) {
        assets = game::probeAssetRoot(configured);
    } else if (autoDetect) {
        assets = game::resolveAssetRoot();
    } else {
        assets = game::AssetProbe{};
    }

    // The downloaded sprite set (first-run, into the storage root's `cache`
    // directory) is preferred over anything auto-detected: it is the set the app
    // is shipped to use, and a user who also has a Growtopia install should still
    // get the curated files the downloader put there. items.dat is taken from the
    // cache too when it is present (the downloader/operator may ship it), but the
    // normal resolution still wins when it found one, because a real install's
    // items.dat is authoritative.
    const std::string cacheDir = storage.path("cache");
    if (!cacheDir.empty()) {
        const game::AssetProbe local = game::probeAssetRoot(cacheDir);
        if (local.hasAtlases()) {
            if (assets.itemsPath.empty()) {
                assets.itemsPath = local.itemsPath;
            }
            assets.atlasDir = local.atlasDir;
            assets.atlasCount = local.atlasCount;
            assets.root = local.root;
        }
    }

    if (assets.root.empty() && !configured.empty()) {
        // The configured path does not hold game data. Keep the path anyway so
        // the UI can name what was tried instead of silently falling back.
        assets.root = configured;
    }
    if (assets.root.empty()) {
        LUM_WARN(kSubsystem,
                 "no Growtopia install found: the world renderer will draw item id blocks "
                 "until assets.game_asset_root points at a directory with cache/items.dat");
    } else {
        LUM_INFO(kSubsystem, "game assets: root %s, items.dat %s, %zu atlas file(s) in %s",
                 assets.root.c_str(), assets.itemsPath.empty() ? "(none)" : assets.itemsPath.c_str(),
                 assets.atlasCount, assets.atlasDir.empty() ? "(none)" : assets.atlasDir.c_str());
    }
    loadItems();
}

} // namespace zephyr::core
