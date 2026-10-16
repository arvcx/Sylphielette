#include "Bot/Farming/FarmingEngine.hpp"

#include <algorithm>

#include "Bot/Bot.hpp"
#include "Core/Logger.hpp"

namespace sylphie::bot {

namespace {

constexpr const char* kSubsystem = "bot.farming";

/// Item ids the built in catalogue marks as plantable.
bool looksLikePlant(uint16_t itemId) {
    switch (itemId) {
    case 16:
    case 17:
    case 21:
    case 15:
    case 39:
    case 130:
    case 138:
    case 144:
        return true;
    default:
        return false;
    }
}

} // namespace

core::JsonValue FarmProfile::toJson() const {
    core::JsonValue root = core::JsonValue::object();
    root.set("name", name);
    root.set("world", world);
    root.set("target_item", static_cast<int64_t>(targetItem));
    root.set("plant_item", static_cast<int64_t>(plantItem));
    root.set("harvest_tool", static_cast<int64_t>(harvestTool));
    root.set("drop_item", static_cast<int64_t>(dropItem));
    root.set("search_radius", static_cast<int64_t>(searchRadius));
    root.set("max_targets", static_cast<int64_t>(maxTargetsPerCycle));
    root.set("action_delay_ms", static_cast<int64_t>(actionDelayMs));
    root.set("cycle_delay_ms", static_cast<int64_t>(cycleDelayMs));
    root.set("replant", replant);
    root.set("drop_collected", dropCollected);
    root.set("diagonal", followDiagonally);
    root.set("max_cycles", static_cast<int64_t>(maxCycles));
    root.set("stop_when_full", stopWhenFull);
    return root;
}

Result<FarmProfile> FarmProfile::fromJson(const core::JsonValue& value) {
    if (!value.isObject()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "farm profile must be a JSON object");
    }
    FarmProfile profile;
    profile.name = value.getString("name", "default");
    profile.world = value.getString("world", "FARM");
    profile.targetItem = static_cast<uint16_t>(value.getInt("target_item", 16));
    profile.plantItem = static_cast<uint16_t>(value.getInt("plant_item", 16));
    profile.harvestTool = static_cast<uint16_t>(value.getInt("harvest_tool", 0));
    profile.dropItem = static_cast<uint16_t>(value.getInt("drop_item", 0));
    profile.searchRadius = static_cast<int32_t>(value.getInt("search_radius", 12));
    profile.maxTargetsPerCycle = static_cast<int32_t>(value.getInt("max_targets", 4));
    profile.actionDelayMs = static_cast<uint32_t>(value.getInt("action_delay_ms", 110));
    profile.cycleDelayMs = static_cast<uint32_t>(value.getInt("cycle_delay_ms", 600));
    profile.replant = value.getBool("replant", true);
    profile.dropCollected = value.getBool("drop_collected", false);
    profile.followDiagonally = value.getBool("diagonal", true);
    profile.maxCycles = static_cast<uint32_t>(value.getInt("max_cycles", 0));
    profile.stopWhenFull = value.getBool("stop_when_full", true);
    return profile;
}

// ---------------------------------------------------------------------------
// FarmingTask
// ---------------------------------------------------------------------------

core::Status FarmingTask::start(Bot& bot) {
    if (!bot.hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "farming needs a loaded world");
    }
    if (!bot.world().name().empty() && !profile_.world.empty() &&
        bot.world().name() != profile_.world) {
        LUM_INFO(kSubsystem, "farming profile expects world '%s' but the bot is in '%s'",
                 profile_.world.c_str(), bot.world().name().c_str());
    }
    queue_.clear();
    currentPass_.clear();
    passIndex_ = 0;
    stats_ = FarmStats{};
    planting_ = false;
    waiting_ = false;
    nextActionAtMs_ = 0;
    currentItem_ = profile_.targetItem;
    return Status::ok();
}

void FarmingTask::stop(Bot& bot) {
    static_cast<void>(bot);
    queue_.clear();
    currentPass_.clear();
    passIndex_ = 0;
}

TaskState FarmingTask::update(Bot& bot, uint64_t now) {
    if (!bot.hasWorld()) {
        return TaskState::Waiting;
    }
    if (profile_.stopWhenFull && bot.inventory().isFull()) {
        return TaskState::Completed;
    }
    if (now < nextActionAtMs_) {
        return TaskState::Waiting;
    }

    if (currentPass_.empty() || passIndex_ >= currentPass_.size()) {
        // Build a new pass: collect everything worth harvesting, then replant.
        currentPass_.clear();
        const game::Player* player = bot.localPlayer();
        if (player == nullptr) {
            return TaskState::Waiting;
        }
        const game::World& world = bot.world().world();
        for (int32_t dy = -profile_.searchRadius; dy <= profile_.searchRadius; ++dy) {
            for (int32_t dx = -profile_.searchRadius; dx <= profile_.searchRadius; ++dx) {
                if (!profile_.followDiagonally && dx != 0 && dy != 0) {
                    continue;
                }
                const int32_t x = player->x + dx;
                const int32_t y = player->y + dy;
                const game::Tile* tile = world.tile(x, y);
                if (tile == nullptr) {
                    continue;
                }
                const bool isTarget = tile->foreground == profile_.targetItem;
                const bool needsPlant = profile_.replant && tile->foreground == 0 &&
                                        looksLikePlant(profile_.plantItem) && tile->background != 0;
                if (isTarget || needsPlant) {
                    currentPass_.push_back(Target{x, y});
                }
                if (currentPass_.size() >= static_cast<size_t>(profile_.maxTargetsPerCycle) * 2) {
                    break;
                }
            }
        }
        passIndex_ = 0;
        ++stats_.cycles;
        if (currentPass_.empty()) {
            nextActionAtMs_ = now + profile_.cycleDelayMs;
            if (profile_.maxCycles != 0 && stats_.cycles >= profile_.maxCycles) {
                return TaskState::Completed;
            }
            return TaskState::Waiting;
        }
    }

    const Target target = currentPass_[passIndex_];
    const game::Tile* tile = bot.world().world().tile(target.x, target.y);
    if (tile == nullptr) {
        ++passIndex_;
        return TaskState::Waiting;
    }

    planting_ = tile->foreground == 0;
    currentItem_ = planting_ ? profile_.plantItem : profile_.targetItem;

    const TaskState state = planting_ ? plant(bot, target, now) : collectOrHarvest(bot, target, now);
    if (isTerminal(state)) {
        ++passIndex_;
    }
    return state;
}

TaskState FarmingTask::collectOrHarvest(Bot& bot, const Target& target, uint64_t now) {
    static_cast<void>(now);
    if (bot.inventory().isFull()) {
        if (!profile_.dropCollected || profile_.dropItem == 0) {
            return TaskState::Completed;
        }
        if (bot.localPlayer() != nullptr && !pacedOut(bot.drop(profile_.dropItem))) {
            ++stats_.failed;
        }
    }

    // Standing on the tile collects the item; punch breaks non-item blocks.
    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return TaskState::Waiting;
    }
    if (player->x == target.x && player->y == target.y) {
        ++stats_.collected;
        return TaskState::Completed;
    }

    bot.setActivity(ActivityState::Farming);
    core::Status status = bot.walkTo(target.x, target.y);
    if (pacedOut(status)) {
        // The pacer refused: nothing was sent and the target is still valid.
        return TaskState::Waiting;
    }
    if (!status.isOk()) {
        ++stats_.failed;
        LUM_DEBUG(kSubsystem, "walk to %d,%d failed: %s", target.x, target.y,
                  status.error().toString().c_str());
        return TaskState::Failed;
    }
    nextActionAtMs_ = now + profile_.actionDelayMs;
    return TaskState::Waiting;
}

TaskState FarmingTask::plant(Bot& bot, const Target& target, uint64_t now) {
    if (!bot.inventory().has(profile_.plantItem)) {
        return TaskState::Completed; // nothing to plant with: end the pass
    }
    if (!bot.world().isWalkable(target.x, target.y)) {
        ++passIndex_;
        return TaskState::Waiting;
    }

    bot.setActivity(ActivityState::Replanting);
    core::Status status = bot.place(target.x, target.y, profile_.plantItem);
    if (pacedOut(status)) {
        return TaskState::Waiting;
    }
    if (!status.isOk()) {
        ++stats_.failed;
        return TaskState::Failed;
    }
    ++stats_.planted;
    nextActionAtMs_ = now + profile_.actionDelayMs;
    return TaskState::Waiting;
}

core::JsonValue FarmingTask::toJson() const {
    core::JsonValue root = profile_.toJson();
    root.set("cycles", static_cast<int64_t>(stats_.cycles));
    root.set("collected", static_cast<int64_t>(stats_.collected));
    root.set("planted", static_cast<int64_t>(stats_.planted));
    root.set("failed", static_cast<int64_t>(stats_.failed));
    root.set("current_item", static_cast<int64_t>(currentItem_));
    root.set("pass", static_cast<int64_t>(currentPass_.size()));
    root.set("index", static_cast<int64_t>(passIndex_));
    return root;
}

// ---------------------------------------------------------------------------
// WorldRotationTask
// ---------------------------------------------------------------------------

WorldRotationTask::WorldRotationTask(std::vector<std::string> worlds, uint32_t dwellMs)
    : worlds_(std::move(worlds)), dwellMs_(dwellMs == 0 ? 30000 : dwellMs) {}

core::Status WorldRotationTask::start(Bot& bot) {
    if (worlds_.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "world rotation has no worlds");
    }
    // The index is positioned on the world the bot is already heading to, and
    // nothing is sent.
    //
    // The old code sent a join for worlds_[0] unconditionally. That was wrong
    // in two ways: the bot has just launched and is already joining its
    // configured world, so this asked for a second world load on top of the
    // first; and if that configured world *was* worlds_[0] the request was a
    // no-op the server would answer with a full world load anyway.
    //
    // Positioning instead of sending means the first rotation happens one dwell
    // after the bot settles, which is what "rotate every 30s" means.
    index_ = 0;
    const std::string current = bot.world().name();
    if (!current.empty()) {
        for (size_t i = 0; i < worlds_.size(); ++i) {
            if (worlds_[i] == current) {
                index_ = i;
                break;
            }
        }
    }
    joinedAtMs_ = 0;
    return Status::ok();
}

TaskState WorldRotationTask::update(Bot& bot, uint64_t now) {
    if (joinedAtMs_ == 0) {
        joinedAtMs_ = now;
        return TaskState::Waiting;
    }
    if (now - joinedAtMs_ < dwellMs_) {
        return TaskState::Waiting;
    }

    const size_t next = (index_ + 1) % worlds_.size();
    // Through warp(), not joinWorld(): a rotation is a stream of world changes
    // and has to ride the Warp pacer clock. dwellMs_ is the *intended* spacing,
    // and dwellMs_ shorter than the pacer allows would otherwise turn into a
    // join every single tick.
    //
    // remember = false: the rotation owns this list, and writing the target into
    // the bot's saved config would make a later reconnect land on whichever
    // world happened to be visited last.
    const core::Status status = bot.warp(worlds_[next], false);

    // A paced-out warp is not a failure and the index must not move: nothing was
    // sent and the bot is still where it was, so the next tick asks for the same
    // world. Advancing here is what the old code did, and it silently skipped
    // every world that was refused.
    if (pacedOut(status)) {
        return TaskState::Waiting;
    }
    if (!status.isOk()) {
        return TaskState::Failed;
    }
    // Only now, after the request is known to be out.
    index_ = next;
    joinedAtMs_ = 0;
    return TaskState::Waiting;
}

// ---------------------------------------------------------------------------
// ReplantTask
// ---------------------------------------------------------------------------

ReplantTask::ReplantTask(uint16_t plantItem, int32_t radius, uint32_t actionDelayMs)
    : plantItem_(plantItem), radius_(radius), actionDelayMs_(actionDelayMs == 0 ? 110 : actionDelayMs) {}

core::Status ReplantTask::start(Bot& bot) {
    tiles_.clear();
    index_ = 0;
    planted_ = 0;
    if (!bot.hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "replant needs a loaded world");
    }
    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "replant needs a local player");
    }
    const game::World& world = bot.world().world();
    for (int32_t dy = -radius_; dy <= radius_; ++dy) {
        for (int32_t dx = -radius_; dx <= radius_; ++dx) {
            const int32_t x = player->x + dx;
            const int32_t y = player->y + dy;
            const game::Tile* tile = world.tile(x, y);
            if (tile != nullptr && tile->foreground == 0 && tile->background != 0 &&
                world.isWalkable(x, y)) {
                tiles_.emplace_back(x, y);
            }
        }
    }
    return Status::ok();
}

TaskState ReplantTask::update(Bot& bot, uint64_t now) {
    if (index_ >= tiles_.size()) {
        return TaskState::Completed;
    }
    if (now < nextActionAtMs_) {
        return TaskState::Waiting;
    }
    if (!bot.inventory().has(plantItem_)) {
        return TaskState::Completed;
    }
    // index_ only advances once the action actually went out. A paced-out place
    // leaves the tile in front of the cursor so the next tick retries the same
    // tile instead of silently skipping it.
    const auto [x, y] = tiles_[index_];
    bot.setActivity(ActivityState::Replanting);
    const core::Status status = bot.place(x, y, plantItem_);
    if (pacedOut(status)) {
        nextActionAtMs_ = now + actionDelayMs_;
        return TaskState::Waiting;
    }
    ++index_;
    if (!status.isOk()) {
        return TaskState::Failed;
    }
    ++planted_;
    nextActionAtMs_ = now + actionDelayMs_;
    return TaskState::Waiting;
}

// ---------------------------------------------------------------------------
// WaitTask
// ---------------------------------------------------------------------------

core::Status WaitTask::start(Bot& bot) {
    static_cast<void>(bot);
    startedAtMs_ = 0;
    return Status::ok();
}

TaskState WaitTask::update(Bot& bot, uint64_t now) {
    static_cast<void>(bot);
    if (startedAtMs_ == 0) {
        startedAtMs_ = now;
        return TaskState::Waiting;
    }
    return (now - startedAtMs_ >= durationMs_) ? TaskState::Completed : TaskState::Waiting;
}

} // namespace sylphie::bot
