#include "Core/Storage.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <system_error>

#include "Core/Encoding.hpp"

#include <windows.h>
#include <wincrypt.h>
#include <dpapi.h>
#include <shlobj.h>

namespace sylphie::core {
namespace fs = std::filesystem;

namespace {

std::atomic<uint64_t> g_tempCounter{0};

std::string uniqueSuffix() {
    const uint64_t ticket = g_tempCounter.fetch_add(1) + 1;
    return std::to_string(static_cast<unsigned long long>(
        GetCurrentProcessId()
        )) + "-" + std::to_string(ticket);
}


void restrictPermissions(const std::string&) {
    // DPAPI already scopes the payload to the current user account.
}


} // namespace


// ---------------------------------------------------------------------------
// Storage
// ---------------------------------------------------------------------------

namespace {
/// Empty unless --root (or an explicit override) was given. Deliberately a
/// namespace-scope global rather than a static member so it is visible to every
/// Storage instance without a header dependency.
std::string g_defaultRootOverride;
} // namespace

void Storage::setDefaultRoot(std::string root) { g_defaultRootOverride = std::move(root); }

std::string Storage::executableDirectory() {
    std::string path;
    char buffer[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return {};
    }
    path.assign(buffer, length);
    const size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos) {
        return {};
    }
    return path.substr(0, slash);
}

std::string Storage::defaultRoot() {
    // Set by --root / SYLPHIE_HOME plumbing in Application::startup. Highest
    // priority, because a caller that asked for a specific root must get it.
    if (!g_defaultRootOverride.empty()) {
        return g_defaultRootOverride;
    }
    if (const char* override = std::getenv("SYLPHIE_HOME"); override != nullptr && *override != '\0') {
        return override;
    }
    if (const char* appData = std::getenv("LOCALAPPDATA"); appData != nullptr && *appData != '\0') {
        return (fs::path(appData) / "Sylphie").string();
    }
    if (const char* userProfile = std::getenv("USERPROFILE"); userProfile != nullptr) {
        return (fs::path(userProfile) / "AppData" / "Local" / "Sylphie").string();
    }
    return "Sylphie";
}

Storage::Storage(std::string root) : root_(std::move(root)) {
    while (root_.size() > 1 && (root_.back() == '/' || root_.back() == '\\')) {
        root_.pop_back();
    }
}

Status Storage::ensureDirectory(const std::string& path) const {
    std::error_code ec;
    fs::create_directories(path, ec);
    if (ec && !fs::is_directory(path)) {
        return Error(ErrorCode::STORAGE_UNAVAILABLE, "cannot create directory: " + path)
            .with("path", path)
            .with("reason", ec.message());
    }
    return Status::ok();
}

Status Storage::ensureLayout() const {
    for (const std::string& dir :
         {configDir(), botsDir(), scriptsDir(), logsDir(), cacheDir(), dataDir()}) {
        Status status = ensureDirectory(dir);
        if (!status.isOk()) {
            return status;
        }
    }
    return Status::ok();
}

std::string Storage::configDir() const { return path("config"); }
std::string Storage::botsDir() const { return path("bots"); }
std::string Storage::scriptsDir() const { return path("scripts"); }
std::string Storage::logsDir() const { return path("logs"); }
std::string Storage::cacheDir() const { return path("cache"); }
std::string Storage::dataDir() const { return path("data"); }

std::string Storage::path(std::string_view relative) const {
    return (fs::path(root_) / std::string(relative)).string();
}

bool Storage::isInsideRoot(std::string_view candidate) const {
    if (candidate.empty()) {
        return false;
    }
    std::error_code ec;
    const fs::path base = fs::weakly_canonical(fs::path(root_), ec);
    if (ec) {
        return false;
    }
    // A relative candidate is interpreted the way path() would interpret it,
    // otherwise "config/sylphie.json" would be resolved against the current
    // working directory and always look like an escape attempt.
    const fs::path raw(candidate);
    const fs::path target = fs::weakly_canonical(raw.is_absolute() ? raw : fs::path(root_) / raw, ec);
    if (ec) {
        return false;
    }
    const auto baseString = base.generic_string();
    const auto targetString = target.generic_string();
    return targetString == baseString ||
           (targetString.size() > baseString.size() &&
            targetString.compare(0, baseString.size(), baseString) == 0 &&
            targetString[baseString.size()] == '/');
}

Status Storage::readFile(const std::string& path, std::string& out) const {
    std::ifstream stream(path, std::ios::binary);
    if (!stream.is_open()) {
        return Error(ErrorCode::STORAGE_UNAVAILABLE, "cannot open file: " + path).with("path", path);
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    out = buffer.str();
    return Status::ok();
}

Status Storage::writeFileAtomic(const std::string& path, std::string_view contents) const {
    const fs::path target(path);
    Status dirStatus = ensureDirectory(target.parent_path().string());
    if (!dirStatus.isOk()) {
        return dirStatus;
    }

    const std::string tempPath = path + ".tmp-" + uniqueSuffix();
    {
        std::ofstream stream(tempPath, std::ios::binary | std::ios::trunc);
        if (!stream.is_open()) {
            return Error(ErrorCode::STORAGE_UNAVAILABLE, "cannot open for writing: " + tempPath)
                .with("path", tempPath);
        }
        stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        if (!stream.good()) {
            return Error(ErrorCode::STORAGE_UNAVAILABLE, "write failed: " + tempPath).with("path", tempPath);
        }
    }

    std::error_code ec;
    fs::rename(tempPath, path, ec);
    if (ec) {
        // Fall back to copy + remove for cross device renames.
        fs::copy_file(tempPath, path, fs::copy_options::overwrite_existing, ec);
        fs::remove(tempPath, ec);
        if (ec) {
            return Error(ErrorCode::STORAGE_UNAVAILABLE, "cannot replace file: " + path)
                .with("path", path)
                .with("reason", ec.message());
        }
    }
    return Status::ok();
}

Status Storage::writeJson(const std::string& path, const JsonValue& value) const {
    return writeFileAtomic(path, value.dump(2) + "\n");
}

Result<JsonValue> Storage::readJson(const std::string& path) const {
    return JsonValue::parseFile(path);
}

std::vector<std::string> Storage::listDirectory(const std::string& path) const {
    std::vector<std::string> entries;
    std::error_code ec;
    if (!fs::is_directory(path, ec)) {
        return entries;
    }
    for (const auto& entry : fs::directory_iterator(path, ec)) {
        entries.push_back(entry.path().filename().string());
    }
    std::sort(entries.begin(), entries.end());
    return entries;
}

bool Storage::exists(const std::string& path) const {
    std::error_code ec;
    return fs::exists(path, ec);
}


// ---------------------------------------------------------------------------
// SecureStorage
// ---------------------------------------------------------------------------

namespace {

std::mutex g_secretsMutex;

} // namespace

SecureStorage::SecureStorage(std::string secretsPath) : secretsPath_(std::move(secretsPath)) {
}


Status SecureStorage::store(std::string_view key, std::string_view secret) {
    if (key.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "credential key must not be empty");
    }
    std::lock_guard lock(g_secretsMutex);

    Result<JsonValue> document = JsonValue::parseFile(secretsPath_);
    JsonValue root = document.hasValue() && document.value().isObject() ? document.value() : JsonValue::object();

    // DPAPI protects data bound to the current user account.
    DATA_BLOB input{};
    input.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(secret.data()));
    input.cbData = static_cast<DWORD>(secret.size());
    DATA_BLOB output{};
    if (!CryptProtectData(&input, L"Sylphie", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output)) {
        return Error(ErrorCode::PERMISSION_DENIED, "CryptProtectData failed")
            .with("key", std::string(key))
            .with("win32", std::to_string(GetLastError()));
    }
    std::string protectedBytes(reinterpret_cast<char*>(output.pbData), output.cbData);
    LocalFree(output.pbData);
    root.set(std::string(key), JsonValue(base64Encode(protectedBytes)));

    std::string text = root.dump(2) + "\n";
    std::error_code ec;
    fs::create_directories(fs::path(secretsPath_).parent_path(), ec);
    {
        std::ofstream stream(secretsPath_, std::ios::binary | std::ios::trunc);
        if (!stream.is_open()) {
            return Error(ErrorCode::STORAGE_UNAVAILABLE, "cannot open secrets file: " + secretsPath_);
        }
        stream << text;
    }
    restrictPermissions(secretsPath_);
    return Status::ok();
}

Result<std::string> SecureStorage::load(std::string_view key) const {
    if (key.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "credential key must not be empty");
    }
    std::lock_guard lock(g_secretsMutex);

    Result<JsonValue> document = JsonValue::parseFile(secretsPath_);
    if (document.hasError()) {
        return document.error().with("key", std::string(key));
    }
    const JsonValue& entry = document.value()[key];
    if (!entry.isString()) {
        return Error(ErrorCode::BOT_CREDENTIALS_MISSING, "no credential stored for key")
            .with("key", std::string(key));
    }

    const std::vector<uint8_t> protectedBytes = base64Decode(entry.asString());
    DATA_BLOB input{};
    input.pbData = const_cast<BYTE*>(protectedBytes.data());
    input.cbData = static_cast<DWORD>(protectedBytes.size());
    DATA_BLOB output{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output)) {
        return Error(ErrorCode::PERMISSION_DENIED, "CryptUnprotectData failed")
            .with("key", std::string(key))
            .with("win32", std::to_string(GetLastError()));
    }
    std::string secret(reinterpret_cast<char*>(output.pbData), output.cbData);
    LocalFree(output.pbData);
    return secret;
}

Status SecureStorage::erase(std::string_view key) {
    std::lock_guard lock(g_secretsMutex);
    Result<JsonValue> document = JsonValue::parseFile(secretsPath_);
    if (document.hasError()) {
        return document.error();
    }
    JsonValue root = document.value();
    if (!root.erase(key)) {
        return Error(ErrorCode::BOT_CREDENTIALS_MISSING, "no credential stored for key")
            .with("key", std::string(key));
    }
    std::error_code ec;
    fs::create_directories(fs::path(secretsPath_).parent_path(), ec);
    std::ofstream stream(secretsPath_, std::ios::binary | std::ios::trunc);
    if (!stream.is_open()) {
        return Error(ErrorCode::STORAGE_UNAVAILABLE, "cannot open secrets file: " + secretsPath_);
    }
    stream << root.dump(2) << '\n';
    return Status::ok();
}

} // namespace sylphie::core
