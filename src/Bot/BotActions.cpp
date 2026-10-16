#include "Bot/BotActions.hpp"

#include <algorithm>

#include "Bot/Bot.hpp"
#include "Core/Logger.hpp"

namespace sylphie::bot {

namespace {

constexpr const char* kSubsystem = "bot.actions";

/// Keep the queue shallow: automation queues work items, not individual clicks.
constexpr size_t kMaxQueueDepth = 64;

uint64_t nowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

} // namespace

const char* toString(ActionType type) noexcept {
    switch (type) {
    case ActionType::Move: return "move";
    case ActionType::Walk: return "walk";
    case ActionType::Punch: return "punch";
    case ActionType::Place: return "place";
    case ActionType::Collect: return "collect";
    case ActionType::Drop: return "drop";
    case ActionType::Wear: return "wear";
    case ActionType::Say: return "say";
    case ActionType::JoinWorld: return "join world";
    case ActionType::LeaveWorld: return "leave world";
    }
    return "unknown";
}

const char* toString(ActionState state) noexcept {
    switch (state) {
    case ActionState::Queued: return "queued";
    case ActionState::Running: return "running";
    case ActionState::Completed: return "completed";
    case ActionState::Failed: return "failed";
    case ActionState::Cancelled: return "cancelled";
    case ActionState::TimedOut: return "timed out";
    }
    return "unknown";
}

std::string ActionResult::describe() const {
    std::string text = toString(type);
    text += ' ';
    text += toString(state);
    if (state == ActionState::Failed || state == ActionState::TimedOut) {
        text += " (";
        text += error.toString();
        text += ')';
    } else if (!detail.empty()) {
        text += " (";
        text += detail;
        text += ')';
    }
    return text;
}

ActionQueue::~ActionQueue() = default;

core::Status ActionQueue::validate(const ActionRequest& request) const {
    if (owner_ == nullptr) {
        return Error(ErrorCode::BOT_INVALID_STATE, "action queue has no owner");
    }
    switch (request.type) {
    case ActionType::Move:
    case ActionType::Walk:
    case ActionType::Punch:
    case ActionType::Place:
    case ActionType::Collect:
        if (!owner_->hasWorld()) {
            return Error(ErrorCode::BOT_NO_WORLD, "bot has no world loaded");
        }
        if (!owner_->world().world().inBounds(request.x, request.y)) {
            return Error(ErrorCode::INVALID_ARGUMENT, "action target is outside the world")
                .with("x", std::to_string(request.x))
                .with("y", std::to_string(request.y));
        }
        break;
    case ActionType::Drop:
    case ActionType::Wear:
        if (request.value == 0) {
            return Error(ErrorCode::INVALID_ARGUMENT, "action requires an item id");
        }
        break;
    case ActionType::Say:
        if (request.text.empty() || request.text.size() > 200) {
            return Error(ErrorCode::INVALID_ARGUMENT, "chat message must be 1..200 characters");
        }
        break;
    case ActionType::JoinWorld:
        if (request.text.empty() || request.text.size() > 32) {
            return Error(ErrorCode::INVALID_ARGUMENT, "world name must be 1..32 characters");
        }
        break;
    case ActionType::LeaveWorld:
        break;
    }
    return Status::ok();
}

core::Status ActionQueue::submit(const ActionRequest& request, ActionCallback callback) {
    core::Status validation = validate(request);
    if (!validation.isOk()) {
        lastState_.store(ActionState::Failed);
        ++failed_;
        if (callback) {
            ActionResult result;
            result.type = request.type;
            result.state = ActionState::Failed;
            result.error = validation.error();
            result.x = request.x;
            result.y = request.y;
            result.value = request.value;
            callback(result);
        }
        return validation;
    }

    {
        std::lock_guard lock(mutex_);
        if (queue_.size() >= kMaxQueueDepth) {
            return Error(ErrorCode::PROXY_LIMIT_EXCEEDED, "action queue is full")
                .with("depth", std::to_string(queue_.size()));
        }
        Entry entry;
        entry.request = request;
        entry.callback = std::move(callback);
        entry.state = std::make_shared<std::atomic<ActionState>>(ActionState::Queued);
        entry.queuedAtMs = nowMs();
        queue_.push_back(std::move(entry));
    }
    return Status::ok();
}

void ActionQueue::cancelAll() {
    std::vector<Entry> cancelled;
    {
        std::lock_guard lock(mutex_);
        cancelled.swap(queue_);
    }
    for (auto& entry : cancelled) {
        entry.state->store(ActionState::Cancelled);
        lastState_.store(ActionState::Cancelled);
        if (entry.callback) {
            ActionResult result;
            result.type = entry.request.type;
            result.state = ActionState::Cancelled;
            result.x = entry.request.x;
            result.y = entry.request.y;
            result.value = entry.request.value;
            result.detail = "cancelled before execution";
            entry.callback(result);
        }
    }
}

size_t ActionQueue::pending() const {
    std::lock_guard lock(mutex_);
    return queue_.size();
}

void ActionQueue::tick(uint64_t now) {
    if (paused_.load()) {
        return;
    }

    Entry current;
    {
        std::lock_guard lock(mutex_);
        if (queue_.empty()) {
            return;
        }
        current = std::move(queue_.front());
        queue_.erase(queue_.begin());
    }

    current.state->store(ActionState::Running);
    current.startedAtMs = now;
    lastState_.store(ActionState::Running);

    ActionResult result;
    result.type = current.request.type;
    result.x = current.request.x;
    result.y = current.request.y;
    result.value = current.request.value;

    core::Status status = owner_ == nullptr
                              ? Error(ErrorCode::BOT_INVALID_STATE, "action queue has no owner")
                              : owner_->executeAction(current.request, result);

    const uint64_t elapsed = nowMs() - current.startedAtMs;
    if (current.state->load() == ActionState::Cancelled) {
        result.state = ActionState::Cancelled;
        result.error = Error(ErrorCode::BOT_ACTION_CANCELLED, "action was cancelled");
    } else if (!status.isOk()) {
        result.state = elapsed > current.request.timeoutMs ? ActionState::TimedOut : ActionState::Failed;
        if (result.state == ActionState::TimedOut) {
            result.error = status.error().withRecovery(core::Recovery::None)
                               .with("timeout_ms", std::to_string(current.request.timeoutMs));
        } else {
            result.error = status.error();
        }
        ++failed_;
    } else {
        result.state = ActionState::Completed;
        ++completed_;
    }
    result.durationMs = elapsed;
    current.state->store(result.state);
    lastState_.store(result.state);

    if (result.state != ActionState::Completed && result.state != ActionState::Cancelled) {
        LUM_DEBUG(kSubsystem, "bot %u action %s -> %s", owner_ ? owner_->id() : 0,
                  toString(result.type), toString(result.state));
    }
    if (current.callback) {
        current.callback(result);
    }
}

core::JsonValue ActionQueue::toJson() const {
    std::lock_guard lock(mutex_);
    core::JsonArray entries;
    for (const auto& entry : queue_) {
        core::JsonValue item = core::JsonValue::object();
        item.set("type", std::string(toString(entry.request.type)));
        item.set("state", std::string(toString(entry.state->load())));
        item.set("x", static_cast<int64_t>(entry.request.x));
        item.set("y", static_cast<int64_t>(entry.request.y));
        entries.push_back(std::move(item));
    }
    core::JsonValue root = core::JsonValue::object();
    root.set("paused", paused_.load());
    root.set("completed", static_cast<int64_t>(completed_.load()));
    root.set("failed", static_cast<int64_t>(failed_.load()));
    root.set("queue", core::JsonValue::array(std::move(entries)));
    return root;
}

} // namespace sylphie::bot
