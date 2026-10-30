#include "Bot/Automation/PlaceBreakTask.hpp"

#include <algorithm>
#include <string>

#include "Bot/Bot.hpp"
#include "Bot/BotActions.hpp"
#include "Core/Logger.hpp"
#include "Game/Items/ItemDatabase.hpp"

namespace sylphie::bot {

namespace {
constexpr const char* kSubsystem = "bot.pnb";

/// How long a sent placement waits for the server to echo the tile back before
/// the cell is tried again. The echo is a type 3 tile change and arrives within
/// a few hundred milliseconds on a live session; a retry inside that window
/// would send a second place onto a tile that already has our block.
constexpr uint64_t kPlaceConfirmMs = 1500;
/// A placement the server never acknowledged is retired after this many tries.
/// That covers a selected cell that cannot be built on (the bot's own tile, a
/// protected tile), which would otherwise be retried once per pass forever.
constexpr int32_t kMaxPlaceFailures = 3;
/// How long a pass that found nothing to do waits before looking again.
constexpr uint64_t kIdleCycleMs = 250;
} // namespace

PlaceBreakTask::PlaceBreakTask(uint16_t blockItem, uint16_t mask, uint32_t actionDelayMs)
    : blockItem_(blockItem),
      mask_(static_cast<uint16_t>(mask & BotConfig::kPlaceBreakMaskBits)),
      actionDelayMs_(actionDelayMs == 0 ? 110 : actionDelayMs) {}

std::vector<PlaceBreakTask::CellOffset> PlaceBreakTask::cellsForMask(uint16_t mask) {
    std::vector<CellOffset> cells;
    const uint16_t bits = static_cast<uint16_t>(mask & BotConfig::kPlaceBreakMaskBits);
    for (int32_t row = 0; row < 3; ++row) {
        for (int32_t column = 0; column < 3; ++column) {
            if ((bits & (1u << (row * 3 + column))) == 0) {
                continue;
            }
            cells.push_back(CellOffset{column - 1, row - 1});
        }
    }
    return cells;
}

PlaceBreakTask::CellAction PlaceBreakTask::actionFor(uint16_t foreground, uint16_t blockItem,
                                                     bool haveBlock, int32_t punchesLeft) {
    if (foreground == 0) {
        // Nothing there: place our block, but only while we still carry one.
        return (blockItem != 0 && haveBlock) ? CellAction::Place : CellAction::Skip;
    }
    if (foreground == blockItem) {
        // Our block: break it. A spent budget means the server is not letting
        // this one go, and hammering it would be a packet on every pass forever.
        return punchesLeft > 0 ? CellAction::Punch : CellAction::Skip;
    }
    // Somebody else's block, a lock, a door: never touched.
    return CellAction::Skip;
}

core::Status PlaceBreakTask::start(Bot& bot) {
    cells_.clear();
    index_ = 0;
    placed_ = 0;
    punched_ = 0;
    cycles_ = 0;
    attempts_ = 0;
    lastAction_ = CellAction::Skip;
    lastTileX_ = 0;
    lastTileY_ = 0;
    nextActionAtMs_ = 0;

    if (blockItem_ == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT, "place and break needs a block item id");
    }
    if (mask_ == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "place and break needs at least one selected tile");
    }
    const game::ItemDatabase* items = bot.items();
    const game::ItemDefinition* definition = items != nullptr ? items->find(blockItem_) : nullptr;
    if (definition == nullptr) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "place and break does not know item " + std::to_string(blockItem_))
            .with("item", std::to_string(blockItem_));
    }
    if (definition->actionType != game::itemType::kForegroundBlock) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "item " + std::to_string(blockItem_) + " is not a foreground block")
            .with("item", std::to_string(blockItem_));
    }
    if (!bot.hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "place and break needs a loaded world");
    }
    if (bot.localPlayer() == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "place and break needs a local player");
    }
    for (const CellOffset& offset : cellsForMask(mask_)) {
        Cell cell;
        cell.dx = offset.dx;
        cell.dy = offset.dy;
        cells_.push_back(cell);
    }
    if (cells_.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "place and break needs at least one selected tile");
    }
    LUM_INFO(kSubsystem, "%s started place and break: block %u on %llu tile(s)",
             bot.name().c_str(), static_cast<unsigned>(blockItem_),
             static_cast<unsigned long long>(cells_.size()));
    return Status::ok();
}

TaskState PlaceBreakTask::update(Bot& bot, uint64_t now) {
    if (!bot.hasWorld() || bot.localPlayer() == nullptr) {
        return TaskState::Failed;
    }
    if (cells_.empty()) {
        return TaskState::Completed;
    }
    if (now < nextActionAtMs_) {
        return TaskState::Waiting;
    }

    const game::Player& player = *bot.localPlayer();
    const game::World& world = bot.world().world();
    const bool haveBlock = bot.inventory().has(blockItem_);
    bool emptyTile = false;
    bool ourBlock = false;
    bool breakableBlock = false;

    for (size_t step = 0; step < cells_.size(); ++step) {
        const size_t cellIndex = (index_ + step) % cells_.size();
        Cell& cell = cells_[cellIndex];
        const int32_t x = player.x + cell.dx;
        const int32_t y = player.y + cell.dy;
        const game::Tile* tile = world.tile(x, y);
        if (tile == nullptr) {
            continue;
        }
        const uint16_t foreground = tile->foreground;
        if (foreground != cell.seenForeground) {
            // A different tile than the one the bookkeeping described: a fresh
            // punch budget and a fresh placement count.
            cell.seenForeground = foreground;
            cell.punchesLeft = -1;
            cell.placeFailures = 0;
            cell.pendingUntilMs = 0;
        }
        if (cell.pendingUntilMs != 0) {
            if (foreground == blockItem_) {
                cell.pendingUntilMs = 0; // confirmed: the punch comes next
            } else if (now < cell.pendingUntilMs) {
                continue;
            } else {
                // Sent, never echoed: the server refused it or the packet was
                // lost. Count it, and try again on a later pass.
                cell.pendingUntilMs = 0;
                if (++cell.placeFailures == kMaxPlaceFailures) {
                    LUM_INFO(kSubsystem,
                             "%s leaving tile %d,%d alone: %d placements were never confirmed",
                             bot.name().c_str(), x, y, kMaxPlaceFailures);
                }
            }
        }
        if (foreground == 0) {
            emptyTile = true;
            if (cell.placeFailures >= kMaxPlaceFailures) {
                continue;
            }
        }
        if (foreground == blockItem_) {
            ourBlock = true;
            if (cell.punchesLeft < 0) {
                // Remaining server-side health when known, floored at four so a
                // block whose health this build does not know (no items.dat, the
                // built-in stub) still gets a few honest swings before the cell
                // is given up on.
                cell.punchesLeft = std::max<int32_t>(4, world.tileHealth(x, y));
            }
            if (cell.punchesLeft > 0) {
                breakableBlock = true;
            }
        }

        switch (actionFor(foreground, blockItem_, haveBlock, cell.punchesLeft)) {
        case CellAction::Skip:
            continue;
        case CellAction::Place: {
            ++attempts_;
            lastAction_ = CellAction::Place;
            lastTileX_ = x;
            lastTileY_ = y;
            const core::Status status = bot.place(x, y, blockItem_);
            if (pacedOut(status)) {
                // Nothing was sent; the same cell is first next tick.
                return TaskState::Waiting;
            }
            if (status.isOk()) {
                ++placed_;
                cell.pendingUntilMs = now + kPlaceConfirmMs;
            } else {
                // A transport refusal (not connected) or a local one (the bag
                // ran out between the check and the call).
                ++cell.placeFailures;
                LUM_DEBUG(kSubsystem, "%s place on %d,%d failed: %s", bot.name().c_str(), x, y,
                          status.error().toString().c_str());
            }
            index_ = (cellIndex + 1) % cells_.size();
            nextActionAtMs_ = now + actionDelayMs_;
            return TaskState::Waiting;
        }
        case CellAction::Punch: {
            ++attempts_;
            lastAction_ = CellAction::Punch;
            lastTileX_ = x;
            lastTileY_ = y;
            const core::Status status = bot.punch(x, y);
            if (pacedOut(status)) {
                return TaskState::Waiting;
            }
            --cell.punchesLeft;
            if (status.isOk()) {
                ++punched_;
            } else {
                LUM_DEBUG(kSubsystem, "%s punch on %d,%d failed: %s", bot.name().c_str(), x, y,
                          status.error().toString().c_str());
            }
            index_ = (cellIndex + 1) % cells_.size();
            nextActionAtMs_ = now + actionDelayMs_;
            return TaskState::Waiting;
        }
        }
    }

    ++cycles_;
    index_ = 0;
    if (!emptyTile && !ourBlock) {
        // Every selected cell holds something that is not ours: nothing here is
        // this task's to touch.
        return TaskState::Completed;
    }
    if (!haveBlock && !breakableBlock) {
        // The bag is empty and every one of our blocks is stuck; there is
        // nothing left to place and nothing left to break.
        return TaskState::Completed;
    }
    nextActionAtMs_ = now + kIdleCycleMs;
    return TaskState::Waiting;
}

core::JsonValue PlaceBreakTask::toJson() const {
    core::JsonValue value = core::JsonValue::object();
    value.set("kind", "place-break");
    value.set("item", static_cast<int64_t>(blockItem_));
    value.set("mask", static_cast<int64_t>(mask_));
    value.set("placed", static_cast<int64_t>(placed_));
    value.set("punched", static_cast<int64_t>(punched_));
    value.set("cycles", static_cast<int64_t>(cycles_));
    return value;
}

} // namespace sylphie::bot
