#include "Bot/BotState.hpp"

namespace sylphie::bot {

const char* toString(BotState state) noexcept {
    switch (state) {
    case BotState::Created: return "created";
    case BotState::Connecting: return "connecting";
    case BotState::Authenticating: return "authenticating";
    case BotState::JoiningServer: return "joining server";
    case BotState::Connected: return "connected";
    case BotState::EnteringWorld: return "entering world";
    case BotState::InWorld: return "in world";
    case BotState::Reconnecting: return "reconnecting";
    case BotState::Disconnecting: return "disconnecting";
    case BotState::Disconnected: return "disconnected";
    case BotState::Error: return "error";
    case BotState::Banned: return "banned";
    }
    return "unknown";
}

bool isOnline(BotState state) noexcept {
    return state == BotState::Connected || state == BotState::EnteringWorld || state == BotState::InWorld;
}

const char* toString(DisconnectReason reason) noexcept {
    switch (reason) {
    case DisconnectReason::None: return "none";
    case DisconnectReason::UserRequest: return "requested";
    case DisconnectReason::ServerClosed: return "server closed";
    case DisconnectReason::LoginFailed: return "login failed";
    case DisconnectReason::SessionExpired: return "session expired";
    case DisconnectReason::NetworkError: return "network error";
    case DisconnectReason::Kicked: return "kicked";
    case DisconnectReason::Replaced: return "replaced";
    }
    return "unknown";
}

const char* disconnectReasonName(DisconnectReason reason) noexcept {
    switch (reason) {
    case DisconnectReason::None: return "None";
    case DisconnectReason::UserRequest: return "UserRequest";
    case DisconnectReason::ServerClosed: return "ServerClosed";
    case DisconnectReason::LoginFailed: return "LoginFailed";
    case DisconnectReason::SessionExpired: return "SessionExpired";
    case DisconnectReason::NetworkError: return "NetworkError";
    case DisconnectReason::Kicked: return "Kicked";
    case DisconnectReason::Replaced: return "Replaced";
    }
    return "Unknown";
}

const char* toString(ActivityState state) noexcept {
    switch (state) {
    case ActivityState::Idle: return "idle";
    case ActivityState::Moving: return "moving";
    case ActivityState::Punching: return "punching";
    case ActivityState::Placing: return "placing";
    case ActivityState::Collecting: return "collecting";
    case ActivityState::Farming: return "farming";
    case ActivityState::Scripted: return "scripted";
    case ActivityState::Rotating: return "rotating";
    case ActivityState::Replanting: return "replanting";
    }
    return "unknown";
}

const char* toString(TaskState state) noexcept {
    switch (state) {
    case TaskState::Pending: return "pending";
    case TaskState::Running: return "running";
    case TaskState::Waiting: return "waiting";
    case TaskState::Completed: return "completed";
    case TaskState::Failed: return "failed";
    case TaskState::Cancelled: return "cancelled";
    }
    return "unknown";
}

bool isTerminal(TaskState state) noexcept {
    return state == TaskState::Completed || state == TaskState::Failed || state == TaskState::Cancelled;
}

} // namespace sylphie::bot
