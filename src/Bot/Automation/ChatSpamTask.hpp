#pragma once

// Chat spammer: repeat a list of lines on an interval.
//
// Owner request (2026-10-19). Neither Mori nor GTBot-JS has one — both expose
// only `say(text)` and `sleep(ms)` — so this is a Zephyr feature, and the shape
// is the smallest safe one: a long-running task that sends through `Bot::say`,
// which already rides the per-bot Chat pacer. The pacer is the real rate limit;
// `intervalMs` is an extra floor the user sets.
//
// Chat is world-scoped, so a task with no world waits rather than failing: since
// logins stop at `Connected`, a bot between worlds is a normal state.

#include <atomic>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "Bot/Automation/AutomationManager.hpp"

namespace zephyr::bot {

class Bot;

class ChatSpamTask final : public AutomationTask {
public:
    ChatSpamTask(std::vector<std::string> messages, uint32_t intervalMs,
                 bool randomInterval = false);

    [[nodiscard]] const char* name() const override { return "chat-spam"; }
    core::Status start(Bot& bot) override;
    TaskState update(Bot& bot, uint64_t nowMs) override;

    /// Ask the task to stop; it returns Cancelled on its next update. The UI holds
    /// the handle and uses this rather than `AutomationManager::cancelAll()`: a
    /// user spamming chat while farming should not lose the farm to Stop.
    void requestStop() noexcept { stopRequested_.store(true, std::memory_order_release); }
    [[nodiscard]] bool stopRequested() const noexcept { return stopRequested_.load(std::memory_order_acquire); }
    [[nodiscard]] uint32_t intervalMs() const noexcept { return intervalMs_; }
    /// Lines actually sent. Counted on send, so a pacer refusal is not mistaken
    /// for an attempt.
    [[nodiscard]] uint64_t sentCount() const noexcept { return sent_.load(std::memory_order_relaxed); }

private:
    std::vector<std::string> messages_;
    uint32_t intervalMs_;
    bool randomInterval_;
    std::minstd_rand random_{std::random_device{}()};
    std::atomic<size_t> index_{0};
    std::atomic<uint64_t> nextSendAtMs_{0};
    std::atomic<uint64_t> sent_{0};
    std::atomic<bool> stopRequested_{false};
};

} // namespace zephyr::bot
