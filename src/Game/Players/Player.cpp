#include "Game/Players/Player.hpp"

#include <cmath>
#include <algorithm>

namespace sylphie::game {

const char* toString(PlayerState state) noexcept {
    switch (state) {
    case PlayerState::Idle: return "idle";
    case PlayerState::Walking: return "walking";
    case PlayerState::Punching: return "punching";
    case PlayerState::Placing: return "placing";
    case PlayerState::Swimming: return "swimming";
    case PlayerState::Climbing: return "climbing";
    case PlayerState::Sliding: return "sliding";
    case PlayerState::Jumping: return "jumping";
    }
    return "idle";
}

std::string Player::describe() const {
    std::string text = name.empty() ? ("player#" + std::to_string(netId)) : name;
    text += " @ ";
    text += std::to_string(x);
    text += ',';
    text += std::to_string(y);
    text += ' ';
    text += toString(state);
    return text;
}

void PlayerManager::setLocalPlayer(int32_t netId) {
    std::lock_guard lock(mutex_);
    localNetId_ = netId;
    Player& player = players_[netId];
    player.netId = netId;
    player.isLocal = true;
}

void PlayerManager::add(const Player& player) {
    std::lock_guard lock(mutex_);
    const auto it = players_.find(player.netId);
    if (it != players_.end()) {
        it->second = player;
        it->second.isLocal = it->first == localNetId_;
        return;
    }
    players_.emplace(player.netId, player);
}

void PlayerManager::remove(int32_t netId) {
    std::lock_guard lock(mutex_);
    if (netId == localNetId_) {
        localNetId_ = 0;
    }
    players_.erase(netId);
}

void PlayerManager::clear() {
    std::lock_guard lock(mutex_);
    players_.clear();
    localNetId_ = 0;
}

bool PlayerManager::updatePosition(int32_t netId, int32_t x, int32_t y, int32_t direction,
                                   int32_t movingFrame, PlayerState state) {
    return updatePosition(netId, static_cast<float>(x) * 32.0f, static_cast<float>(y) * 32.0f,
                          direction, movingFrame, state);
}

bool PlayerManager::updatePosition(int32_t netId, float worldX, float worldY, int32_t direction,
                                   int32_t movingFrame, PlayerState state) {
    std::lock_guard lock(mutex_);
    const auto it = players_.find(netId);
    if (it == players_.end()) {
        return false;
    }
    it->second.worldX = worldX;
    it->second.worldY = worldY;
    it->second.x = static_cast<int32_t>(std::floor(worldX / 32.0f));
    it->second.y = static_cast<int32_t>(std::floor(worldY / 32.0f));
    it->second.direction = direction;
    it->second.movingFrame = movingFrame;
    it->second.state = state;
    return true;
}

void PlayerManager::updateAppearance(int32_t netId,
                                     const std::array<uint32_t, clothingSlot::kCount>& ids) {
    std::lock_guard lock(mutex_);
    const auto it = players_.find(netId);
    if (it == players_.end()) {
        return;
    }
    it->second.clothing = ids;
}

void PlayerManager::updateEquipment(int32_t netId, size_t slot, uint16_t itemId) {
    std::lock_guard lock(mutex_);
    if (slot >= 7) {
        return;
    }
    const auto it = players_.find(netId);
    if (it == players_.end()) {
        return;
    }
    it->second.equipment[slot] = itemId;
}

const Player* PlayerManager::find(int32_t netId) const {
    std::lock_guard lock(mutex_);
    const auto it = players_.find(netId);
    return it == players_.end() ? nullptr : &it->second;
}

Player* PlayerManager::find(int32_t netId) {
    std::lock_guard lock(mutex_);
    const auto it = players_.find(netId);
    return it == players_.end() ? nullptr : &it->second;
}

const Player* PlayerManager::find(std::string_view name) const {
    std::lock_guard lock(mutex_);
    for (const auto& [netId, player] : players_) {
        static_cast<void>(netId);
        if (player.name == name) {
            return &player;
        }
    }
    return nullptr;
}

const Player* PlayerManager::local() const { return find(localNetId()); }

int32_t PlayerManager::localNetId() const {
    std::lock_guard lock(mutex_);
    return localNetId_;
}

std::vector<int32_t> PlayerManager::playersAt(int32_t x, int32_t y) const {
    std::lock_guard lock(mutex_);
    std::vector<int32_t> out;
    for (const auto& [netId, player] : players_) {
        if (player.x == x && player.y == y) {
            out.push_back(netId);
        }
    }
    return out;
}

std::vector<const Player*> PlayerManager::snapshot() const {
    std::lock_guard lock(mutex_);
    std::vector<const Player*> out;
    out.reserve(players_.size());
    for (const auto& [netId, player] : players_) {
        static_cast<void>(netId);
        out.push_back(&player);
    }
    return out;
}

size_t PlayerManager::size() const {
    std::lock_guard lock(mutex_);
    return players_.size();
}

} // namespace sylphie::game
