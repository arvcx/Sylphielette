#pragma once

// Local filesystem layout and secure credential storage.
//
// All platform specific code lives behind this interface so the rest of the
// engine stays platform independent.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Core/Error.hpp"
#include "Core/Json.hpp"

namespace sylphie::core {

/// Resolves and creates the Sylphie storage tree:
///
///   <root>/config   <root>/bots   <root>/scripts   <root>/logs
///   <root>/cache    <root>/data    <root>/certificates
class Storage {
public:
    explicit Storage(std::string root);

    /// Creates every directory. Returns the first failure encountered.
    Status ensureLayout() const;

    [[nodiscard]] const std::string& root() const noexcept { return root_; }

    /// Re-points the storage root. Only valid before any path is consumed.
    void setRoot(std::string root) { root_ = std::move(root); }
    [[nodiscard]] std::string configDir() const;
    [[nodiscard]] std::string botsDir() const;
    [[nodiscard]] std::string scriptsDir() const;
    [[nodiscard]] std::string logsDir() const;
    [[nodiscard]] std::string cacheDir() const;
    [[nodiscard]] std::string dataDir() const;
    [[nodiscard]] std::string certificatesDir() const;

    [[nodiscard]] std::string path(std::string_view relative) const;

    /// Rejects paths that escape the storage root ("../..", absolute paths).
    [[nodiscard]] bool isInsideRoot(std::string_view candidate) const;

    Status readFile(const std::string& path, std::string& out) const;
    Status writeFileAtomic(const std::string& path, std::string_view contents) const;
    Status writeJson(const std::string& path, const JsonValue& value) const;
    Result<JsonValue> readJson(const std::string& path) const;

    [[nodiscard]] std::vector<std::string> listDirectory(const std::string& path) const;
    [[nodiscard]] bool exists(const std::string& path) const;
    Status removeFile(const std::string& path) const;
    Status ensureDirectory(const std::string& path) const;

    /// Default storage root for the current platform and user.
    static std::string defaultRoot();

    /// The directory the running executable sits in, without a trailing slash.
    /// Empty when it cannot be determined. Used to keep user-facing folders next
    /// to the app rather than buried in the platform profile.
    static std::string executableDirectory();

    /// Overrides defaultRoot() for the rest of the process.
    ///
    /// This exists because `--root` has to win everywhere, not just for the
    /// AppContext that happens to be handed it. Several components construct
    /// their own `Storage(defaultRoot())` — BotManager's bots.json, the script
    /// manager's scripts/, Config, License — and before this setter existed they
    /// silently ignored `--root` and used the platform directory instead. The
    /// result was a split brain: logging, config and items went to `--root` while
    /// bots and scripts went somewhere else, so a run against a copy could read
    /// the real bots.json and then *write* it back. That is how a saved bot was
    /// lost.
    ///
    /// Called once from Application::startup, before anything reads storage.
    static void setDefaultRoot(std::string root);

private:
    std::string root_;
};

/// Credential storage.
///
/// Windows uses DPAPI (CryptProtectData), Linux uses a 0600 permission file
/// inside the storage tree. There is no plaintext fallback: when the platform
/// store is unavailable the API reports PERMISSION_DENIED instead of silently
/// writing a secret to disk.
class SecureStorage {
public:
    explicit SecureStorage(std::string secretsPath);

    Status store(std::string_view key, std::string_view secret);
    Result<std::string> load(std::string_view key) const;
    Status erase(std::string_view key);

    [[nodiscard]] bool available() const noexcept { return available_; }
    [[nodiscard]] const std::string& path() const noexcept { return secretsPath_; }

    /// Re-points the secrets file. Used when the storage root changes.
    void setPath(std::string secretsPath) { secretsPath_ = std::move(secretsPath); }

    /// Describes the protection actually used, surfaced in Settings.
    [[nodiscard]] std::string describeBackend() const;

private:
    std::string secretsPath_;
    bool available_ = true;
};

} // namespace sylphie::core
