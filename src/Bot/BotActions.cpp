#include "Bot/BotActions.hpp"


namespace sylphie::bot {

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
    std::string out(toString(type));
    out += ok() ? " ok" : " failed";
    if (!ok() && !error.message().empty()) {
        out += ": ";
        out += error.message();
    }
    if (!detail.empty()) {
        out += " (";
        out += detail;
        out += ')';
    }
    return out;
}

// The action queue that used to live here was removed: nothing ever submitted
// to it. `Bot::executeAction` is the path the automation, the two verbs and the
// UI all take, and it runs an action immediately through the pacer -- so the
// queue's validate/submit/pending/paused machinery had no caller in `src/`, and
// `Bot::toJson` (its only indirect entry point) was itself unreachable.

} // namespace sylphie::bot
