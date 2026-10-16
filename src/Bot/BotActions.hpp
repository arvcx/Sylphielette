#pragma once

// Bot action abstraction.
//
// Every action follows the same contract: validate, execute, report a result,
// honour a timeout and stay cancellable. Actions return immediately; completion
// is observed through the future returned by submit() or through the action's
// state, so no engine thread ever blocks on the network.

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <memory>
#include <string>
#include <vector>

#include "Core/Error.hpp"
#include "Core/Json.hpp"

namespace sylphie::bot {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

// Bot is only referenced through a pointer here; the definition lives in
// Bot.hpp, which includes this header. Keeping the include one way avoids a
// include cycle that otherwise explodes the preprocessor nesting depth.
class Bot;

enum class ActionType : uint8_t {
    Move = 0,      ///< one step towards a tile
    Walk,          ///< walk the full path
    Punch,
    Place,
    Collect,
    Drop,
    Wear,
    Say,
    JoinWorld,
    LeaveWorld,
};

const char* toString(ActionType type) noexcept;

enum class ActionState : uint8_t {
    Queued = 0,
    Running,
    Completed,
    Failed,
    Cancelled,
    TimedOut,
};

const char* toString(ActionState state) noexcept;

/// True when a status is the action pacer refusing an action, not a real
/// failure (PRD2 F-34). A caller that checks this should return Waiting and let
/// the next tick retry the same action: the pacer has already sent nothing, and
/// the position has not moved, so a retry is safe and a failure is a lie.
[[nodiscard]] inline bool pacedOut(const core::Status& status) noexcept {
    return !status.isOk() && status.error().code() == ErrorCode::BOT_ACTION_RATE_LIMITED;
}

/// Description of a requested action, used for validation and logging.
struct ActionRequest {
    ActionType type = ActionType::Move;
    int32_t x = 0;
    int32_t y = 0;
    int32_t value = 0;        ///< item id, direction, tile index ...
    std::string text;         ///< chat message, world name
    uint32_t timeoutMs = 5000;
};

/// Result handed back when an action finishes.
struct ActionResult {
    ActionType type = ActionType::Move;
    ActionState state = ActionState::Completed;
    core::Error error;
    int32_t x = 0;
    int32_t y = 0;
    int32_t value = 0;
    uint64_t durationMs = 0;
    std::string detail;

    [[nodiscard]] bool ok() const { return state == ActionState::Completed; }
    [[nodiscard]] std::string describe() const;
};

using ActionCallback = std::function<void(const ActionResult&)>;

/// A handle used to observe or cancel a submitted action.
class ActionHandle {
public:
    ActionHandle() = default;

    [[nodiscard]] bool valid() const { return state_ != nullptr; }
    [[nodiscard]] ActionState state() const {
        return state_ == nullptr ? ActionState::Queued : state_->load();
    }
    [[nodiscard]] bool done() const { return isTerminal(state()); }

    void cancel() {
        if (state_ != nullptr) {
            state_->store(ActionState::Cancelled);
        }
    }

    void attach(std::shared_ptr<std::atomic<ActionState>> state) { state_ = std::move(state); }

private:
    static bool isTerminal(ActionState value) {
        return value == ActionState::Completed || value == ActionState::Failed ||
               value == ActionState::Cancelled || value == ActionState::TimedOut;
    }

    std::shared_ptr<std::atomic<ActionState>> state_;
};

/// Validates, queues and executes actions for one bot.
class ActionQueue {
public:
    explicit ActionQueue(Bot* owner) : owner_(owner) {}
    ~ActionQueue();

    ActionQueue(const ActionQueue&) = delete;
    ActionQueue& operator=(const ActionQueue&) = delete;

    /// Validates the request without running it (used by the UI and Lua).
    core::Status validate(const ActionRequest& request) const;

    /// Queues the action. The callback runs on the network thread.
    core::Status submit(const ActionRequest& request, ActionCallback callback = nullptr);

    /// Cancels every queued or running action.
    void cancelAll();

    [[nodiscard]] size_t pending() const;
    [[nodiscard]] uint64_t completed() const { return completed_.load(); }
    [[nodiscard]] uint64_t failed() const { return failed_.load(); }
    [[nodiscard]] ActionState lastState() const { return lastState_.load(); }

    /// Called by the bot's tick: validates timeouts and returns the result of
    /// finished actions to their callbacks.
    void tick(uint64_t nowMs);

    /// Serialises the queue for the UI.
    [[nodiscard]] core::JsonValue toJson() const;

    void setPaused(bool paused) { paused_.store(paused); }
    [[nodiscard]] bool paused() const { return paused_.load(); }

private:
    struct Entry {
        ActionRequest request;
        ActionCallback callback;
        std::shared_ptr<std::atomic<ActionState>> state;
        uint64_t queuedAtMs = 0;
        uint64_t startedAtMs = 0;
    };

    Bot* owner_ = nullptr;
    mutable std::mutex mutex_;
    std::vector<Entry> queue_;
    std::atomic<bool> paused_{false};
    std::atomic<uint64_t> completed_{0};
    std::atomic<uint64_t> failed_{0};
    std::atomic<ActionState> lastState_{ActionState::Queued};
};

} // namespace sylphie::bot
