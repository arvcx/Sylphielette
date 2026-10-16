#include "Core/Runtime.hpp"

#include <algorithm>
#include <thread>

#include "Network/NetworkUtils.hpp"

namespace sylphie::core {

namespace {

PlatformInfo detectPlatform() {
    PlatformInfo info;
    info.hardwareThreads = std::thread::hardware_concurrency();
    info.hostName = net::hostName();
    info.localAddress = net::localAddress();

#if defined(_WIN32)
    info.os = "Windows";
#elif defined(__APPLE__)
    info.os = "macOS";
#elif defined(__linux__)
    info.os = "Linux";
#else
    info.os = "unknown";
#endif

#if defined(__x86_64__) || defined(_M_X64)
    info.architecture = "x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
    info.architecture = "arm64";
#else
    info.architecture = "unknown";
#endif

#if defined(__clang__)
    info.compiler = "clang " __VERSION__;
#elif defined(__GNUC__)
    info.compiler = "gcc " __VERSION__;
#elif defined(_MSC_VER)
    info.compiler = "msvc";
#else
    info.compiler = "unknown";
#endif
    return info;
}

} // namespace

Runtime::Runtime() : platform_(detectPlatform()) {}

void Runtime::start() {
    startedAt_ = std::chrono::steady_clock::now();
    frames_.store(0);
    running_.store(true);
    exitRequested_.store(false);
}

void Runtime::stop() { running_.store(false); }

uint64_t Runtime::uptimeMs() const {
    if (!running_.load()) {
        return 0;
    }
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now() - startedAt_)
                                     .count());
}

uint64_t Runtime::uptimeSeconds() const { return uptimeMs() / 1000; }

void Runtime::addCounter(std::string key, uint64_t delta) {
    std::lock_guard lock(mutex_);
    for (auto& [name, value] : counters_) {
        if (name == key) {
            value += delta;
            return;
        }
    }
    counters_.emplace_back(std::move(key), delta);
}

uint64_t Runtime::counter(const std::string& key) const {
    std::lock_guard lock(mutex_);
    for (const auto& [name, value] : counters_) {
        if (name == key) {
            return value;
        }
    }
    return 0;
}

std::vector<std::pair<std::string, uint64_t>> Runtime::counters() const {
    std::lock_guard lock(mutex_);
    return counters_;
}

void Runtime::setStatus(std::string key, std::string value) {
    std::lock_guard lock(mutex_);
    for (auto& [name, current] : statuses_) {
        if (name == key) {
            current = std::move(value);
            return;
        }
    }
    statuses_.emplace_back(std::move(key), std::move(value));
}

std::vector<std::pair<std::string, std::string>> Runtime::statuses() const {
    std::lock_guard lock(mutex_);
    return statuses_;
}

} // namespace sylphie::core
