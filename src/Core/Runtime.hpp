#pragma once

// Runtime state shared by every subsystem.
//
// Nothing here holds behaviour: it is counters, clocks and environment facts
// that the UI, the console and the dashboard read.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "Core/Version.hpp"

namespace sylphie::core {

struct PlatformInfo {
    std::string os = "unknown";
    std::string architecture = "unknown";
    std::string compiler = "unknown";
    std::string hostName;
    std::string localAddress;
    size_t hardwareThreads = 0;
};

class Runtime {
public:
    Runtime();

    void start();
    void stop();

    [[nodiscard]] uint64_t uptimeMs() const;
    [[nodiscard]] uint64_t uptimeSeconds() const;
    [[nodiscard]] uint64_t frameCount() const noexcept { return frames_.load(); }
    void countFrame() { frames_.fetch_add(1); }
    [[nodiscard]] double lastFrameMs() const noexcept { return lastFrameMs_.load(); }
    void recordFrame(double milliseconds) { lastFrameMs_.store(milliseconds); }

    [[nodiscard]] const PlatformInfo& platform() const noexcept { return platform_; }
    [[nodiscard]] std::string versionString() const { return SYLPHIE_VERSION_STRING; }
    [[nodiscard]] std::string userAgent() const { return SYLPHIE_USER_AGENT; }

    [[nodiscard]] bool running() const noexcept { return running_.load(); }
    void requestExit() { exitRequested_.store(true); }
    [[nodiscard]] bool exitRequested() const noexcept { return exitRequested_.load(); }
    void clearExitRequest() { exitRequested_.store(false); }

    /// Named counters, e.g. "packets.captured".
    void addCounter(std::string key, uint64_t delta = 1);
    [[nodiscard]] uint64_t counter(const std::string& key) const;
    [[nodiscard]] std::vector<std::pair<std::string, uint64_t>> counters() const;

    /// Records a state label shown in the status bar.
    void setStatus(std::string key, std::string value);
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> statuses() const;

private:
    std::chrono::steady_clock::time_point startedAt_{};
    std::atomic<uint64_t> frames_{0};
    std::atomic<double> lastFrameMs_{0.0};
    std::atomic<bool> running_{false};
    std::atomic<bool> exitRequested_{false};
    PlatformInfo platform_;

    mutable std::mutex mutex_;
    std::vector<std::pair<std::string, uint64_t>> counters_;
    std::vector<std::pair<std::string, std::string>> statuses_;
};

} // namespace sylphie::core
