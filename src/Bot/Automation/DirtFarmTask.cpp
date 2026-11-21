#include "Bot/Automation/DirtFarmTask.hpp"

#include <cmath>

#include "Bot/Bot.hpp"
#include "Bot/BotActions.hpp"
#include "Bot/Pathfinding/Pathfinder.hpp"

namespace zephyr::bot {

namespace {
constexpr uint16_t kDirt = 2;
constexpr uint16_t kDirtSeed = 3;
constexpr uint16_t kMainDoor = 6;
constexpr uint16_t kRock = 10;
constexpr uint32_t kDirtBatch = 200;
constexpr uint64_t kConfirmMs = 1500;
constexpr uint64_t kPunchIntervalMs = 150;
constexpr uint64_t kPunchNoProgressMs = 12000;
constexpr unsigned kMaxAttempts = 8;

bool editable(const game::World& world, int32_t x, int32_t y, uint32_t uid) {
    bool requiresAccess = false;
    int32_t lockIndex = -1;
    int32_t width = 0;
    {
        const auto guard = world.readGuard();
        const auto* tile = world.tile(x, y);
        if (tile == nullptr || tile->isLock() || tile->isDoor() || world.isBedrock(x, y)) {
            return false;
        }
        requiresAccess = tile->hasParent();
        lockIndex = world.worldLockIndex();
        width = world.width();
    }
    if (requiresAccess) return world.hasLockAccess(x, y, uid);
    return lockIndex < 0 || world.hasLockAccess(lockIndex % width, lockIndex / width, uid);
}

bool lowerCropCell(const game::World& world, int32_t x, int32_t y, uint32_t uid) {
    {
        const auto guard = world.readGuard();
        const uint16_t item = world.tileAt(x, y).foreground;
        if ((item != 0 && item != kDirt && item != kRock && item != kDirtSeed) ||
            world.isWalkable(x, y + 1)) return false;
    }
    return editable(world, x, y, uid);
}

} // namespace

core::Status DirtFarmTask::start(Bot& bot) {
    if (!bot.hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "Dirt Farm needs a loaded world");
    }
    const auto* player = bot.localPlayer();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "Dirt Farm needs a local player");
    }
    const auto& world = bot.world().world();
    const int32_t y = player->y;
    const int32_t width = world.width();
    if (width < 3 || y < 1 || y + 2 >= world.height()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "Dirt Farm needs room above and below the bot");
    }

    const uint32_t uid = player->userId > 0 ? static_cast<uint32_t>(player->userId) : 0;
    for (int32_t x = 0; x < width; ++x) {
        uint16_t roof = 0;
        uint16_t trench = 0;
        {
            const auto guard = world.readGuard();
            const bool edge = x == 0 || x == width - 1;
            if (!world.isWalkable(x, y) || ((!layered_ || !edge) && world.isWalkable(x, y + 1))) {
                return Error(ErrorCode::INVALID_ARGUMENT, "Stand on a flat floor across the world")
                    .with("column", std::to_string(x));
            }
            roof = world.tileAt(x, y - 1).foreground;
            trench = world.tileAt(x, y + 2).foreground;
        }
        const bool edge = x == 0 || x == width - 1;
        const bool checkTrench = !layered_ || edge;
        if ((roof != 0 && roof != kDirt) ||
            (checkTrench && trench != 0 && trench != kDirt && trench != kRock)) {
            return Error(ErrorCode::INVALID_ARGUMENT, "Dirt Farm found an obstacle in its work rows")
                .with("column", std::to_string(x));
        }
        if (((edge ? roof != 0 : roof != kDirt) && !editable(world, x, y - 1, uid)) ||
            (checkTrench && trench != 0 && !editable(world, x, y + 2, uid))) {
            return Error(ErrorCode::INVALID_ARGUMENT, "Dirt Farm cannot edit a tile in its work rows")
                .with("column", std::to_string(x));
        }
    }

    bot.stopWalk();
    world_ = bot.world().name();
    width_ = width;
    walkY_ = y;
    if (layered_) {
        const auto plan = planLayers(bot);
        if (!plan.isOk()) return plan;
    }
    column_ = 0;
    phase_ = Phase::SurveyLeft;
    workingOnRoof_ = false;
    attempts_ = 0;
    nextActionAt_ = 0;
    punchProgressDeadline_ = 0;
    bot.logGame("Dirt Farm: " + std::to_string(width) + " x " +
                std::to_string(world.height()) + ". Checking left and right edges.");
    return Status::ok();
}

TaskState DirtFarmTask::update(Bot& bot, uint64_t now) {
    const auto fail = [&](const std::string& reason) {
        bot.logGame("Dirt Farm stopped: " + reason);
        return TaskState::Failed;
    };
    if (!bot.hasWorld() || bot.world().name() != world_) return fail("the bot left the world");
    if (phase_ == Phase::Lower || phase_ == Phase::Harvest || phase_ == Phase::Respawn ||
        phase_ == Phase::Upper) {
        return updateLayers(bot, now);
    }
    const auto* player = bot.localPlayer();
    if (player == nullptr || player->y != walkY_) return fail("the bot left the walking row");
    if (player->x != column_) {
        const auto& world = bot.world().world();
        const int32_t step = player->x + (player->x < column_ ? 1 : -1);
        {
            const auto guard = world.readGuard();
            const bool edge = step == 0 || step == width_ - 1;
            if (!world.isWalkable(step, walkY_) ||
                ((!layered_ || !edge) && world.isWalkable(step, walkY_ + 1))) {
                return fail("the walking row is blocked or has a hole");
            }
        }
        const auto moved = bot.moveTo(step, walkY_);
        return moved.isOk() || pacedOut(moved) ? TaskState::Waiting : fail(moved.error().toString());
    }
    if (phase_ == Phase::SurveyLeft) {
        phase_ = Phase::SurveyRight;
        column_ = width_ - 1;
        return TaskState::Waiting;
    }
    if (phase_ == Phase::SurveyRight) {
        phase_ = Phase::Build;
        bot.logGame("Dirt Farm: edges checked. Building from right to left.");
    }

    const bool edge = column_ == 0 || column_ == width_ - 1;
    const int32_t targetY = workingOnRoof_ ? walkY_ - 1 : walkY_ + 2;
    const uint16_t desired = workingOnRoof_ && !edge ? kDirt : 0;
    const auto& world = bot.world().world();
    uint16_t foreground = 0;
    {
        const auto guard = world.readGuard();
        foreground = world.tileAt(column_, targetY).foreground;
    }
    const uint32_t uid = player->userId > 0 ? static_cast<uint32_t>(player->userId) : 0;
    const bool skipLowerTile = layered_ && !workingOnRoof_ && !edge &&
        (foreground == kDirtSeed || !lowerCropCell(world, column_, targetY, uid));
    if (foreground == desired || skipLowerTile) {
        attempts_ = 0;
        nextActionAt_ = 0;
        punchProgressDeadline_ = 0;
        if (!workingOnRoof_) {
            workingOnRoof_ = true;
        } else {
            if (column_ == 0) {
                if (layered_) {
                    phase_ = Phase::Lower;
                    bot.logGame("Dirt Farm: clearing shafts and planting lower rows.");
                    return TaskState::Waiting;
                }
                bot.logGame("Dirt Farm complete. Both ends of the roof are open.");
                if (completion_) completion_(bot);
                return TaskState::Completed;
            }
            workingOnRoof_ = false;
            --column_;
        }
        return TaskState::Waiting;
    }
    if (now < nextActionAt_) return TaskState::Waiting;
    if ((foreground != 0 && foreground != kDirt && (workingOnRoof_ || foreground != kRock)) ||
        !editable(world, column_, targetY, uid)) {
        return fail("tile " + std::to_string(column_) + "," + std::to_string(targetY) +
                    " changed or is protected");
    }

    const int32_t health = world.tileHealth(column_, targetY);
    if (desired == 0) {
        if (punchProgressDeadline_ != 0) {
            if (foreground != previousTile_ || health < previousHealth_) {
                punchProgressDeadline_ = now + kPunchNoProgressMs;
            } else if (now >= punchProgressDeadline_) {
                return fail("no punch progress at " + std::to_string(column_) + "," +
                            std::to_string(targetY));
            }
        }
        const auto sent = bot.punch(column_, targetY, false);
        if (pacedOut(sent)) return TaskState::Waiting;
        if (!sent.isOk()) return fail(sent.error().toString());
        if (punchProgressDeadline_ == 0) punchProgressDeadline_ = now + kPunchNoProgressMs;
        previousTile_ = foreground;
        previousHealth_ = health;
        nextActionAt_ = now + kPunchIntervalMs;
        return TaskState::Waiting;
    }
    if (attempts_ != 0 && (foreground != previousTile_ || health < previousHealth_)) {
        attempts_ = 0;
    }
    if (attempts_ >= kMaxAttempts) {
        return fail("no server confirmation at " + std::to_string(column_) + "," +
                    std::to_string(targetY));
    }
    const bool needsDirt = desired == kDirt && !bot.inventory().has(kDirt);
    if (needsDirt) {
        for (const auto& drop : world.droppedItems()) {
            if (drop.itemId != kDirt || std::abs(drop.tileX() - player->x) > 2 ||
                std::abs(drop.tileY() - player->y) > 2) continue;
            const auto collected = bot.collectObject(drop.x, drop.y, drop.uid);
            if (pacedOut(collected)) return TaskState::Waiting;
            if (!collected.isOk()) return fail(collected.error().toString());
            ++attempts_;
            nextActionAt_ = now + kConfirmMs;
            return TaskState::Waiting;
        }
        return fail("Dirt ran out. Restock and start again to finish the remaining tiles");
    }

    const auto sent = bot.place(column_, targetY, kDirt, false);
    if (pacedOut(sent)) return TaskState::Waiting;
    if (!sent.isOk()) return fail(sent.error().toString());
    previousTile_ = foreground;
    previousHealth_ = health;
    ++attempts_;
    nextActionAt_ = now + kConfirmMs;
    return TaskState::Waiting;
}

core::Status DirtFarmTask::planLayers(Bot& bot) {
    const auto& world = bot.world().world();
    lower_.clear();
    crops_.clear();
    upper_.clear();
    growth_.clear();
    workIndex_ = upperIndex_ = 0;
    respawnDeadline_ = 0;
    movementDeadline_ = 0;
    bestPathSize_ = 0;
    finishingLower_ = true;
    replantPending_ = false;
    doorX_ = -1;
    int32_t bedrockY = -1;
    const auto userId = bot.localPlayer()->userId;
    const uint32_t uid = userId > 0 ? static_cast<uint32_t>(userId) : 0;
    for (int32_t x = 1; x < width_ - 1; ++x) {
        if (world.tileAt(x, walkY_).foreground == kMainDoor) doorX_ = x;
    }
    if (doorX_ < 0) {
        return Error(ErrorCode::INVALID_ARGUMENT, "Start Dirt Farm on the White Door row");
    }
    for (int32_t y = walkY_ + 2; y < world.height(); ++y) {
        bool bedrock = false;
        for (int32_t x = 0; x < width_; ++x) {
            bedrock |= world.isBedrock(x, y);
        }
        if (bedrock) {
            bedrockY = y;
            break;
        }
    }
    if (bedrockY < walkY_ + 3) {
        return Error(ErrorCode::INVALID_ARGUMENT, "Cannot locate the Bedrock boundary below Dirt Farm");
    }

    const auto canClear = [&](int32_t x, int32_t y) {
        const uint16_t foreground = world.tileAt(x, y).foreground;
        return foreground == 0 ||
               ((foreground == kDirt || foreground == kRock) && editable(world, x, y, uid));
    };
    for (const int32_t x : {0, width_ - 1}) {
        lower_.push_back({x, walkY_, Work::Enter});
        for (int32_t y = walkY_ - 2; y >= 0; --y) {
            if (!canClear(x, y)) return Error(ErrorCode::INVALID_ARGUMENT, "Upper shaft is blocked");
            lower_.push_back({x, y, Work::Clear});
            lower_.push_back({x, y, Work::Enter});
        }
        lower_.push_back({x, walkY_, Work::Enter});
        for (int32_t y = walkY_ + 1; y < bedrockY; ++y) {
            if (!canClear(x, y)) return Error(ErrorCode::INVALID_ARGUMENT, "Lower shaft is blocked");
            lower_.push_back({x, y, Work::Clear});
            lower_.push_back({x, y, Work::Enter});
        }
    }
    const auto addCrop = [&](int32_t x, int32_t y) {
        if (world.tileAt(x, y).foreground != kDirtSeed) lower_.push_back({x, y, Work::Clear});
        lower_.push_back({x, y, Work::Enter});
        lower_.push_back({x, y, Work::Plant});
        crops_.push_back({x, y, Work::Harvest});
    };
    size_t possible = 0;
    for (int32_t y = walkY_ + 2; y < bedrockY; y += 2) {
        possible += static_cast<size_t>(width_ - 2);
        int32_t right = width_ - 2;
        if (lowerCropCell(world, right, y, uid)) {
            lower_.push_back({width_ - 1, y, Work::Enter});
            do {
                addCrop(right, y);
                --right;
            } while (right > 0 && lowerCropCell(world, right, y, uid));
        }
        if (right > 0 && lowerCropCell(world, 1, y, uid)) {
            lower_.push_back({0, y, Work::Enter});
            for (int32_t x = 1; x <= right && lowerCropCell(world, x, y, uid); ++x) {
                addCrop(x, y);
            }
        }
    }
    if (crops_.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "No lower crop row is reachable from either shaft with solid ground underneath");
    }
    if (possible > crops_.size()) {
        bot.logGame("Dirt Farm: skipping " + std::to_string(possible - crops_.size()) +
                    " lower tiles that are blocked, protected, unsupported, or beyond an obstruction.");
    }
    for (int32_t y = walkY_ - 3; y >= 1; y -= 2) {
        const int32_t standY = y + 1;
        for (int32_t x = 1; x < width_ - 1; ++x) {
            const uint16_t foreground = world.tileAt(x, y).foreground;
            if ((foreground != 0 && foreground != kDirt) || !world.isWalkable(x, standY) ||
                (foreground == 0 && !editable(world, x, y, uid))) {
                return Error(ErrorCode::INVALID_ARGUMENT, "Cannot prepare upper farm row")
                    .with("tile", std::to_string(x) + "," + std::to_string(y));
            }
            upper_.push_back({x, standY, Work::Enter});
            upper_.push_back({x, y, Work::Build});
        }
    }
    return Status::ok();
}

void DirtFarmTask::advanceWork() {
    if (phase_ == Phase::Upper) ++upperIndex_;
    else ++workIndex_;
    attempts_ = 0;
    nextActionAt_ = 0;
    punchProgressDeadline_ = 0;
    replantPending_ = false;
    movementDeadline_ = 0;
    bestPathSize_ = 0;
}

TaskState DirtFarmTask::updateLayers(Bot& bot, uint64_t now) {
    if (now < nextActionAt_) return TaskState::Waiting;
    if (phase_ == Phase::Lower && workIndex_ < lower_.size()) {
        return doWork(bot, lower_[workIndex_], now);
    }
    if (upperIndex_ == upper_.size() && phase_ != Phase::Lower) {
        bot.logGame("Dirt Farm complete. Both shafts are open to Bedrock.");
        if (completion_) completion_(bot);
        return TaskState::Completed;
    }
    if (phase_ == Phase::Lower ||
        (phase_ == Phase::Harvest && !replantPending_ &&
         bot.inventory().countOf(kDirt) >= kDirtBatch)) {
        phase_ = Phase::Respawn;
        respawnDeadline_ = 0;
    }
    if (phase_ == Phase::Respawn) {
        const auto* player = bot.localPlayer();
        if (respawnDeadline_ == 0) {
            const auto status = bot.respawn();
            if (pacedOut(status)) return TaskState::Waiting;
            if (!status.isOk()) {
                bot.logGame("Dirt Farm stopped: " + status.error().toString());
                return TaskState::Failed;
            }
            respawnDeadline_ = now + kPunchNoProgressMs;
            return TaskState::Waiting;
        }
        if (player != nullptr && player->x == doorX_ && player->y == walkY_) {
            phase_ = finishingLower_ && bot.inventory().countOf(kDirt) < kDirtBatch
                         ? Phase::Harvest : Phase::Upper;
            finishingLower_ = false;
            workIndex_ = 0;
        } else if (now >= respawnDeadline_) {
            bot.logGame("Dirt Farm stopped: respawn did not reach the White Door.");
            return TaskState::Failed;
        }
        return TaskState::Waiting;
    }
    if (phase_ == Phase::Upper) {
        return doWork(bot, upper_[upperIndex_], now);
    }
    if (workIndex_ >= crops_.size()) {
        bool renewable = bot.inventory().has(kDirtSeed);
        const auto& world = bot.world().world();
        for (const auto& crop : crops_) {
            if (world.tileAt(crop.x, crop.y).foreground == kDirtSeed) {
                renewable = true;
                break;
            }
        }
        if (!renewable) {
            bot.logGame("Dirt Farm stopped: no Dirt trees or Dirt Seeds to reach 200 Dirt Blocks.");
            return TaskState::Failed;
        }
        workIndex_ = 0;
    }
    return doWork(bot, crops_[workIndex_], now);
}

TaskState DirtFarmTask::doWork(Bot& bot, const TileWork& work, uint64_t now) {
    const auto fail = [&](const std::string& reason) {
        bot.logGame("Dirt Farm stopped at " + std::to_string(work.x) + "," +
                    std::to_string(work.y) + ": " + reason);
        return TaskState::Failed;
    };
    const auto* player = bot.localPlayer();
    if (player == nullptr) return fail("missing player position");
    const auto& world = bot.world().world();
    const game::Tile tile = world.tileAt(work.x, work.y);
    const bool atTile = player->x == work.x && player->y == work.y;
    const bool nearby = std::abs(player->x - work.x) + std::abs(player->y - work.y) <= 1;
    if ((work.kind == Work::Enter || work.kind == Work::Plant || work.kind == Work::Harvest)
            ? !atTile : !nearby) {
        const auto path = Pathfinder::findDirectional(world, player->x, player->y, work.x, work.y,
                                                      bot.config().pathfindingMaxNodes);
        if (!path.hasValue() || path.value().nodes.size() < 2) {
            return fail("no traversable path to the work tile");
        }
        const size_t pathSize = path.value().nodes.size();
        if (movementDeadline_ == 0 || pathSize < bestPathSize_) {
            bestPathSize_ = pathSize;
            movementDeadline_ = now + kPunchNoProgressMs;
        } else if (now >= movementDeadline_) {
            return fail("the bot could not reach the work tile");
        }
        const auto& step = path.value().nodes[1];
        const auto moved = bot.moveTo(step.x, step.y);
        return moved.isOk() || pacedOut(moved) ? TaskState::Waiting : fail(moved.error().toString());
    }

    if ((work.kind == Work::Clear && tile.foreground == 0) ||
        (work.kind == Work::Plant && tile.foreground == kDirtSeed) ||
        (work.kind == Work::Harvest && replantPending_ && tile.foreground == kDirtSeed) ||
        (work.kind == Work::Build && tile.foreground == kDirt) || work.kind == Work::Enter) {
        advanceWork();
        return TaskState::Waiting;
    }
    if (work.kind == Work::Harvest &&
        !replantPending_ && (tile.foreground == 0 || tile.foreground == kDirtSeed)) {
        const bool harvested = tile.foreground == 0;
        for (const auto& drop : world.droppedItems()) {
            if ((drop.itemId != kDirt && drop.itemId != kDirtSeed) ||
                std::abs(drop.tileX() - work.x) + std::abs(drop.tileY() - work.y) > 2 ||
                bot.inventory().countOf(drop.itemId) >= kDirtBatch) continue;
            if (attempts_ >= kMaxAttempts) return fail("drop pickup was not confirmed");
            const auto collected = bot.collectObject(drop.x, drop.y, drop.uid);
            if (pacedOut(collected)) return TaskState::Waiting;
            if (!collected.isOk()) return fail(collected.error().toString());
            ++attempts_;
            nextActionAt_ = now + kConfirmMs;
            return TaskState::Waiting;
        }
        if (!harvested && !growth_.cropReady(tile, bot.items(), work.x, work.y, now)) {
            advanceWork();
            return TaskState::Waiting;
        }
    }
    if (!editable(world, work.x, work.y, player->userId)) return fail("tile is protected");
    const bool breaking = work.kind == Work::Clear ||
                          (work.kind == Work::Harvest && tile.foreground == kDirtSeed);
    if (breaking) {
        if (work.kind == Work::Clear && tile.foreground != kDirt && tile.foreground != kRock) {
            return fail("unexpected block in the work row");
        }
        const auto health = world.tileHealth(work.x, work.y);
        if (punchProgressDeadline_ == 0 || health < previousHealth_) {
            punchProgressDeadline_ = now + kPunchNoProgressMs;
        } else if (now >= punchProgressDeadline_) {
            return fail("no punch progress");
        }
        const auto sent = bot.punch(work.x, work.y, false);
        if (pacedOut(sent)) return TaskState::Waiting;
        if (!sent.isOk()) return fail(sent.error().toString());
        previousHealth_ = health;
        nextActionAt_ = now + kPunchIntervalMs;
        return TaskState::Waiting;
    }
    if (tile.foreground != 0) return fail("tile is occupied");
    if (attempts_ >= kMaxAttempts) return fail("placement was not confirmed");
    const auto item = work.kind == Work::Build ? kDirt : kDirtSeed;
    if (!bot.inventory().has(item)) {
        if (work.kind == Work::Build) {
            phase_ = Phase::Harvest;
            workIndex_ = 0;
            attempts_ = 0;
            movementDeadline_ = 0;
            return TaskState::Waiting;
        }
        for (const auto& drop : world.droppedItems()) {
            if (drop.itemId != item ||
                std::abs(drop.tileX() - work.x) + std::abs(drop.tileY() - work.y) > 2) continue;
            const auto collected = bot.collectObject(drop.x, drop.y, drop.uid);
            if (pacedOut(collected)) return TaskState::Waiting;
            if (!collected.isOk()) return fail(collected.error().toString());
            ++attempts_;
            nextActionAt_ = now + kConfirmMs;
            return TaskState::Waiting;
        }
        advanceWork();
        return TaskState::Waiting;
    }
    const auto sent = bot.place(work.x, work.y, item, false);
    if (pacedOut(sent)) return TaskState::Waiting;
    if (!sent.isOk()) return fail(sent.error().toString());
    if (item == kDirtSeed) {
        growth_.markPlanted(work.x, work.y, now);
        replantPending_ = work.kind == Work::Harvest;
    }
    ++attempts_;
    nextActionAt_ = now + kConfirmMs;
    return TaskState::Waiting;
}

void DirtFarmTask::stop(Bot& bot) {
    if (!bot.walking()) bot.setActivity(ActivityState::Idle);
}

} // namespace zephyr::bot
