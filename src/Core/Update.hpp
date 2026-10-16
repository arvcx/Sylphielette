#pragma once

// Update checking.
//
// The updater never phones home on its own: a check only runs when the user asks
// for one or when `updates.checkOnStartup` is enabled, and the manifest URL is
// configurable so a self hosted mirror works just as well as the default one.
// Every network call happens on a TaskManager worker, so the UI thread only ever
// reads an atomic snapshot.
//
// Manifest format (served next to the binaries, one object per release):
//
//   {
//     "version": "0.2.0",
//     "notes": "https://example.invalid/notes/0.2.0",
//     "published_at": 1750000000,
//     "assets": [
//       { "platform": "linux",   "url": "...", "sha256": "..." },
//       { "platform": "windows", "url": "...", "sha256": "..." }
//     ]
//   }
//
// The updater reports *that* a newer release exists and how to fetch it. It does
// not replace the running binary: swapping files underneath a live process is a
// job for the installer (or the user's package manager), and silently
// overwriting a build is exactly the kind of surprise this project avoids.

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Core/Error.hpp"
#include "Core/Json.hpp"

namespace sylphie::net {
class HttpClient;
} // namespace sylphie::net

namespace sylphie::core {

class EventBus;
class TaskManager;

/// One downloadable build of a release.
struct ReleaseAsset {
    std::string platform;   ///< "linux", "windows", "macos", ...
    std::string url;
    std::string sha256;     ///< lowercase hex, may be empty when unknown
};

/// A published release as described by the manifest.
struct ReleaseInfo {
    std::string version;
    std::string notes;
    int64_t publishedAt = 0;
    std::vector<ReleaseAsset> assets;

    /// Asset for the running platform, or nullptr when the release has none.
    [[nodiscard]] const ReleaseAsset* assetFor(std::string_view platform) const;
};

/// Compares dotted versions, tolerating a leading "v" and missing parts.
/// Returns <0, 0 or >0 like strcmp.
int compareVersions(std::string_view left, std::string_view right) noexcept;

/// Platform tag for the running binary ("linux", "windows", "macos").
std::string currentPlatform();

Result<ReleaseInfo> parseReleaseInfo(std::string_view json);

enum class UpdateState : uint8_t {
    Idle = 0,
    Checking,
    UpToDate,
    Available,
    Failed,
    Disabled,
};

const char* toString(UpdateState state) noexcept;

/// Non blocking update checker.
class UpdateChecker {
public:
    UpdateChecker(TaskManager* tasks, net::HttpClient* http, EventBus* bus);
    ~UpdateChecker();

    UpdateChecker(const UpdateChecker&) = delete;
    UpdateChecker& operator=(const UpdateChecker&) = delete;

    /// Manifest location. Empty disables the checker entirely.
    void setManifestUrl(std::string url);
    [[nodiscard]] std::string manifestUrl() const;

    /// Version of the running build, used for the comparison.
    void setCurrentVersion(std::string version);
    [[nodiscard]] std::string currentVersion() const;

    /// Minimum delay between two checks, so a click cannot hammer the endpoint.
    void setMinimumInterval(uint64_t seconds);
    [[nodiscard]] uint64_t minimumInterval() const;

    /// Queues a check. Returns UPDATE_CHECK_IN_PROGRESS or UPDATE_DISABLED
    /// instead of queueing a second concurrent request.
    Status checkNow();

    [[nodiscard]] UpdateState state() const;
    [[nodiscard]] std::optional<ReleaseInfo> release() const;
    [[nodiscard]] Error lastError() const;
    [[nodiscard]] int64_t lastCheckUnix() const;
    /// True when the manifest describes a newer version than the running build.
    [[nodiscard]] bool updateAvailable() const;

private:
    void runCheck(std::string url);

    TaskManager* tasks_ = nullptr;
    net::HttpClient* http_ = nullptr;
    EventBus* bus_ = nullptr;

    mutable std::mutex mutex_;
    std::string manifestUrl_;
    std::string currentVersion_;
    uint64_t minimumIntervalSeconds_ = 6 * 60 * 60;
    UpdateState state_ = UpdateState::Idle;
    std::optional<ReleaseInfo> release_;
    Error lastError_;
    int64_t lastCheckUnix_ = 0;
    int64_t lastAttemptUnix_ = 0;
    bool inFlight_ = false;
};

} // namespace sylphie::core
